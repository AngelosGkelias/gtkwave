/*
 * Copyright (c) Tony Bybell 2018.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include <config.h>
#include "globals.h"
#include "gtk23compat.h"

#if GTK_CHECK_VERSION(3, 0, 0)

#if GTK_CHECK_VERSION(4, 0, 0)
gboolean XXX_gdk_surface_get_device_position(
    GdkSurface *surface, gint *x, gint *y, GdkModifierType *mask)
{
    gdouble dx = 0.0, dy = 0.0;
    gboolean rc;

    g_return_val_if_fail(GDK_IS_SURFACE(surface), FALSE);

    rc = gdk_surface_get_device_position(
        surface,
        gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())),
        &dx,
        &dy,
        mask);

    if (x)
        *x = (gint)dx;
    if (y)
        *y = (gint)dy;

    return (rc);
}

void XXX_gtk_widget_destroy(GtkWidget *widget)
{
    if (!widget)
        return;

    if (GTK_IS_WINDOW(widget)) {
        gtk_window_destroy(GTK_WINDOW(widget));
    } else {
        gtk_widget_unparent(widget);
    }
}

void XXX_gtk_container_remove(GtkWidget *container, GtkWidget *child)
{
    if (!container || !child)
        return;

    if (GTK_IS_EXPANDER(container)) {
        if (gtk_expander_get_child(GTK_EXPANDER(container)) == child)
            gtk_expander_set_child(GTK_EXPANDER(container), NULL);
    } else if (GTK_IS_BOX(container)) {
        gtk_box_remove(GTK_BOX(container), child);
    } else if (GTK_IS_WINDOW(container)) {
        if (gtk_window_get_child(GTK_WINDOW(container)) == child)
            gtk_window_set_child(GTK_WINDOW(container), NULL);
    } else {
        gtk_widget_unparent(child);
    }
}

void XXX_gtk_container_add(GtkWidget *container, GtkWidget *child)
{
    g_return_if_fail(GTK_IS_WIDGET(container));
    g_return_if_fail(GTK_IS_WIDGET(child));

    if (GTK_IS_EXPANDER(container)) {
        gtk_expander_set_child(GTK_EXPANDER(container), child);
    } else if (GTK_IS_BOX(container)) {
        gtk_box_append(GTK_BOX(container), child);
    } else if (GTK_IS_WINDOW(container)) {
        gtk_window_set_child(GTK_WINDOW(container), child);
    } else {
        g_warning("XXX_gtk_container_add(): unsupported container type %s",
                  G_OBJECT_TYPE_NAME(container));
    }
}
#else
#ifdef WAVE_ALLOW_GTK3_CAIRO_CREATE_FIX
cairo_t *XXX_gdk_cairo_create(GdkWindow *window, GdkDrawingContext **gdc)
{
    cairo_region_t *region = gdk_window_get_visible_region(window);
    GdkDrawingContext *context = gdk_window_begin_draw_frame(window, region);
    *gdc = context;
    cairo_region_destroy(region);

    cairo_t *cr = gdk_drawing_context_get_cairo_context(context);

    return (cr);
}
#endif
#endif

#ifdef WAVE_ALLOW_GTK3_SEAT_VS_POINTER_GRAB_UNGRAB
void XXX_gdk_pointer_ungrab(guint32 time_)
{
    (void)time_;

#if GTK_CHECK_VERSION(4, 0, 0)
    /* GTK4 removed the global pointer/seat grab API.  There is no grab to
     * release, so this is intentionally a no-op. */
#else
    GdkDisplay *display = gdk_display_get_default();
    GdkSeat *seat = gdk_display_get_default_seat(display);
    gdk_seat_ungrab(seat);
#endif
}
#endif

#endif
