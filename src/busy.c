/*
 * Copyright (c) Tony Bybell 2006-2009.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "globals.h"
#include <config.h>
#include "busy.h"

static int inside_iteration = 0;

/*
 * GTK4 note: gtk_events_pending()/gtk_main_iteration() and the global
 * GdkEvent handler were removed.  The main loop is now driven by GMainContext;
 * pumping the default context is the direct replacement and keeps the busy
 * cursor responsive while a large file is being parsed.
 */
void gtk_events_pending_gtk_main_iteration(void)
{
    inside_iteration++;

    while (g_main_context_pending(NULL)) {
        g_main_context_iteration(NULL, FALSE);
    }

    inside_iteration--;
}

gboolean in_main_iteration(void)
{
    return (inside_iteration != 0);
}

gboolean ignore_context_swap(void)
{
    /* return (GLOBALS->splash_is_loading != 0); */
    return FALSE;
}

void gtkwave_main_iteration(void)
{
    struct Global *g_old = GLOBALS;
    struct Global *gcache = NULL;

    set_window_busy(NULL);

    while (g_main_context_pending(NULL)) {
        g_main_context_iteration(NULL, FALSE);
        if (GLOBALS != g_old) {
            /* this should never happen! */
            /* if it does, the program state is probably screwed */
            fprintf(stderr,
                    "GTKWAVE | WARNING: globals changed during gtkwave_main_iteration()!\n");
            gcache = GLOBALS;
        }
    }

    set_GLOBALS(g_old);
    set_window_idle(NULL);

    if (gcache) {
        set_GLOBALS(gcache);
    }
}

void init_busy(void)
{
    /*
     * GDK_WATCH no longer exists in GTK4 and GdkCursor is per-widget instead
     * of per-GdkWindow.  The cursor is created once and installed through
     * gtk_widget_set_cursor() below.
     */
    GLOBALS->busycursor_busy_c_1 = gdk_cursor_new_from_name("wait", NULL);
    if (GLOBALS->busycursor_busy_c_1 == NULL) {
        GLOBALS->busycursor_busy_c_1 = gdk_cursor_new_from_name("progress", NULL);
    }
}

static GtkWidget *busy_cursor_widget = NULL;

static void busy_clear_tracked_widget(void)
{
    if (busy_cursor_widget != NULL) {
        g_object_remove_weak_pointer(G_OBJECT(busy_cursor_widget),
                                     (gpointer *)&busy_cursor_widget);
        busy_cursor_widget = NULL;
    }
}

static void busy_set_cursor(GtkWidget *w, GdkCursor *cursor)
{
    if (w == NULL) {
        w = GLOBALS->mainwindow;
    }

    if (busy_cursor_widget != NULL && busy_cursor_widget != w) {
        gtk_widget_set_cursor(busy_cursor_widget, NULL);
        busy_clear_tracked_widget();
    }

    if (w != NULL) {
        gtk_widget_set_cursor(w, cursor);
        if (cursor != NULL) {
            if (busy_cursor_widget != w) {
                busy_cursor_widget = w;
                g_object_add_weak_pointer(G_OBJECT(w), (gpointer *)&busy_cursor_widget);
            }
        } else {
            busy_clear_tracked_widget();
        }
    }
}

void set_window_busy_no_refresh(GtkWidget *w)
{
    unsigned int i;

    /* if(GLOBALS->tree_dnd_begin) return; */

    if (!GLOBALS->busy_busy_c_1) {
        busy_set_cursor(w, GLOBALS->busycursor_busy_c_1);
    }

    GLOBALS->busy_busy_c_1++;

    if (GLOBALS->contexts != NULL) {
        for (i = 0; i < GLOBALS->num_notebook_pages; i++) {
            (*GLOBALS->contexts)[i]->busy_busy_c_1 = GLOBALS->busy_busy_c_1;
        }
    }
}

void set_window_busy(GtkWidget *w)
{
    set_window_busy_no_refresh(w);
    busy_window_refresh();
}

void set_window_idle(GtkWidget *w)
{
    unsigned int i;

    /* if(GLOBALS->tree_dnd_begin) return; */

    if (GLOBALS->busy_busy_c_1) {
        if (GLOBALS->busy_busy_c_1 <=
            1) /* defensively, in case something causes the value to go below zero */
        {
            /*
             * Reset the widget that actually received the busy cursor.  In
             * GTK4 cursors are per-widget, so resetting only the widget passed
             * to set_window_idle() (which is frequently NULL) would leave the
             * old window stuck with a watch cursor forever.
             */
            if (busy_cursor_widget != NULL) {
                GtkWidget *tracked = busy_cursor_widget;
                busy_clear_tracked_widget();
                gtk_widget_set_cursor(tracked, NULL);
            } else {
                busy_set_cursor(w, NULL);
            }
        }

        GLOBALS->busy_busy_c_1--;

        if (GLOBALS->contexts != NULL) {
            for (i = 0; i < GLOBALS->num_notebook_pages; i++) {
                (*GLOBALS->contexts)[i]->busy_busy_c_1 = GLOBALS->busy_busy_c_1;
            }
        }
    }
}

void busy_window_refresh(void)
{
    if (GLOBALS->busy_busy_c_1) {
        gtk_events_pending_gtk_main_iteration();
    }
}
