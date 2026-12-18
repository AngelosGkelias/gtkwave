/*
 * Copyright (c) Tony Bybell 1999-2016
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
#include "gtk23compat.h"
#include "symbol.h"
#include "debug.h"

void time_update(void)
{
    DEBUG(printf("Timeentry Configure Event\n"));

    calczoom(GLOBALS->tims.zoom);
    fix_wavehadj();
    g_signal_emit_by_name(GTK_ADJUSTMENT(GLOBALS->wave_hslider), "changed");
    g_signal_emit_by_name(GTK_ADJUSTMENT(GLOBALS->wave_hslider), "value_changed");
}

void from_entry_callback(GtkWidget *widget, GtkWidget *entry)
{
    (void)widget;

    const gchar *entry_text;
    GwTime newlo;
    char fromstr[40];

    entry_text = gtk_editable_get_text(GTK_EDITABLE(entry));
    entry_text = entry_text ? entry_text : "";
    DEBUG(printf("From Entry contents: %s\n", entry_text));

    GwTime global_time_offset = gw_dump_file_get_global_time_offset(GLOBALS->dump_file);
    GwTimeDimension time_dimension = gw_dump_file_get_time_dimension(GLOBALS->dump_file);
    GwTimeRange *time_range = gw_dump_file_get_time_range(GLOBALS->dump_file);

    newlo = unformat_time(entry_text, time_dimension) - global_time_offset;
    newlo = MAX(newlo, gw_time_range_get_start(time_range));

    if (newlo < (GLOBALS->tims.last)) {
        gtk_widget_remove_css_class(entry, "error");
        GLOBALS->tims.first = newlo;
        if (GLOBALS->tims.start < GLOBALS->tims.first)
            GLOBALS->tims.timecache = GLOBALS->tims.start = GLOBALS->tims.first;

        reformat_time(fromstr, GLOBALS->tims.first + global_time_offset, time_dimension);
        gtk_editable_set_text(GTK_EDITABLE(entry), fromstr);
        time_update();
    } else {
        gtk_widget_add_css_class(entry, "error");
        reformat_time(fromstr, GLOBALS->tims.first + global_time_offset, time_dimension);
        gtk_editable_set_text(GTK_EDITABLE(entry), fromstr);
        status_text("Start time must be earlier than end time.\n");
    }
}

void to_entry_callback(GtkWidget *widget, GtkWidget *entry)
{
    (void)widget;

    const gchar *entry_text;
    GwTime newhi;
    char tostr[40];

    entry_text = gtk_editable_get_text(GTK_EDITABLE(entry));
    entry_text = entry_text ? entry_text : "";
    DEBUG(printf("To Entry contents: %s\n", entry_text));

    GwTime global_time_offset = gw_dump_file_get_global_time_offset(GLOBALS->dump_file);
    GwTimeDimension time_dimension = gw_dump_file_get_time_dimension(GLOBALS->dump_file);
    GwTimeRange *time_range = gw_dump_file_get_time_range(GLOBALS->dump_file);

    newhi = unformat_time(entry_text, time_dimension) - global_time_offset;

    /* null string makes max time */
    if (newhi > gw_time_range_get_end(time_range) || strlen(entry_text) == 0) {
        newhi = gw_time_range_get_end(time_range);
    }

    if (newhi > (GLOBALS->tims.first)) {
        gtk_widget_remove_css_class(entry, "error");
        GLOBALS->tims.last = newhi;
        reformat_time(tostr, GLOBALS->tims.last + global_time_offset, time_dimension);
        gtk_editable_set_text(GTK_EDITABLE(entry), tostr);
        time_update();
    } else {
        gtk_widget_add_css_class(entry, "error");
        reformat_time(tostr, GLOBALS->tims.last + global_time_offset, time_dimension);
        gtk_editable_set_text(GTK_EDITABLE(entry), tostr);
        status_text("End time must be later than start time.\n");
    }
}

typedef struct
{
    GtkWidget *dialog;
    GtkWidget *from_entry;
    GtkWidget *to_entry;
} TimeDialog;

static void time_dialog_cancel(GtkButton *button, TimeDialog *dialog)
{
    (void)button;

    gtk_window_destroy(GTK_WINDOW(dialog->dialog));
}

static void time_dialog_accept(GtkButton *button, TimeDialog *dialog)
{
    (void)button;

    /* Apply before the entries are destroyed with the dialog. */
    from_entry_callback(NULL, dialog->from_entry);
    to_entry_callback(NULL, dialog->to_entry);

    gtk_window_destroy(GTK_WINDOW(dialog->dialog));
}

static gboolean time_dialog_close_shortcut(GtkWidget *widget, GVariant *args, gpointer user_data)
{
    (void)args;
    (void)user_data;

    gtk_window_destroy(GTK_WINDOW(widget));

    return TRUE;
}

