/*
 * Copyright (c) Tony Bybell 2005-2009.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "globals.h"
#include <config.h>
#include <gtk/gtk.h>
#include <adwaita.h>
#include "gtk23compat.h"
#include "symbol.h"
#include "ptranslate.h"
#include "pipeio.h"
#include "debug.h"

enum
{
    NAME_COLUMN,
    N_COLUMNS
};

static gboolean XXX_view_selection_func(GtkTreeSelection *selection,
                                        GtkTreeModel *model,
                                        GtkTreePath *path,
                                        gboolean path_currently_selected,
                                        gpointer userdata)
{
    (void)selection;
    (void)model;
    (void)userdata;

    gint *idx = NULL;

    if (path) {
        idx = gtk_tree_path_get_indices(path);

        if (idx) {
            if (!path_currently_selected) {
                GLOBALS->current_filter_ptranslate_c_1 = idx[0] + 1;
            } else {
                GLOBALS->current_filter_ptranslate_c_1 = 0; /* none */
            }
        }
    }

    return (TRUE);
}

void init_proctrans_data(void)
{
    int i;

    if (!GLOBALS->procsel_filter) {
        GLOBALS->procsel_filter = calloc_2(PROC_FILTER_MAX + 1, sizeof(char *));
    }
    if (!GLOBALS->proc_filter) {
        GLOBALS->proc_filter = calloc_2(PROC_FILTER_MAX + 1, sizeof(struct pipe_ctx *));
    }

    for (i = 0; i < PROC_FILTER_MAX + 1; i++) {
        GLOBALS->procsel_filter[i] = NULL;
        GLOBALS->proc_filter[i] = NULL;
    }
}

void remove_all_proc_filters(void)
{
    struct Global *GLOBALS_cache = GLOBALS;
    unsigned int i, j;

    for (j = 0; j < GLOBALS->num_notebook_pages; j++) {
        GLOBALS = (*GLOBALS->contexts)[j];

        if (GLOBALS) {
            for (i = 1; i < PROC_FILTER_MAX + 1; i++) {
                if (GLOBALS->proc_filter[i]) {
                    pipeio_destroy(GLOBALS->proc_filter[i]);
                    GLOBALS->proc_filter[i] = NULL;
                }

                if (GLOBALS->procsel_filter[i]) {
                    free_2(GLOBALS->procsel_filter[i]);
                    GLOBALS->procsel_filter[i] = NULL;
                }
            }
        }

        GLOBALS = GLOBALS_cache;
    }
}

/*
 * this is likely obsolete
 */
#if 0
static void remove_proc_filter(int which, int regen)
{
if(GLOBALS->proc_filter[which])
	{
	pipeio_destroy(GLOBALS->proc_filter[which]);
	GLOBALS->proc_filter[which] = NULL;

	if(regen)
	        {
		regen_display();
	        }
	}
}
#endif

static void load_proc_filter(int which, char *name)
{
    char exec_name[1025];
    char abs_path[1025];
    char *arg;
    int end;

    exec_name[0] = 0;
    abs_path[0] = 0;

    /* if name has arguments grab only the first word (the name of the executable)*/
    if (sscanf(name, "%1024s", exec_name) != 1)
        return;

    /* skip the executable name, then any separating whitespace */
    arg = name;
    while (isspace((int)(unsigned char)*arg))
        arg++;
    while (*arg && !isspace((int)(unsigned char)*arg))
        arg++;
    while (isspace((int)(unsigned char)*arg))
        arg++;

    /* remove trailing spaces from argument */
    end = (int)strlen(arg) - 1;
    while (end >= 0 && arg[end] == ' ') {
        arg[end] = 0;
        end--;
    }

    /* turn the exec_name into an absolute path */
#if !defined __MINGW32__
    {
        char *resolved = g_find_program_in_path(exec_name);

        if (!resolved) {
            status_text("Could not find filter process!\n");
            return;
        }

        g_strlcpy(abs_path, resolved, sizeof(abs_path));
        g_free(resolved);
    }
#else
    g_strlcpy(abs_path, exec_name, sizeof(abs_path));
#endif

    /* remove_proc_filter(which, 0); ... should never happen from GUI, but perhaps possible from
     * save files or other weirdness */
    if (!GLOBALS->proc_filter[which]) {
        GLOBALS->proc_filter[which] = pipeio_create(abs_path, arg);
    }
}

