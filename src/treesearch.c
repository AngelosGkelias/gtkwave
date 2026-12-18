/*
 * Copyright (c) Tristan Gingold and Tony Bybell 2006-2017.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#include <config.h>
#include "globals.h"
#include <gtk/gtk.h>
#include <adwaita.h>
#include <string.h>
#include <ctype.h>
#include "gtk23compat.h"
#include "analyzer.h"
#include "tree.h"
#include "symbol.h"
#include "vcd.h"
#include "lx2.h"
#include "busy.h"
#include "debug.h"
#include "tcl_helper.h"
#include "signal_list.h"
#include "gw-fst-file.h"

/* Treesearch is a pop-up window used to select signals.
   It is composed of two main areas:
   * A tree area to select the hierarchy [tree area]
   * The (filtered) list of signals contained in the hierarchy [signal area].
*/

/* SIG_ROOT is the branch currently selected.
   Signals of SIG_ROOT are displayed in the signals window.  */

/* Only signals which match the filter are displayed in the signal area.  */

/* The signal area is based on a tree view which requires a store model.
   This store model contains the list of signals to be displayed.
*/
enum
{
    NAME_COLUMN,
    TREE_COLUMN,
    TYPE_COLUMN,
    DIR_COLUMN,
    DTYPE_COLUMN,
    N_COLUMNS
};

#define SST_NODE_FOUND 0
#define SST_NODE_CURRENT 2
#define SST_NODE_NOT_EXIST 1
#define SST_TREE_NOT_EXIST -1

/* list of autocoalesced (synthesized) filter names that need to be freed at some point) */

void free_afl(void)
{
    struct autocoalesce_free_list *at;

    while (GLOBALS->afl_treesearch_gtk2_c_1) {
        if (GLOBALS->afl_treesearch_gtk2_c_1->name)
            free_2(GLOBALS->afl_treesearch_gtk2_c_1->name);
        at = GLOBALS->afl_treesearch_gtk2_c_1->next;
        free_2(GLOBALS->afl_treesearch_gtk2_c_1);
        GLOBALS->afl_treesearch_gtk2_c_1 = at;
    }
}

/* point to pure signame (remove hierarchy) for fill_sig_store() */
static char *prune_hierarchy(char *nam)
{
    char cmpchar = '.';
    char *t = nam;
    char *lastmatch = NULL;

    while (t && *t) {
        if (*t == cmpchar) {
            lastmatch = t + 1;
        }
        t++;
    }

    return (lastmatch ? lastmatch : nam);
}

/* fix escaped signal names */
static void *fix_escaped_names(char *s, int do_free)
{
    char *s2 = s;
    int found = 0;

    while (*s2) {
        if ((*s2) == VCDNAM_ESCAPE) {
            found = 1;
            break;
        }
        s2++;
    }

    if (found) {
        s2 = strdup_2(s);
        if (do_free)
            free_2(s);
        s = s2;

        while (*s2) {
            if (*s2 == VCDNAM_ESCAPE) {
                *s2 = GLOBALS->hier_delimeter;
            } /* restore back to normal */
            s2++;
        }
    }

    return (s);
}

/* truncate VHDL types to string directly after final '.' */
char *varxt_fix(char *s)
{
    if (!s) {
        return NULL;
    }
    char *pnt = strrchr(s, '.');
    return (pnt ? (pnt + 1) : s);
}

/* Fill the store model using current SIG_ROOT and FILTER_STR.  */
void fill_sig_store(void)
{
    GwTreeNode *t;
    GwTreeNode *t_prev = NULL;
    GtkTreeIter iter;
    GtkTreeView *sig_tv = NULL;

    if (GLOBALS->selected_sig_name) {
        free_2(GLOBALS->selected_sig_name);
        GLOBALS->selected_sig_name = NULL;
    }

    /* Detach model from GtkTreeView during bulk rebuild to avoid O(N) per-row
     * layout/signal overhead when scopes contain tens of thousands of signals. */
    if (GLOBALS->dnd_sigview && GTK_IS_TREE_VIEW(GLOBALS->dnd_sigview) &&
        gtk_tree_view_get_model(GTK_TREE_VIEW(GLOBALS->dnd_sigview)) ==
            GTK_TREE_MODEL(GLOBALS->sig_store_treesearch_gtk2_c_1)) {
        sig_tv = GTK_TREE_VIEW(GLOBALS->dnd_sigview);
        g_object_ref(GLOBALS->sig_store_treesearch_gtk2_c_1);
        gtk_tree_view_set_model(sig_tv, NULL);
    }

    free_afl();
    gtk_list_store_clear(GLOBALS->sig_store_treesearch_gtk2_c_1);

    GwFacs *facs = gw_dump_file_get_facs(GLOBALS->dump_file);
    gboolean has_supplemental_datatypes =
        gw_dump_file_has_supplemental_datatypes(GLOBALS->dump_file);
    gboolean has_supplemental_vartypes = gw_dump_file_has_supplemental_vartypes(GLOBALS->dump_file);

    for (t = GLOBALS->sig_root_treesearch_gtk2_c_1; t != NULL; t = t->next) {
        int i = t->t_which;
        char *s, *tmp2;
        int vartype;
        int vardir;
        int is_tname = 0;
        int wrexm;
        int vardt;
        unsigned int varxt;
        char *varxt_pnt;

        if (i < 0) {
            t_prev = NULL;
            continue;
        }

        if (t_prev) /* duplicates removal for faulty dumpers */
        {
            if (!strcmp(t_prev->name, t->name)) {
                continue;
            }
        }
        t_prev = t;

        GwSymbol *fac = gw_facs_get(facs, i);

        varxt = fac->n->varxt;
        varxt_pnt = (varxt && GW_IS_FST_FILE(GLOBALS->dump_file))
                        ? varxt_fix(gw_fst_file_get_subvar(GW_FST_FILE(GLOBALS->dump_file), varxt))
                        : NULL;

        vartype = fac->n->vartype;
        if ((vartype < 0) || (vartype > GW_VAR_TYPE_MAX)) {
            vartype = 0;
        }

        vardir = fac->n->vardir; /* two bit already chops down to 0..3, but this doesn't hurt */
        if ((vardir < 0) || (vardir > GW_VAR_DIR_MAX)) {
            vardir = 0;
        }

        vardt = fac->n->vardt;
        if ((vardt < 0) || (vardt > GW_VAR_DATA_TYPE_MAX)) {
            vardt = 0;
        }

        if (!fac->vec_root) {
            is_tname = 1;
            s = t->name;
            s = fix_escaped_names(s, 0);
        } else {
            if (GLOBALS->autocoalesce) {
                char *p;
                if (fac->vec_root != fac)
                    continue;

                tmp2 = makename_chain(fac);
                p = prune_hierarchy(tmp2);
                s = (char *)malloc_2(strlen(p) + 4);
                strcpy(s, "[] ");
                strcpy(s + 3, p);
                s = fix_escaped_names(s, 1);
                free_2(tmp2);
            } else {
                char *p = prune_hierarchy(fac->name);
                s = (char *)malloc_2(strlen(p) + 4);
                strcpy(s, "[] ");
                strcpy(s + 3, p);
                s = fix_escaped_names(s, 1);
            }
        }

        wrexm = 0;
        if ((GLOBALS->filter_str_treesearch_gtk2_c_1 == NULL) ||
            ((!GLOBALS->filter_noregex_treesearch_gtk2_c_1) &&
             (wrexm = wave_regex_match(t->name, WAVE_REGEX_TREE)) &&
             (!GLOBALS->filter_matlen_treesearch_gtk2_c_1)) ||
            (GLOBALS->filter_matlen_treesearch_gtk2_c_1 &&
             ((GLOBALS->filter_typ_treesearch_gtk2_c_1 == vardir) ^
              GLOBALS->filter_typ_polarity_treesearch_gtk2_c_1) &&
             (wrexm || (wrexm = wave_regex_match(t->name, WAVE_REGEX_TREE))))) {
            gtk_list_store_prepend(GLOBALS->sig_store_treesearch_gtk2_c_1, &iter);
            if (is_tname) {
                gtk_list_store_set(GLOBALS->sig_store_treesearch_gtk2_c_1,
                                   &iter,
                                   NAME_COLUMN,
                                   s,
                                   TREE_COLUMN,
                                   t,
                                   TYPE_COLUMN,
                                   ((has_supplemental_datatypes && !has_supplemental_vartypes)
                                        ? (varxt ? varxt_pnt : gw_var_data_type_to_string(vardt))
                                        : gw_var_type_to_string(vartype)),
                                   DIR_COLUMN,
                                   gw_var_dir_to_string(vardir),
                                   DTYPE_COLUMN,
                                   varxt ? varxt_pnt : gw_var_data_type_to_string(vardt),
                                   -1);

                if (s != t->name) {
                    free_2(s);
                }
            } else {
                struct autocoalesce_free_list *a =
                    calloc_2(1, sizeof(struct autocoalesce_free_list));
                a->name = s;
                a->next = GLOBALS->afl_treesearch_gtk2_c_1;
                GLOBALS->afl_treesearch_gtk2_c_1 = a;

                gtk_list_store_set(GLOBALS->sig_store_treesearch_gtk2_c_1,
                                   &iter,
                                   NAME_COLUMN,
                                   s,
                                   TREE_COLUMN,
                                   t,
                                   TYPE_COLUMN,
                                   ((has_supplemental_datatypes && !has_supplemental_vartypes)
                                        ? (varxt ? varxt_pnt : gw_var_data_type_to_string(vardt))
                                        : gw_var_type_to_string(vartype)),
                                   DIR_COLUMN,
                                   gw_var_dir_to_string(vardir),
                                   DTYPE_COLUMN,
                                   varxt ? varxt_pnt : gw_var_data_type_to_string(vardt),
                                   -1);
            }
        } else {
            if (s != t->name) {
                free_2(s);
            }
        }
    }

    if (sig_tv != NULL) {
        gtk_tree_view_set_model(sig_tv, GTK_TREE_MODEL(GLOBALS->sig_store_treesearch_gtk2_c_1));
        g_object_unref(GLOBALS->sig_store_treesearch_gtk2_c_1);
    }
}

