/*
 * Copyright (c) Tony Bybell 2010
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#ifndef WAVE_ENTRY_H
#define WAVE_ENTRY_H

/*
 * GTK4/libadwaita entry requester.
 *
 * Implemented with AdwMessageDialog and adw_message_dialog_choose(), so func()
 * is invoked asynchronously after the dialog closes.  On OK the entered text
 * is stored in GLOBALS->entrybox_text (NULL for empty input) before func()
 * runs; on cancel func() is not called.  Script mode (wave_script_args) remains
 * synchronous and calls func() immediately.
 *
 * Callers must not depend on entrybox() returning before func() has run.
 */
void entrybox(const char *title, int width, const char *dflt_text, const char *comment, int maxch, GCallback func);

#endif