int install_proc_filter(int which)
{
    int found = 0;

    if ((which < 0) || (which >= (PROC_FILTER_MAX + 1))) {
        which = 0;
    }

    if (GLOBALS->traces.first) {
        GwTrace *t = GLOBALS->traces.first;
        while (t) {
            if (t->flags & TR_HIGHLIGHT) {
                if (!(t->flags & (TR_BLANK | TR_ANALOG_BLANK_STRETCH))) {
                    t->f_filter = 0;
                    t->p_filter = which;
                    if (!which) {
                        t->flags &= (~(TR_FTRANSLATED | TR_PTRANSLATED | TR_ANALOGMASK));
                    } else {
                        t->flags &= (~(TR_ANALOGMASK));
                        t->flags |= TR_PTRANSLATED;
                    }
                    found++;
                }
            }
            t = t->t_next;
        }
    }

    if (found) {
        GLOBALS->signalwindow_width_dirty = 1;
        redraw_signals_and_waves();
    }

    return (found);
}

/************************************************************************/

static void destroy_callback(GtkWidget *widget, gpointer nothing)
{
    (void)widget;
    (void)nothing;

    GLOBALS->is_active_ptranslate_c_2 = 0;
    if (GLOBALS->window_ptranslate_c_5) {
        gtk_window_destroy(GTK_WINDOW(GLOBALS->window_ptranslate_c_5));
        GLOBALS->window_ptranslate_c_5 = NULL;
    }
}

static gboolean close_request_callback(GtkWindow *window, gpointer nothing)
{
    (void)window;
    (void)nothing;

    /* GTK4 destroys the window after the handler returns FALSE. */
    GLOBALS->is_active_ptranslate_c_2 = 0;
    GLOBALS->window_ptranslate_c_5 = NULL;
    return (FALSE);
}

static void ok_callback(GtkWidget *widget, gpointer nothing)
{
    install_proc_filter(GLOBALS->current_filter_ptranslate_c_1);
    destroy_callback(widget, nothing);
}

static void add_filter_callback_2(GtkWidget *widget, GtkWidget *nothing)
{
    (void)widget;
    (void)nothing;

    int i;

    if (!GLOBALS->filesel_ok) {
        return;
    }

    if (*GLOBALS->fileselbox_text) {
        for (i = 1; i <= GLOBALS->num_proc_filters; i++) {
            if (GLOBALS->procsel_filter[i]) {
                if (!strcmp(GLOBALS->procsel_filter[i], *GLOBALS->fileselbox_text)) {
                    status_text("Filter already imported.\n");
                    if (GLOBALS->is_active_ptranslate_c_2 && GLOBALS->window_ptranslate_c_5)
                        gtk_window_present(GTK_WINDOW(GLOBALS->window_ptranslate_c_5));
                    return;
                }
            }
        }
    }

    GLOBALS->num_proc_filters++;
    load_proc_filter(GLOBALS->num_proc_filters, *GLOBALS->fileselbox_text);
    if (GLOBALS->proc_filter[GLOBALS->num_proc_filters]) {
        if (GLOBALS->procsel_filter[GLOBALS->num_proc_filters])
            free_2(GLOBALS->procsel_filter[GLOBALS->num_proc_filters]);
        GLOBALS->procsel_filter[GLOBALS->num_proc_filters] =
            malloc_2(strlen(*GLOBALS->fileselbox_text) + 1);
        strcpy(GLOBALS->procsel_filter[GLOBALS->num_proc_filters], *GLOBALS->fileselbox_text);

        GtkTreeIter iter;
        gtk_list_store_append(GTK_LIST_STORE(GLOBALS->sig_store_ptranslate), &iter);
        gtk_list_store_set(GTK_LIST_STORE(GLOBALS->sig_store_ptranslate),
                           &iter,
                           NAME_COLUMN,
                           GLOBALS->procsel_filter[GLOBALS->num_proc_filters],
                           -1);
    } else {
        GLOBALS->num_proc_filters--;
    }

    if (GLOBALS->is_active_ptranslate_c_2 && GLOBALS->window_ptranslate_c_5)
        gtk_window_present(GTK_WINDOW(GLOBALS->window_ptranslate_c_5));
}

