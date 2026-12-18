/*
 * Copyright (c) Tony Bybell 1999.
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
#include "analyzer.h"
#include "symbol.h"
#include "debug.h"

typedef struct
{
    const char *label;
    uint64_t value;
} LabeledUint64;

typedef struct
{
    const char *label;
    int64_t value;
} LabeledInt64;

static const LabeledUint64 ATTRIBUTES[] = {{"Right Justify", TR_RJUSTIFY},
                                           {"Invert", TR_INVERT},
                                           {"Reverse", TR_REVERSE},
                                           {"Exclude", TR_EXCLUDE},
                                           {"Popcnt", TR_POPCNT},
                                           {"Find First One", TR_FFO},
                                           {}};

static const LabeledUint64 BASES[] = {{"Hex", TR_HEX},
                                      {"Decimal", TR_DEC},
                                      {"Signed Decimal", TR_SIGNED},
                                      {"Binary", TR_BIN},
                                      {"Octal", TR_OCT},
                                      {"ASCII", TR_ASCII},
                                      {"Real", TR_REAL},
                                      {"Time", TR_TIME | TR_DEC},
                                      {"Enum", TR_ENUM | TR_BIN},
                                      {}};

/*
 * t_color uses 0 for the theme colour and 1..GW_NUM_RAINBOW_COLORS for the
 * rainbow palette (see gw-wave-view-traces.c).  Keep the combo box values in
 * that same unit so selecting a colour does not shift the trace by one entry.
 */
static const LabeledInt64 COLORS[] = {{"Normal", 0},
                                      {"Red", GW_RAINBOW_COLOR_RED + 1},
                                      {"Orange", GW_RAINBOW_COLOR_ORANGE + 1},
                                      {"Yellow", GW_RAINBOW_COLOR_YELLOW + 1},
                                      {"Green", GW_RAINBOW_COLOR_GREEN + 1},
                                      {"Blue", GW_RAINBOW_COLOR_BLUE + 1},
                                      {"Indigo", GW_RAINBOW_COLOR_INDIGO + 1},
                                      {"Violet", GW_RAINBOW_COLOR_VIOLET + 1},
                                      {}};

static const LabeledUint64 ANALOG_FORMATS[] = {
    {"Off", 0},
    {"Step", TR_ANALOG_STEP},
    {"Interpolated", TR_ANALOG_INTERPOLATED},
    {"Interpolated Annotated", TR_ANALOG_INTERPOLATED | TR_ANALOG_STEP},
    {}};

static const LabeledUint64 ANALOG_RESIZING[] = {{"Screen Data", 0},
                                                {"All Data", TR_ANALOG_FULLSCALE},
                                                {}};

typedef struct
{
    GtkWidget *window;
    GtkWidget *base_dropdown;
    GtkWidget *color_dropdown;
    GtkWidget *analog_format_dropdown;
    GtkWidget *analog_resizing_dropdown;
    GPtrArray *attribute_toggles;
    GwTrace *trace;
    GCallback func;
    TraceFlagsType old_flags;
    unsigned int old_color;
} ShowChangeData;

/*
 * GTK4 note: GtkComboBox and GtkListStore are deprecated.  GtkDropDown with a
 * GtkStringList model is the native replacement and gives us keyboard/touch
 * handling without a GtkCellRenderer.
 */
static GtkWidget *flags_dropdown_new(const LabeledUint64 *flags, uint64_t active)
{
    GtkStringList *model = gtk_string_list_new(NULL);
    GtkWidget *dropdown;
    const LabeledUint64 *flag;
    guint active_index = 0;
    guint i = 0;
    gboolean found = FALSE;

    for (flag = flags; flag->label; flag++, i++) {
        gtk_string_list_append(model, flag->label);
        if (!found && flag->value == active) {
            active_index = i;
            found = TRUE;
        }
    }

    /* gtk_drop_down_new() takes ownership of the model. */
    dropdown = gtk_drop_down_new(G_LIST_MODEL(model), NULL);

    if (i > 0) {
        gtk_drop_down_set_selected(GTK_DROP_DOWN(dropdown), active_index);
    }

    return dropdown;
}

