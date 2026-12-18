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
#include "pixmaps.h"

/*
 * GTK4 removed gtk_icon_theme_load_icon().  Look the icon up the modern way
 * and decode the resolved icon file into the GdkPixbuf the tree store still
 * expects.  GtkIconPaintable may be backed by a GResource, so read through
 * GFile rather than assuming a filesystem path.
 */
static GdkPixbuf *load_icon(GtkIconTheme *theme, const char *name)
{
    GtkIconPaintable *icon =
        gtk_icon_theme_lookup_icon(theme, name, NULL, 16, 1, GTK_TEXT_DIR_NONE, 0);
    GdkPixbuf *pixbuf = NULL;

    if (icon) {
        GFile *file = gtk_icon_paintable_get_file(icon);
        if (file) {
            GFileInputStream *stream = g_file_read(file, NULL, NULL);
            if (stream) {
                pixbuf = gdk_pixbuf_new_from_stream(G_INPUT_STREAM(stream), NULL, NULL);
                g_object_unref(stream);
            }
            g_object_unref(file);
        }
        g_object_unref(icon);
    }

    return pixbuf;
}

GwHierarchyIcons *gw_hierarchy_icons_new(void)
{
    GwHierarchyIcons *self = g_new0(GwHierarchyIcons, 1);
    GdkDisplay *display = gdk_display_get_default();
    GtkIconTheme *theme =
        display ? gtk_icon_theme_get_for_display(display) : gtk_icon_theme_new();

    gtk_icon_theme_add_resource_path(theme, "/io/github/gtkwave/GTKWave/icons");

    /* Verilog */
    self->module = load_icon(theme, "gtkwave-hierarchy-module");
    self->task = load_icon(theme, "gtkwave-hierarchy-task");
    self->function = load_icon(theme, "gtkwave-hierarchy-function");
    self->begin = load_icon(theme, "gtkwave-hierarchy-begin");
    self->fork = load_icon(theme, "gtkwave-hierarchy-fork");

    /* SV */
    self->interface = load_icon(theme, "gtkwave-hierarchy-interface");
    self->svpackage = load_icon(theme, "gtkwave-hierarchy-svpackage");
    self->program = load_icon(theme, "gtkwave-hierarchy-program");
    self->class = load_icon(theme, "gtkwave-hierarchy-class");

    /* VHDL */
    self->design = load_icon(theme, "gtkwave-hierarchy-design");
    self->block = load_icon(theme, "gtkwave-hierarchy-block");
    self->generateif = load_icon(theme, "gtkwave-hierarchy-generateif");
    self->generatefor = load_icon(theme, "gtkwave-hierarchy-generatefor");
    self->instance = load_icon(theme, "gtkwave-hierarchy-instance");
    self->package = load_icon(theme, "gtkwave-hierarchy-package");

    self->signal = load_icon(theme, "gtkwave-hierarchy-signal");
    self->portin = load_icon(theme, "gtkwave-hierarchy-portin");
    self->portout = load_icon(theme, "gtkwave-hierarchy-portout");
    self->portinout = load_icon(theme, "gtkwave-hierarchy-portinout");
    self->buffer = load_icon(theme, "gtkwave-hierarchy-buffer");
    self->linkage = load_icon(theme, "gtkwave-hierarchy-linkage");

    /* FSDB VHDL (on top of GHW's existing) */
    self->record = load_icon(theme, "gtkwave-hierarchy-record");
    self->generate = load_icon(theme, "gtkwave-hierarchy-generate");

    if (!display) {
        g_object_unref(theme);
    }

    return self;
}

GdkPixbuf *gw_hierarchy_icons_get(GwHierarchyIcons *self, guint tree_kind)
{
    g_return_val_if_fail(self != NULL, NULL);

    // clang-format off
    switch (tree_kind) {
        case GW_TREE_KIND_VCD_ST_MODULE:    return self->module;
        case GW_TREE_KIND_VCD_ST_TASK:      return self->task;
        case GW_TREE_KIND_VCD_ST_FUNCTION:  return self->function;
        case GW_TREE_KIND_VCD_ST_BEGIN:     return self->begin;
        case GW_TREE_KIND_VCD_ST_FORK:      return self->fork;
        case GW_TREE_KIND_VCD_ST_GENERATE:  return self->generatefor; // same as GW_TREE_KIND_VHDL_ST_GENFOR
        case GW_TREE_KIND_VCD_ST_STRUCT:    return self->block;       // same as GW_TREE_KIND_VHDL_ST_BLOCK
        case GW_TREE_KIND_VCD_ST_UNION:     return self->instance;    // same as GW_TREE_KIND_VHDL_ST_INSTANCE
        case GW_TREE_KIND_VCD_ST_CLASS:     return self->class;
        case GW_TREE_KIND_VCD_ST_INTERFACE: return self->interface;
        case GW_TREE_KIND_VCD_ST_PACKAGE:   return self->svpackage;
        case GW_TREE_KIND_VCD_ST_PROGRAM:   return self->program;

        case GW_TREE_KIND_VHDL_ST_DESIGN:   return self->design;
        case GW_TREE_KIND_VHDL_ST_BLOCK:    return self->block;
        case GW_TREE_KIND_VHDL_ST_GENIF:    return self->generateif;
        case GW_TREE_KIND_VHDL_ST_GENFOR:   return self->generatefor;
        case GW_TREE_KIND_VHDL_ST_INSTANCE: return self->instance;
        case GW_TREE_KIND_VHDL_ST_PACKAGE:  return self->package;

        case GW_TREE_KIND_VHDL_ST_SIGNAL:    return self->signal;
        case GW_TREE_KIND_VHDL_ST_PORTIN:    return self->portin;
        case GW_TREE_KIND_VHDL_ST_PORTOUT:   return self->portout;
        case GW_TREE_KIND_VHDL_ST_PORTINOUT: return self->portinout;
        case GW_TREE_KIND_VHDL_ST_BUFFER:    return self->buffer;
        case GW_TREE_KIND_VHDL_ST_LINKAGE:   return self->linkage;

        case GW_TREE_KIND_VHDL_ST_ARCHITECTURE: return self->module; // same as GW_TREE_KIND_VCD_ST_MODULE
        case GW_TREE_KIND_VHDL_ST_FUNCTION:     return self->function; // same as GW_TREE_KIND_VCD_ST_FUNCTION
        case GW_TREE_KIND_VHDL_ST_PROCESS:      return self->task; // same as GW_TREE_KIND_VCD_ST_TASK
        case GW_TREE_KIND_VHDL_ST_PROCEDURE:    return self->class; // same as GW_TREE_KIND_VCD_ST_CLASS
        case GW_TREE_KIND_VHDL_ST_RECORD:       return self->record;
        case GW_TREE_KIND_VHDL_ST_GENERATE:     return self->generate;

        default:
            return NULL;
    }
    // clang-format on
}