/*
 * tree open/close handling
 */
static void XXX_create_sst_nodes_if_necessary(GtkTreeModel *model,
                                              GtkTreeIter *iter,
                                              GtkTreePath *path)
{
#ifndef WAVE_DISABLE_FAST_TREE

    GwTreeNode *t;

    gtk_tree_model_get(model, iter, XXX_TREE_COLUMN, &t, -1);

    if (t->child) {
        GtkTreePath *path2 = gtk_tree_path_copy(path);
        GtkTreeIter iter2;

        gtk_tree_path_down(path2);

        while (path2) {
            if (!gtk_tree_model_get_iter(model, &iter2, path2)) {
                break;
            }

            gtk_tree_model_get(model, &iter2, XXX_TREE_COLUMN, &t, -1);

            if (t->t_which < 0) {
                if (!t->children_in_gui) {
                    GtkTreeIter iter2_copy = iter2;

                    t->children_in_gui = 1;

                    if (t->child)
                        XXX_maketree2(&iter2_copy, t->child, 0);
                }
            }

            gtk_tree_path_next(path2);
        }

        gtk_tree_path_free(path2);
    }

#endif
}

int force_open_tree_node(char *name, int keep_path_nodes_open, GwTreeNode **t_pnt)
{
    GtkTreeModel *model = GTK_TREE_MODEL(GLOBALS->treestore_main);
    GtkTreeIter iter;
    int rv = SST_NODE_NOT_EXIST; /* can possibly open */

    if (model && gtk_tree_model_get_iter_first(model, &iter)) {
        if (1) {
            int namlen = strlen(name);
            char *namecache = g_alloca(namlen + 1);
            char *name_end = name + namlen - 1;
            char *zap = name;
            int depth = 1;

            strcpy(namecache, name);
            for (;;) {
                GwTreeNode *t;
                gtk_tree_model_get(model, &iter, XXX_TREE_COLUMN, &t, -1);
                if (t_pnt) {
                    *t_pnt = t;
                }
                while (*zap) {
                    if (*zap != GLOBALS->hier_delimeter) {
                        zap++;
                    } else {
                        *zap = 0;
                        break;
                    }
                }

                if (!strcmp(t->name, name)) {
                    if (zap == name_end) {
                        GtkTreePath *path = gtk_tree_model_get_path(model, &iter);
                        GtkTreePath *path2 = gtk_tree_model_get_path(model, &iter);
                        gboolean *exphist = g_alloca(depth * sizeof(gboolean));
                        GtkTreePath **pathhist = g_alloca(depth * sizeof(GtkTreePath *));
                        int i = depth - 1;

                        memset(exphist, 0, depth * sizeof(gboolean)); /* scan-build */
                        memset(pathhist, 0, depth * sizeof(GtkTreePath *)); /* scan-build */

                        while (gtk_tree_path_up(path2)) {
                            exphist[i] =
                                gtk_tree_view_row_expanded(GTK_TREE_VIEW(GLOBALS->treeview_main),
                                                           path2);
                            pathhist[i] = gtk_tree_path_copy(path2);
                            i--;
                        }
                        gtk_tree_path_free(path2);

                        for (i = 0; i < depth; i++) /* fully expand down */
                        {
                            if (pathhist[i] != NULL) {
                                gtk_tree_view_expand_row(GTK_TREE_VIEW(GLOBALS->treeview_main),
                                                         pathhist[i],
                                                         0);
                            }
                        }

                        gtk_tree_view_expand_row(GTK_TREE_VIEW(GLOBALS->treeview_main), path, 0);

                        for (i = depth - 1; i >= 0; i--) /* collapse back up */
                        {
                            if (pathhist[i] != NULL) {
                                if (!keep_path_nodes_open && !exphist[i]) {
                                    gtk_tree_view_collapse_row(
                                        GTK_TREE_VIEW(GLOBALS->treeview_main),
                                        pathhist[i]);
                                }

                                gtk_tree_path_free(pathhist[i]);
                            }
                        }

                        gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(GLOBALS->treeview_main),
                                                     path,
                                                     NULL,
                                                     TRUE,
                                                     0.5,
                                                     0.5);

                        gtk_tree_path_free(path);
                        rv = SST_NODE_FOUND; /* opened */
                        GLOBALS->open_tree_nodes =
                            xl_insert(namecache, GLOBALS->open_tree_nodes, NULL);
                        return rv;
                        /* break; */
                    } else {
                        depth++;
                        GtkTreePath *path = gtk_tree_model_get_path(model, &iter);
                        XXX_create_sst_nodes_if_necessary(model, &iter, path);
                        gtk_tree_path_down(path);
                        gboolean child_exists = gtk_tree_model_get_iter(model, &iter, path);
                        gtk_tree_path_free(path);
                        if (!child_exists) {
                            break;
                        }
                        name = ++zap;
                        continue;
                    }
                }

                if (!gtk_tree_model_iter_next(model, &iter)) {
                    return (rv);
                }
            }
        }
    }

    return (SST_TREE_NOT_EXIST);
}

void dump_open_tree_nodes(FILE *wave, xl_Tree *t)
{
    if (t->left) {
        dump_open_tree_nodes(wave, t->left);
    }

    fprintf(wave, "[treeopen] %s\n", t->item);

    if (t->right) {
        dump_open_tree_nodes(wave, t->right);
    }
}

void select_tree_node(char *name)
{
    GtkTreeModel *model = GTK_TREE_MODEL(GLOBALS->treestore_main);
    GtkTreeIter iter;

    if (model && gtk_tree_model_get_iter_first(model, &iter)) {
        if (1) {
            int namlen = strlen(name);
            char *namecache = g_alloca(namlen + 1);
            char *name_end = name + namlen - 1;
            char *zap = name;

            strcpy(namecache, name);
            for (;;) {
                GwTreeNode *t;
                gtk_tree_model_get(model, &iter, XXX_TREE_COLUMN, &t, -1);
                while (*zap) {
                    if (*zap != GLOBALS->hier_delimeter) {
                        zap++;
                    } else {
                        *zap = 0;
                        break;
                    }
                }

                if (!strcmp(t->name, name)) {
                    if (zap == name_end) {
                        /* printf("[treeselectnode] '%s' ok\n", name); */
                        GtkTreePath *path = gtk_tree_model_get_path(model, &iter);
                        gtk_tree_view_set_cursor(GTK_TREE_VIEW(GLOBALS->treeview_main),
                                                 path,
                                                 NULL,
                                                 FALSE);
                        gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(GLOBALS->treeview_main),
                                                     path,
                                                     NULL,
                                                     TRUE,
                                                     0.5,
                                                     0.5);
                        gtk_tree_path_free(path);

                        GLOBALS->sst_sig_root_treesearch_gtk2_c_1 = t;
                        GLOBALS->sig_root_treesearch_gtk2_c_1 = t->child;
                        fill_sig_store();

                        return;
                    } else {
                        GtkTreePath *path = gtk_tree_model_get_path(model, &iter);
                        XXX_create_sst_nodes_if_necessary(model, &iter, path);
                        gtk_tree_path_down(path);
                        gboolean child_exists = gtk_tree_model_get_iter(model, &iter, path);
                        gtk_tree_path_free(path);
                        if (!child_exists) {
                            break;
                        }
                        name = ++zap;
                        continue;
                    }
                }

                if (!gtk_tree_model_iter_next(model, &iter)) {
                    return;
                }
            }
        }
    }
}

/* Callbacks for tree area when a row is selected/deselected.  */
static void XXX_select_row_callback(GtkTreeModel *model, GtkTreePath *path)
{
    GtkTreeIter iter;
    GwTreeNode *t;
    GwTreeNode **gctr;
    int depth, i;
    int len = 1;
    char *tstring;
    char hier_suffix[2];
    GtkTreePath *path2;

    if (!gtk_tree_model_get_iter(model, &iter, path)) {
        return; /* path describes a non-existing row - should not happen */
    }

    hier_suffix[0] = GLOBALS->hier_delimeter;
    hier_suffix[1] = 0;

    depth = gtk_tree_store_iter_depth(GLOBALS->treestore_main, &iter);
    depth++;

    path2 = gtk_tree_path_copy(path);

    gctr = g_alloca(depth * sizeof(GwTreeNode *));
    for (i = depth - 1; i >= 0; i--) {
        gtk_tree_model_get_iter(model, &iter, path2);
        gtk_tree_model_get(model, &iter, XXX_TREE_COLUMN, &gctr[i], -1);
        t = gctr[i];

        len += (strlen(t->name) + 1);
        gtk_tree_path_up(path2);
    }

    gtk_tree_path_free(path2);

    tstring = g_alloca(len);
    memset(tstring, 0, len);

    for (i = 0; i < depth; i++) {
        t = gctr[i];
        strcat(tstring, t->name);
        strcat(tstring, hier_suffix);
    }

    if (GLOBALS->selected_hierarchy_name) {
        free_2(GLOBALS->selected_hierarchy_name);
    }
    GLOBALS->selected_hierarchy_name = strdup_2(tstring);

    t = gctr[depth - 1];
    DEBUG(printf("TS: %08x %s\n", t, t->name));
    GLOBALS->sst_sig_root_treesearch_gtk2_c_1 = t;
    GLOBALS->sig_root_treesearch_gtk2_c_1 = t->child;
    fill_sig_store();
}

