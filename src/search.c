/*
 * Copyright (c) Tony Bybell 1999-2014.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

/* AIX may need this for alloca to work */
#if defined _AIX
#pragma alloca
#endif

#include "globals.h"
#include <config.h>
#include <gtk/gtk.h>
#include <adwaita.h>
#include <gdk/gdkkeysyms.h>
#include "gtk23compat.h"
#include "analyzer.h"
#include "symbol.h"
#include "vcd.h"
#include "lx2.h"
#include "debug.h"
#include "busy.h"
#include "signal_list.h"
#include "gw-ghw-file.h"

enum
{
    NAME_COLUMN,
    PTR_COLUMN,
    N_COLUMNS
};

static gboolean XXX_view_selection_func(GtkTreeSelection *selection,
                                        GtkTreeModel *model,
                                        GtkTreePath *path,
                                        gboolean path_currently_selected,
                                        gpointer userdata)
{
    (void)selection;
    (void)userdata;

    GtkTreeIter iter;
    char *nam = NULL;
    GwSymbol *s;

    if (path) {
        if (gtk_tree_model_get_iter(model, &iter, path)) /* null return should not happen */
        {
            gtk_tree_model_get(model, &iter, NAME_COLUMN, &nam, PTR_COLUMN, &s, -1);

            if (!path_currently_selected) {
                set_s_selected(s, 1);
                GLOBALS->selected_rows_search_c_2++;
            } else {
                set_s_selected(s, 0);
                GLOBALS->selected_rows_search_c_2--;
            }
        }
    }

    return (TRUE);
}

int searchbox_is_active(void)
{
    return (GLOBALS->is_active_search_c_4);
}

/***************************************************************************/

static const char *regex_type[] = {"(?:\\[.*\\])*$",
                                   "\\b.[0-9]*$",
                                   "(?:\\[.*\\])*$",
                                   "\\b.[0-9]*$",
                                   ""};
static const char *regex_name[] = {"WRange", "WStrand", "Range", "Strand", "None"};

static void on_changed(GObject *object, GParamSpec *pspec, gpointer user_data)
{
    (void)pspec;
    (void)user_data;

    int which = gtk_drop_down_get_selected(GTK_DROP_DOWN(object));
    int i;

    if (which < 0 || which >= (int)G_N_ELEMENTS(regex_name)) {
        return;
    }

    for (i = 0; i < 5; i++)
        GLOBALS->regex_mutex_search_c_1[i] = 0;

    GLOBALS->regex_which_search_c_1 = which;
    GLOBALS->regex_mutex_search_c_1[GLOBALS->regex_which_search_c_1] = 1; /* mark our choice */

    DEBUG(printf("picked: %s\n", regex_name[GLOBALS->regex_which_search_c_1]));
}

/***************************************************************************/

/* call cleanup() on ok/insert functions */

static void insert_callback(GtkWidget *widget, GtkWidget *nothing)
{
    (void)nothing;

    search_insert_callback(widget, 0); /* native to search */
}

struct symchain /* for restoring state of ->selected in signal regex search */
{
    struct symchain *next;
    GwSymbol *symbol;
};

