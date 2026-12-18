/*
 * Copyright (c) Tony Bybell 2006-2016.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "globals.h"
#include <config.h>
#include <gw-mouseover.h>

/*
 * GTK4 note: the mouse-over used to be an override-redirect GTK_WINDOW_POPUP
 * whose position was calculated from the GdkWindow origin and moved with
 * gtk_window_move().  GTK4 removed both gdk_window_get_origin() and
 * gtk_window_move(), and Wayland does not allow clients to position top-level
 * windows at all.  GwMouseover is now a GtkPopover anchored to the widget that
 * the pointer is over; the toolkit handles placement and flipping at monitor
 * edges, which also keeps the overlay from being clipped at the bottom of the
 * waveform or signal area.
 */

/* The mouse-over timer polls every 100 ms even while the pointer is still.
 * Only move the popover when the anchor or the pointer position actually
 * changes; re-setting the same pointing rectangle on every tick needlessly
 * repositions the native popover surface and can cause visible churn. */
static GtkWidget *mouseover_placed_anchor = NULL;
static gint mouseover_placed_x = G_MININT;
static gint mouseover_placed_y = G_MININT;

static void mouseover_hide(void)
{
    GtkWidget *widget = GLOBALS->mouseover_mouseover_c_1;

    mouseover_placed_anchor = NULL;
    mouseover_placed_x = G_MININT;
    mouseover_placed_y = G_MININT;

    if (widget == NULL) {
        return;
    }

    if (GW_IS_MOUSEOVER(widget) && gtk_widget_get_visible(widget)) {
        gtk_popover_popdown(GTK_POPOVER(widget));
    }
}

void mouseover_destroy(void)
{
    GtkWidget *widget = GLOBALS->mouseover_mouseover_c_1;

    mouseover_placed_anchor = NULL;
    mouseover_placed_x = G_MININT;
    mouseover_placed_y = G_MININT;

    if (widget == NULL) {
        return;
    }

    GLOBALS->mouseover_mouseover_c_1 = NULL;

    if (GW_IS_MOUSEOVER(widget)) {
        gtk_popover_popdown(GTK_POPOVER(widget));
    }

    if (gtk_widget_get_parent(widget) != NULL) {
        gtk_widget_unparent(widget);
    } else {
        g_object_unref(widget);
    }
}

static GtkWidget *mouseover_ensure(GtkWidget *anchor)
{
    GtkWidget *widget = GLOBALS->mouseover_mouseover_c_1;

    if (widget == NULL) {
        widget = gw_mouseover_new();
        GLOBALS->mouseover_mouseover_c_1 = widget;
    }

    if (anchor != NULL && gtk_widget_get_parent(widget) != anchor) {
        /* Hold a temporary reference across unparent(): otherwise the last
         * reference can disappear before the popover is re-anchored. */
        g_object_ref(widget);
        if (gtk_widget_get_parent(widget) != NULL) {
            gtk_popover_popdown(GTK_POPOVER(widget));
            gtk_widget_unparent(widget);
        }
        gtk_widget_set_parent(widget, anchor);
        g_object_unref(widget);
    }

    return widget;
}

static void mouseover_place(GtkWidget *widget, GtkWidget *anchor, gint xin, gint yin)
{
    GdkRectangle pointing_to;
    int width;
    int height;

    if (widget == NULL || anchor == NULL) {
        return;
    }

    width = gtk_widget_get_width(anchor);
    height = gtk_widget_get_height(anchor);

    /* Keep the anchor point inside the drawing area.  The popover itself is
     * flipped by GTK when it would extend past the monitor edge. */
    if (width > 0 && xin >= width) {
        xin = width - 1;
    }
    if (height > 0 && yin >= height) {
        yin = height - 1;
    }
    if (xin < 0) {
        xin = 0;
    }
    if (yin < 0) {
        yin = 0;
    }

    if (mouseover_placed_anchor == anchor && mouseover_placed_x == xin &&
        mouseover_placed_y == yin && gtk_widget_get_visible(widget)) {
        return;
    }

    /* Offset the pointing rect slightly around the cursor so flipping at a
     * monitor edge keeps the popover from landing directly under the pointer
     * and triggering leave/enter flicker loops. */
    pointing_to.x = MAX(0, xin - 8);
    pointing_to.y = MAX(0, yin - 8);
    pointing_to.width = 16;
    pointing_to.height = 16;
    gtk_popover_set_pointing_to(GTK_POPOVER(widget), &pointing_to);

    if (!gtk_widget_get_visible(widget)) {
        gtk_popover_popup(GTK_POPOVER(widget));
    }

    mouseover_placed_anchor = anchor;
    mouseover_placed_x = xin;
    mouseover_placed_y = yin;
}

void move_mouseover(GwTrace *t, gint xin, gint yin, GwTime tim)
{
    GtkWidget *widget;

    if (t == NULL || GLOBALS->disable_mouseover || xin <= 0 || yin <= 0 ||
        yin > GLOBALS->waveheight) {
        mouseover_hide();
        return;
    }

    if (GLOBALS->wavearea == NULL) {
        mouseover_hide();
        return;
    }

    widget = mouseover_ensure(GLOBALS->wavearea);
    if (widget == NULL) {
        return;
    }

    gw_mouseover_update(GW_MOUSEOVER(widget), t, tim);
    mouseover_place(widget, GLOBALS->wavearea, xin, yin);
}

void move_mouseover_sigs(GwTrace *t, gint xin, gint yin, GwTime tim)
{
    GtkWidget *anchor = GLOBALS->signalarea ? GLOBALS->signalarea : GLOBALS->signalwindow;
    GtkWidget *widget;

    if (t == NULL || GLOBALS->disable_mouseover) {
        mouseover_hide();
        return;
    }

    if (anchor == NULL) {
        mouseover_hide();
        return;
    }

    widget = mouseover_ensure(anchor);
    if (widget == NULL) {
        return;
    }

    gw_mouseover_update_signal_list(GW_MOUSEOVER(widget), t, tim);
    mouseover_place(widget, anchor, xin, yin);
}
