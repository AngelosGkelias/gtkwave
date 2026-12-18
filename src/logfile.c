/*
 * Copyright (c) Tony Bybell 1999-2010.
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
#include <ctype.h>
#include "debug.h"
#include "symbol.h"
#include "currenttime.h"
#include "fgetdynamic.h"

/* only for use locally */
struct wave_logfile_lines_t
{
    struct wave_logfile_lines_t *next;
    char *text;
};

struct logfile_instance_t
{
    struct logfile_instance_t *next;
    GtkWidget *window;
    GtkWidget *text;

    GtkTextTag *bold_tag;
    GtkTextTag *mono_tag;
    GtkTextTag *size_tag;

    char default_text[1];
};

#define log_collection (*((struct logfile_instance_t **)GLOBALS->logfiles))

/* Add some text to our text widget. */

void log_text(GtkWidget *text, void *font, const char *str)
{
    (void)font;

    gtk_text_buffer_insert_with_tags(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)),
                                     &GLOBALS->iter_logfile_c_2,
                                     str,
                                     -1,
                                     GLOBALS->mono_tag_logfile_c_1,
                                     GLOBALS->size_tag_logfile_c_1,
                                     NULL);
}

void log_text_bold(GtkWidget *text, void *font, const char *str)
{
    (void)font;

    gtk_text_buffer_insert_with_tags(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)),
                                     &GLOBALS->iter_logfile_c_2,
                                     str,
                                     -1,
                                     GLOBALS->bold_tag_logfile_c_2,
                                     GLOBALS->mono_tag_logfile_c_1,
                                     GLOBALS->size_tag_logfile_c_1,
                                     NULL);
}

static void center_op(void)
{
    GwTime middle = 0, width;

    GwMarker *primary_marker = gw_project_get_primary_marker(GLOBALS->project);
    GwTime primary_pos = gw_marker_get_position(primary_marker);

    if (!gw_marker_is_enabled(primary_marker) || primary_pos < GLOBALS->tims.first ||
        primary_pos > GLOBALS->tims.last) {
        if (GLOBALS->tims.end > GLOBALS->tims.last)
            GLOBALS->tims.end = GLOBALS->tims.last;
        middle = (GLOBALS->tims.start / 2) + (GLOBALS->tims.end / 2);
        if ((GLOBALS->tims.start & 1) && (GLOBALS->tims.end & 1))
            middle++;
    } else {
        middle = primary_pos;
    }

    width = (GwTime)(((gdouble)GLOBALS->wavewidth) * GLOBALS->nspx);
    GLOBALS->tims.start = time_trunc(middle - (width / 2));
    if (GLOBALS->tims.start + width > GLOBALS->tims.last)
        GLOBALS->tims.start = time_trunc(GLOBALS->tims.last - width);
    if (GLOBALS->tims.start < GLOBALS->tims.first)
        GLOBALS->tims.start = GLOBALS->tims.first;
    gtk_adjustment_set_value(GTK_ADJUSTMENT(GLOBALS->wave_hslider),
                             GLOBALS->tims.timecache = GLOBALS->tims.start);

    fix_wavehadj();

    g_signal_emit_by_name(GTK_ADJUSTMENT(GLOBALS->wave_hslider), "changed"); /* force zoom update */
    g_signal_emit_by_name(GTK_ADJUSTMENT(GLOBALS->wave_hslider),
                          "value_changed"); /* force zoom update */
}