static void XXX_unselect_row_callback(GtkTreeModel *model, GtkTreePath *path)
{
    GtkTreeIter iter;
    GwTreeNode *t;

    if (!gtk_tree_model_get_iter(model, &iter, path)) {
        return; /* path describes a non-existing row - should not happen */
    }

    if (GLOBALS->selected_hierarchy_name) {
        free_2(GLOBALS->selected_hierarchy_name);
        GLOBALS->selected_hierarchy_name = NULL;
    }

    gtk_tree_model_get(model, &iter, XXX_TREE_COLUMN, &t, -1);
    if (t) {
        /* unused */
    }

    GwTreeNode *tree_root = gw_tree_get_root(gw_dump_file_get_tree(GLOBALS->dump_file));

    DEBUG(printf("TU: %08x %s\n", t, t->name));
    GLOBALS->sst_sig_root_treesearch_gtk2_c_1 = NULL;
    GLOBALS->sig_root_treesearch_gtk2_c_1 = tree_root;
    fill_sig_store();
}

/* Apply the current signal filter text and rebuild the signal area.  */
static void filter_apply(GtkWidget *widget)
{
    const char *t;

    /* Get the filter string, save it and change the store.  */
    if (GLOBALS->filter_str_treesearch_gtk2_c_1) {
        free_2((char *)GLOBALS->filter_str_treesearch_gtk2_c_1);
        GLOBALS->filter_str_treesearch_gtk2_c_1 = NULL;
    }
    t = gtk_editable_get_text(GTK_EDITABLE(widget));
    if (t == NULL || *t == 0)
        GLOBALS->filter_str_treesearch_gtk2_c_1 = NULL;
    else {
        int i;

        GLOBALS->filter_str_treesearch_gtk2_c_1 = malloc_2(strlen(t) + 1);
        strcpy(GLOBALS->filter_str_treesearch_gtk2_c_1, t);

        GLOBALS->filter_typ_treesearch_gtk2_c_1 = GW_VAR_DIR_UNSPECIFIED;
        GLOBALS->filter_typ_polarity_treesearch_gtk2_c_1 = 0;
        GLOBALS->filter_matlen_treesearch_gtk2_c_1 = 0;
        GLOBALS->filter_noregex_treesearch_gtk2_c_1 = 0;

        if (GLOBALS->filter_str_treesearch_gtk2_c_1[0] == '+') {
            for (i = 0; i <= GW_VAR_DIR_MAX; i++) {
                int tlen = strlen(gw_var_dir_to_string(i));
                if (!strncasecmp(gw_var_dir_to_string(i),
                                 GLOBALS->filter_str_treesearch_gtk2_c_1 + 1,
                                 tlen)) {
                    if (GLOBALS->filter_str_treesearch_gtk2_c_1[tlen + 1] == '+') {
                        GLOBALS->filter_matlen_treesearch_gtk2_c_1 = tlen + 2;
                        GLOBALS->filter_typ_treesearch_gtk2_c_1 = i;
                        if (GLOBALS->filter_str_treesearch_gtk2_c_1[tlen + 2] == 0) {
                            GLOBALS->filter_noregex_treesearch_gtk2_c_1 = 1;
                        }
                    }
                }
            }
        } else if (GLOBALS->filter_str_treesearch_gtk2_c_1[0] == '-') {
            for (i = 0; i <= GW_VAR_DIR_MAX; i++) {
                int tlen = strlen(gw_var_dir_to_string(i));
                if (!strncasecmp(gw_var_dir_to_string(i),
                                 GLOBALS->filter_str_treesearch_gtk2_c_1 + 1,
                                 tlen)) {
                    if (GLOBALS->filter_str_treesearch_gtk2_c_1[tlen + 1] == '-') {
                        GLOBALS->filter_matlen_treesearch_gtk2_c_1 = tlen + 2;
                        GLOBALS->filter_typ_treesearch_gtk2_c_1 = i;
                        GLOBALS->filter_typ_polarity_treesearch_gtk2_c_1 =
                            1; /* invert via XOR with 1 */
                        if (GLOBALS->filter_str_treesearch_gtk2_c_1[tlen + 2] == 0) {
                            GLOBALS->filter_noregex_treesearch_gtk2_c_1 = 1;
                        }
                    }
                }
            }
        }

        int regex_ok = 1;
        if (!GLOBALS->filter_noregex_treesearch_gtk2_c_1) {
            regex_ok = wave_regex_compile(GLOBALS->filter_str_treesearch_gtk2_c_1 +
                                              GLOBALS->filter_matlen_treesearch_gtk2_c_1,
                                          WAVE_REGEX_TREE);
        }
        if (regex_ok) {
            gtk_widget_remove_css_class(widget, "error");
        } else {
            gtk_widget_add_css_class(widget, "error");
        }
    }
    if (GLOBALS->filter_str_treesearch_gtk2_c_1 == NULL) {
        gtk_widget_remove_css_class(widget, "error");
    }
    fill_sig_store();
}

static void filter_stop_search_cb(GtkSearchEntry *entry, gpointer data)
{
    (void)data;

    if (*gtk_editable_get_text(GTK_EDITABLE(entry)) != '\0') {
        gtk_editable_set_text(GTK_EDITABLE(entry), "");
        filter_apply(GTK_WIDGET(entry));
    }
}

/* Signal callback for the filter widget: Return applies the filter.  */
static void filter_activate_cb(GtkWidget *widget, gpointer data)
{
    (void)data;

    filter_apply(widget);
}

static gboolean XXX_view_selection_func(GtkTreeSelection *selection,
                                        GtkTreeModel *model,
                                        GtkTreePath *path,
                                        gboolean path_currently_selected,
                                        gpointer userdata)
{
    (void)selection;
    (void)userdata;

    if (!path_currently_selected) {
        XXX_select_row_callback(model, path);
    } else {
        XXX_unselect_row_callback(model, path);
    }

    return (TRUE);
}

static void XXX_generic_tree_expand_collapse_callback(int is_expand,
                                                      GtkTreeModel *model,
                                                      GtkTreeIter *iter,
                                                      GtkTreePath *path)
{
    GwTreeNode *t;
    GwTreeNode **gctr;
    int depth, i;
    int len = 1;
    char *tstring;
    char hier_suffix[2];
    GtkTreePath *path2;

    if (!gtk_tree_model_get_iter(model, iter, path)) {
        return; /* path describes a non-existing row - should not happen */
    }

    hier_suffix[0] = GLOBALS->hier_delimeter;
    hier_suffix[1] = 0;

    depth = gtk_tree_store_iter_depth(GLOBALS->treestore_main, iter);
    depth++;

    path2 = gtk_tree_path_copy(path);

    gctr = g_alloca(depth * sizeof(GwTreeNode *));
    for (i = depth - 1; i >= 0; i--) {
        gtk_tree_model_get_iter(model, iter, path2);
        gtk_tree_model_get(model, iter, XXX_TREE_COLUMN, &gctr[i], -1);
        t = gctr[i];

        len += (strlen(t->name) + 1);
        gtk_tree_path_up(path2);
    }

    gtk_tree_path_free(path2);

    tstring = g_alloca(len);
    memset(tstring, 0, len);

    for (i = 0; i < depth; i++) {
        t = gctr[i];
        strcat(tstring, t->name);
        strcat(tstring, hier_suffix);
    }

    if (GLOBALS->open_tree_nodes) {
        GLOBALS->open_tree_nodes = xl_splay(tstring, GLOBALS->open_tree_nodes);
    }

    if (is_expand) {
        GLOBALS->open_tree_nodes = xl_insert(tstring, GLOBALS->open_tree_nodes, NULL);
    } else {
        GLOBALS->open_tree_nodes = xl_delete(tstring, GLOBALS->open_tree_nodes);
    }
}

static void XXX_tree_expand_callback(GtkTreeView *tree_view,
                                     GtkTreeIter *iter,
                                     GtkTreePath *path,
                                     gpointer user_data)
{
    (void)tree_view;
    (void)user_data;

    XXX_create_sst_nodes_if_necessary(
        gtk_tree_view_get_model(GTK_TREE_VIEW(GLOBALS->treeview_main)),
        iter,
        path);

    XXX_generic_tree_expand_collapse_callback(
        1,
        gtk_tree_view_get_model(GTK_TREE_VIEW(GLOBALS->treeview_main)),
        iter,
        path);

#ifdef WAVE_GTK3_SIZE_ALLOCATE_WORKAROUND_TREESEARCH
    gtk_widget_queue_resize(GTK_WIDGET(GLOBALS->treeview_main));
#endif

#ifdef WAVE_ALLOW_QUARTZ_FLUSH_WORKAROUND
#ifdef MAC_INTEGRATION
    /* workaround for ctree not rendering properly in OSX */
    gtk_widget_set_visible(GTK_WIDGET(GLOBALS->treeview_main), FALSE);
    gtk_widget_set_visible(GTK_WIDGET(GLOBALS->treeview_main), TRUE);
#endif
#endif
}

static void XXX_tree_collapse_callback(GtkTreeView *tree_view,
                                       GtkTreeIter *iter,
                                       GtkTreePath *path,
                                       gpointer user_data)
{
    (void)tree_view;
    (void)user_data;

    XXX_generic_tree_expand_collapse_callback(
        0,
        gtk_tree_view_get_model(GTK_TREE_VIEW(GLOBALS->treeview_main)),
        iter,
        path);

#ifdef WAVE_ALLOW_QUARTZ_FLUSH_WORKAROUND
#ifdef MAC_INTEGRATION
    /* workaround for ctree not rendering properly in OSX */
    gtk_widget_set_visible(GTK_WIDGET(GLOBALS->treeview_main), FALSE);
    gtk_widget_set_visible(GTK_WIDGET(GLOBALS->treeview_main), TRUE);
#endif
#endif
}

