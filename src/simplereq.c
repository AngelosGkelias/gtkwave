/*
 * Copyright (c) Tony Bybell 1999-2012.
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
#include "pixmaps.h"

#ifdef MAC_INTEGRATION

#include <cocoa_misc.h>

#else

static void simplereq_response(GObject *source, GAsyncResult *result, gpointer user_data)
{
    AdwMessageDialog *dialog = ADW_MESSAGE_DIALOG(source);
    const char *response;
    gboolean ok;

    (void)user_data;

    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    response = adw_message_dialog_choose_finish(dialog, result);
    G_GNUC_END_IGNORE_DEPRECATIONS

    ok = (g_strcmp0(response, "ok") == 0);

    if (GLOBALS->window_simplereq_c_9 == GTK_WIDGET(dialog))
        GLOBALS->window_simplereq_c_9 = NULL;

    if (ok) {
        DEBUG(printf("OK\n"));
    } else {
        DEBUG(printf("Cancel\n"));
    }

    if (GLOBALS->cleanup)
        GLOBALS->cleanup(NULL, ok ? (gpointer)1 : NULL);
}
#endif

void simplereqbox(const char *title,
                  int width,
                  const char *default_text,
                  const char *oktext,
                  const char *canceltext,
                  GCallback func,
                  int is_alert)
{
#ifdef MAC_INTEGRATION
    (void)width;
    (void)is_alert;
#endif

    if (GLOBALS->window_simplereq_c_9)
        return; /* only should happen with a still-open requester */

    GLOBALS->cleanup = WAVE_GTK_SFUNCAST(func);

    if (GLOBALS->wave_script_args) {
        if (GLOBALS->cleanup)
            GLOBALS->cleanup(NULL, (gpointer)1);
        return;
    }

#ifdef MAC_INTEGRATION
    /* requester is modal so it will block */
    switch (gtk_simplereqbox_req_bridge(title, default_text, oktext, canceltext, is_alert)) {
        case 1:
            if (GLOBALS->cleanup)
                GLOBALS->cleanup(NULL, (gpointer)1);
            break;

        case 2:
            if (GLOBALS->cleanup)
                GLOBALS->cleanup(NULL, NULL);
            break;

        default:
            break;
    }
#else
    {
        GtkWindow *parent = (GLOBALS->mainwindow && GTK_IS_WINDOW(GLOBALS->mainwindow))
                                ? GTK_WINDOW(GLOBALS->mainwindow)
                                : NULL;
        AdwMessageDialog *dialog;

        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        dialog = ADW_MESSAGE_DIALOG(adw_message_dialog_new(parent, title, default_text));

        if (canceltext) {
            adw_message_dialog_add_response(dialog, "cancel", canceltext);
            adw_message_dialog_set_close_response(dialog, "cancel");
        }

        adw_message_dialog_add_response(dialog, "ok", (oktext && *oktext) ? oktext : "OK");
        adw_message_dialog_set_response_appearance(
            dialog,
            "ok",
            (is_alert && canceltext != NULL) ? ADW_RESPONSE_DESTRUCTIVE : ADW_RESPONSE_SUGGESTED);
        adw_message_dialog_set_default_response(dialog, "ok");

        if (!canceltext) {
            adw_message_dialog_set_close_response(dialog, "ok");
        }

        GLOBALS->window_simplereq_c_9 = GTK_WIDGET(dialog);

        adw_message_dialog_choose(dialog, NULL, simplereq_response, NULL);
        G_GNUC_END_IGNORE_DEPRECATIONS
    }
#endif
}
