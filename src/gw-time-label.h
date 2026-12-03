#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

/* GtkLabel is final in GTK 4.24, so this is a small container that keeps the
 * fixed-width, ellipsizing time readout used by GwTimeDisplay. */
#define GW_TYPE_TIME_LABEL (gw_time_label_get_type())
G_DECLARE_FINAL_TYPE(GwTimeLabel, gw_time_label, GW, TIME_LABEL, GtkBox)

void gw_time_label_set_text(GwTimeLabel *self, const gchar *text);
const gchar *gw_time_label_get_text(GwTimeLabel *self);

G_END_DECLS