/*
 * select/unselect all in treeview
 */
void treeview_select_all_callback(void)
{
    GtkTreeSelection *ts = gtk_tree_view_get_selection(GTK_TREE_VIEW(GLOBALS->dnd_sigview));
    gtk_tree_selection_select_all(ts);
}

void treeview_unselect_all_callback(void)
{
    GtkTreeSelection *ts = gtk_tree_view_get_selection(GTK_TREE_VIEW(GLOBALS->dnd_sigview));
    gtk_tree_selection_unselect_all(ts);
}

int treebox_is_active(void)
{
    return (GLOBALS->is_active_treesearch_gtk2_c_6);
}

/***************************************************************************/

/* Callback for insert/replace/append buttions.
   This call-back is called for every signal selected.  */

static void sig_selection_foreach(GtkTreeModel *model,
                                  GtkTreePath *path,
                                  GtkTreeIter *iter,
                                  gpointer data)
{
    (void)path;
    (void)data;

    GwTreeNode *sel;
    /* const enum sst_cb_action action = (enum sst_cb_action)data; */
    int i;
    int low, high;

    /* Get the tree.  */
    gtk_tree_model_get(model, iter, TREE_COLUMN, &sel, -1);

    if (!sel)
        return;

    low = fetchlow(sel)->t_which;
    high = fetchhigh(sel)->t_which;

    GwFacs *facs = gw_dump_file_get_facs(GLOBALS->dump_file);

    /* Add signals and vectors.  */
    for (i = low; i <= high; i++) {
        int len;
        GwSymbol *s = gw_facs_get(facs, i);
        GwSymbol *t = s->vec_root;
        if ((t) && (GLOBALS->autocoalesce)) {
            if (get_s_selected(t)) {
                set_s_selected(t, 0);
                len = 0;
                while (t) {
                    len++;
                    t = t->vec_chain;
                }
                if (len)
                    add_vector_chain(s->vec_root, len);
            }
        } else {
            AddNode(s->n, NULL);
        }
    }
}

static void sig_selection_foreach_finalize(gpointer data)
{
    const enum sst_cb_action action = GPOINTER_TO_INT(data);

    if (action == SST_ACTION_REPLACE || action == SST_ACTION_INSERT ||
        action == SST_ACTION_PREPEND) {
        GwTrace *tfirst = NULL;
        GwTrace *tlast = NULL;
        GwTrace *t;
        GwTrace **tp = NULL;
        int numhigh = 0;
        int it;

        if (action == SST_ACTION_REPLACE) {
            tfirst = GLOBALS->traces.first;
            tlast = GLOBALS->traces.last; /* cache for highlighting */
        }

        GLOBALS->traces.buffercount = GLOBALS->traces.total;
        GLOBALS->traces.buffer = GLOBALS->traces.first;
        GLOBALS->traces.bufferlast = GLOBALS->traces.last;
        GLOBALS->traces.first = GLOBALS->tcache_treesearch_gtk2_c_2.first;
        GLOBALS->traces.last = GLOBALS->tcache_treesearch_gtk2_c_2.last;
        GLOBALS->traces.total = GLOBALS->tcache_treesearch_gtk2_c_2.total;

        if (action == SST_ACTION_REPLACE) {
            t = GLOBALS->traces.first;
            while (t) {
                if (t->flags & TR_HIGHLIGHT) {
                    numhigh++;
                }
                t = t->t_next;
            }
            if (numhigh) {
                tp = calloc_2(numhigh, sizeof(GwTrace *));
                t = GLOBALS->traces.first;
                it = 0;
                while (t) {
                    if (t->flags & TR_HIGHLIGHT) {
                        tp[it++] = t;
                    }
                    t = t->t_next;
                }
            }
        }

        if (action == SST_ACTION_PREPEND) {
            PrependBuffer();
        } else {
            PasteBuffer();
        }

        GLOBALS->traces.buffercount = GLOBALS->tcache_treesearch_gtk2_c_2.buffercount;
        GLOBALS->traces.buffer = GLOBALS->tcache_treesearch_gtk2_c_2.buffer;
        GLOBALS->traces.bufferlast = GLOBALS->tcache_treesearch_gtk2_c_2.bufferlast;

        if (action == SST_ACTION_REPLACE) {
            for (it = 0; it < numhigh; it++) {
                tp[it]->flags |= TR_HIGHLIGHT;
            }

            t = tfirst;
            while (t) {
                t->flags &= ~TR_HIGHLIGHT;
                if (t == tlast)
                    break;
                t = t->t_next;
            }

            CutBuffer();

            while (tfirst) {
                tfirst->flags |= TR_HIGHLIGHT;
                if (tfirst == tlast)
                    break;
                tfirst = tfirst->t_next;
            }

            if (tp) {
                free_2(tp);
            }
        }
    }
}

static void sig_selection_foreach_preload_lx2(GtkTreeModel *model,
                                              GtkTreePath *path,
                                              GtkTreeIter *iter,
                                              gpointer data)
{
    (void)path;
    (void)data;

    GwTreeNode *sel;
    /* const enum sst_cb_action action = (enum sst_cb_action)data; */
    int i;
    int low, high;

    /* Get the tree.  */
    gtk_tree_model_get(model, iter, TREE_COLUMN, &sel, -1);

    if (!sel)
        return;

    low = fetchlow(sel)->t_which;
    high = fetchhigh(sel)->t_which;

    GwFacs *facs = gw_dump_file_get_facs(GLOBALS->dump_file);

    /* If signals are vectors, coalesces vectors if so.  */
    for (i = low; i <= high; i++) {
        GwSymbol *s = gw_facs_get(facs, i);
        if (s->vec_root) {
            set_s_selected(s->vec_root, GLOBALS->autocoalesce);
        }
    }

    /* LX2 */
    if (GLOBALS->is_lx2) {
        for (i = low; i <= high; i++) {
            GwSymbol *s = gw_facs_get(facs, i);
            GwSymbol *t = s->vec_root;
            if ((t) && (GLOBALS->autocoalesce)) {
                if (get_s_selected(t)) {
                    while (t) {
                        if (t->n->mv.mvlfac) {
                            lx2_set_fac_process_mask(t->n);
                            GLOBALS->pre_import_treesearch_gtk2_c_1++;
                        }
                        t = t->vec_chain;
                    }
                }
            } else {
                if (s->n->mv.mvlfac) {
                    lx2_set_fac_process_mask(s->n);
                    GLOBALS->pre_import_treesearch_gtk2_c_1++;
                }
            }
        }
    }
    /* LX2 */
}

void action_callback(enum sst_cb_action action)
{
    if (action == SST_ACTION_NONE)
        return; /* only used for double-click in signals pane of SST */

    GLOBALS->pre_import_treesearch_gtk2_c_1 = 0;

    /* once through to mass gather lx2 traces... */
    gtk_tree_selection_selected_foreach(GLOBALS->sig_selection_treesearch_gtk2_c_1,
                                        &sig_selection_foreach_preload_lx2,
                                        GINT_TO_POINTER(action));
    if (GLOBALS->pre_import_treesearch_gtk2_c_1) {
        lx2_import_masked();
    }

    /* then do */
    if (action == SST_ACTION_INSERT || action == SST_ACTION_REPLACE ||
        action == SST_ACTION_PREPEND) {
        /* Save and clear current traces.  */
        memcpy(&GLOBALS->tcache_treesearch_gtk2_c_2, &GLOBALS->traces, sizeof(Traces));
        GLOBALS->traces.total = 0;
        GLOBALS->traces.first = GLOBALS->traces.last = NULL;
    }

    gtk_tree_selection_selected_foreach(GLOBALS->sig_selection_treesearch_gtk2_c_1,
                                        &sig_selection_foreach,
                                        GINT_TO_POINTER(action));

    sig_selection_foreach_finalize(GINT_TO_POINTER(action));

    if (action == SST_ACTION_APPEND) {
        gw_signal_list_scroll_to_trace(GW_SIGNAL_LIST(GLOBALS->signalarea), GLOBALS->traces.last);
    }
    redraw_signals_and_waves();
}

static void insert_callback(GtkWidget *widget, GtkWidget *nothing)
{
    (void)nothing;

    set_window_busy(widget);
    action_callback(SST_ACTION_INSERT);
    set_window_idle(widget);
}

static void replace_callback(GtkWidget *widget, GtkWidget *nothing)
{
    (void)nothing;

    set_window_busy(widget);
    action_callback(SST_ACTION_REPLACE);
    set_window_idle(widget);
}

static void ok_callback(GtkWidget *widget, GtkWidget *nothing)
{
    (void)nothing;

    set_window_busy(widget);
    action_callback(SST_ACTION_APPEND);
    set_window_idle(widget);
}

/**********************************************************************/

static gboolean view_selection_func(GtkTreeSelection *selection,
                                    GtkTreeModel *model,
                                    GtkTreePath *path,
                                    gboolean path_currently_selected,
                                    gpointer userdata)
{
    (void)selection;
    (void)userdata;

    GtkTreeIter iter;

    if (gtk_tree_model_get_iter(model, &iter, path)) {
        gchar *name;

        gtk_tree_model_get(model, &iter, 0, &name, -1);

        if (GLOBALS->selected_sig_name) {
            free_2(GLOBALS->selected_sig_name);
            GLOBALS->selected_sig_name = NULL;
        }

        if (!path_currently_selected) {
            GLOBALS->selected_sig_name = strdup_2(name);
        }

        g_free(name);
    }
    return TRUE; /* allow selection state to change */
}

/**********************************************************************/

/* Double click (or Enter) on a signal in the SST signal list performs the
 * configured default action.  GTK4 delivers this through row-activated.  */