void search_insert_callback(GtkWidget *widget, char is_prepend)
{
    Traces tcache;
    struct symchain *symc, *symc_current;
    int i;

    gfloat interval;

    if (GLOBALS->is_insert_running_search_c_1)
        return;
    GLOBALS->is_insert_running_search_c_1 = ~0;
    wave_gtk_grab_add(widget);
    set_window_busy(widget);

    symc = NULL;

    memcpy(&tcache, &GLOBALS->traces, sizeof(Traces));
    GLOBALS->traces.total = 0;
    GLOBALS->traces.first = GLOBALS->traces.last = NULL;

    interval = (gfloat)(GLOBALS->num_rows_search_c_2 / 100.0);

    /* LX2 */
    GtkTreeIter iter;
    if (GLOBALS->is_lx2) {
        int pre_import = 0;

        gtk_tree_model_get_iter_first(GTK_TREE_MODEL(GLOBALS->sig_store_search), &iter);
        for (i = 0; i < GLOBALS->num_rows_search_c_2; i++) {
            GwSymbol *s, *t;

            gtk_tree_model_get(GTK_TREE_MODEL(GLOBALS->sig_store_search),
                               &iter,
                               PTR_COLUMN,
                               &s,
                               -1);
            gtk_tree_model_iter_next(GTK_TREE_MODEL(GLOBALS->sig_store_search), &iter);

            if (get_s_selected(s)) {
                if ((!s->vec_root) || (!GLOBALS->autocoalesce)) {
                    if (s->n->mv.mvlfac) {
                        lx2_set_fac_process_mask(s->n);
                        pre_import++;
                    }
                } else {
                    t = s->vec_root;
                    while (t) {
                        if (t->n->mv.mvlfac) {
                            lx2_set_fac_process_mask(t->n);
                            pre_import++;
                        }
                        t = t->vec_chain;
                    }
                }
            }
        }

        if (pre_import) {
            lx2_import_masked();
        }
    }
    /* LX2 */

    gtk_tree_model_get_iter_first(GTK_TREE_MODEL(GLOBALS->sig_store_search), &iter);
    for (i = 0; i < GLOBALS->num_rows_search_c_2; i++) {
        int len;
        GwSymbol *s, *t;

        gtk_tree_model_get(GTK_TREE_MODEL(GLOBALS->sig_store_search), &iter, PTR_COLUMN, &s, -1);
        gtk_tree_model_iter_next(GTK_TREE_MODEL(GLOBALS->sig_store_search), &iter);

        if (get_s_selected(s)) {
            GLOBALS->pdata->value = i;
            if (((int)(GLOBALS->pdata->value / interval)) !=
                ((int)(GLOBALS->pdata->oldvalue / interval))) {
                gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(GLOBALS->pdata->pbar),
                                              i / (gfloat)((GLOBALS->num_rows_search_c_2 > 1)
                                                               ? GLOBALS->num_rows_search_c_2 - 1
                                                               : 1));
                gtkwave_main_iteration();
            }
            GLOBALS->pdata->oldvalue = i;

            if ((!s->vec_root) || (!GLOBALS->autocoalesce)) {
                AddNode(s->n, NULL);
            } else {
                len = 0;
                t = s->vec_root;
                set_s_selected(t, 1); /* move selected to head */
                while (t) {
                    if (get_s_selected(t)) {
                        if (len)
                            set_s_selected(t, 0);
                        symc_current = (struct symchain *)calloc_2(1, sizeof(struct symchain));
                        symc_current->next = symc;
                        symc_current->symbol = t;
                        symc = symc_current;
                    }
                    len++;
                    t = t->vec_chain;
                }
                if (len)
                    add_vector_chain(s->vec_root, len);
            }
        }
    }

    while (symc) {
        set_s_selected(symc->symbol, 1);
        symc_current = symc;
        symc = symc->next;
        free_2(symc_current);
    }

    GLOBALS->traces.buffercount = GLOBALS->traces.total;
    GLOBALS->traces.buffer = GLOBALS->traces.first;
    GLOBALS->traces.bufferlast = GLOBALS->traces.last;
    GLOBALS->traces.first = tcache.first;
    GLOBALS->traces.last = tcache.last;
    GLOBALS->traces.total = tcache.total;

    if (is_prepend) {
        PrependBuffer();
    } else {
        PasteBuffer();
    }

    GLOBALS->traces.buffercount = tcache.buffercount;
    GLOBALS->traces.buffer = tcache.buffer;
    GLOBALS->traces.bufferlast = tcache.bufferlast;

    redraw_signals_and_waves();

    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(GLOBALS->pdata->pbar), 0.0);
    GLOBALS->pdata->oldvalue = -1.0;

    set_window_idle(widget);
    wave_gtk_grab_remove(widget);
    GLOBALS->is_insert_running_search_c_1 = 0;
}

