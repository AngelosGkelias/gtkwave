#pragma once

#include <gtk/gtk.h>
#include <gtkwave.h>

G_BEGIN_DECLS

struct _GwWaveView
{
    GtkDrawingArea parent_instance;

    cairo_surface_t *traces_surface;

    /* Size and scale factor of traces_surface, in device pixels / factor. */
    int surface_width;
    int surface_height;
    gdouble surface_scale;

    gboolean dirty;
};

G_END_DECLS