static void sig_context_append(GSimpleAction *action, GVariant *param, gpointer data)
{
    (void)action;
    (void)param;
    (void)data;
    action_callback(SST_ACTION_APPEND);
}

static void sig_context_insert(GSimpleAction *action, GVariant *param, gpointer data)
{
    (void)action;
    (void)param;
    (void)data;
    action_callback(SST_ACTION_INSERT);
}

static void sig_context_replace(GSimpleAction *action, GVariant *param, gpointer data)
{
    (void)action;
    (void)param;
    (void)data;
    action_callback(SST_ACTION_REPLACE);
}

static void sig_context_copy_name(GSimpleAction *action, GVariant *param, gpointer data)
{
    GtkTreeView *tree_view = GTK_TREE_VIEW(data);
    GtkTreeSelection *selection;
    GtkTreeModel *model = NULL;
    GList *rows;

    (void)action;
    (void)param;

    if (!tree_view) {
        return;
    }

    selection = gtk_tree_view_get_selection(tree_view);
    rows = gtk_tree_selection_get_selected_rows(selection, &model);
    if (!rows || !model) {
        return;
    }

    GString *names = g_string_new(NULL);
    for (GList *l = rows; l != NULL; l = l->next) {
        GtkTreeIter iter;
        if (gtk_tree_model_get_iter(model, &iter, (GtkTreePath *)l->data)) {
            gchar *sig_name = NULL;
            gtk_tree_model_get(model, &iter, NAME_COLUMN, &sig_name, -1);
            if (sig_name) {
                if (names->len > 0) {
                    g_string_append_c(names, '\n');
                }
                if (GLOBALS->selected_hierarchy_name && *GLOBALS->selected_hierarchy_name) {
                    g_string_append(names, GLOBALS->selected_hierarchy_name);
                    g_string_append_c(names, GLOBALS->hier_delimeter);
                }
                g_string_append(names, sig_name);
                g_free(sig_name);
            }
        }
    }
    g_list_free_full(rows, (GDestroyNotify)gtk_tree_path_free);

    if (names->len > 0) {
        GdkDisplay *display = gtk_widget_get_display(GTK_WIDGET(tree_view));
        if (display) {
            gdk_clipboard_set_text(gdk_display_get_clipboard(display), names->str);
        }
        status_text("Copied signal name to clipboard.\n");
    }
    g_string_free(names, TRUE);
}

static void sig_popup_closed(GtkPopover *popover, gpointer data)
{
    (void)data;
    if (gtk_widget_get_parent(GTK_WIDGET(popover)) != NULL) {
        gtk_widget_unparent(GTK_WIDGET(popover));
    }
}

static void sig_right_click_cb(GtkGestureClick *gesture,
                               int n_press,
                               double x,
                               double y,
                               gpointer data)
{
    GtkTreeView *tree_view = GTK_TREE_VIEW(data);
    GtkTreePath *path = NULL;
    GtkTreeSelection *selection;
    int bx = 0, by = 0;

    (void)gesture;
    (void)n_press;

    gtk_tree_view_convert_widget_to_bin_window_coords(tree_view, (int)x, (int)y, &bx, &by);
    selection = gtk_tree_view_get_selection(tree_view);
    if (gtk_tree_view_get_path_at_pos(tree_view, bx, by, &path, NULL, NULL, NULL)) {
        if (!gtk_tree_selection_path_is_selected(selection, path)) {
            gtk_tree_selection_unselect_all(selection);
            gtk_tree_selection_select_path(selection, path);
        }
        gtk_tree_path_free(path);
    }

    if (gtk_tree_selection_count_selected_rows(selection) == 0) {
        return;
    }

    GMenu *menu = g_menu_new();
    g_menu_append(menu, "Append", "sstsig.append");
    g_menu_append(menu, "Insert", "sstsig.insert");
    g_menu_append(menu, "Replace", "sstsig.replace");

    GMenu *copy_section = g_menu_new();
    g_menu_append(copy_section, "Copy Full Name", "sstsig.copy");
    g_menu_append_section(menu, NULL, G_MENU_MODEL(copy_section));
    g_object_unref(copy_section);

    GSimpleActionGroup *group = g_simple_action_group_new();
    const GActionEntry entries[] = {
        {"append", sig_context_append, NULL, NULL, NULL},
        {"insert", sig_context_insert, NULL, NULL, NULL},
        {"replace", sig_context_replace, NULL, NULL, NULL},
        {"copy", sig_context_copy_name, NULL, NULL, NULL},
    };
    g_action_map_add_action_entries(G_ACTION_MAP(group),
                                    entries,
                                    G_N_ELEMENTS(entries),
                                    tree_view);

    GtkWidget *popover = gtk_popover_menu_new_from_model(G_MENU_MODEL(menu));
    g_object_unref(menu);
    gtk_widget_insert_action_group(popover, "sstsig", G_ACTION_GROUP(group));
    g_object_unref(group);

    gtk_popover_set_has_arrow(GTK_POPOVER(popover), FALSE);
    gtk_widget_set_parent(popover, GTK_WIDGET(tree_view));
    GdkRectangle rect = {(int)x, (int)y, 1, 1};
    gtk_popover_set_pointing_to(GTK_POPOVER(popover), &rect);
    g_signal_connect(popover, "closed", G_CALLBACK(sig_popup_closed), NULL);
    gtk_popover_popup(GTK_POPOVER(popover));
}

static void signal_row_activated_cb(GtkTreeView *tree_view,
                                    GtkTreePath *path,
                                    GtkTreeViewColumn *column,
                                    gpointer user_data)
{
    GtkTreeSelection *selection;

    (void)path;
    (void)column;
    (void)user_data;

    selection = gtk_tree_view_get_selection(tree_view);
    if (selection && gtk_tree_selection_count_selected_rows(selection) > 0) {
        action_callback(GLOBALS->sst_dbl_action_type);
    }
}

/* Select the hierarchy row under a pointer position.  GTK's own treeview
 * gesture does this for secondary clicks too, but our controller can run
 * before it; doing it here ensures a right click on a different row acts on
 * that row and updates the signal list in the same event. */
static void hierarchy_select_row_at(GtkTreeView *tree_view, double x, double y)
{
    GtkTreePath *path = NULL;
    GtkTreeSelection *selection;
    int bin_x, bin_y;

    gtk_tree_view_convert_widget_to_bin_window_coords(tree_view,
                                                      (int)x,
                                                      (int)y,
                                                      &bin_x,
                                                      &bin_y);

    if (!gtk_tree_view_get_path_at_pos(tree_view, bin_x, bin_y, &path, NULL, NULL, NULL)) {
        return;
    }

    selection = gtk_tree_view_get_selection(tree_view);
    if (!gtk_tree_selection_path_is_selected(selection, path)) {
        gtk_tree_view_set_cursor(tree_view, path, NULL, FALSE);
    }

    gtk_tree_path_free(path);
}

/* Right click in the hierarchy opens the SST context menu.  The popover is
 * presented from an idle callback so a re-entrant popup present cannot run
 * inside the GtkGestureClick::pressed emission; the row selection and signal
 * list refresh still happen synchronously. */
struct hierarchy_popup_ctx
{
    GtkWidget *widget;
    double x;
    double y;
};

static void hierarchy_popup_ctx_free(gpointer data)
{
    struct hierarchy_popup_ctx *ctx = data;

    g_object_unref(ctx->widget);
    g_free(ctx);
}

static gboolean hierarchy_popup_idle(gpointer data)
{
    struct hierarchy_popup_ctx *ctx = data;

    if (ctx->widget && GLOBALS->sst_sig_root_treesearch_gtk2_c_1) {
        do_sst_popup_menu_at(ctx->widget, ctx->x, ctx->y);
    }

    return G_SOURCE_REMOVE;
}

static void hierarchy_open_popup_at(GtkWidget *widget, double x, double y)
{
    struct hierarchy_popup_ctx *ctx = g_new0(struct hierarchy_popup_ctx, 1);

    ctx->widget = g_object_ref(widget);
    ctx->x = x;
    ctx->y = y;
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,
                    hierarchy_popup_idle,
                    ctx,
                    hierarchy_popup_ctx_free);
}

static void hierarchy_right_click_cb(GtkGestureClick *gesture,
                                     gint n_press,
                                     gdouble x,
                                     gdouble y,
                                     gpointer user_data)
{
    (void)n_press;

    if (gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture)) !=
        GDK_BUTTON_SECONDARY) {
        return;
    }

    hierarchy_select_row_at(GTK_TREE_VIEW(user_data), x, y);

    if (GLOBALS->sst_sig_root_treesearch_gtk2_c_1) {
        hierarchy_open_popup_at(GTK_WIDGET(user_data), x, y);
        gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    }
}

/* Shift+F10 / Menu opens the same hierarchy popup at the selected row.  The
 * popover handles Escape to dismiss itself.  This is a managed shortcut
 * controller: managed shortcuts are evaluated by the window's capture-phase
 * shortcut manager, before GtkTreeView's own key controller can consume F10 or
 * start its type-ahead popover.  The callback returns FALSE when the treeview
 * does not have focus, so the shortcut only acts on the hierarchy. */
static gboolean hierarchy_shortcut_activate(GtkWidget *widget,
                                            GVariant *args,
                                            gpointer user_data)
{
    GtkTreeView *tree_view = GTK_TREE_VIEW(user_data);
    GtkTreeSelection *selection;
    GtkTreeModel *model;
    GtkTreeIter iter;
    GtkTreePath *path;
    GdkRectangle rect;

    (void)widget;
    (void)args;

    if (!gtk_widget_has_focus(GTK_WIDGET(tree_view))) {
        return FALSE;
    }

    selection = gtk_tree_view_get_selection(tree_view);
    if (!gtk_tree_selection_get_selected(selection, &model, &iter)) {
        return FALSE;
    }

    path = gtk_tree_model_get_path(model, &iter);
    gtk_tree_view_get_background_area(tree_view, path, NULL, &rect);
    gtk_tree_path_free(path);
    gtk_tree_view_convert_bin_window_to_widget_coords(tree_view, rect.x, rect.y, &rect.x, &rect.y);

    hierarchy_open_popup_at(GTK_WIDGET(tree_view), rect.x + 16, rect.y + rect.height);

    return TRUE;
}

