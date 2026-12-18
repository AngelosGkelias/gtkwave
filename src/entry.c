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
#include <adwaita.h>
#include "menu.h"
#include "debug.h"
#include <string.h>

/*
 * GTK4 removed the blocking gtk_dialog_run().  The entry requester is built
 * with AdwMessageDialog (libadwaita >= 1.2, we require 1.4) and completed
 * asynchronously via adw_message_dialog_choose().  The public entrybox()
 * contract is unchanged: on OK, GLOBALS->entrybox_text receives the text and
 * func() is invoked; on cancel nothing happens.
 */
typedef struct
{
    GtkWidget *entry;
    GCallback func;
} EntryData;

static void entry_activate(GtkEntry *entry, AdwMessageDialog *dialog)
{
    GtkWidget *default_widget = gtk_window_get_default_widget(GTK_WINDOW(dialog));

    (void)entry;

    /* Activate the default response button so AdwMessageDialog performs its
     * normal close-and-respond sequence (adw_message_dialog_response() alone
     * does not close the window). */
    if (default_widget)
        gtk_widget_activate(default_widget);
}

static void entry_response(GObject *source, GAsyncResult *result, gpointer user_data)
{
    EntryData *data = user_data;
    AdwMessageDialog *dialog = ADW_MESSAGE_DIALOG(source);
    const char *response;
    const char *text;
    char *copy = NULL;
    GCallback func;
    gboolean accepted;

    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    response = adw_message_dialog_choose_finish(dialog, result);
    G_GNUC_END_IGNORE_DEPRECATIONS

    accepted = (g_strcmp0(response, "ok") == 0);
    text = NULL;

    /* The dialog is destroyed when it is closed; keep the entry alive so its
     * contents can still be read here. */
    if (accepted) {
        text = gtk_editable_get_text(GTK_EDITABLE(data->entry));
        if (text && *text) {
            copy = malloc_2(strlen(text) + 1);
            strcpy(copy, text);
        }
    }

    g_object_unref(data->entry);
    func = data->func;
    g_free(data);

    if (!accepted)
        return;

    if (copy) {
        if (GLOBALS->entrybox_text)
            free_2(GLOBALS->entrybox_text);
        GLOBALS->entrybox_text = copy;
    }

    func();
}

void entrybox(const char *title,
              int width,
              const char *dflt_text,
              const char *comment,
              int maxch,
              GCallback func)
{
    GtkWindow *parent;
    GtkWidget *entry;
    AdwMessageDialog *dialog;
    EntryData *data;

    if (GLOBALS->entrybox_text != NULL) {
        free_2(GLOBALS->entrybox_text);
        GLOBALS->entrybox_text = NULL;
    }

    if (GLOBALS->wave_script_args) {
        char *s = NULL;

        while (s == NULL && GLOBALS->wave_script_args->curr != NULL)
            s = wave_script_args_fgetmalloc_stripspaces(GLOBALS->wave_script_args);

        if (s) {
            fprintf(stderr, "GTKWAVE | Entry '%s'\n", s);
            GLOBALS->entrybox_text = s;
            func();
        } else {
            GLOBALS->entrybox_text = NULL;
        }

        return;
    }

    parent = (GLOBALS->mainwindow && GTK_IS_WINDOW(GLOBALS->mainwindow))
                 ? GTK_WINDOW(GLOBALS->mainwindow)
                 : NULL;

    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    dialog = ADW_MESSAGE_DIALOG(adw_message_dialog_new(parent, title, comment));

    adw_message_dialog_add_response(dialog, "cancel", "Cancel");
    adw_message_dialog_add_response(dialog, "ok", "OK");
    adw_message_dialog_set_response_appearance(dialog, "ok", ADW_RESPONSE_SUGGESTED);
    adw_message_dialog_set_default_response(dialog, "ok");
    adw_message_dialog_set_close_response(dialog, "cancel");

    entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(entry), dflt_text ? dflt_text : "");
    gtk_entry_set_max_length(GTK_ENTRY(entry), maxch > 0 ? maxch : 0);
    if (width > 0)
        gtk_widget_set_size_request(entry, width, -1);
    gtk_accessible_update_property(GTK_ACCESSIBLE(entry),
                                   GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   title ? title : "Value",
                                   -1);

    adw_message_dialog_set_extra_child(dialog, entry);

    data = g_new0(EntryData, 1);
    data->entry = g_object_ref(entry);
    data->func = func;

    /* Enter in the entry accepts the dialog; the OK button remains the
     * default response for keyboard users. */
    g_signal_connect(entry,
                     "activate",
                     G_CALLBACK(entry_activate),
                     dialog);

    adw_message_dialog_choose(dialog, NULL, entry_response, data);
    gtk_widget_grab_focus(entry);
    gtk_editable_select_region(GTK_EDITABLE(entry), 0, -1);
    G_GNUC_END_IGNORE_DEPRECATIONS
}
