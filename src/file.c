/*
 * Copyright (c) Tony Bybell 1999-2013.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "globals.h"
#include <config.h>
#include <gtk/gtk.h>
#include "menu.h"
#include "debug.h"
#include <ctype.h>
#include <string.h>
#include <stdlib.h>

/*
 * GTK4/libadwaita file requester.
 *
 * GtkFileDialog (GTK >= 4.10) is asynchronous and native: completion is
 * delivered to a GAsyncReadyCallback instead of a blocking run() loop.  The
 * historical fileselbox() contract is kept: ok_func() runs after a successful
 * selection and notok_func() after a cancel or dismissal, with
 * GLOBALS->fileselbox_text pointing at the selected path.
 *
 * There is one exception: when fileselbox() is called before the application
 * main loop is running (the "-n" command line option), callers such as
 * wave_get_filename() expect the selection to be complete on return.  In that
 * bootstrap case a private GMainLoop is run until the async result arrives,
 * reproducing the old synchronous behaviour without a nested GTK dialog loop.
 *
 * GLOBALS->pFileChoose is kept as the "a chooser is open" flag used by the DnD
 * code (see signalwindow.c).  It is a GtkFileDialog pointer owned by this
 * module while the async request is outstanding; only its NULL-ness is used
 * outside file.c.
 */
typedef struct
{
    char **filesel_path;
    GCallback ok_func;
    GCallback notok_func;
    struct Global *owner;
    GMainLoop *loop;
    char *pattn;
    int is_writemode;
} FileselData;

/* Add the suffix implied by the filter pattern, mirroring the GTK3 code. */
static void filesel_add_suffix(char **pathref, const char *pattn, int *gtkw_test)
{
    char *s = *pathref;
    char *suffix_storage = g_strdup(pattn);
    char *suffix = suffix_storage;
    char *term;
    int attempt_suffix = 1;

    if (!suffix_storage)
        return;

    while ((*suffix) && (*suffix != '.'))
        suffix++;
    term = *suffix ? suffix + 1 : suffix;
    while ((*term) && (isalnum((int)(unsigned char)*term)))
        term++;
    *term = 0;

    *gtkw_test = suffix_check(pattn, ".gtkw") || suffix_check(pattn, ".sav");

    if (*gtkw_test)
        attempt_suffix = (!suffix_check(s, ".gtkw")) && (!suffix_check(s, ".sav"));

    if (attempt_suffix) {
        size_t slen = strlen(s);
        size_t suffixlen = strlen(suffix);

        if ((slen <= suffixlen) || (strcmp(s + slen - suffixlen, suffix))) {
            char *s2 = malloc_2(slen + suffixlen + 1);
            strcpy(s2, s);
            strcat(s2, suffix);
            free_2(s);
            *pathref = s2;
        }
    }

    g_free(suffix_storage);
}

static void filesel_data_free(gpointer data)
{
    FileselData *d = data;

    g_free(d->pattn);
    g_free(d);
}

static void filesel_response(GObject *source, GAsyncResult *result, gpointer user_data)
{
    GtkFileDialog *dialog = GTK_FILE_DIALOG(source);
    FileselData *d = g_object_get_data(source, "gtkwave-filesel");
    struct Global *owner;
    GCallback ok_func;
    GCallback notok_func;
    GMainLoop *loop;
    GError *error = NULL;
    GFile *file;
    char *allocbuf = NULL;
    gboolean accepted = FALSE;

    (void)user_data;

    if (!d)
        return;

    owner = d->owner;
    ok_func = d->ok_func;
    notok_func = d->notok_func;
    loop = d->loop;

    if (d->is_writemode)
        file = gtk_file_dialog_save_finish(dialog, result, &error);
    else
        file = gtk_file_dialog_open_finish(dialog, result, &error);

    if (file)
        allocbuf = g_file_get_path(file);

    /* A DnD context swap can change GLOBALS while the chooser is open.  The
     * GTK3 implementation treated that as a cancel; keep doing so instead of
     * writing a path into a stale context.  The request pointer guards against
     * a stale completion overwriting a newer request in the same context. */
    if (!error && file && (GLOBALS == owner) && (GLOBALS->pFileChoose == dialog) &&
        (GLOBALS->fileselbox_text == d->filesel_path) && d->filesel_path) {
        if (allocbuf && *allocbuf) {
            size_t alloclen = strlen(allocbuf);
            int gtkw_test = 0;

            accepted = TRUE;
            GLOBALS->filesel_ok = 1;

            if (*GLOBALS->fileselbox_text)
                free_2(*GLOBALS->fileselbox_text);
            *GLOBALS->fileselbox_text = (char *)malloc_2(alloclen + 1);
            strcpy(*GLOBALS->fileselbox_text, allocbuf);

            /* add missing suffix to write files */
            if (d->pattn && d->is_writemode)
                filesel_add_suffix(GLOBALS->fileselbox_text, d->pattn, &gtkw_test);

            if (gtkw_test && *GLOBALS->fileselbox_text)
                GLOBALS->is_gtkw_save_file = suffix_check(*GLOBALS->fileselbox_text, ".gtkw");

            DEBUG(printf("Filesel OK %s\n", allocbuf));
        }
    }

    g_clear_error(&error);
    g_free(allocbuf);
    if (file)
        g_object_unref(file);

    if (owner->pFileChoose == dialog)
        owner->pFileChoose = NULL;
    if ((GLOBALS != owner) && (GLOBALS->pFileChoose == dialog))
        GLOBALS->pFileChoose = NULL;

    g_object_unref(dialog); /* also frees the handler data */

    if (accepted) {
#ifdef MAC_INTEGRATION
        osx_menu_sensitivity(TRUE);
#endif
        gtkwave_main_iteration();
        ok_func();
    } else {
        DEBUG(printf("Filesel Entry Cancel\n"));
#ifdef MAC_INTEGRATION
        osx_menu_sensitivity(TRUE);
#endif
        gtkwave_main_iteration();
        if (notok_func)
            notok_func();
    }

    if (loop)
        g_main_loop_quit(loop);
}