static void replace_callback(GtkWidget *widget, GtkWidget *nothing)
{
    (void)nothing;

    Traces tcache;
    int i;
    GwTrace *tfirst;
    GwTrace *tlast;
    struct symchain *symc, *symc_current;

    gfloat interval;

    if (GLOBALS->is_replace_running_search_c_1)
        return;
    GLOBALS->is_replace_running_search_c_1 = ~0;
    wave_gtk_grab_add(widget);
    set_window_busy(widget);

    tfirst = NULL;
    tlast = NULL;
    symc = NULL;
    memcpy(&tcache, &GLOBALS->traces, sizeof(Traces));
    GLOBALS->traces.total = 0;
    GLOBALS->traces.first = GLOBALS->traces.last = NULL;

    interval = (gfloat)(GLOBALS->num_rows_search_c_2 / 100.0);
    GLOBALS->pdata->oldvalue = -1.0;

    /* LX2 */
    GtkTreeIter iter;
    if (GLOBALS->is_lx2) {
        int pre_import = 0;

        gtk_tree_model_get_iter_first(GTK_TREE_MODEL(GLOBALS->sig_store_search), &iter);
        for (i = 0; i < GLOBALS->num_rows_search_c_2; i++) {
            GwSymbol *s, *t;

            gtk_tree_model_get(GTK_TREE_MODEL(GLOBALS->sig_store_search),
                               &iter,
                               PTR_COLUMN,
                               &s,
                               -1);
            gtk_tree_model_iter_next(GTK_TREE_MODEL(GLOBALS->sig_store_search), &iter);

            if (get_s_selected(s)) {
                if ((!s->vec_root) || (!GLOBALS->autocoalesce)) {
                    if (s->n->mv.mvlfac) {
                        lx2_set_fac_process_mask(s->n);
                        pre_import++;
                    }
                } else {
                    t = s->vec_root;
                    while (t) {
                        if (t->n->mv.mvlfac) {
                            lx2_set_fac_process_mask(t->n);
                            pre_import++;
                        }
                        t = t->vec_chain;
                    }
                }
            }
        }

        if (pre_import) {
            lx2_import_masked();
        }
    }
    /* LX2 */

    gtk_tree_model_get_iter_first(GTK_TREE_MODEL(GLOBALS->sig_store_search), &iter);
    for (i = 0; i < GLOBALS->num_rows_search_c_2; i++) {
        int len;
        GwSymbol *s, *t;

        gtk_tree_model_get(GTK_TREE_MODEL(GLOBALS->sig_store_search), &iter, PTR_COLUMN, &s, -1);
        gtk_tree_model_iter_next(GTK_TREE_MODEL(GLOBALS->sig_store_search), &iter);

        if (get_s_selected(s)) {
            GLOBALS->pdata->value = i;
            if (((int)(GLOBALS->pdata->value / interval)) !=
                ((int)(GLOBALS->pdata->oldvalue / interval))) {
                gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(GLOBALS->pdata->pbar),
                                              i / (gfloat)((GLOBALS->num_rows_search_c_2 > 1)
                                                               ? GLOBALS->num_rows_search_c_2 - 1
                                                               : 1));
                gtkwave_main_iteration();
            }
            GLOBALS->pdata->oldvalue = i;

            if ((!s->vec_root) || (!GLOBALS->autocoalesce)) {
                AddNode(s->n, NULL);
            } else {
                len = 0;
                t = s->vec_root;
                while (t) {
                    if (get_s_selected(t)) {
                        if (len)
                            set_s_selected(t, 0);
                        symc_current = (struct symchain *)calloc_2(1, sizeof(struct symchain));
                        symc_current->next = symc;
                        symc_current->symbol = t;
                        symc = symc_current;
                    }
                    len++;
                    t = t->vec_chain;
                }
                if (len)
                    add_vector_chain(s->vec_root, len);
            }
        }
    }

    while (symc) {
        set_s_selected(symc->symbol, 1);
        symc_current = symc;
        symc = symc->next;
        free_2(symc_current);
    }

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

    redraw_signals_and_waves();

    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(GLOBALS->pdata->pbar), 0.0);
    GLOBALS->pdata->oldvalue = -1.0;

    set_window_idle(widget);
    wave_gtk_grab_remove(widget);
    GLOBALS->is_replace_running_search_c_1 = 0;
}

