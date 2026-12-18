/*
 * Copyright (c) Tony Bybell 1999-2012.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "globals.h"

#ifndef __MFMAIN_H__
#define __MFMAIN_H__

#include "busy.h"

/*
 * GTK4/libadwaita shell notes
 *
 * GLOBALS->mainwindow is an AdwApplicationWindow (still a GtkWidget and a
 * GtkWindow for every existing caller).  The window content is an
 * AdwToolbarView with an AdwHeaderBar, the GTK4 menu widget and the legacy
 * icon strip.  GLOBALS->notebook remains a real GtkNotebook: GTK4 keeps
 * GtkNotebook, so the context-tab machinery in menu.c/globals.c is unchanged.
 */

#define HAVE_PANED_PACK /* undefine this if you have an older GTK */

struct logfile_chain
{
    struct logfile_chain *next;
    char *name;
};

int main_2(int opt_vcd, int argc, char *argv[]);

GtkWidget *create_text(void);
GtkWidget *create_entry_box(void);
GtkWidget *create_wavewindow(void);
GtkWidget *create_signalwindow(void);

void wave_gtk_window_set_title(GtkWindow *window, const gchar *title, int typ, int pct);
void wave_show_toast(const char *message);
void wave_show_shortcuts_window(void);

/* Get/set the current size of the window.  */
extern void get_window_size(int *x, int *y);
extern void set_window_size(int x, int y);

/* Get/set the x/y pos of the window */
void get_window_xypos(int *root_x, int *root_y);
void set_window_xypos(int root_x, int root_y);

/* stems helper activation */
int stems_are_active(void);
void activate_stems_reader(char *stems_name);
void kill_stems_browser(void);
void kill_stems_browser_single(void *G);

/* prototype only used in main.c */
void menu_reload_waveform_marshal(GtkWidget *widget, gpointer data);

/* function for spawning vcd conversions */
void optimize_vcd_file(void);

enum FileType
{
    MISSING_FILE,
    GHW_FILE,
    VCD_RECODER_FILE,
#ifdef EXTLOAD_SUFFIX
    EXTLOAD_FILE,
#endif
    FST_FILE,
    DUMPLESS_FILE
};

#endif
