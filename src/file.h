/*
 * Copyright (c) Tony Bybell 2010-2013
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#ifndef WAVE_FILESEL_H
#define WAVE_FILESEL_H

/*
 * GTK4/libadwaita file requester.
 *
 * The dialog is native and asynchronous: this function returns before the
 * user has made a choice, and ok_func/notok_func are invoked (with the
 * historical void signature) from the GtkFileDialog async callback.  Callers
 * must therefore keep *filesel_path valid until then (all current callers use
 * fields in struct Global) and must not assume the selection is available on
 * return.
 *
 * Exception: when called before the application main loop is running (for
 * example "-n" during command line parsing), a private GMainLoop is run until
 * the chooser completes so that the historical synchronous contract holds.
 *
 * GLOBALS->filesel_ok is set before ok_func is invoked; on cancel it remains 0.
 *
 * Integration note: struct Global::pFileChoose is a GtkFileDialog * owned by
 * this module while the request is outstanding.  Code outside file.c only uses
 * it as the DnD "a chooser is open" flag, so it must not be dereferenced or
 * destroyed elsewhere.
 */
void fileselbox(const char *title, char **filesel_path, GCallback ok_func, GCallback notok_func, const char *pattn, int is_writemode);

#endif