static gboolean button_release_event(GtkEventControllerLegacy *controller,
                                     GdkEvent *event,
                                     gpointer data)
{
    (void)data;

    if (gdk_event_get_event_type(event) != GDK_BUTTON_RELEASE ||
        gdk_button_event_get_button(event) != GDK_BUTTON_PRIMARY) {
        return (FALSE);
    }

    GtkWidget *text = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(controller));
    gchar *sel;

    GtkTextIter start;
    GtkTextIter end;

    if (!text) {
        return (FALSE);
    }

    if (gtk_text_buffer_get_selection_bounds(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)),
                                             &start,
                                             &end)) {
        if (gtk_text_iter_compare(&start, &end) < 0) {
            sel = gtk_text_buffer_get_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)),
                                           &start,
                                           &end,
                                           FALSE);

            if (sel) {
                int slen = strlen(sel);
                char *sel2 = NULL;

                if ((slen) && (sel[0] >= '0') && (sel[0] <= '9')) {
                    GwTime tm;
                    gunichar gch = gtk_text_iter_get_char(&end);
                    int do_si_append = 0;

                    if (gch == ' ') /* in case time is of format "100 ps" with a space */
                    {
                        gtk_text_iter_forward_char(&end);
                        gch = gtk_text_iter_get_char(&end);
                    }

                    if ((sel[slen - 1] >= '0') &&
                        (sel[slen - 1] <= '9')) /* need to append units? */
                    {
                        int silen = strlen(WAVE_SI_UNITS);
                        int silp;

                        gch = tolower(gch);
                        if (gch == 's') {
                            do_si_append = 1;
                        } else {
                            for (silp = 0; silp < silen; silp++) {
                                if ((unsigned)gch == (unsigned)WAVE_SI_UNITS[silp]) {
                                    do_si_append = 1;
                                    break;
                                }
                            }
                        }
                    }

                    if (do_si_append) {
                        sel2 = malloc_2(slen + 2);
                        sprintf(sel2, "%s%c", sel, (unsigned char)gch);
                    }

                    GwTimeDimension time_dimension =
                        gw_dump_file_get_time_dimension(GLOBALS->dump_file);

                    tm = unformat_time(sel2 ? sel2 : sel, time_dimension);
                    if ((tm >= GLOBALS->tims.first) && (tm <= GLOBALS->tims.last)) {
                        GwMarker *primary_marker = gw_project_get_primary_marker(GLOBALS->project);
                        gw_marker_set_position(primary_marker, tm);
                        gw_marker_set_enabled(primary_marker, TRUE);

                        GwMarker *ghost_marker = gw_project_get_ghost_marker(GLOBALS->project);
                        gw_marker_set_enabled(ghost_marker, FALSE);

                        center_op();
                        redraw_signals_and_waves();
                        update_time_box(); /* centering problem in GTK2 */
                    }
                }

                if (sel2) {
                    free_2(sel2);
                }
                g_free(sel);
            }
        }
    }

    return (FALSE); /* let the text view finish handling the release */
}

/* Create a scrolled text area that displays a "message" */
static GtkWidget *create_log_text(GtkWidget **textpnt)
{
    GtkWidget *text;
    GtkWidget *scrolled_window;

    text = gtk_text_view_new();
    gtk_text_buffer_get_start_iter(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)),
                                   &GLOBALS->iter_logfile_c_2);
    GLOBALS->bold_tag_logfile_c_2 =
        gtk_text_buffer_create_tag(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)),
                                   "bold",
                                   "weight",
                                   PANGO_WEIGHT_BOLD,
                                   NULL);
    GLOBALS->mono_tag_logfile_c_1 =
        gtk_text_buffer_create_tag(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)),
                                   "monospace",
                                   "family",
                                   "monospace",
                                   NULL);

    GLOBALS->size_tag_logfile_c_1 =
        gtk_text_buffer_create_tag(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)),
                                   "fsiz",
                                   "size",
                                   (GLOBALS->use_big_fonts ? 12 : 8) * PANGO_SCALE,
                                   NULL);

    *textpnt = text;
    gtk_widget_set_size_request(text, 100, 100);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(text), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(text), TRUE);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(text), 8);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(text), 8);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(text), 8);
    gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(text), 8);

    scrolled_window = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled_window),
                                   GTK_POLICY_AUTOMATIC,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled_window), text);

    GtkEventController *controller = gtk_event_controller_legacy_new();
    g_signal_connect(controller, "event", G_CALLBACK(button_release_event), NULL);
    gtk_widget_add_controller(text, controller);

    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(text), GTK_WRAP_CHAR);
    return (scrolled_window);
}

/***********************************************************************************/