void fileselbox(const char *title,
                char **filesel_path,
                GCallback ok_func,
                GCallback notok_func,
                const char *pattn,
                int is_writemode)
{
    int can_set_filename = 0;
    GtkFileDialog *pFileChoose;
    GtkWindow *pWindowMain;
    GtkFileFilter *filter;
    GListStore *filters;
    GtkFileFilter *default_filter = NULL;
    struct Global *old_globals = GLOBALS;
    FileselData *data;
    GMainLoop *wait_loop = NULL;

    if (!*filesel_path) /* if no name specified, hijack loaded file name path */
    {
        if (GLOBALS->loaded_file_name) {
            char *can =
                realpath_2(GLOBALS->loaded_file_name,
                           NULL); /* prevents filechooser from blocking/asking where to save file */
            char *tname = strdup_2(can ? can : GLOBALS->loaded_file_name);
            char *delim = strrchr(tname, '/');
            if (!delim)
                delim = strrchr(tname, '\\');
            if (delim) {
                *(delim + 1) = 0; /* keep slash for set_initial_folder vs
                                     set_initial_file test below */
                *filesel_path = tname;
            } else {
                free_2(tname);
            }

            free(can);
        }
    }

    if (GLOBALS->wave_script_args) {
        char *s = NULL;

        GLOBALS->fileselbox_text = filesel_path;
        GLOBALS->filesel_ok = 1;

        while ((!s) && (GLOBALS->wave_script_args->curr))
            s = wave_script_args_fgetmalloc_stripspaces(GLOBALS->wave_script_args);

        if (*GLOBALS->fileselbox_text)
            free_2(*GLOBALS->fileselbox_text);
        if (!s) {
            fprintf(stderr, "Null filename passed to fileselbox in script, exiting.\n");
            exit(255);
        }
        *GLOBALS->fileselbox_text = s;
        fprintf(stderr, "GTKWAVE | Filename '%s'\n", s);

        ok_func();
        return;
    }

    pWindowMain = (GLOBALS->mainwindow && GTK_IS_WINDOW(GLOBALS->mainwindow))
                      ? GTK_WINDOW(GLOBALS->mainwindow)
                      : NULL;
    GLOBALS->fileselbox_text = filesel_path;
    GLOBALS->filesel_ok = 0;

    if (*GLOBALS->fileselbox_text && (!g_path_is_absolute(*GLOBALS->fileselbox_text))) {
        char *can = realpath_2(*GLOBALS->fileselbox_text, NULL);

        if (can) {
            if (*GLOBALS->fileselbox_text)
                free_2(*GLOBALS->fileselbox_text);
            *GLOBALS->fileselbox_text = (char *)malloc_2(strlen(can) + 1);
            strcpy(*GLOBALS->fileselbox_text, can);
            free(can);
            can_set_filename = 1;
        }
    } else {
        if (*GLOBALS->fileselbox_text) {
            can_set_filename = 1;
        }
    }

    pFileChoose = gtk_file_dialog_new();
    gtk_file_dialog_set_title(pFileChoose, title);
    gtk_file_dialog_set_modal(pFileChoose, TRUE);
    gtk_file_dialog_set_accept_label(pFileChoose, is_writemode ? "Save" : "Open");

    GLOBALS->pFileChoose = pFileChoose;

    if ((can_set_filename) && (*filesel_path)) {
        GFile *file = g_file_new_for_path(*filesel_path);
        int flen = strlen(*filesel_path);

        if ((flen > 0) &&
            (((*filesel_path)[flen - 1] == '/') || ((*filesel_path)[flen - 1] == '\\'))) {
            gtk_file_dialog_set_initial_folder(pFileChoose, file);
        } else {
            gtk_file_dialog_set_initial_file(pFileChoose, file);
        }
        g_object_unref(file);
    }

    filters = g_list_store_new(GTK_TYPE_FILE_FILTER);

    if (pattn) {
        int is_gtkw = suffix_check(pattn, ".gtkw");
        int is_sav = suffix_check(pattn, ".sav");

        filter = gtk_file_filter_new();
        gtk_file_filter_add_pattern(filter, pattn);
        if (is_gtkw) {
            gtk_file_filter_set_name(filter, "GTKWave Save Files (*.gtkw)");
        } else if (is_sav) {
            gtk_file_filter_set_name(filter, "Legacy Save Files (*.sav)");
        } else if (strcmp(pattn, "*") == 0) {
            gtk_file_filter_set_name(filter, "All Files");
        } else {
            gchar *label = g_strdup_printf("Matching Files (%s)", pattn);
            gtk_file_filter_set_name(filter, label);
            g_free(label);
        }
        g_list_store_append(filters, filter);
        default_filter = filter;
        g_object_unref(filter);

        if (is_gtkw || is_sav) {
            const char *pattn2 = is_sav ? "*.gtkw" : "*.sav";

            filter = gtk_file_filter_new();
            gtk_file_filter_add_pattern(filter, pattn2);
            gtk_file_filter_set_name(filter,
                                     is_sav ? "GTKWave Save Files (*.gtkw)"
                                            : "Legacy Save Files (*.sav)");
            g_list_store_append(filters, filter);
            g_object_unref(filter);
        }

        if (strcmp(pattn, "*")) {
            filter = gtk_file_filter_new();
            gtk_file_filter_add_pattern(filter, "*");
            gtk_file_filter_set_name(filter, "All Files");
            g_list_store_append(filters, filter);
            g_object_unref(filter);
        }
    } else if (!is_writemode) {
        /* Default Open Waveform filters: common dump formats + All Files. */
        filter = gtk_file_filter_new();
        gtk_file_filter_set_name(filter, "Waveform Files (*.fst, *.vcd, *.ghw, *.gtkw)");
        gtk_file_filter_add_pattern(filter, "*.fst");
        gtk_file_filter_add_pattern(filter, "*.vcd");
        gtk_file_filter_add_pattern(filter, "*.vcd.gz");
        gtk_file_filter_add_pattern(filter, "*.evcd");
        gtk_file_filter_add_pattern(filter, "*.ghw");
        gtk_file_filter_add_pattern(filter, "*.gtkw");
        g_list_store_append(filters, filter);
        default_filter = filter;
        g_object_unref(filter);

        filter = gtk_file_filter_new();
        gtk_file_filter_set_name(filter, "All Files");
        gtk_file_filter_add_pattern(filter, "*");
        g_list_store_append(filters, filter);
        g_object_unref(filter);
    }

    if (g_list_model_get_n_items(G_LIST_MODEL(filters)) > 0) {
        gtk_file_dialog_set_filters(pFileChoose, G_LIST_MODEL(filters));
        if (default_filter)
            gtk_file_dialog_set_default_filter(pFileChoose, default_filter);
    }
    g_object_unref(filters);

#ifdef MAC_INTEGRATION
    osx_menu_sensitivity(FALSE);
#endif

    data = g_new0(FileselData, 1);
    data->filesel_path = filesel_path;
    data->ok_func = ok_func;
    data->notok_func = notok_func;
    data->owner = old_globals;
    data->pattn = pattn ? g_strdup(pattn) : NULL;
    data->is_writemode = is_writemode;

    /* Called outside of a running main loop ("-n" during option parsing). */
    if (g_main_depth() == 0) {
        data->loop = g_main_loop_new(NULL, FALSE);
        wait_loop = data->loop;
    }

    g_object_set_data_full(G_OBJECT(pFileChoose),
                           "gtkwave-filesel",
                           data,
                           filesel_data_free);

    if (is_writemode)
        gtk_file_dialog_save(pFileChoose, pWindowMain, NULL, filesel_response, NULL);
    else
        gtk_file_dialog_open(pFileChoose, pWindowMain, NULL, filesel_response, NULL);

    if (wait_loop) {
        g_main_loop_run(wait_loop);
        g_main_loop_unref(wait_loop);
    }
}