static TimeDialog *build_time_dialog(void)
{
    GwTime global_time_offset = 0;
    GwTimeDimension time_dimension = GW_TIME_DIMENSION_BASE;
    GwTimeRange *time_range = NULL;

    if (GLOBALS->dump_file != NULL) {
        global_time_offset = gw_dump_file_get_global_time_offset(GLOBALS->dump_file);
        time_dimension = gw_dump_file_get_time_dimension(GLOBALS->dump_file);
        time_range = gw_dump_file_get_time_range(GLOBALS->dump_file);
    }

    GtkWidget *dialog = adw_window_new();
    gtk_window_set_title(GTK_WINDOW(dialog), "Time Settings");
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog), TRUE);
    if (GLOBALS->mainwindow != NULL) {
        gtk_window_set_transient_for(GTK_WINDOW(dialog), GTK_WINDOW(GLOBALS->mainwindow));
    }

    AdwHeaderBar *header_bar = ADW_HEADER_BAR(adw_header_bar_new());
    adw_header_bar_set_show_start_title_buttons(header_bar, FALSE);
    adw_header_bar_set_show_end_title_buttons(header_bar, FALSE);

    GtkWidget *cancel_button = gtk_button_new_with_label("Cancel");
    GtkWidget *ok_button = gtk_button_new_with_label("OK");
    gtk_widget_add_css_class(ok_button, "suggested-action");
    gtk_widget_set_receives_default(ok_button, TRUE);

    adw_header_bar_pack_start(header_bar, cancel_button);
    adw_header_bar_pack_end(header_bar, ok_button);

    GtkWidget *heading = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(heading), "<b>Time Range</b>");
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0);
    gtk_widget_set_margin_bottom(heading, 6);

    GtkWidget *from_label = gtk_label_new_with_mnemonic("_From:");
    gtk_label_set_xalign(GTK_LABEL(from_label), 0.0);
    GtkWidget *from_entry = X_gtk_entry_new_with_max_length(40);
    gtk_widget_set_hexpand(from_entry, TRUE);
    gtk_entry_set_activates_default(GTK_ENTRY(from_entry), TRUE);
    gtk_label_set_mnemonic_widget(GTK_LABEL(from_label), from_entry);
    gtk_accessible_update_property(GTK_ACCESSIBLE(from_entry),
                                   GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   "From time",
                                   -1);

    GtkWidget *to_label = gtk_label_new_with_mnemonic("_To:");
    gtk_label_set_xalign(GTK_LABEL(to_label), 0.0);
    GtkWidget *to_entry = X_gtk_entry_new_with_max_length(40);
    gtk_widget_set_hexpand(to_entry, TRUE);
    gtk_entry_set_activates_default(GTK_ENTRY(to_entry), TRUE);
    gtk_label_set_mnemonic_widget(GTK_LABEL(to_label), to_entry);
    gtk_accessible_update_property(GTK_ACCESSIBLE(to_entry),
                                   GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   "To time",
                                   -1);

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_widget_set_margin_top(grid, 12);
    gtk_widget_set_margin_bottom(grid, 12);
    gtk_widget_set_margin_start(grid, 12);
    gtk_widget_set_margin_end(grid, 12);

    gtk_grid_attach(GTK_GRID(grid), heading, 0, 0, 2, 1);
    gtk_grid_attach(GTK_GRID(grid), from_label, 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), from_entry, 1, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), to_label, 0, 2, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), to_entry, 1, 2, 1, 1);

    GtkWidget *toolbar_view = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar_view), GTK_WIDGET(header_bar));
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar_view), grid);
    adw_window_set_content(ADW_WINDOW(dialog), toolbar_view);
    gtk_window_set_default_widget(GTK_WINDOW(dialog), ok_button);

    char fromstr[32];
    char tostr[32];
    if (time_range != NULL) {
        reformat_time(fromstr, GLOBALS->tims.first + global_time_offset, time_dimension);
        reformat_time(tostr, GLOBALS->tims.last + global_time_offset, time_dimension);
    } else {
        strcpy(fromstr, "-");
        strcpy(tostr, "-");
    }
    gtk_editable_set_text(GTK_EDITABLE(from_entry), fromstr);
    gtk_editable_set_text(GTK_EDITABLE(to_entry), tostr);

    TimeDialog *result = g_new0(TimeDialog, 1);
    result->dialog = dialog;
    result->from_entry = from_entry;
    result->to_entry = to_entry;

    g_object_set_data_full(G_OBJECT(dialog), "time-dialog", result, g_free);

    g_signal_connect(cancel_button, "clicked", G_CALLBACK(time_dialog_cancel), result);
    g_signal_connect(ok_button, "clicked", G_CALLBACK(time_dialog_accept), result);

    GtkShortcut *escape =
        gtk_shortcut_new(gtk_keyval_trigger_new(GDK_KEY_Escape, GDK_NO_MODIFIER_MASK),
                         gtk_callback_action_new(time_dialog_close_shortcut, NULL, NULL));
    GtkEventController *shortcuts = gtk_shortcut_controller_new();
    gtk_shortcut_controller_add_shortcut(GTK_SHORTCUT_CONTROLLER(shortcuts), escape);
    gtk_widget_add_controller(dialog, shortcuts);

    return result;
}

void show_time_dialog(void)
{
    TimeDialog *dialog = build_time_dialog();

    gtk_window_present(GTK_WINDOW(dialog->dialog));
}