static void forget_logfile_window(GtkWidget *cached_window)
{
    struct logfile_instance_t *l = log_collection;
    struct logfile_instance_t *lprev = NULL;

    while (l) {
        if (l->window == cached_window) {
            if (lprev) {
                lprev->next = l->next;
            } else {
                log_collection = l->next;
            }

            free(l); /* deliberately not free_2 */
            break;
        }

        lprev = l;
        l = l->next;
    }
}

static void ok_callback(GtkWidget *widget, GtkWidget *cached_window)
{
    (void)widget;

    DEBUG(printf("OK\n"));
    forget_logfile_window(cached_window);
    gtk_window_destroy(GTK_WINDOW(cached_window));
}

static gboolean close_request_callback(GtkWindow *window, gpointer data)
{
    (void)data;

    /* GTK4 destroys the window after the handler returns FALSE. */
    forget_logfile_window(GTK_WIDGET(window));
    return (FALSE);
}

static gboolean logbox_key_pressed(GtkEventControllerKey *controller,
                                   guint keyval,
                                   guint keycode,
                                   GdkModifierType state,
                                   gpointer data)
{
    (void)controller;
    (void)keycode;
    (void)state;

    if (keyval == GDK_KEY_Escape) {
        ok_callback(NULL, GTK_WIDGET(data));
        return GDK_EVENT_STOP;
    }

    return GDK_EVENT_PROPAGATE;
}

void logbox(const char *title, int width, const char *default_text)
{
    GtkWidget *window;
    GtkWidget *toolbar_view;
    GtkWidget *header;
    GtkWidget *title_widget;
    GtkWidget *ctext;
    GtkWidget *text;
    struct logfile_instance_t *log_c;

    FILE *handle;
    struct wave_logfile_lines_t *wlog_head = NULL, *wlog_curr = NULL;
    int wlog_size = 0;

    handle = fopen(default_text, "rb");
    if (!handle) {
        char *buf = malloc_2(strlen(default_text) + 128);
        sprintf(buf, "Could not open logfile '%s'\n", default_text);
        status_text(buf);
        free_2(buf);
        return;
    }

    /* create a new nonmodal AdwWindow */
    window = adw_window_new();
    if (GLOBALS->disable_window_manager)
        gtk_window_set_decorated(GTK_WINDOW(window), FALSE);
    if (GLOBALS->use_big_fonts || GLOBALS->fontname_logfile) {
        gtk_window_set_default_size(GTK_WINDOW(window), (int)(width * 1.8), 600);
    } else {
        gtk_window_set_default_size(GTK_WINDOW(window), MAX(width, 560), 440);
    }
    gtk_window_set_title(GTK_WINDOW(window), title);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);
    if (GLOBALS->mainwindow != NULL) {
        gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(GLOBALS->mainwindow));
    }

    GtkEventController *key = gtk_event_controller_key_new();
    g_signal_connect(key, "key-pressed", G_CALLBACK(logbox_key_pressed), window);
    gtk_widget_add_controller(window, key);

    g_signal_connect(window, "close-request", G_CALLBACK(close_request_callback), window);

    toolbar_view = adw_toolbar_view_new();
    header = adw_header_bar_new();
    gchar *base = g_path_get_basename(default_text);
    title_widget = adw_window_title_new(base, default_text);
    g_free(base);
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header), title_widget);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar_view), header);

    ctext = create_log_text(&text);
    gtk_widget_set_vexpand(ctext, TRUE);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar_view), ctext);
    adw_window_set_content(ADW_WINDOW(window), toolbar_view);

    gtk_window_present(GTK_WINDOW(window));

    log_text_bold(text, NULL, "Click-select");
    log_text(text, NULL, " on numbers to jump to that time value in the wave viewer.\n");
    log_text(text, NULL, " \n");

    while (!feof(handle)) {
        char *pnt = fgetmalloc(handle);
        if (pnt) {
            struct wave_logfile_lines_t *w = calloc_2(1, sizeof(struct wave_logfile_lines_t));

            wlog_size += (GLOBALS->fgetmalloc_len + 1);
            w->text = pnt;
            if (!wlog_curr) {
                wlog_head = wlog_curr = w;
            } else {
                wlog_curr->next = w;
                wlog_curr = w;
            }
        }
    }

    if (wlog_curr) {
        struct wave_logfile_lines_t *w = wlog_head;
        struct wave_logfile_lines_t *wt;
        char *pnt = malloc_2(wlog_size + 1);
        char *pnt2 = pnt;

        while (w) {
            int len = strlen(w->text);
            memcpy(pnt2, w->text, len);
            pnt2 += len;
            *pnt2 = '\n';
            pnt2++;

            free_2(w->text);
            wt = w;
            w = w->next;
            free_2(wt);
        }
        /* wlog_head = */ wlog_curr = NULL; /* scan-build */
        *pnt2 = 0;
        log_text(text, NULL, pnt);
        free_2(pnt);
    }

    fclose(handle);

    log_c =
        calloc(1,
               sizeof(struct logfile_instance_t) +
                   strlen(default_text)); /* deliberately not calloc_2, needs to be persistent! */
    strcpy(log_c->default_text, default_text);
    log_c->window = window;
    log_c->text = text;
    log_c->next = log_collection;
    log_c->bold_tag = GLOBALS->bold_tag_logfile_c_2;
    log_c->mono_tag = GLOBALS->mono_tag_logfile_c_1;
    log_c->size_tag = GLOBALS->size_tag_logfile_c_1;
    log_collection = log_c;
}