static void hierarchy_add_shortcuts(GtkWidget *tree_view)
{
    GtkEventController *controller = gtk_shortcut_controller_new();
    GtkShortcut *shortcut;

    gtk_shortcut_controller_set_scope(GTK_SHORTCUT_CONTROLLER(controller),
                                      GTK_SHORTCUT_SCOPE_MANAGED);
    gtk_event_controller_set_propagation_phase(controller, GTK_PHASE_CAPTURE);

    shortcut = gtk_shortcut_new(
        gtk_keyval_trigger_new(GDK_KEY_F10, GDK_SHIFT_MASK),
        gtk_callback_action_new(hierarchy_shortcut_activate, tree_view, NULL));
    gtk_shortcut_controller_add_shortcut(GTK_SHORTCUT_CONTROLLER(controller),
                                         g_object_ref_sink(shortcut));
    g_object_unref(shortcut);

    shortcut = gtk_shortcut_new(gtk_keyval_trigger_new(GDK_KEY_Menu, 0),
                                gtk_callback_action_new(hierarchy_shortcut_activate,
                                                        tree_view,
                                                        NULL));
    gtk_shortcut_controller_add_shortcut(GTK_SHORTCUT_CONTROLLER(controller),
                                         g_object_ref_sink(shortcut));
    g_object_unref(shortcut);

    gtk_widget_add_controller(tree_view, controller);
}

/**********************************************************************/

/*
 * for use with expander in gtk2.4 and higher...
 */
GtkWidget *treeboxframe(const char *title)
{
    (void)title;

    GtkWidget *scrolled_win, *sig_scroll_win;
    GtkWidget *hbox;
    GtkWidget *button1, *button2, *button4;
    GtkWidget *sig_frame;
    GtkWidget *vbox, *vpan, *filter_hbox;
    GtkWidget *sig_view;

    GLOBALS->is_active_treesearch_gtk2_c_6 = 1;

    /* create the SST pane */

    vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(vbox, 6);
    gtk_widget_set_margin_end(vbox, 6);
    gtk_widget_set_margin_top(vbox, 6);
    gtk_widget_set_margin_bottom(vbox, 6);
    gtk_widget_set_hexpand(vbox, TRUE);
    gtk_widget_set_vexpand(vbox, TRUE);

    vpan = gtk_paned_new(GTK_ORIENTATION_VERTICAL); /* GLOBALS->sst_vpaned is to be used to clone
                                                       position over during reload */
    GLOBALS->sst_vpaned = (GtkPaned *)vpan;
    gtk_box_append(GTK_BOX(vbox), vpan);

    gtk_widget_set_vexpand(vpan, TRUE); /* the pane has to grow with the SST expander */

    /* Hierarchy.  */
    GLOBALS->gtk2_tree_frame = gtk_frame_new(NULL);
    gtk_widget_set_margin_start(GLOBALS->gtk2_tree_frame, 3);
    gtk_widget_set_margin_end(GLOBALS->gtk2_tree_frame, 3);
    gtk_widget_set_margin_top(GLOBALS->gtk2_tree_frame, 3);
    gtk_widget_set_margin_bottom(GLOBALS->gtk2_tree_frame, 3);
    gtk_paned_set_start_child(GTK_PANED(vpan), GLOBALS->gtk2_tree_frame);
    gtk_paned_set_resize_start_child(GTK_PANED(vpan), TRUE);
    gtk_paned_set_shrink_start_child(GTK_PANED(vpan), FALSE);

    GwTreeNode *tree_root = gw_tree_get_root(gw_dump_file_get_tree(GLOBALS->dump_file));

    XXX_maketree(NULL, tree_root);
    gtk_tree_selection_set_select_function(
        gtk_tree_view_get_selection(GTK_TREE_VIEW(GLOBALS->treeview_main)),
        XXX_view_selection_func,
        NULL,
        NULL);
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(GLOBALS->treeview_main)),
                                GTK_SELECTION_SINGLE);
    gtkwave_signal_connect_object(GLOBALS->treeview_main,
                                  "row-expanded",
                                  G_CALLBACK(XXX_tree_expand_callback),
                                  NULL);
    gtkwave_signal_connect_object(GLOBALS->treeview_main,
                                  "row-collapsed",
                                  G_CALLBACK(XXX_tree_collapse_callback),
                                  NULL);

    /* GtkTreeView's interactive type-ahead builds its search popover with the
     * same broken CSS-node insertion that affects any popover parented to the
     * treeview (see menu.c), and it consumes F10 before the hierarchy context
     * shortcut can run.  The SST filter entry provides the keyboard search, so
     * keep the deprecated type-ahead popover disabled. */
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(GLOBALS->treeview_main), FALSE);

    scrolled_win = gtk_scrolled_window_new();
    gtk_widget_set_size_request(GTK_WIDGET(scrolled_win), -1, 50);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled_win),
                                   GTK_POLICY_AUTOMATIC,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled_win),
                                  GTK_WIDGET(GLOBALS->treeview_main));

    GtkGesture *hier_click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(hier_click), GDK_BUTTON_SECONDARY);
    gtk_widget_add_controller(GLOBALS->treeview_main, GTK_EVENT_CONTROLLER(hier_click));
    g_signal_connect(hier_click,
                     "pressed",
                     G_CALLBACK(hierarchy_right_click_cb),
                     GLOBALS->treeview_main);

    hierarchy_add_shortcuts(GLOBALS->treeview_main);

    gtk_frame_set_child(GTK_FRAME(GLOBALS->gtk2_tree_frame), scrolled_win);

    /* Signal names.  */
    GLOBALS->sig_store_treesearch_gtk2_c_1 = gtk_list_store_new(N_COLUMNS,
                                                                G_TYPE_STRING,
                                                                G_TYPE_POINTER,
                                                                G_TYPE_STRING,
                                                                G_TYPE_STRING,
                                                                G_TYPE_STRING);
    GLOBALS->sst_sig_root_treesearch_gtk2_c_1 = NULL;
    GLOBALS->sig_root_treesearch_gtk2_c_1 = tree_root;
    fill_sig_store();

    sig_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(GLOBALS->sig_store_treesearch_gtk2_c_1));

    /* The view now holds a reference.  We can get rid of our own reference */
    g_object_unref(G_OBJECT(GLOBALS->sig_store_treesearch_gtk2_c_1));

    gtk_tree_view_set_activate_on_single_click(GTK_TREE_VIEW(sig_view), FALSE);
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(sig_view), TRUE);
    gtk_widget_set_hexpand(sig_view, TRUE);
    gtk_widget_set_vexpand(sig_view, TRUE);
    gtk_accessible_update_property(GTK_ACCESSIBLE(sig_view),
                                   GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   "Signals in the selected hierarchy",
                                   -1);

    {
        GtkTreeViewColumn *column;

        gboolean has_nonimplicit_directions =
            gw_dump_file_has_nonimplicit_directions(GLOBALS->dump_file);
        gboolean has_supplemental_datatypes =
            gw_dump_file_has_supplemental_datatypes(GLOBALS->dump_file);
        gboolean has_supplemental_vartypes =
            gw_dump_file_has_supplemental_vartypes(GLOBALS->dump_file);

        switch (GLOBALS->loaded_file_type) {
#ifdef EXTLOAD_SUFFIX
            case EXTLOAD_FILE:
#endif
            case FST_FILE:
                /* fallthrough for Dir is deliberate for extload and FST */
                if (has_nonimplicit_directions) {
                    column = gtk_tree_view_column_new_with_attributes(
                        "Dir", gtk_cell_renderer_text_new(), "text", DIR_COLUMN, NULL);
                    gtk_tree_view_column_set_resizable(column, TRUE);
                    gtk_tree_view_append_column(GTK_TREE_VIEW(sig_view), column);
                }
                /* fallthrough */
            case VCD_RECODER_FILE:
            case DUMPLESS_FILE:
                column = gtk_tree_view_column_new_with_attributes(
                    (has_supplemental_datatypes && has_supplemental_vartypes) ? "VType" : "Type",
                    gtk_cell_renderer_text_new(),
                    "text",
                    TYPE_COLUMN,
                    NULL);
                gtk_tree_view_column_set_resizable(column, TRUE);
                gtk_tree_view_append_column(GTK_TREE_VIEW(sig_view), column);
                if (has_supplemental_datatypes && has_supplemental_vartypes) {
                    column = gtk_tree_view_column_new_with_attributes(
                        "DType", gtk_cell_renderer_text_new(), "text", DTYPE_COLUMN, NULL);
                    gtk_tree_view_column_set_resizable(column, TRUE);
                    gtk_tree_view_append_column(GTK_TREE_VIEW(sig_view), column);
                }
                break;
            case GHW_FILE:
            case MISSING_FILE:
            default:
                break;
        }

        column = gtk_tree_view_column_new_with_attributes(
            "Signals", gtk_cell_renderer_text_new(), "text", NAME_COLUMN, NULL);
        gtk_tree_view_column_set_expand(column, TRUE);
        gtk_tree_view_column_set_resizable(column, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(sig_view), column);

        /* Setup the selection handler */
        GLOBALS->sig_selection_treesearch_gtk2_c_1 =
            gtk_tree_view_get_selection(GTK_TREE_VIEW(sig_view));
        gtk_tree_selection_set_mode(GLOBALS->sig_selection_treesearch_gtk2_c_1,
                                    GTK_SELECTION_MULTIPLE);
        gtk_tree_selection_set_select_function(GLOBALS->sig_selection_treesearch_gtk2_c_1,
                                               view_selection_func,
                                               NULL,
                                               NULL);

        gtkwave_signal_connect(sig_view,
                               "row-activated",
                               G_CALLBACK(signal_row_activated_cb),
                               NULL);

        GtkGesture *sig_click = gtk_gesture_click_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(sig_click), GDK_BUTTON_SECONDARY);
        g_signal_connect(sig_click, "pressed", G_CALLBACK(sig_right_click_cb), sig_view);
        gtk_widget_add_controller(sig_view, GTK_EVENT_CONTROLLER(sig_click));
    }

    GLOBALS->dnd_sigview = sig_view;

    sig_frame = gtk_frame_new(NULL);
    gtk_widget_set_margin_start(sig_frame, 3);
    gtk_widget_set_margin_end(sig_frame, 3);
    gtk_widget_set_margin_top(sig_frame, 3);
    gtk_widget_set_margin_bottom(sig_frame, 3);
    gtk_paned_set_end_child(GTK_PANED(vpan), sig_frame);
    gtk_paned_set_resize_end_child(GTK_PANED(vpan), TRUE);
    gtk_paned_set_shrink_end_child(GTK_PANED(vpan), FALSE);

    if (GLOBALS->vpanedwindow_size_cache) {
        gtk_paned_set_position(GTK_PANED(vpan), GLOBALS->vpanedwindow_size_cache);
        GLOBALS->vpanedwindow_size_cache = 0;
    }

    sig_scroll_win = gtk_scrolled_window_new();
    gtk_widget_set_size_request(GTK_WIDGET(sig_scroll_win), 80, 100);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sig_scroll_win),
                                   GTK_POLICY_AUTOMATIC,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sig_scroll_win), sig_view);
    gtk_frame_set_child(GTK_FRAME(sig_frame), sig_scroll_win);

    /* Filter.  */
    filter_hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_start(filter_hbox, 2);
    gtk_widget_set_margin_end(filter_hbox, 2);
    gtk_widget_set_margin_top(filter_hbox, 2);
    gtk_widget_set_margin_bottom(filter_hbox, 2);

    GtkWidget *filter_label = gtk_label_new_with_mnemonic("_Filter:");
    gtk_label_set_xalign(GTK_LABEL(filter_label), 0.0);

    GLOBALS->filter_entry = gtk_search_entry_new();
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(GLOBALS->filter_entry),
                                          "Filter signals");
    gtk_accessible_update_property(GTK_ACCESSIBLE(GLOBALS->filter_entry),
                                   GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   "Signal filter expression",
                                   -1);
    gtk_label_set_mnemonic_widget(GTK_LABEL(filter_label), GLOBALS->filter_entry);
    if (GLOBALS->filter_str_treesearch_gtk2_c_1) {
        gtk_editable_set_text(GTK_EDITABLE(GLOBALS->filter_entry),
                              GLOBALS->filter_str_treesearch_gtk2_c_1);
    }
    gtk_widget_set_hexpand(GLOBALS->filter_entry, TRUE);
    gtk_widget_set_focus_on_click(GLOBALS->filter_entry, TRUE);

    gtkwave_signal_connect(GLOBALS->filter_entry,
                           "activate",
                           G_CALLBACK(filter_activate_cb),
                           NULL);
    gtkwave_signal_connect(GLOBALS->filter_entry,
                           "stop-search",
                           G_CALLBACK(filter_stop_search_cb),
                           NULL);
    if (GLOBALS->do_dynamic_treefilter) {
        /* GtkSearchEntry::search-changed debounces keystrokes (~150 ms) so
         * typing into large scopes doesn't stall the UI on every character. */
        gtkwave_signal_connect(GLOBALS->filter_entry,
                               "search-changed",
                               G_CALLBACK(filter_activate_cb),
                               NULL);
    }

    gtk_tooltips_set_tip_2(GLOBALS->filter_entry,
                           "Add a POSIX filter. "
                           "'.*' matches any number of characters,"
                           " '.' matches any character.  Hit Return to apply."
                           " The filter may be preceded with the port direction if it exists such "
                           "as ++ (show only non-port), +I+, +O+, +IO+, etc."
                           " Use -- to exclude all non-ports (i.e., show only all ports), -I- to "
                           "exclude all input ports, etc.");
    gtk_box_append(GTK_BOX(filter_hbox), filter_label);
    gtk_box_append(GTK_BOX(filter_hbox), GLOBALS->filter_entry);

    gtk_box_append(GTK_BOX(vbox), filter_hbox);

    /* Buttons.  */
    hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

    button1 = gtk_button_new_with_label("Append");
    gtk_widget_set_hexpand(button1, TRUE);
    gtkwave_signal_connect_object(button1,
                                  "clicked",
                                  G_CALLBACK(ok_callback),
                                  GLOBALS->gtk2_tree_frame);
    gtk_tooltips_set_tip_2(
        button1,
        "Add selected signal hierarchy to end of the display on the main window.");
    gtk_box_append(GTK_BOX(hbox), button1);

    button2 = gtk_button_new_with_label("Insert");
    gtk_widget_set_hexpand(button2, TRUE);
    gtkwave_signal_connect_object(button2,
                                  "clicked",
                                  G_CALLBACK(insert_callback),
                                  GLOBALS->gtk2_tree_frame);
    gtk_tooltips_set_tip_2(
        button2,
        "Add selected signal hierarchy after last highlighted signal on the main window.");
    gtk_box_append(GTK_BOX(hbox), button2);

    button4 = gtk_button_new_with_label("Replace");
    gtk_widget_set_hexpand(button4, TRUE);
    gtkwave_signal_connect_object(button4,
                                  "clicked",
                                  G_CALLBACK(replace_callback),
                                  GLOBALS->gtk2_tree_frame);
    gtk_tooltips_set_tip_2(
        button4,
        "Replace highlighted signals on the main window with signals selected above.");
    gtk_box_append(GTK_BOX(hbox), button4);

    gtk_box_append(GTK_BOX(vbox), hbox);
    return vbox;
}