static void ok_callback(GtkWidget *widget, GtkWidget *nothing)
{
    (void)nothing;

    int i;
    struct symchain *symc, *symc_current;

    gfloat interval;

    if (GLOBALS->is_append_running_search_c_1)
        return;
    GLOBALS->is_append_running_search_c_1 = ~0;
    wave_gtk_grab_add(widget);
    set_window_busy(widget);

    symc = NULL;

    interval = (gfloat)(GLOBALS->num_rows_search_c_2 / 100.0);
    GLOBALS->pdata->oldvalue = -1.0;

    /* LX2 */
    GtkTreeIter iter;
    if (GLOBALS->is_lx2) {
        int pre_import = 0;

        gtk_tree_model_get_iter_first(GTK_TREE_MODEL(GLOBALS->sig_store_search), &iter);
        for (i = 0; i < GLOBALS->num_rows_search_c_2; i++) {
            GwSymbol *s, *t;

            gtk_tree_model_get(GTK_TREE_MODEL(GLOBALS->sig_store_search),
                               &iter,
                               PTR_COLUMN,
                               &s,
                               -1);
            gtk_tree_model_iter_next(GTK_TREE_MODEL(GLOBALS->sig_store_search), &iter);

            if (get_s_selected(s)) {
                if ((!s->vec_root) || (!GLOBALS->autocoalesce)) {
                    if (s->n->mv.mvlfac) {
                        lx2_set_fac_process_mask(s->n);
                        pre_import++;
                    }
                } else {
                    t = s->vec_root;
                    while (t) {
                        if (t->n->mv.mvlfac) {
                            lx2_set_fac_process_mask(t->n);
                            pre_import++;
                        }
                        t = t->vec_chain;
                    }
                }
            }
        }

        if (pre_import) {
            lx2_import_masked();
        }
    }
    /* LX2 */

    gtk_tree_model_get_iter_first(GTK_TREE_MODEL(GLOBALS->sig_store_search), &iter);
    for (i = 0; i < GLOBALS->num_rows_search_c_2; i++) {
        int len;
        GwSymbol *s, *t;

        gtk_tree_model_get(GTK_TREE_MODEL(GLOBALS->sig_store_search), &iter, PTR_COLUMN, &s, -1);
        gtk_tree_model_iter_next(GTK_TREE_MODEL(GLOBALS->sig_store_search), &iter);

        if (get_s_selected(s)) {
            GLOBALS->pdata->value = i;
            if (((int)(GLOBALS->pdata->value / interval)) !=
                ((int)(GLOBALS->pdata->oldvalue / interval))) {
                gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(GLOBALS->pdata->pbar),
                                              i / (gfloat)((GLOBALS->num_rows_search_c_2 > 1)
                                                               ? GLOBALS->num_rows_search_c_2 - 1
                                                               : 1));
                gtkwave_main_iteration();
            }
            GLOBALS->pdata->oldvalue = i;

            if ((!s->vec_root) || (!GLOBALS->autocoalesce)) {
                AddNode(s->n, NULL);
            } else {
                len = 0;
                t = s->vec_root;
                while (t) {
                    if (get_s_selected(t)) {
                        if (len)
                            set_s_selected(t, 0);
                        symc_current = (struct symchain *)calloc_2(1, sizeof(struct symchain));
                        symc_current->next = symc;
                        symc_current->symbol = t;
                        symc = symc_current;
                    }
                    len++;
                    t = t->vec_chain;
                }
                if (len)
                    add_vector_chain(s->vec_root, len);
            }
        }
    }

    while (symc) {
        set_s_selected(symc->symbol, 1);
        symc_current = symc;
        symc = symc->next;
        free_2(symc_current);
    }

    gw_signal_list_scroll_to_trace(GW_SIGNAL_LIST(GLOBALS->signalarea), GLOBALS->traces.last);
    redraw_signals_and_waves();

    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(GLOBALS->pdata->pbar), 0.0);
    GLOBALS->pdata->oldvalue = -1.0;

    set_window_idle(widget);
    wave_gtk_grab_remove(widget);
    GLOBALS->is_append_running_search_c_1 = 0;
}