static void logbox_reload_single(GtkWidget *window, GtkWidget *text, char *default_text)
{
    (void)window;

    FILE *handle;
    struct wave_logfile_lines_t *wlog_head = NULL, *wlog_curr = NULL;
    int wlog_size = 0;

    handle = fopen(default_text, "rb");
    if (!handle) {
        char *buf = malloc_2(strlen(default_text) + 128);
        sprintf(buf, "Could not open logfile '%s'\n", default_text);
        status_text(buf);
        free_2(buf);
        return;
    }

    {
        GtkTextIter st_iter, en_iter;

        gtk_text_buffer_get_start_iter(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)), &st_iter);
        gtk_text_buffer_get_end_iter(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)), &en_iter);
        gtk_text_buffer_delete(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)), &st_iter, &en_iter);

        gtk_text_buffer_get_start_iter(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)),
                                       &GLOBALS->iter_logfile_c_2);
    }

    log_text_bold(text, NULL, "Click-select");
    log_text(text, NULL, " on numbers to jump to that time value in the wave viewer.\n");
    log_text(text, NULL, " \n");

    while (!feof(handle)) {
        char *pnt = fgetmalloc(handle);
        if (pnt) {
            struct wave_logfile_lines_t *w = calloc_2(1, sizeof(struct wave_logfile_lines_t));

            wlog_size += (GLOBALS->fgetmalloc_len + 1);
            w->text = pnt;
            if (!wlog_curr) {
                wlog_head = wlog_curr = w;
            } else {
                wlog_curr->next = w;
                wlog_curr = w;
            }
        }
    }

    if (wlog_curr) {
        struct wave_logfile_lines_t *w = wlog_head;
        struct wave_logfile_lines_t *wt;
        char *pnt = malloc_2(wlog_size + 1);
        char *pnt2 = pnt;

        while (w) {
            int len = strlen(w->text);
            memcpy(pnt2, w->text, len);
            pnt2 += len;
            *pnt2 = '\n';
            pnt2++;

            free_2(w->text);
            wt = w;
            w = w->next;
            free_2(wt);
        }
        /* wlog_head = */ wlog_curr = NULL; /* scan-build */
        *pnt2 = 0;
        log_text(text, NULL, pnt);
        free_2(pnt);
    }

    fclose(handle);
}

void logbox_reload(void)
{
    struct logfile_instance_t *l = log_collection;

    while (l) {
        GLOBALS->bold_tag_logfile_c_2 = l->bold_tag;
        GLOBALS->mono_tag_logfile_c_1 = l->mono_tag;
        GLOBALS->size_tag_logfile_c_1 = l->size_tag;

        logbox_reload_single(l->window, l->text, l->default_text);
        l = l->next;
    }
}