/****************************************************************
 **
 ** dnd
 **
 ****************************************************************/

/*
 * GTK4 drag sources are event controllers and use a GdkContentProvider
 * instead of selection-data callbacks.  The provider is built lazily in the
 * "prepare" phase so that the current tree selection is serialised exactly
 * when the drag starts.
 */
static GdkContentProvider *DNDPrepareCB(GtkDragSource *source,
                                        double x,
                                        double y,
                                        gpointer data)
{
    gboolean search = GPOINTER_TO_INT(data);
    char *text;

    (void)source;
    (void)x;
    (void)y;

    text = search ? add_dnd_from_searchbox() : add_dnd_from_tree_window();
    if (!text || !*text) {
        free_2(text);
        return NULL;
    }

    /* Advertise both the historic custom MIME type and plain G_TYPE_STRING.
     * The GTK4 signal list drop target is a GtkDropTarget(G_TYPE_STRING), so
     * the string form is what makes drops work there, while the MIME form
     * keeps compatibility with anything still listening for the old target. */
    GdkContentProvider *providers[2];
    providers[0] = gdk_content_provider_new_typed(G_TYPE_STRING, text);
    GBytes *bytes = g_bytes_new(text, strlen(text));
    providers[1] = gdk_content_provider_new_for_bytes(WAVE_DRAG_TARGET_TCL, bytes);
    g_bytes_unref(bytes);
    free_2(text);

    /* gdk_content_provider_new_union() takes ownership of the providers. */
    return gdk_content_provider_new_union(providers, G_N_ELEMENTS(providers));
}

/*
 *	DND "drag_begin" handler, this is called whenever a drag starts.
 */
static void DNDBeginCB(GtkDragSource *source, GdkDrag *drag, gpointer data)
{
    (void)source;
    (void)drag;
    (void)data;

    GLOBALS->dnd_state = 1;
}

static void DNDEndCB(GtkDragSource *source, GdkDrag *drag, gboolean delete_data, gpointer data)
{
    (void)source;
    (void)drag;
    (void)delete_data;
    (void)data;

    GLOBALS->dnd_state = 0;

    redraw_signals_and_waves();
}

/***********************/

void dnd_setup(GtkWidget *src, gboolean search)
{
    /* dnd_setup() is called on reload for the same widgets as well.  Avoid
     * stacking a second drag source on top of the existing one. */
    if (g_object_get_data(G_OBJECT(src), "gw-sst-drag-source")) {
        return;
    }

    GtkDragSource *source = gtk_drag_source_new();
    gtk_drag_source_set_actions(source, GDK_ACTION_COPY);

    /* GtkTreeView normally drags a snapshot of the whole row, which can hide
     * a large part of the drop destination.  An empty paintable keeps the
     * destination highlight in the signal list visible. */
    GdkPaintable *empty = gdk_paintable_new_empty(1, 1);
    gtk_drag_source_set_icon(source, empty, 0, 0);
    g_object_unref(empty);

    g_signal_connect(source, "prepare", G_CALLBACK(DNDPrepareCB), GINT_TO_POINTER(search != FALSE));
    g_signal_connect(source, "drag-begin", G_CALLBACK(DNDBeginCB), NULL);
    g_signal_connect(source, "drag-end", G_CALLBACK(DNDEndCB), NULL);

    gtk_widget_add_controller(src, GTK_EVENT_CONTROLLER(source));
    g_object_set_data(G_OBJECT(src), "gw-sst-drag-source", source);
}

/***************************************************************************/