void search_enter_callback(GtkWidget *widget, GtkWidget *do_warning)
{
    if (GLOBALS->is_searching_running_search_c_1) {
        return;
    }
    GLOBALS->is_searching_running_search_c_1 = ~0;
    wave_gtk_grab_add(widget);

    const gchar *entry_text = GLOBALS->entry_search_c_3
                                  ? gtk_editable_get_text(GTK_EDITABLE(GLOBALS->entry_search_c_3))
                                  : GLOBALS->searchbox_text_search_c_1;
    entry_text = entry_text ? entry_text : "";
    DEBUG(printf("Entry contents: %s\n", entry_text));

    free_2(GLOBALS->searchbox_text_search_c_1);

    if (strlen(entry_text) > 0) {
        GLOBALS->searchbox_text_search_c_1 = strdup_2(entry_text);
    } else {
        GLOBALS->searchbox_text_search_c_1 = strdup_2("");
    }

    GLOBALS->num_rows_search_c_2 = 0;

    gboolean use_word_boundaries = GLOBALS->regex_which_search_c_1 < 2;
    const gchar *regex_suffix = regex_type[GLOBALS->regex_which_search_c_1];

    gchar *regex;
    if (use_word_boundaries) {
        regex = g_strconcat("\\b", GLOBALS->searchbox_text_search_c_1, regex_suffix, NULL);
    } else {
        regex = g_strconcat(GLOBALS->searchbox_text_search_c_1, regex_suffix, NULL);
    }

    GPtrArray *symbols = gw_dump_file_find_symbols(GLOBALS->dump_file, regex, NULL);
    if (symbols == NULL) {
        if (GLOBALS->entry_search_c_3) {
            gtk_widget_add_css_class(GLOBALS->entry_search_c_3, "error");
        }
        status_text("Invalid search regular expression.\n");
        symbols = g_ptr_array_new();
    } else if (GLOBALS->entry_search_c_3) {
        gtk_widget_remove_css_class(GLOBALS->entry_search_c_3, "error");
    }
    g_free(regex);

    // GLOBALS->pdata->oldvalue = -1.0;
    // interval = (gfloat)(numfacs / 100.0);

    gtk_list_store_clear(GTK_LIST_STORE(GLOBALS->sig_store_search));

    GString *duplicate_row_buffer = g_string_new(NULL);

    for (guint i = 0; i < symbols->len; i++) {
        // TODO: update progress bar while `gw_dump_file_find_symbols` is searching for symbols
        // GLOBALS->pdata->value = i;
        // if (((int)(GLOBALS->pdata->value / interval)) !=
        //     ((int)(GLOBALS->pdata->oldvalue / interval))) {
        //     gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(GLOBALS->pdata->pbar),
        //                                   i / (gfloat)((numfacs > 1) ? numfacs - 1 : 1));
        //     gtkwave_main_iteration();
        // }
        // GLOBALS->pdata->oldvalue = i;

        GwSymbol *fac = g_ptr_array_index(symbols, i);

        if (strcmp(fac->name, duplicate_row_buffer->str) == 0) {
            continue;
        }

        GtkTreeIter iter;

        if (fac->vec_root == NULL) {
            gtk_list_store_append(GTK_LIST_STORE(GLOBALS->sig_store_search), &iter);
            gtk_list_store_set(GTK_LIST_STORE(GLOBALS->sig_store_search),
                               &iter,
                               NAME_COLUMN,
                               fac->name,
                               PTR_COLUMN,
                               fac,
                               -1);
        } else {
            gchar *name;
            if (GLOBALS->autocoalesce) {
                if (fac->vec_root != fac) {
                    continue;
                }

                char *tmp2 = makename_chain(fac);
                name = g_strconcat("[] ", tmp2, NULL);
                free_2(tmp2);
            } else {
                name = g_strconcat("[] ", fac->name, NULL);
            }

            gtk_list_store_append(GTK_LIST_STORE(GLOBALS->sig_store_search), &iter);
            gtk_list_store_set(GTK_LIST_STORE(GLOBALS->sig_store_search),
                               &iter,
                               NAME_COLUMN,
                               name,
                               PTR_COLUMN,
                               fac,
                               -1);
            g_free(name);
        }

        GLOBALS->num_rows_search_c_2++;
        if (GLOBALS->num_rows_search_c_2 == WAVE_MAX_CLIST_LENGTH) {
            /* if(was_packed) { free_2(hfacname); } ...not needed with HIER_DEPACK_STATIC */
            break;
        }
    }

    g_ptr_array_unref(symbols);
    g_string_free(duplicate_row_buffer, TRUE);

    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(GLOBALS->pdata->pbar), 0.0);
    GLOBALS->pdata->oldvalue = -1.0;
    wave_gtk_grab_remove(widget);
    GLOBALS->is_searching_running_search_c_1 = 0;

    if (do_warning)
        if (GLOBALS->num_rows_search_c_2 >= WAVE_MAX_CLIST_LENGTH) {
            char buf[256];
            sprintf(buf, "Limiting results to first %d entries.", GLOBALS->num_rows_search_c_2);
            simplereqbox("Regex Search Warning", 300, buf, "OK", NULL, NULL, 1);
        }
}

static gboolean search_operation_running(void)
{
    return GLOBALS->is_insert_running_search_c_1 || GLOBALS->is_replace_running_search_c_1 ||
           GLOBALS->is_append_running_search_c_1 || GLOBALS->is_searching_running_search_c_1;
}

static gboolean search_close_request_cb(GtkWindow *window, gpointer user_data)
{
    (void)window;
    (void)user_data;

    if (search_operation_running()) {
        return TRUE; /* do not pull the widgets out from under a running import */
    }

    GLOBALS->is_active_search_c_4 = 0;
    GLOBALS->window_search_c_7 = NULL;
    GLOBALS->entry_search_c_3 = NULL;
    GLOBALS->sig_store_search = NULL;
    GLOBALS->sig_selection_search = NULL;
    GLOBALS->sig_view_search = NULL;

    return FALSE; /* allow the window to be destroyed */
}

static void search_exit_cb(GtkWidget *widget, gpointer user_data)
{
    (void)widget;
    (void)user_data;

    if (GLOBALS->window_search_c_7) {
        gtk_window_close(GTK_WINDOW(GLOBALS->window_search_c_7));
    }
}