static GtkWidget *color_dropdown_new(unsigned int active)
{
    GtkStringList *model = gtk_string_list_new(NULL);
    GtkWidget *dropdown;
    const LabeledInt64 *color;
    guint active_index = 0;
    guint i = 0;
    gboolean found = FALSE;

    for (color = COLORS; color->label; color++, i++) {
        gtk_string_list_append(model, color->label);
        if (!found && (int64_t)active == color->value) {
            active_index = i;
            found = TRUE;
        }
    }

    /* gtk_drop_down_new() takes ownership of the model. */
    dropdown = gtk_drop_down_new(G_LIST_MODEL(model), NULL);

    if (i > 0) {
        gtk_drop_down_set_selected(GTK_DROP_DOWN(dropdown), active_index);
    }

    return dropdown;
}

static void add_header(GtkWidget *grid, const gchar *text, int row)
{
    gchar *markup = g_markup_printf_escaped("<b>%s</b>", text);
    GtkWidget *label = gtk_label_new(NULL);

    gtk_label_set_markup(GTK_LABEL(label), markup);
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_widget_set_hexpand(label, TRUE);
    gtk_widget_set_margin_top(label, 6);
    gtk_grid_attach(GTK_GRID(grid), label, 0, row, 2, 1);

    g_free(markup);
}

static void add_labeled_widget(GtkWidget *grid,
                               const gchar *text,
                               GtkWidget *widget,
                               int row)
{
    GtkWidget *label = gtk_label_new(text);

    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_widget_set_hexpand(label, TRUE);
    gtk_widget_set_hexpand(widget, TRUE);

    gtk_grid_attach(GTK_GRID(grid), label, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), widget, 1, row, 1, 1);
}

static void showchange_free(gpointer data)
{
    ShowChangeData *sc = data;

    if (sc == NULL) {
        return;
    }

    if (sc->attribute_toggles != NULL) {
        g_ptr_array_unref(sc->attribute_toggles);
    }

    g_free(sc);
}

static void showchange_cancel(GtkButton *button, gpointer user_data)
{
    ShowChangeData *sc = user_data;

    (void)button;
    gtk_window_destroy(GTK_WINDOW(sc->window));
}

static uint64_t selected_flags_value(GtkWidget *dropdown, const LabeledUint64 *flags)
{
    guint selected = gtk_drop_down_get_selected(GTK_DROP_DOWN(dropdown));
    const LabeledUint64 *flag;

    if (selected == GTK_INVALID_LIST_POSITION) {
        return 0;
    }

    flag = flags;
    while (flag->label && selected > 0) {
        flag++;
        selected--;
    }

    return flag->label ? flag->value : 0;
}

static int64_t selected_color_value(GtkWidget *dropdown)
{
    guint selected = gtk_drop_down_get_selected(GTK_DROP_DOWN(dropdown));

    if (selected == GTK_INVALID_LIST_POSITION) {
        return 0;
    }

    return COLORS[selected].value;
}

static void showchange_ok(GtkButton *button, gpointer user_data)
{
    ShowChangeData *sc = user_data;
    GwTrace *t = sc->trace;
    TraceFlagsType new_flags = sc->old_flags;
    unsigned int new_color = sc->old_color;
    guint i;

    (void)button;

    new_flags = (new_flags & ~TR_NUMMASK) |
                (TraceFlagsType)selected_flags_value(sc->base_dropdown, BASES);

    new_color = (unsigned int)selected_color_value(sc->color_dropdown);

    new_flags = (new_flags & ~TR_ANALOGMASK) |
                (TraceFlagsType)selected_flags_value(sc->analog_format_dropdown,
                                                     ANALOG_FORMATS);

    new_flags = (new_flags & ~TR_ANALOG_FULLSCALE) |
                (TraceFlagsType)selected_flags_value(sc->analog_resizing_dropdown,
                                                     ANALOG_RESIZING);

    for (i = 0; ATTRIBUTES[i].label; i++) {
        GtkWidget *check_button = g_ptr_array_index(sc->attribute_toggles, i);

        if (gtk_check_button_get_active(GTK_CHECK_BUTTON(check_button))) {
            new_flags |= ATTRIBUTES[i].value;
        } else {
            new_flags &= ~ATTRIBUTES[i].value;
        }
    }

    if (t->flags != new_flags || t->t_color != new_color) {
        t->flags = new_flags;
        t->t_color = new_color;
        t->minmax_valid = 0; /* force analog traces to regenerate if necessary */

        if (sc->func != NULL) {
            ((void (*)(void))sc->func)();
        }
    }

    gtk_window_destroy(GTK_WINDOW(sc->window));
}

