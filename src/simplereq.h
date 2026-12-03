/*
 * Copyright (c) Tony Bybell 2010
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#ifndef WAVE_SIMPLEREQ_H
#define WAVE_SIMPLEREQ_H

/*
 * GTK4/libadwaita message requester (AdwMessageDialog).
 *
 * The response callback is asynchronous: func() is invoked later with
 * (NULL, (gpointer)1) for the OK response and (NULL, NULL) for cancel, close
 * or Escape.  Script mode (wave_script_args) remains synchronous and invokes
 * func() immediately with the OK value.
 *
 * While a requester is visible GLOBALS->window_simplereq_c_9 is non-NULL and
 * further simplereqbox() calls are ignored.
 */
void simplereqbox(const char *title, int width, const char *default_text, const char *oktext, const char *canceltext, GCallback func, int is_alert);

#endif