static void add_filter_callback(GtkWidget *widget, GtkWidget *nothing)
{
    (void)widget;
    (void)nothing;

    if (GLOBALS->num_proc_filters == PROC_FILTER_MAX) {
        status_text("Max number of process filters installed already.\n");
        return;
    }

    fileselbox("Select Filter Process",
               &GLOBALS->fcurr_ptranslate_c_1,
               G_CALLBACK(add_filter_callback_2),
               G_CALLBACK(NULL),
               "*",
               0);
}

/*
 * mainline..
 */
static gboolean ptranslate_key_pressed(GtkEventControllerKey *controller,
                                       guint keyval,
                                       guint keycode,
                                       GdkModifierType state,
                                       gpointer data)
{
    (void)controller;
    (void)keycode;
    (void)state;

    if (keyval == GDK_KEY_Escape) {
        destroy_callback(NULL, GTK_WIDGET(data));
        return GDK_EVENT_STOP;
    }
    return GDK_EVENT_PROPAGATE;
}

void ptrans_searchbox(const char *title)
{
    int i;

    const gchar *titles[] = {"Process Filter Select"};

    if (GLOBALS->is_active_ptranslate_c_2) {
        if (GLOBALS->window_ptranslate_c_5)
            gtk_window_present(GTK_WINDOW(GLOBALS->window_ptranslate_c_5));
        return;
    }

    GLOBALS->is_active_ptranslate_c_2 = 1;
    GLOBALS->current_filter_ptranslate_c_1 = 0;

    /* create a new modeless AdwWindow */
    GLOBALS->window_ptranslate_c_5 = adw_window_new();
    if (GLOBALS->disable_window_manager)
        gtk_window_set_decorated(GTK_WINDOW(GLOBALS->window_ptranslate_c_5), FALSE);
    if (GLOBALS->mainwindow != NULL) {
        gtk_window_set_transient_for(GTK_WINDOW(GLOBALS->window_ptranslate_c_5),
                                     GTK_WINDOW(GLOBALS->mainwindow));
    }
    gtk_window_set_destroy_with_parent(GTK_WINDOW(GLOBALS->window_ptranslate_c_5), TRUE);
    install_focus_cb(GLOBALS->window_ptranslate_c_5,
                     ((char *)&GLOBALS->window_ptranslate_c_5) - ((char *)GLOBALS));

    gtk_window_set_title(GTK_WINDOW(GLOBALS->window_ptranslate_c_5), title);
    g_signal_connect(GLOBALS->window_ptranslate_c_5,
                     "close-request",
                     G_CALLBACK(close_request_callback),
                     NULL);

    GtkEventController *key = gtk_event_controller_key_new();
    g_signal_connect(key,
                     "key-pressed",
                     G_CALLBACK(ptranslate_key_pressed),
                     GLOBALS->window_ptranslate_c_5);
    gtk_widget_add_controller(GLOBALS->window_ptranslate_c_5, key);

    GtkWidget *toolbar_view = adw_toolbar_view_new();
    GtkWidget *header = adw_header_bar_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar_view), header);

    GtkWidget *main_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(main_vbox, 12);
    gtk_widget_set_margin_end(main_vbox, 12);
    gtk_widget_set_margin_top(main_vbox, 12);
    gtk_widget_set_margin_bottom(main_vbox, 12);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar_view), main_vbox);
    adw_window_set_content(ADW_WINDOW(GLOBALS->window_ptranslate_c_5), toolbar_view);

    GLOBALS->sig_store_ptranslate = gtk_list_store_new(N_COLUMNS, G_TYPE_STRING);
    GtkWidget *sig_view =
        gtk_tree_view_new_with_model(GTK_TREE_MODEL(GLOBALS->sig_store_ptranslate));

    /* The view now holds a reference.  We can get rid of our own reference */
    g_object_unref(G_OBJECT(GLOBALS->sig_store_ptranslate));

    GtkCellRenderer *renderer = gtk_cell_renderer_text_new();
    GtkTreeViewColumn *column =
        gtk_tree_view_column_new_with_attributes(titles[0], renderer, "text", NAME_COLUMN, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(sig_view), column);

    /* Setup the selection handler */
    GLOBALS->sig_selection_ptranslate = gtk_tree_view_get_selection(GTK_TREE_VIEW(sig_view));
    gtk_tree_selection_set_mode(GLOBALS->sig_selection_ptranslate, GTK_SELECTION_SINGLE);
    gtk_tree_selection_set_select_function(GLOBALS->sig_selection_ptranslate,
                                           XXX_view_selection_func,
                                           NULL,
                                           NULL);

    gtk_list_store_clear(GTK_LIST_STORE(GLOBALS->sig_store_ptranslate));
    for (i = 0; i < GLOBALS->num_proc_filters; i++) {
        GtkTreeIter iter;
        gtk_list_store_append(GTK_LIST_STORE(GLOBALS->sig_store_ptranslate), &iter);
        gtk_list_store_set(GTK_LIST_STORE(GLOBALS->sig_store_ptranslate),
                           &iter,
                           NAME_COLUMN,
                           GLOBALS->procsel_filter[i + 1],
                           -1);
    }

    GtkWidget *scrolled_win = gtk_scrolled_window_new();
    gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(scrolled_win), TRUE);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled_win),
                                   GTK_POLICY_AUTOMATIC,
                                   GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(scrolled_win, -1, 300);
    gtk_widget_set_vexpand(scrolled_win, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled_win), sig_view);

    gtk_box_append(GTK_BOX(main_vbox), scrolled_win);

    GtkWidget *add_button = gtk_button_new_with_label("Add Proc Filter to List");
    gtkwave_signal_connect(add_button,
                           "clicked",
                           G_CALLBACK(add_filter_callback),
                           GLOBALS->window_ptranslate_c_5);
    gtk_tooltips_set_tip_2(
        add_button,
        "Bring up a file requester to add a process filter to the filter select window.");
    gtk_box_append(GTK_BOX(main_vbox), add_button);

    GtkWidget *button_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(button_box, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(main_vbox), button_box);

    GtkWidget *cancel_button = gtk_button_new_with_label("Cancel");
    gtkwave_signal_connect(cancel_button,
                           "clicked",
                           G_CALLBACK(destroy_callback),
                           GLOBALS->window_ptranslate_c_5);
    gtk_tooltips_set_tip_2(cancel_button, "Do nothing and return to the main window.");
    gtk_box_append(GTK_BOX(button_box), cancel_button);

    GtkWidget *ok_button = gtk_button_new_with_label("Apply");
    gtk_widget_add_css_class(ok_button, "suggested-action");
    gtkwave_signal_connect(ok_button,
                           "clicked",
                           G_CALLBACK(ok_callback),
                           GLOBALS->window_ptranslate_c_5);
    gtk_tooltips_set_tip_2(ok_button,
                           "Apply the selected process filter to highlighted signals.");
    gtk_box_append(GTK_BOX(button_box), ok_button);

    gtk_window_set_default_widget(GTK_WINDOW(GLOBALS->window_ptranslate_c_5), ok_button);
    gtk_window_set_default_size(GTK_WINDOW(GLOBALS->window_ptranslate_c_5), 400, 400);
    gtk_window_present(GTK_WINDOW(GLOBALS->window_ptranslate_c_5));
}

/*
 * currently only called by parsewavline
 */
void set_current_translate_proc(char *name)
{
    int i;

    for (i = 1; i <= GLOBALS->num_proc_filters; i++) {
        if (GLOBALS->procsel_filter[i] && !strcmp(GLOBALS->procsel_filter[i], name)) {
            GLOBALS->current_translate_proc = i;
            return;
        }
    }

    if (GLOBALS->num_proc_filters < PROC_FILTER_MAX) {
        GLOBALS->num_proc_filters++;
        load_proc_filter(GLOBALS->num_proc_filters, name);
        if (!GLOBALS->proc_filter[GLOBALS->num_proc_filters]) {
            GLOBALS->num_proc_filters--;
            GLOBALS->current_translate_proc = 0;
        } else {
            if (GLOBALS->procsel_filter[GLOBALS->num_proc_filters])
                free_2(GLOBALS->procsel_filter[GLOBALS->num_proc_filters]);
            GLOBALS->procsel_filter[GLOBALS->num_proc_filters] = malloc_2(strlen(name) + 1);
            strcpy(GLOBALS->procsel_filter[GLOBALS->num_proc_filters], name);
            GLOBALS->current_translate_proc = GLOBALS->num_proc_filters;
        }
    }
}