static gboolean showchange_key_pressed(GtkEventControllerKey *controller,
                                       guint keyval,
                                       guint keycode,
                                       GdkModifierType state,
                                       gpointer data)
{
    (void)controller;
    (void)keycode;
    (void)state;

    if (keyval == GDK_KEY_Escape) {
        showchange_cancel(NULL, data);
        return GDK_EVENT_STOP;
    }

    return GDK_EVENT_PROPAGATE;
}

void showchange(const char *title, GwTrace *t, GCallback func)
{
    ShowChangeData *sc = g_new0(ShowChangeData, 1);
    GtkWidget *window;
    GtkWidget *vbox;
    GtkWidget *grid;
    GtkWidget *actions;
    GtkWidget *button;
    int row = 0;
    const LabeledUint64 *attribute;

    sc->trace = t;
    sc->func = func;
    sc->old_flags = t->flags;
    sc->old_color = t->t_color;
    sc->attribute_toggles =
        g_ptr_array_new_with_free_func((GDestroyNotify)g_object_unref);

    window = adw_window_new();
    sc->window = window;

    gtk_window_set_title(GTK_WINDOW(window),
                         (title != NULL) ? title : "Trace Properties");
    gtk_window_set_resizable(GTK_WINDOW(window), FALSE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);

    if (GLOBALS->mainwindow != NULL) {
        gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(GLOBALS->mainwindow));
        gtk_window_set_modal(GTK_WINDOW(window), TRUE);
    }

    GtkEventController *key = gtk_event_controller_key_new();
    g_signal_connect(key, "key-pressed", G_CALLBACK(showchange_key_pressed), sc);
    gtk_widget_add_controller(window, key);

    g_object_set_data_full(G_OBJECT(window), "showchange-data", sc, showchange_free);

    GtkWidget *toolbar_view = adw_toolbar_view_new();
    GtkWidget *header = adw_header_bar_new();
    adw_header_bar_set_show_end_title_buttons(ADW_HEADER_BAR(header), FALSE);
    adw_header_bar_set_show_start_title_buttons(ADW_HEADER_BAR(header), FALSE);

    button = gtk_button_new_with_label("Cancel");
    gtkwave_signal_connect(button, "clicked", G_CALLBACK(showchange_cancel), sc);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), button);

    button = gtk_button_new_with_label("OK");
    gtk_widget_add_css_class(button, "suggested-action");
    gtkwave_signal_connect(button, "clicked", G_CALLBACK(showchange_ok), sc);
    gtk_window_set_default_widget(GTK_WINDOW(window), button);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), button);

    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar_view), header);

    vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(vbox, 12);
    gtk_widget_set_margin_bottom(vbox, 16);
    gtk_widget_set_margin_start(vbox, 16);
    gtk_widget_set_margin_end(vbox, 16);

    grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);

    sc->base_dropdown = flags_dropdown_new(BASES, sc->old_flags & TR_NUMMASK);
    add_labeled_widget(grid, "Base", sc->base_dropdown, row++);

    sc->color_dropdown = color_dropdown_new(sc->old_color);
    add_labeled_widget(grid, "Color", sc->color_dropdown, row++);

    add_header(grid, "Analog", row++);

    sc->analog_format_dropdown =
        flags_dropdown_new(ANALOG_FORMATS, sc->old_flags & TR_ANALOGMASK);
    add_labeled_widget(grid, "Format", sc->analog_format_dropdown, row++);

    sc->analog_resizing_dropdown =
        flags_dropdown_new(ANALOG_RESIZING, sc->old_flags & TR_ANALOG_FULLSCALE);
    add_labeled_widget(grid, "Resizing", sc->analog_resizing_dropdown, row++);

    add_header(grid, "Attributes", row++);

    for (attribute = ATTRIBUTES; attribute->label; attribute++) {
        GtkWidget *check_button = gtk_check_button_new_with_label(attribute->label);
        gboolean active = (sc->old_flags & attribute->value) != 0;

        gtk_widget_set_hexpand(check_button, TRUE);
        gtk_widget_set_margin_start(check_button, 12);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(check_button), active);
        gtk_grid_attach(GTK_GRID(grid), check_button, 0, row++, 2, 1);

        g_ptr_array_add(sc->attribute_toggles, g_object_ref_sink(check_button));
    }

    gtk_box_append(GTK_BOX(vbox), grid);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar_view), vbox);
    adw_window_set_content(ADW_WINDOW(window), toolbar_view);
    (void)actions;

    gtk_window_present(GTK_WINDOW(window));
}