static void select_vec_roots(GwFacs *facs, gint low, gint high)
{
    for (gint i = low; i <= high; i++) {
        if (i < 0) {
            break; /* GHW */
        }

        GwSymbol *s = gw_facs_get(facs, i);
        if (s->vec_root != NULL) {
            set_s_selected(s->vec_root, GLOBALS->autocoalesce);
        }
    }
}

static void import_lx2(GwFacs *facs, gint low, gint high)
{
    int pre_import = 0;

    for (int i = low; i <= high; i++) {
        if (i < 0) {
            break; /* GHW */
        }

        GwSymbol *s = gw_facs_get(facs, i);
        GwSymbol *t = s->vec_root;
        if ((t) && (GLOBALS->autocoalesce)) {
            if (get_s_selected(t)) {
                while (t) {
                    if (t->n->mv.mvlfac) {
                        lx2_set_fac_process_mask(t->n);
                        pre_import++;
                    }
                    t = t->vec_chain;
                }
            }
        } else {
            if (s->n->mv.mvlfac) {
                lx2_set_fac_process_mask(s->n);
                pre_import++;
            }
        }
    }

    if (pre_import) {
        lx2_import_masked();
    }
}

static void add_nodes(GwFacs *facs, gint low, gint high)
{
    for (gint i = low; i <= high; i++) {
        int len;
        if (i < 0) {
            break; /* GHW */
        }

        GwSymbol *s = gw_facs_get(facs, i);
        GwSymbol *t = s->vec_root;
        if ((t) && (GLOBALS->autocoalesce)) {
            if (get_s_selected(t)) {
                set_s_selected(t, 0);
                len = 0;
                while (t) {
                    len++;
                    t = t->vec_chain;
                }
                if (len)
                    add_vector_chain(s->vec_root, len);
            }
        } else {
            AddNode(s->n, NULL);
        }
    }
}

static void recurse_append_callback(GwFacs *facs, gint low, gint high)
{
    select_vec_roots(facs, low, high);

    if (GLOBALS->is_lx2) {
        import_lx2(facs, low, high);
    }

    add_nodes(facs, low, high);

    gw_signal_list_scroll_to_trace(GW_SIGNAL_LIST(GLOBALS->signalarea), GLOBALS->traces.last);
    redraw_signals_and_waves();
}

static void recurse_insert_callback(GwFacs *facs, gint low, gint high)
{
    Traces tcache;
    memcpy(&tcache, &GLOBALS->traces, sizeof(Traces));
    GLOBALS->traces.total = 0;
    GLOBALS->traces.first = GLOBALS->traces.last = NULL;

    select_vec_roots(facs, low, high);

    /* LX2 */
    if (GLOBALS->is_lx2) {
        import_lx2(facs, low, high);
    }
    /* LX2 */

    add_nodes(facs, low, high);

    GLOBALS->traces.buffercount = GLOBALS->traces.total;
    GLOBALS->traces.buffer = GLOBALS->traces.first;
    GLOBALS->traces.bufferlast = GLOBALS->traces.last;
    GLOBALS->traces.first = tcache.first;
    GLOBALS->traces.last = tcache.last;
    GLOBALS->traces.total = tcache.total;

    PasteBuffer();

    GLOBALS->traces.buffercount = tcache.buffercount;
    GLOBALS->traces.buffer = tcache.buffer;
    GLOBALS->traces.bufferlast = tcache.bufferlast;

    redraw_signals_and_waves();
}

static void recurse_replace_callback(GwFacs *facs, gint low, gint high)
{
    Traces tcache;
    int i;
    GwTrace *tfirst = NULL;
    GwTrace *tlast = NULL;

    memcpy(&tcache, &GLOBALS->traces, sizeof(Traces));
    GLOBALS->traces.total = 0;
    GLOBALS->traces.first = GLOBALS->traces.last = NULL;

    select_vec_roots(facs, low, high);

    if (GLOBALS->is_lx2) {
        import_lx2(facs, low, high);
    }

    add_nodes(facs, low, high);

    tfirst = GLOBALS->traces.first;
    tlast = GLOBALS->traces.last; /* cache for highlighting */

    GLOBALS->traces.buffercount = GLOBALS->traces.total;
    GLOBALS->traces.buffer = GLOBALS->traces.first;
    GLOBALS->traces.bufferlast = GLOBALS->traces.last;
    GLOBALS->traces.first = tcache.first;
    GLOBALS->traces.last = tcache.last;
    GLOBALS->traces.total = tcache.total;

    {
        GwTrace *t = GLOBALS->traces.first;
        GwTrace **tp = NULL;
        int numhigh = 0;
        int it;

        while (t) {
            if (t->flags & TR_HIGHLIGHT) {
                numhigh++;
            }
            t = t->t_next;
        }
        if (numhigh) {
            tp = calloc_2(numhigh, sizeof(GwTrace *));
            t = GLOBALS->traces.first;
            it = 0;
            while (t) {
                if (t->flags & TR_HIGHLIGHT) {
                    tp[it++] = t;
                }
                t = t->t_next;
            }
        }

        PasteBuffer();

        GLOBALS->traces.buffercount = tcache.buffercount;
        GLOBALS->traces.buffer = tcache.buffer;
        GLOBALS->traces.bufferlast = tcache.bufferlast;

        for (i = 0; i < numhigh; i++) {
            tp[i]->flags |= TR_HIGHLIGHT;
        }

        t = tfirst;
        while (t) {
            t->flags &= ~TR_HIGHLIGHT;
            if (t == tlast)
                break;
            t = t->t_next;
        }

        CutBuffer();

        while (tfirst) {
            tfirst->flags |= TR_HIGHLIGHT;
            if (tfirst == tlast)
                break;
            tfirst = tfirst->t_next;
        }

        if (tp) {
            free_2(tp);
        }
    }

    redraw_signals_and_waves();
}

static void recurse_fetch_high_low(GwTreeNode *t, gint *low, gint *high)
{
top:
    if (t->t_which >= 0) {
        if (t->t_which > *high) {
            *high = t->t_which;
        }
        if (*low < 0) {
            *low = t->t_which;
        } else if (t->t_which < *low) {
            *low = t->t_which;
        }
    }

    if (t->child) {
        recurse_fetch_high_low(t->child, low, high);
    }

    if (t->next) {
        t = t->next;
        goto top;
    }
}

struct recurse_import_ctx
{
    guint callback_action;
    gint low;
    gint high;
};

static void recurse_import_perform(guint callback_action, gint low, gint high)
{
    GtkWidget *widget = GLOBALS->mainwindow; /* otherwise using widget passed from the menu item
                                                crashes on OSX */
    set_window_busy(widget);

    GwFacs *facs = gw_dump_file_get_facs(GLOBALS->dump_file);

    if (callback_action == WV_RECURSE_INSERT) {
        recurse_insert_callback(facs, low, high);
    } else if (callback_action == WV_RECURSE_REPLACE) {
        recurse_replace_callback(facs, low, high);
    } else { // WV_RECURSE_APPEND
        recurse_append_callback(facs, low, high);
    }

    set_window_idle(widget);
}

static void recurse_import_response_cb(AdwMessageDialog *dialog,
                                       const char *response,
                                       gpointer user_data)
{
    (void)user_data;

    struct recurse_import_ctx *ctx =
        g_object_get_data(G_OBJECT(dialog), "gw-recurse-import-ctx");
    gboolean do_import = ctx && g_strcmp0(response, "import") == 0;
    guint callback_action = ctx ? ctx->callback_action : 0;
    gint low = ctx ? ctx->low : -1;
    gint high = ctx ? ctx->high : -1;

    /* Destroying the dialog also frees ctx through the data destroy notify,
     * so all of its values have been copied out above. */
    gtk_window_destroy(GTK_WINDOW(dialog));

    if (do_import) {
        recurse_import_perform(callback_action, low, high);
    }
}

void recurse_import(GtkWidget *widget, guint callback_action)
{
    (void)widget;

    if (GLOBALS->sst_sig_root_treesearch_gtk2_c_1 == NULL) {
        return;
    }

    gint low = -1;
    gint high = -1;
    if (GLOBALS->sst_sig_root_treesearch_gtk2_c_1->child) {
        recurse_fetch_high_low(GLOBALS->sst_sig_root_treesearch_gtk2_c_1->child, &low, &high);
    }

    if (low < 0 || high < 0) {
        return;
    }
    int fz = high - low + 1;

    if (fz > WV_RECURSE_IMPORT_WARN && GLOBALS->mainwindow) {
        char *body = g_strdup_printf(
            "This will import %d facilit%s from the selected hierarchy.",
            fz,
            (fz == 1) ? "y" : "ies");

        AdwMessageDialog *dialog =
            ADW_MESSAGE_DIALOG(adw_message_dialog_new(GTK_WINDOW(GLOBALS->mainwindow),
                                                      "Import hierarchy?",
                                                      body));
        g_free(body);

        adw_message_dialog_add_response(dialog, "cancel", "Cancel");
        adw_message_dialog_add_response(dialog, "import", "Import");
        adw_message_dialog_set_response_appearance(dialog, "import", ADW_RESPONSE_SUGGESTED);
        adw_message_dialog_set_default_response(dialog, "import");
        adw_message_dialog_set_close_response(dialog, "cancel");

        struct recurse_import_ctx *ctx = g_new0(struct recurse_import_ctx, 1);
        ctx->callback_action = callback_action;
        ctx->low = low;
        ctx->high = high;
        g_object_set_data_full(G_OBJECT(dialog), "gw-recurse-import-ctx", ctx, g_free);

        g_signal_connect(dialog,
                         "response",
                         G_CALLBACK(recurse_import_response_cb),
                         NULL);
        gtk_window_present(GTK_WINDOW(dialog));
        return;
    }

    recurse_import_perform(callback_action, low, high);
}

/***************************************************************************/