static gboolean search_key_pressed_cb(GtkEventControllerKey *controller,
                                      guint keyval,
                                      guint keycode,
                                      GdkModifierType state,
                                      gpointer user_data)
{
    (void)controller;
    (void)keycode;
    (void)state;

    if (keyval == GDK_KEY_Escape) {
        gtk_window_close(GTK_WINDOW(user_data));
        return TRUE;
    }

    return FALSE;
}

static void select_all_callback(GtkWidget *widget, GtkWidget *nothing)
{
    (void)widget;
    (void)nothing;

    gtk_tree_selection_select_all(GLOBALS->sig_selection_search);
}

static void unselect_all_callback(GtkWidget *widget, GtkWidget *nothing)
{
    (void)widget;
    (void)nothing;

    gtk_tree_selection_unselect_all(GLOBALS->sig_selection_search);
}

/*
 * mainline..
 */
void searchbox(const char *title, GCallback func)
{
    int i;
    int cached_which = GLOBALS->regex_which_search_c_1;

    /* fix problem where ungrab doesn't occur if button pressed + simultaneous accelerator key
     * occurs */
    if (GLOBALS->in_button_press_wavewindow_c_1) {
        XXX_gdk_pointer_ungrab(GDK_CURRENT_TIME);
    }

    if (GLOBALS->is_active_search_c_4 && GLOBALS->window_search_c_7) {
        gtk_window_present(GTK_WINDOW(GLOBALS->window_search_c_7));
        return;
    }

    if (!GLOBALS->searchbox_text_search_c_1)
        GLOBALS->searchbox_text_search_c_1 = strdup_2("");

    GLOBALS->is_active_search_c_4 = 1;
    GLOBALS->cleanup_search_c_5 = func;
    GLOBALS->num_rows_search_c_2 = GLOBALS->selected_rows_search_c_2 = 0;

    GtkWidget *window = adw_window_new();
    GLOBALS->window_search_c_7 = window;
    install_focus_cb(window, ((char *)&GLOBALS->window_search_c_7) - ((char *)GLOBALS));

    gtk_window_set_title(GTK_WINDOW(window), title);
    gtk_window_set_default_size(GTK_WINDOW(window), 560, 520);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);
    if (GLOBALS->mainwindow != NULL) {
        gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(GLOBALS->mainwindow));
    }
    gtkwave_signal_connect(window,
                           "close-request",
                           G_CALLBACK(search_close_request_cb),
                           NULL);

    GtkEventController *key_controller = gtk_event_controller_key_new();
    gtk_widget_add_controller(window, key_controller);
    g_signal_connect(key_controller,
                     "key-pressed",
                     G_CALLBACK(search_key_pressed_cb),
                     window);

    GtkWidget *main_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(main_vbox, 12);
    gtk_widget_set_margin_end(main_vbox, 12);
    gtk_widget_set_margin_top(main_vbox, 12);
    gtk_widget_set_margin_bottom(main_vbox, 12);
    gtk_widget_set_vexpand(main_vbox, TRUE);

    AdwToolbarView *toolbar_view = ADW_TOOLBAR_VIEW(adw_toolbar_view_new());
    gtk_widget_set_vexpand(GTK_WIDGET(toolbar_view), TRUE);

    if (!GLOBALS->disable_window_manager) {
        AdwHeaderBar *header = ADW_HEADER_BAR(adw_header_bar_new());
        GtkWidget *title_widget = gtk_label_new(title);
        gtk_widget_add_css_class(title_widget, "title");
        adw_header_bar_set_title_widget(header, title_widget);
        adw_toolbar_view_add_top_bar(toolbar_view, GTK_WIDGET(header));
    } else {
        gtk_window_set_decorated(GTK_WINDOW(window), FALSE);
    }

    adw_toolbar_view_set_content(toolbar_view, main_vbox);
    adw_window_set_content(ADW_WINDOW(window), GTK_WIDGET(toolbar_view));

    GtkWidget *label = gtk_label_new_with_mnemonic("_Signal Search Expression");
    gtk_label_set_xalign(GTK_LABEL(label), 0.0);

    GLOBALS->entry_search_c_3 = gtk_search_entry_new();
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(GLOBALS->entry_search_c_3),
                                          "Search signals (regex)...");
    gtk_accessible_update_property(GTK_ACCESSIBLE(GLOBALS->entry_search_c_3),
                                   GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   "Signal search expression",
                                   -1);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), GLOBALS->entry_search_c_3);
    gtkwave_signal_connect(GLOBALS->entry_search_c_3,
                           "activate",
                           G_CALLBACK(search_enter_callback),
                           GLOBALS->entry_search_c_3);
    gtkwave_signal_connect(GLOBALS->entry_search_c_3,
                           "search-changed",
                           G_CALLBACK(search_enter_callback),
                           GLOBALS->entry_search_c_3);
    gtk_editable_set_text(GTK_EDITABLE(GLOBALS->entry_search_c_3),
                          GLOBALS->searchbox_text_search_c_1);
    gtk_editable_select_region(GTK_EDITABLE(GLOBALS->entry_search_c_3), 0, -1);
    gtk_widget_set_hexpand(GLOBALS->entry_search_c_3, TRUE);
    gtk_tooltips_set_tip_2(
        GLOBALS->entry_search_c_3,
        "Enter a regular expression to find signals. You can also choose \"[W]Range\", "
        "\"[W]Strand\", or \"None\" for suffix matching.");
    gtk_box_append(GTK_BOX(main_vbox), label);
    gtk_box_append(GTK_BOX(main_vbox), GLOBALS->entry_search_c_3);

    /* Allocate memory for the data that is used later */
    GLOBALS->pdata = calloc_2(1, sizeof(SearchProgressData));
    GLOBALS->pdata->value = GLOBALS->pdata->oldvalue = 0.0;

    /* Create the GtkProgressBar (hidden while idle) */
    GLOBALS->pdata->pbar = gtk_progress_bar_new();
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(GLOBALS->pdata->pbar), " ");
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(GLOBALS->pdata->pbar), 0.0);
    gtk_widget_set_visible(GLOBALS->pdata->pbar, FALSE);
    gtk_box_append(GTK_BOX(main_vbox), GLOBALS->pdata->pbar);

    GLOBALS->sig_store_search = gtk_list_store_new(N_COLUMNS, G_TYPE_STRING, G_TYPE_POINTER);
    GLOBALS->sig_view_search =
        gtk_tree_view_new_with_model(GTK_TREE_MODEL(GLOBALS->sig_store_search));

    /* The view now holds a reference.  We can get rid of our own reference */
    g_object_unref(G_OBJECT(GLOBALS->sig_store_search));

    gtk_tree_view_set_activate_on_single_click(GTK_TREE_VIEW(GLOBALS->sig_view_search), FALSE);
    gtk_widget_set_hexpand(GLOBALS->sig_view_search, TRUE);
    gtk_widget_set_vexpand(GLOBALS->sig_view_search, TRUE);
    gtk_accessible_update_property(GTK_ACCESSIBLE(GLOBALS->sig_view_search),
                                   GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   "Signal search matches",
                                   -1);

    GtkTreeViewColumn *column = gtk_tree_view_column_new_with_attributes(
        "Matches", gtk_cell_renderer_text_new(), "text", NAME_COLUMN, NULL);
    gtk_tree_view_column_set_expand(column, TRUE);
    gtk_tree_view_column_set_resizable(column, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(GLOBALS->sig_view_search), column);

    /* Setup the selection handler */
    GLOBALS->sig_selection_search =
        gtk_tree_view_get_selection(GTK_TREE_VIEW(GLOBALS->sig_view_search));
    gtk_tree_selection_set_mode(GLOBALS->sig_selection_search, GTK_SELECTION_MULTIPLE);
    gtk_tree_selection_set_select_function(GLOBALS->sig_selection_search,
                                           XXX_view_selection_func,
                                           NULL,
                                           NULL);

    gtk_list_store_clear(GTK_LIST_STORE(GLOBALS->sig_store_search));

    dnd_setup(GLOBALS->sig_view_search, TRUE);

    GtkWidget *scrolled_win = gtk_scrolled_window_new();
    gtk_widget_add_css_class(scrolled_win, "frame");
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled_win),
                                   GTK_POLICY_AUTOMATIC,
                                   GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(GTK_WIDGET(scrolled_win), -1, 300);
    gtk_widget_set_vexpand(scrolled_win, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled_win), GLOBALS->sig_view_search);

    gtk_box_append(GTK_BOX(main_vbox), scrolled_win);

    GtkWidget *button_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_append(GTK_BOX(main_vbox), button_box);

    GtkWidget *select_all_button = gtk_button_new_with_label("Select All");
    gtkwave_signal_connect_object(select_all_button,
                                  "clicked",
                                  G_CALLBACK(select_all_callback),
                                  GLOBALS->window_search_c_7);
    gtk_tooltips_set_tip_2(select_all_button, "Highlight all signals listed in the match window.");
    gtk_widget_set_hexpand(select_all_button, TRUE);
    gtk_box_append(GTK_BOX(button_box), select_all_button);

    GtkWidget *combo_box = gtk_drop_down_new_from_strings(regex_name);
    for (i = 0; i < 5; i++) {
        GLOBALS->regex_mutex_search_c_1[i] = 0;
    }

    GLOBALS->regex_which_search_c_1 = cached_which;
    if ((GLOBALS->regex_which_search_c_1 < 0) || (GLOBALS->regex_which_search_c_1 > 4))
        GLOBALS->regex_which_search_c_1 = 0;
    GLOBALS->regex_mutex_search_c_1[GLOBALS->regex_which_search_c_1] =
        1; /* configure for "range", etc */
    gtk_drop_down_set_selected(GTK_DROP_DOWN(combo_box), GLOBALS->regex_which_search_c_1);

    gtk_accessible_update_property(GTK_ACCESSIBLE(combo_box),
                                   GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   "Signal name suffix matching mode",
                                   -1);
    gtk_tooltips_set_tip_2(
        combo_box,
        "Choose \"Range\", \"Strand\", or \"None\" for suffix matching. "
        "Matches a Verilog range (signal[7:0]), a strand (signal.1, signal.0), or anywhere in the "
        "signal name. The \"W\" prefix requires a word boundary (e.g. \"addr\" matches "
        "unit.addr[63:0] but not unit.freezeaddr[63:0]).");

    g_signal_connect(combo_box, "notify::selected", G_CALLBACK(on_changed), NULL);

    gtk_widget_set_hexpand(combo_box, TRUE);
    gtk_box_append(GTK_BOX(button_box), combo_box);

    GtkWidget *unselect_all_button = gtk_button_new_with_label("Unselect All");
    gtkwave_signal_connect_object(unselect_all_button,
                                  "clicked",
                                  G_CALLBACK(unselect_all_callback),
                                  GLOBALS->window_search_c_7);
    gtk_tooltips_set_tip_2(unselect_all_button,
                           "Unhighlight all signals listed in the match window.");
    gtk_widget_set_hexpand(unselect_all_button, TRUE);
    gtk_box_append(GTK_BOX(button_box), unselect_all_button);

    GtkWidget *button_box2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_append(GTK_BOX(main_vbox), button_box2);

    GtkWidget *append_button = gtk_button_new_with_label("Append");
    gtk_widget_add_css_class(append_button, "suggested-action");
    gtkwave_signal_connect_object(append_button,
                                  "clicked",
                                  G_CALLBACK(ok_callback),
                                  GLOBALS->window_search_c_7);
    gtk_tooltips_set_tip_2(append_button,
                           "Add selected signals to end of the display on the main window.");
    gtk_widget_set_hexpand(append_button, TRUE);
    gtk_box_append(GTK_BOX(button_box2), append_button);

    GtkWidget *insert_button = gtk_button_new_with_label("Insert");
    gtkwave_signal_connect_object(insert_button,
                                  "clicked",
                                  G_CALLBACK(insert_callback),
                                  GLOBALS->window_search_c_7);
    gtk_tooltips_set_tip_2(
        insert_button,
        "Add selected signals after last highlighted signal on the main window.");
    gtk_widget_set_hexpand(insert_button, TRUE);
    gtk_box_append(GTK_BOX(button_box2), insert_button);

    GtkWidget *replace_button = gtk_button_new_with_label("Replace");
    gtkwave_signal_connect_object(replace_button,
                                  "clicked",
                                  G_CALLBACK(replace_callback),
                                  GLOBALS->window_search_c_7);
    gtk_tooltips_set_tip_2(
        replace_button,
        "Replace highlighted signals on the main window with signals selected above.");
    gtk_widget_set_hexpand(replace_button, TRUE);
    gtk_box_append(GTK_BOX(button_box2), replace_button);

    GtkWidget *exit_button = gtk_button_new_with_label("Close");
    gtkwave_signal_connect(exit_button, "clicked", G_CALLBACK(search_exit_cb), NULL);
    gtk_tooltips_set_tip_2(exit_button, "Close the search window.");
    gtk_widget_set_hexpand(exit_button, TRUE);
    gtk_box_append(GTK_BOX(button_box2), exit_button);

    gtk_window_set_default_widget(GTK_WINDOW(window), GLOBALS->entry_search_c_3);
    gtk_window_present(GTK_WINDOW(window));

    if (strlen(GLOBALS->searchbox_text_search_c_1) > 0)
        search_enter_callback(GLOBALS->entry_search_c_3, NULL);

    gtk_widget_grab_focus(GLOBALS->entry_search_c_3);
}
