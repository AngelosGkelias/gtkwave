#include "gw-time-label.h"

struct _GwTimeLabel
{
    GtkBox parent_instance;

    GtkWidget *label;
};

G_DEFINE_TYPE(GwTimeLabel, gw_time_label, GTK_TYPE_BOX)

enum
{
    PROP_0,
    PROP_TEXT,
    PROP_XALIGN,
    PROP_WIDTH_CHARS,
    PROP_ELLIPSIZE,
    N_PROPERTIES,
};

static GParamSpec *properties[N_PROPERTIES];

void gw_time_label_set_text(GwTimeLabel *self, const gchar *text)
{
    g_return_if_fail(GW_IS_TIME_LABEL(self));

    gtk_label_set_text(GTK_LABEL(self->label), text != NULL ? text : "");
}

const gchar *gw_time_label_get_text(GwTimeLabel *self)
{
    g_return_val_if_fail(GW_IS_TIME_LABEL(self), NULL);

    return gtk_label_get_text(GTK_LABEL(self->label));
}

static void gw_time_label_set_property(GObject *object,
                                       guint property_id,
                                       const GValue *value,
                                       GParamSpec *pspec)
{
    GwTimeLabel *self = GW_TIME_LABEL(object);

    switch (property_id) {
        case PROP_TEXT:
            gw_time_label_set_text(self, g_value_get_string(value));
            break;

        case PROP_XALIGN:
            gtk_label_set_xalign(GTK_LABEL(self->label), g_value_get_float(value));
            break;

        case PROP_WIDTH_CHARS:
            gtk_label_set_width_chars(GTK_LABEL(self->label), g_value_get_int(value));
            break;

        case PROP_ELLIPSIZE:
            gtk_label_set_ellipsize(GTK_LABEL(self->label), g_value_get_enum(value));
            break;

        default:
            G_OBJECT_WARN_INVALID_PROPERTY_ID(object, property_id, pspec);
            break;
    }
}

static void gw_time_label_get_property(GObject *object,
                                       guint property_id,
                                       GValue *value,
                                       GParamSpec *pspec)
{
    GwTimeLabel *self = GW_TIME_LABEL(object);

    switch (property_id) {
        case PROP_TEXT:
            g_value_set_string(value, gw_time_label_get_text(self));
            break;

        case PROP_XALIGN:
            g_value_set_float(value, gtk_label_get_xalign(GTK_LABEL(self->label)));
            break;

        case PROP_WIDTH_CHARS:
            g_value_set_int(value, gtk_label_get_width_chars(GTK_LABEL(self->label)));
            break;

        case PROP_ELLIPSIZE:
            g_value_set_enum(value, gtk_label_get_ellipsize(GTK_LABEL(self->label)));
            break;

        default:
            G_OBJECT_WARN_INVALID_PROPERTY_ID(object, property_id, pspec);
            break;
    }
}

static void gw_time_label_measure(GtkWidget *widget,
                                  GtkOrientation orientation,
                                  int for_size,
                                  int *minimum,
                                  int *natural,
                                  int *minimum_baseline,
                                  int *natural_baseline)
{
    GTK_WIDGET_CLASS(gw_time_label_parent_class)
        ->measure(widget,
                  orientation,
                  for_size,
                  minimum,
                  natural,
                  minimum_baseline,
                  natural_baseline);

    /* Keep the time readout from jumping around as the value changes. */
    if (orientation == GTK_ORIENTATION_HORIZONTAL) {
        *minimum = MAX(*minimum, 50);
        *natural = MAX(*natural, *minimum);
    }
}

static void gw_time_label_class_init(GwTimeLabelClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS(klass);
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);

    object_class->set_property = gw_time_label_set_property;
    object_class->get_property = gw_time_label_get_property;

    properties[PROP_TEXT] = g_param_spec_string("text",
                                                "Text",
                                                "The displayed time",
                                                NULL,
                                                G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_XALIGN] = g_param_spec_float("xalign",
                                                 "X align",
                                                 "The horizontal alignment of the text",
                                                 0.0,
                                                 1.0,
                                                 1.0,
                                                 G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_WIDTH_CHARS] = g_param_spec_int("width-chars",
                                                    "Width in characters",
                                                    "The natural width of the label in characters",
                                                    -1,
                                                    G_MAXINT,
                                                    -1,
                                                    G_PARAM_READWRITE |
                                                        G_PARAM_STATIC_STRINGS);

    properties[PROP_ELLIPSIZE] = g_param_spec_enum("ellipsize",
                                                    "Ellipsize",
                                                    "The ellipsization mode of the text",
                                                    PANGO_TYPE_ELLIPSIZE_MODE,
                                                    PANGO_ELLIPSIZE_END,
                                                    G_PARAM_READWRITE |
                                                        G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES, properties);

    widget_class->measure = gw_time_label_measure;
}

static void gw_time_label_init(GwTimeLabel *self)
{
    gtk_orientable_set_orientation(GTK_ORIENTABLE(self), GTK_ORIENTATION_HORIZONTAL);

    self->label = gtk_label_new(NULL);
    gtk_widget_add_css_class(self->label, "value");
    gtk_label_set_xalign(GTK_LABEL(self->label), 1.0);
    gtk_label_set_ellipsize(GTK_LABEL(self->label), PANGO_ELLIPSIZE_END);
    gtk_label_set_width_chars(GTK_LABEL(self->label), 17);
    gtk_widget_set_hexpand(self->label, TRUE);
    gtk_widget_set_valign(self->label, GTK_ALIGN_BASELINE_FILL);

    gtk_box_append(GTK_BOX(self), self->label);
}
