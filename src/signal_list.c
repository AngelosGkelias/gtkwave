#include "signal_list.h"
#include "gw-wave-view.h"
#include "globals.h"
#include "menu.h"
#include "signalwindow.h"
#include <adwaita.h>
#include <math.h>

#define SCROLL_AREA_HEIGHT (GLOBALS->fontheight * 2)

#ifdef MAC_INTEGRATION
#define GW_CONTROL_MASK GDK_META_MASK
#else
#define GW_CONTROL_MASK GDK_CONTROL_MASK
#endif

/* GTK4 note: trace drags from the signal search window are provided as
 * G_TYPE_STRING content (in a union with the historic MIME type) so that the
 * GtkDropTarget below can load them.  A provider created only with
 * gdk_content_provider_new_for_bytes() advertises a MIME type but no GType,
 * and GtkDropTarget cannot deserialize that. */

// Variables related to dragging from the signal list
typedef struct
{
    // TRUE if the primary button is pressed but the drag distance threshold hasn't been reached
    gboolean pending;

    // TRUE if the cursor was located over a selected trace when the button was pressed
    gboolean selected;
} Drag;

// Variables related to dropping traces on the signal list
typedef struct
{
    // Index of the drop position highlight or -1 if no drop position is shown
    int highlight_position;

    // Selected action.
    GdkDragAction action;

    // TRUE if the cursor is inside the autoscroll area in the top and bottom of the list
    gboolean in_scroll_area_top;
    gboolean in_scroll_area_bottom;

    // Timer for automatic scrolling
    guint scroll_timeout_source;
} Drop;

/* GTK4 has no drag context accessible from the drop callback that carries the
 * source widget, and signal-list reordering needs to know whether the drag
 * originated here (move) or from the signal search window (copy).  Only one
 * drag can be active at a time in the process, so remember the source. */
static GtkWidget *signal_list_drag_source = NULL;

/* Queue a new frame on the native surface.  queue_draw() only marks damage;
 * after a same-widget drop the drag grab can swallow the frame that would
 * normally present it, so ask the surface to render explicitly. */
static void queue_surface_render(GtkWidget *widget)
{
    GtkNative *native = gtk_widget_get_native(widget);

    if (native != NULL) {
        gdk_surface_queue_render(gtk_native_get_surface(native));
    }
}


// Reset a Drop struct
//
// Returns TRUE if the widget needs to be redrawn.
static gboolean drop_reset(Drop *drop)
{
    drop->in_scroll_area_top = FALSE;
    drop->in_scroll_area_bottom = FALSE;

    if (drop->highlight_position != -1) {
        drop->highlight_position = -1;
        return TRUE;
    } else {
        return FALSE;
    }
}

struct _GwSignalList
{
    GtkDrawingArea parent_instance;

    // TRUE if the rendered content needs to be regenerated
    gboolean dirty;

    // Last allocated size, used to invalidate scroll bounds on resize
    gint last_width;
    gint last_height;

    // Cursor trace or NULL if the cursor isn't active
    GwTrace *cursor;

    Drag drag;
    Drop drop;

    // Scroll adjustments
    GtkAdjustment *hadjustment;
    GtkAdjustment *vadjustment;
};

G_DEFINE_TYPE(GwSignalList, gw_signal_list, GTK_TYPE_DRAWING_AREA)

/* The signal pane uses its own instrument palette.  Unlike the waveform
 * canvas, which has always been dark, the signal list used to be hard-wired to
 * a light background.  That left a glaring white pane next to a black waveform
 * whenever the desktop switched to dark mode.
 *
 * A GwSignalListPalette separates the roles that the historic
 * GwSignalListColors struct overloads.  In particular "white" is both the
 * pane/selected-text colour and cannot be remapped for a dark background
 * without making selected text unreadable.
 *
 * Only stock colours are recoloured.  A colour that the user changed in
 * .gtkwaverc still differs from the built-in default and is copied verbatim,
 * so explicit overrides (including a deliberately monochrome palette) keep
 * working.  The stock defaults are read from a temporary GwColorTheme instead
 * of being duplicated here, so libgtkwave remains the single owner of the
 * default instrument colours. */
typedef struct
{
    GwColor canvas_bg;
    GwColor row_bg;
    GwColor header_bg;
    GwColor row_fg;
    GwColor comment_fg;
    GwColor group_fg;

    GwColor selected_wave_bg;
    GwColor selected_group_bg;
    GwColor selected_comment_bg;
    GwColor selected_shadow_bg;

    /* Candidate foreground colours for selected rows.  These are the user's
     * signal-list white/black, so a custom override is still honoured. */
    GwColor selection_text_light;
    GwColor selection_text_dark;
} GwSignalListPalette;

static GwColor color_from_hex(const char *hex)
{
    GwColor color;

    gw_color_init_from_hex(&color, hex);
    return color;
}

static gboolean color_matches(const GwColor *a, const GwColor *b)
{
    return fabs(a->r - b->r) < 1e-4 && fabs(a->g - b->g) < 1e-4 &&
           fabs(a->b - b->b) < 1e-4 && fabs(a->a - b->a) < 1e-4;
}

static gdouble color_luminance(const GwColor *color)
{
    gdouble channels[3] = {color->r, color->g, color->b};
    gdouble linear[3];
    int i;

    for (i = 0; i < 3; i++) {
        linear[i] = channels[i] <= 0.04045 ? channels[i] / 12.92
                                           : pow((channels[i] + 0.055) / 1.055, 2.4);
    }

    return 0.2126 * linear[0] + 0.7152 * linear[1] + 0.0722 * linear[2];
}

static gdouble contrast_ratio(const GwColor *a, const GwColor *b)
{
    gdouble la = color_luminance(a);
    gdouble lb = color_luminance(b);

    return (MAX(la, lb) + 0.05) / (MIN(la, lb) + 0.05);
}

/* Prefer the user's white or black, whichever is legible on bg.  This keeps
 * selected group/comment/shadowed rows readable without changing the
 * selection fill colour. */
static GwColor pick_text_color(const GwColor *bg,
                               const GwColor *light,
                               const GwColor *dark)
{
    if (contrast_ratio(bg, light) >= contrast_ratio(bg, dark)) {
        return *light;
    }

    return *dark;
}

static const GwSignalListColors *signal_list_default_colors(void)
{
    static GwSignalListColors defaults;
    static gboolean initialized = FALSE;

    if (!initialized) {
        GwColorTheme *theme = gw_color_theme_new();
        GwSignalListColors *colors = NULL;

        if (theme != NULL) {
            colors = gw_color_theme_get_signal_list_colors(theme);
        }
        if (colors != NULL) {
            defaults = *colors;
        } else {
            /* Extremely defensive: keep a usable light palette if the theme
             * could not be constructed. */
            defaults.white = color_from_hex("ffffff");
            defaults.black = color_from_hex("000000");
            defaults.ltgray = color_from_hex("f5f5f5");
            defaults.normal = color_from_hex("e6e6e6");
            defaults.mdgray = color_from_hex("cccccc");
            defaults.dkgray = color_from_hex("aaaaaa");
            defaults.dkblue = color_from_hex("4464ac");
            defaults.brkred = color_from_hex("cc0000");
            defaults.ltblue = color_from_hex("5dbebb");
            defaults.gmstrd = color_from_hex("7d8104");
        }
        if (theme != NULL) {
            g_object_unref(theme);
        }
        initialized = TRUE;
    }

    return &defaults;
}

static void replace_if_default(GwColor *out,
                               const GwColor *value,
                               const GwColor *default_value,
                               const GwColor *replacement)
{
    *out = color_matches(value, default_value) ? *replacement : *value;
}

static void build_signal_list_palette(const GwSignalListColors *colors,
                                      gboolean dark,
                                      gboolean high_contrast,
                                      GwSignalListPalette *palette)
{
    const GwSignalListColors *defaults = signal_list_default_colors();

    palette->canvas_bg = colors->white;
    palette->row_bg = colors->ltgray;
    palette->header_bg = colors->mdgray;
    palette->row_fg = colors->black;
    palette->comment_fg = colors->brkred;
    palette->group_fg = colors->gmstrd;

    palette->selected_wave_bg = colors->dkblue;
    palette->selected_group_bg = colors->gmstrd;
    palette->selected_comment_bg = colors->brkred;
    palette->selected_shadow_bg = colors->ltblue;

    palette->selection_text_light = colors->white;
    palette->selection_text_dark = colors->black;

    if (!dark && !high_contrast) {
        return;
    }

    if (high_contrast && dark) {
        GwColor canvas = color_from_hex("000000");
        GwColor row = color_from_hex("000000");
        GwColor header = color_from_hex("1a1a1a");
        GwColor row_fg = color_from_hex("ffffff");
        GwColor comment = color_from_hex("ff9e9e");
        GwColor group = color_from_hex("ffff80");

        replace_if_default(&palette->canvas_bg, &colors->white, &defaults->white, &canvas);
        replace_if_default(&palette->row_bg, &colors->ltgray, &defaults->ltgray, &row);
        replace_if_default(&palette->header_bg, &colors->mdgray, &defaults->mdgray, &header);
        replace_if_default(&palette->row_fg, &colors->black, &defaults->black, &row_fg);
        replace_if_default(&palette->comment_fg, &colors->brkred, &defaults->brkred, &comment);
        replace_if_default(&palette->group_fg, &colors->gmstrd, &defaults->gmstrd, &group);
    } else if (high_contrast) {
        GwColor canvas = color_from_hex("ffffff");
        GwColor row = color_from_hex("ffffff");
        GwColor header = color_from_hex("cccccc");
        GwColor row_fg = color_from_hex("000000");
        GwColor comment = color_from_hex("a30000");
        GwColor group = color_from_hex("4f5200");

        replace_if_default(&palette->canvas_bg, &colors->white, &defaults->white, &canvas);
        replace_if_default(&palette->row_bg, &colors->ltgray, &defaults->ltgray, &row);
        replace_if_default(&palette->header_bg, &colors->mdgray, &defaults->mdgray, &header);
        replace_if_default(&palette->row_fg, &colors->black, &defaults->black, &row_fg);
        replace_if_default(&palette->comment_fg, &colors->brkred, &defaults->brkred, &comment);
        replace_if_default(&palette->group_fg, &colors->gmstrd, &defaults->gmstrd, &group);
    } else {
        GwColor canvas = color_from_hex("1d1d20");
        GwColor row = color_from_hex("242427");
        GwColor header = color_from_hex("2f2f34");
        GwColor row_fg = color_from_hex("f2f2f2");
        GwColor comment = color_from_hex("ff7b72");
        GwColor group = color_from_hex("d8d97a");

        replace_if_default(&palette->canvas_bg, &colors->white, &defaults->white, &canvas);
        replace_if_default(&palette->row_bg, &colors->ltgray, &defaults->ltgray, &row);
        replace_if_default(&palette->header_bg, &colors->mdgray, &defaults->mdgray, &header);
        replace_if_default(&palette->row_fg, &colors->black, &defaults->black, &row_fg);
        replace_if_default(&palette->comment_fg, &colors->brkred, &defaults->brkred, &comment);
        replace_if_default(&palette->group_fg, &colors->gmstrd, &defaults->gmstrd, &group);
    }
}

// Get the text and background colors for a trace
static void get_trace_colors(GwTrace *t,
                             const GwSignalListPalette *palette,
                             GwColor *bg_color,
                             GwColor *text_color)
{
    if (IsSelected(t)) {
        if (HasWave(t)) {
            *bg_color = IsShadowed(t) ? palette->selected_shadow_bg : palette->selected_wave_bg;
        } else if (IsGroupBegin(t) || IsGroupEnd(t)) {
            *bg_color = palette->selected_group_bg;
        } else {
            *bg_color = palette->selected_comment_bg;
        }

        *text_color = pick_text_color(bg_color,
                                      &palette->selection_text_light,
                                      &palette->selection_text_dark);
    } else {
        *bg_color = palette->row_bg;

        if (HasWave(t)) {
            *text_color = palette->row_fg;
        } else if (IsGroupBegin(t) || IsGroupEnd(t)) {
            *text_color = palette->group_fg;
        } else {
            *text_color = palette->comment_fg;
        }
    }
}

// Return the maximum number of traces that can be displayed
int gw_signal_list_get_num_traces_displayable(GwSignalList *signal_list)
{
    g_return_val_if_fail(GW_IS_SIGNAL_LIST(signal_list), 0);

    int height = gtk_widget_get_height(GTK_WIDGET(signal_list));

    /* minus one for the time trace that is always there */
    return height / GLOBALS->fontheight - 1;
}

// Render one signal row
//
// The signal is always rendered at the origin. The cairo context needs to be
// translated to the correct position before calling this function.
static void render_signal(cairo_t *cr,
                          const GwSignalListPalette *palette,
                          GwTrace *t,
                          int width,
                          int text_dx)
{
    char buf[2048];
    char *subname = NULL;
    GwBitVector *bv = NULL;

    /* seek to real xact trace if present... */
    if (t->flags & (TR_BLANK | TR_ANALOG_BLANK_STRETCH)) {
        GwTrace *tscan = t;
        int bcnt = 0;
        while (tscan && (tscan = GivePrevTrace(tscan))) {
            if (!(tscan->flags & (TR_BLANK | TR_ANALOG_BLANK_STRETCH))) {
                if (tscan->flags & TR_TTRANSLATED) {
                    break; /* found it */
                } else {
                    tscan = NULL;
                }
            } else {
                bcnt++; /* bcnt is number of blank traces */
            }
        }

        if (tscan != NULL && tscan->vector != 0) {
            bv = tscan->n.vec;
            do {
                bv = bv->transaction_chain; /* correlate to blank trace */
            } while (bv && (bcnt--));

            if (bv) {
                subname = bv->bvname;
                if (GLOBALS->hier_max_level) {
                    subname = hier_extract(subname, GLOBALS->hier_max_level);
                }
            }
        }
    }

    buf[0] = 0;
    populateBuffer(t, subname, buf);

    UpdateSigValue(t); /* in case it's stale on nonprop */

    // Center text vertically
    gdouble text_y = GLOBALS->fontheight / 2.0 + GLOBALS->signalfont->ascent / 2.0 -
                     GLOBALS->signalfont->descent / 2.0;

    GwColor bg_color;
    GwColor text_color;
    get_trace_colors(t, palette, &bg_color, &text_color);

    cairo_set_source_rgba(cr, bg_color.r, bg_color.g, bg_color.b, bg_color.a);
    cairo_rectangle(cr, 0, 0, width, GLOBALS->fontheight - 1);
    cairo_fill(cr);

    /* Ensure a subtle 1px row hairline remains visible even in high-contrast
     * themes where canvas_bg equals row_bg. */
    if (gw_color_equal(&palette->canvas_bg, &bg_color)) {
        cairo_set_source_rgba(cr, text_color.r, text_color.g, text_color.b, 0.22);
        cairo_rectangle(cr, 0, GLOBALS->fontheight - 1, width, 1);
        cairo_fill(cr);
    }

    if (t->name || subname) {
        int text_x;
        if (((IsGroupBegin(t) || IsGroupEnd(t)) && !HasWave(t)) || GLOBALS->left_justify_sigs) {
            text_x = 3 + text_dx;
        } else {
            text_x = 3 + GLOBALS->max_signal_name_pixel_width -
                     font_engine_string_measure(GLOBALS->signalfont, buf) + text_dx;
        }

        XXX_font_engine_draw_string(cr, GLOBALS->signalfont, &text_color, text_x, text_y, buf);
    }

    if (HasWave(t) || bv) {
        if (t->asciivalue && !(t->flags & TR_EXCLUDE)) {
            int text_x = GLOBALS->max_signal_name_pixel_width + 6 + text_dx;
            XXX_font_engine_draw_string(cr,
                                        GLOBALS->signalfont,
                                        &text_color,
                                        text_x,
                                        text_y,
                                        t->asciivalue);
        }
    }
}

// Render all signals
static void render_signals(GwSignalList *signal_list,
                           cairo_t *cr,
                           const GwSignalListPalette *palette,
                           int width,
                           int height)
{
    int num_traces_displayable = gw_signal_list_get_num_traces_displayable(signal_list);
    int text_dx = -gtk_adjustment_get_value(signal_list->hadjustment);

    /* The time header is drawn separately on top of this area.  The canvas
     * colour tracks the palette so the pane does not stay white in dark
     * mode. */
    cairo_save(cr);
    cairo_rectangle(cr, 0, GLOBALS->fontheight, width, height - GLOBALS->fontheight);
    cairo_clip(cr);

    cairo_set_source_rgba(cr,
                          palette->canvas_bg.r,
                          palette->canvas_bg.g,
                          palette->canvas_bg.b,
                          palette->canvas_bg.a);
    cairo_paint(cr);

    cairo_translate(cr, 0, GLOBALS->fontheight);

    GwTrace *t = gw_signal_list_get_trace(signal_list, 0);
    if (t) {
        int i;
        for (i = 0; i < num_traces_displayable && t; i++) {
            render_signal(cr, palette, t, width, text_dx);

            cairo_translate(cr, 0, GLOBALS->fontheight);

            t = GiveNextTrace(t);
        }
    } else if (GLOBALS->loaded_file_type != MISSING_FILE && width > 80 &&
               height > GLOBALS->fontheight * 3) {
        GwColor muted = palette->row_fg;
        muted.a = 0.55;
        const char *msg1 = "No signals added";
        const char *msg2 = "Double-click or drag from SST";
        int w1 = font_engine_string_measure(GLOBALS->signalfont, msg1);
        int w2 = font_engine_string_measure(GLOBALS->signalfont, msg2);
        int cy = (height - GLOBALS->fontheight) / 2;

        XXX_font_engine_draw_string(cr,
                                    GLOBALS->signalfont,
                                    &muted,
                                    MAX(8, (width - w1) / 2),
                                    cy,
                                    msg1);
        if (width >= w2 + 16) {
            muted.a = 0.4;
            XXX_font_engine_draw_string(cr,
                                        GLOBALS->signalfont,
                                        &muted,
                                        MAX(8, (width - w2) / 2),
                                        cy + GLOBALS->fontheight,
                                        msg2);
        }
    }

    cairo_restore(cr);
}

/* Return the effective color scheme.  GLOBALS->use_dark is an explicit RC /
 * command-line override (main.c forces the Adwaita color scheme in that case),
 * otherwise follow the desktop's system preference so the pane matches the
 * rest of the libadwaita window. */
static gboolean signal_list_is_dark(GtkWidget *widget)
{
    AdwStyleManager *manager = adw_style_manager_get_default();

    (void)widget;

    if (manager != NULL) {
        return adw_style_manager_get_dark(manager);
    }

    return GLOBALS->use_dark ? TRUE : FALSE;
}

static gboolean signal_list_is_high_contrast(void)
{
    AdwStyleManager *manager = adw_style_manager_get_default();

    return manager != NULL ? adw_style_manager_get_high_contrast(manager) : FALSE;
}

/* The signal rows can use explicit RC colors, so a single fixed color for
 * focus/drop indicators can disappear either on the rows or on the
 * theme-colored header.  Draw a theme foreground core with an inverted halo:
 * one of the two always contrasts, in light and dark themes. */
static void get_indicator_colors(GtkWidget *widget, GwColor *core, GwColor *halo)
{
    GdkRGBA foreground;

    gtk_widget_get_color(widget, &foreground);

    core->r = foreground.red;
    core->g = foreground.green;
    core->b = foreground.blue;
    core->a = foreground.alpha;

    halo->r = 1.0 - core->r;
    halo->g = 1.0 - core->g;
    halo->b = 1.0 - core->b;
    halo->a = 1.0;
}

static void set_color(cairo_t *cr, const GwColor *color)
{
    cairo_set_source_rgba(cr, color->r, color->g, color->b, color->a);
}

static void style_changed(GObject *object, GParamSpec *pspec, gpointer data)
{
    (void)object;
    (void)pspec;

    gtk_widget_queue_draw(GTK_WIDGET(data));
}

static void update_hadjustment(GwSignalList *signal_list)
{
    gdouble width = (gdouble)gtk_widget_get_width(GTK_WIDGET(signal_list));

    /* GTK4 asserts that lower + page_size <= upper, so the viewport itself
     * must be part of the scrollable range when the content is narrower. */
    gdouble lower = 0.0;
    gdouble page_size = MAX(width, 1.0);
    gdouble upper = MAX((gdouble)GLOBALS->signal_pixmap_width, page_size);
    gdouble increment = 1.0;
    gdouble page_increment = width;
    gdouble value = gtk_adjustment_get_value(signal_list->hadjustment);

    gtk_adjustment_configure(signal_list->hadjustment,
                             value,
                             lower,
                             upper,
                             increment,
                             page_increment,
                             page_size);
}

/* Recompute both scroll models.  This must not run from the drawing callback:
 * changing an adjustment invalidates the sibling GtkScrollbar widget, and GTK
 * warns when a child is snapped before it has a current allocation. */
static void update_scroll_bounds(GwSignalList *signal_list)
{
    if (GLOBALS->fontheight <= 0) {
        return;
    }

    gw_signal_list_scroll(signal_list, (int)gtk_adjustment_get_value(signal_list->vadjustment));
    update_hadjustment(signal_list);
}

/* GTK4 drawing area callback.  The widget has no GdkWindow and no backing
 * store, so the rows and decorations are rendered directly into the cairo
 * context supplied by GTK. */
static void draw(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer user_data)
{
    (void)user_data;

    GwSignalList *signal_list = GW_SIGNAL_LIST(area);

    if ((GLOBALS->notebook == NULL) || (GLOBALS->contexts == NULL)) {
        return;
    }

    gint page_num = gtk_notebook_get_current_page(GTK_NOTEBOOK(GLOBALS->notebook));

    if ((page_num < 0) ||
        (page_num >= gtk_notebook_get_n_pages(GTK_NOTEBOOK(GLOBALS->notebook)))) {
        return;
    }

    if (GLOBALS->color_theme == NULL) {
        return;
    }

    struct Global *g_old = GLOBALS;
    set_GLOBALS((*GLOBALS->contexts)[page_num]);

    GwSignalListColors *colors = gw_color_theme_get_signal_list_colors(GLOBALS->color_theme);
    gboolean allocated_colors = FALSE;
    if (GLOBALS->black_and_white) {
        colors = gw_signal_list_colors_new_black_and_white();
        allocated_colors = TRUE;
    }

    if (GLOBALS->fontheight <= 0) {
        if (allocated_colors) {
            g_free(colors);
        }
        set_GLOBALS(g_old);
        return;
    }

    /* Scroll bounds are updated by update_scroll_bounds() outside the draw
     * callback (see force-redraw and size-allocate).  Drawing only paints. */
    signal_list->dirty = FALSE;

    /* Monochrome mode is an explicit user choice: use its palette verbatim
     * and do not tint it for the desktop theme. */
    gboolean adaptive = !GLOBALS->black_and_white;
    gboolean dark = adaptive && signal_list_is_dark(GTK_WIDGET(area));
    gboolean high_contrast = adaptive && signal_list_is_high_contrast();

    GwSignalListPalette palette;
    build_signal_list_palette(colors, dark, high_contrast, &palette);

    render_signals(signal_list, cr, &palette, width, height);

    GwColor indicator_core;
    GwColor indicator_halo;
    get_indicator_colors(GTK_WIDGET(area), &indicator_core, &indicator_halo);

    // Draw the header with the same palette as the rows.
    set_color(cr, &palette.header_bg);
    cairo_rectangle(cr, 0, 0, width, GLOBALS->fontheight);
    cairo_fill(cr);

    GwColor header_text =
        pick_text_color(&palette.header_bg, &palette.selection_text_light, &palette.selection_text_dark);
    XXX_font_engine_draw_string(cr,
                                GLOBALS->signalfont,
                                &header_text,
                                4,
                                GLOBALS->fontheight - 4,
                                "Time");

    // Draw focus rectangle (halo first, theme foreground core on top)
    if (gtk_widget_has_focus(GTK_WIDGET(area)) && (width > 2) && (height > 2)) {
        set_color(cr, &indicator_halo);
        cairo_set_line_width(cr, 1.0);
        cairo_rectangle(cr, 1.5, 1.5, width - 3, height - 3);
        cairo_stroke(cr);

        set_color(cr, &indicator_core);
        cairo_set_line_width(cr, 1.0);
        cairo_rectangle(cr, 0.5, 0.5, width - 1, height - 1);
        cairo_stroke(cr);
    }

    // Draw drop position highlight (same two-tone treatment)
    if (signal_list->drop.highlight_position >= 0) {
        int ylin = ((signal_list->drop.highlight_position + 1) * GLOBALS->fontheight) - 1;

        set_color(cr, &indicator_halo);
        cairo_set_line_width(cr, 3.0);
        cairo_move_to(cr, 0.0, ylin + 0.5);
        cairo_rel_line_to(cr, width, 0);
        cairo_stroke(cr);

        set_color(cr, &indicator_core);
        cairo_set_line_width(cr, 1.0);
        cairo_move_to(cr, 0.0, ylin + 0.5);
        cairo_rel_line_to(cr, width, 0);
        cairo_stroke(cr);
    }

    if (allocated_colors) {
        g_free(colors);
    }

    set_GLOBALS(g_old);
}

// Return the nth trace from the top.
GwTrace *gw_signal_list_get_trace(GwSignalList *signal_list, guint index)
{
    g_return_val_if_fail(GW_IS_SIGNAL_LIST(signal_list), NULL);

    guint which = (guint)gtk_adjustment_get_value(signal_list->vadjustment) + index;
    GwTrace *t = GLOBALS->traces.first;
    while (which > 0 && t != NULL) {
        GwTrace *t_next = GiveNextTrace(t);
        if (t_next == NULL) {
            return NULL;
        }

        t = t_next;
        which--;
    }

    return t;
}

// Return the trace at the given y position
//
// Returns NULL if there is no trace at that y position.
static GwTrace *get_trace_for_y(GwSignalList *signal_list, int y)
{
    g_return_val_if_fail(GW_IS_SIGNAL_LIST(signal_list), NULL);

    int num_traces_displayable = gw_signal_list_get_num_traces_displayable(signal_list);

    int which = y;
    which = which / GLOBALS->fontheight - 1; // Subtract one for the header trace

    if (which >= 0 && which < num_traces_displayable) {
        // Get topmost trace
        GwTrace *t = gw_signal_list_get_trace(signal_list, 0);

        while (t != NULL && which > 0) {
            t = GiveNextTrace(t);
            which--;
        }

        if (t != NULL) {
            return t;
        }
    }

    return NULL;
}

static gboolean trace_is_in_list(GwTrace *target)
{
    if (target == NULL) {
        return FALSE;
    }

    for (GwTrace *t = GLOBALS->traces.first; t != NULL; t = t->t_next) {
        if (t == target) {
            return TRUE;
        }
    }

    return FALSE;
}

static GwTrace *get_valid_cursor(GwSignalList *signal_list)
{
    if (signal_list->cursor != NULL && !trace_is_in_list(signal_list->cursor)) {
        signal_list->cursor = NULL;
    }

    return signal_list->cursor;
}

// Selects all traces between a and b (inclusive).
static void select_range(GwTrace *a, GwTrace *b)
{
    // Determine the order of trace a and trace b.
    GwTrace *from = NULL;
    GwTrace *to = NULL;
    GwTrace *t = GLOBALS->traces.first;
    while (t) {
        if (t == a) {
            from = a;
            to = b;
            break;
        } else if (t == b) {
            from = b;
            to = a;
            break;
        }

        t = t->t_next;
    }

    if (from == NULL || to == NULL) {
        if (b != NULL && trace_is_in_list(b)) {
            b->flags |= TR_HIGHLIGHT;
        }
        return;
    }

    // Highlight traces
    t = from;
    while (t != NULL) {
        t->flags |= TR_HIGHLIGHT;

        if (t == to) {
            break;
        }

        t = t->t_next;
    }
}

static gboolean button_press_event(GwSignalList *signal_list,
                                   GdkEvent *event,
                                   double x,
                                   double y,
                                   GdkModifierType state,
                                   gboolean secondary,
                                   guint n_press)
{
    gboolean full_redraw =
        GLOBALS->highlight_wavewindow; // force redraw for this because signal updates cause
                                       // wavewindow updates when active

    gtk_widget_grab_focus(GTK_WIDGET(signal_list));

    if (secondary) {
        GwTrace *t = get_trace_for_y(signal_list, (int)y);
        if (t != NULL) {
            if (IsSelected(t)) {
                // Keep current selection if click was on an already selected trace
            } else {
                // Otherwise only select the clicked trace
                ClearTraces();
                t->flags ^= TR_HIGHLIGHT;
                signal_list->cursor = t;
                signal_list->dirty = TRUE;
            }
        }

        do_popup_menu(GTK_WIDGET(signal_list), event);

        /* Showing the popover can cause a reallocation while menus are being
         * built; make sure the pane is repainted once the event handler has
         * restored the active context. */
        gtk_widget_queue_draw(GTK_WIDGET(signal_list));
        if (GLOBALS->wavearea != NULL) {
            gw_wave_view_force_redraw(GW_WAVE_VIEW(GLOBALS->wavearea));
        }
    } else if (n_press >= 2) {
        // Double primary press -> open/close groups and expand/collapse waves

        // After a double click was detected the user input can no longer be
        // the start of a drag gesture. Reset the pending flag to make sure
        // the release handler doesn't cause unwanted selection changes.
        signal_list->drag.pending = FALSE;

        GwTrace *t = get_trace_for_y(signal_list, (int)y);
        if (t != NULL) {
            if (IsGroupBegin(t) || IsGroupEnd(t)) {
                if (IsClosed(t)) {
                    OpenTrace(t);
                    full_redraw = TRUE;
                } else {
                    CloseTrace(t);
                    full_redraw = TRUE;
                }
            } else if (HasWave(t)) {
                ClearTraces();
                t->flags |= TR_HIGHLIGHT;

                // Setting full_redraw to TRUE isn't necessary because
                // menu_expand already triggers a redraw.
                menu_expand(NULL, 0, NULL);
            }
        }
    } else {
        // Single primary press -> select trace or start DnD

        GwTrace *t = get_trace_for_y(signal_list, (int)y);

        gboolean selected = t != NULL && IsSelected(t) ? TRUE : FALSE;

        // Clear previous selection if control key isn't pressend.
        // Also don't clear selection if an already selected trace was under
        // the cursor. In this case the decision if the selection should be
        // changed is postponed until the button is released to allow dragging
        // of selected traces.
        if (!((state & GW_CONTROL_MASK) || selected)) {
            ClearTraces();
            signal_list->dirty = TRUE;
        }

        if (t != NULL) {
            // Start possible drag gesture.
            signal_list->drag.pending = TRUE;
            signal_list->drag.selected = selected;

            GwTrace *valid_cursor = get_valid_cursor(signal_list);
            if ((state & GDK_SHIFT_MASK) && valid_cursor != NULL) {
                select_range(valid_cursor, t);
                signal_list->dirty = TRUE;
            } else if (!signal_list->drag.selected) {
                // Highlight trace immediately if trace wasn't previously selected.
                // If the trace was already selected this might be the start
                // of a drag gesture and the decision is postoponed until the
                // button is released or the drag threshold distance has
                // been reached.
                t->flags ^= TR_HIGHLIGHT;
                signal_list->cursor = t;
                signal_list->dirty = TRUE;
            }
        }
    }

    // A full redraw isn't necessary if only the selection has changed
    if (full_redraw) {
        redraw_signals_and_waves();
    } else if (signal_list->dirty) {
        gtk_widget_queue_draw(GTK_WIDGET(signal_list));
    }

    return GDK_EVENT_STOP;
}

static void click_pressed(GtkGestureClick *gesture, int n_press, double x, double y, gpointer data)
{
    GwSignalList *signal_list = GW_SIGNAL_LIST(data);
    gboolean secondary =
        gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture)) == GDK_BUTTON_SECONDARY;
    GdkModifierType state =
        gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(gesture));

    button_press_event(signal_list,
                       gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(gesture)),
                       x,
                       y,
                       state,
                       secondary,
                       (guint)n_press);
}

static void click_released(GtkGestureClick *gesture, int n_press, double x, double y, gpointer data)
{
    (void)n_press;

    GwSignalList *signal_list = GW_SIGNAL_LIST(data);

    gtk_widget_grab_focus(GTK_WIDGET(signal_list));

    if (signal_list->drag.pending && signal_list->drag.selected) {
        // The primary button was pressed on a selected trace, but the
        // distance threshold for a drag gesture wasn't reached.
        // This should be handled by selecting the trace under the cursor.

        GdkModifierType state = gtk_event_controller_get_current_event_state(
            GTK_EVENT_CONTROLLER(gesture));

        GwTrace *t = get_trace_for_y(signal_list, (int)y);
        if (t != NULL) {
            if (state & GW_CONTROL_MASK) {
                t->flags ^= TR_HIGHLIGHT;
            } else {
                ClearTraces();
                t->flags |= TR_HIGHLIGHT;
            }

            signal_list->cursor = t;

            signal_list->dirty = TRUE;
            gtk_widget_queue_draw(GTK_WIDGET(signal_list));

            if (GLOBALS->highlight_wavewindow) {
                gw_wave_view_force_redraw(GW_WAVE_VIEW(GLOBALS->wavearea));
            }
        }
    }

    signal_list->drag.pending = FALSE;
}

// Scroll the list to show the trace with the given index as the topmost trace.
void gw_signal_list_scroll(GwSignalList *signal_list, int index)
{
    g_return_if_fail(GW_IS_SIGNAL_LIST(signal_list));

    int num_traces_displayable = gw_signal_list_get_num_traces_displayable(signal_list);

    UpdateTracesVisible();

    /* Keep the adjustment valid when all traces fit on screen (or when the
     * widget has not been allocated yet): GTK4 requires
     * lower + page_size <= upper. */
    gdouble lower = 0.0;
    gdouble page_size = MAX((gdouble)num_traces_displayable, 1.0);
    gdouble upper = MAX((gdouble)GLOBALS->traces.visible, page_size);
    gdouble increment = 1.0;
    gdouble page_increment = page_size;

    gtk_adjustment_configure(signal_list->vadjustment,
                             index,
                             lower,
                             upper,
                             increment,
                             page_increment,
                             page_size);
}

// Scroll the list vertically to show the given trace.
void gw_signal_list_scroll_to_trace(GwSignalList *signal_list, GwTrace *trace)
{
    g_return_if_fail(GW_IS_SIGNAL_LIST(signal_list));

    if (trace == NULL) {
        return;
    }

    int which = 0;
    GwTrace *t = GLOBALS->traces.first;
    while (t != NULL && t != trace) {
        t = GiveNextTrace(t);
        which++;
    }

    int value = (int)gtk_adjustment_get_value(signal_list->vadjustment);
    int num_traces = gw_signal_list_get_num_traces_displayable(signal_list);

    if (which < value) {
        // The trace is above the current top trace
        // -> move scrollbar up to show trace as the new top trace
        value = which;
    } else if (which >= value + num_traces) {
        // The trace is below the current bottom trace
        // -> move scrollbar down to show trace as the new bottom trace
        value = which - num_traces + 1;
    }

    // Use gw_signal_list_scroll instead of gtk_adjustment_set_value to make
    // sure the upper and lower bounds are updated if they have been changed
    // and no redraw has occured since then.
    gw_signal_list_scroll(signal_list, value);
}

// Scroll list upward
//
// page == FALSE -> scroll by one trace
// page == TRUE  -> scroll by one page
static void scroll_up(GwSignalList *signal_list, gboolean page)
{
    gdouble delta = 1.0;
    if (page) {
        delta = gtk_adjustment_get_page_increment(signal_list->vadjustment);
    }

    gdouble new_value = gtk_adjustment_get_value(signal_list->vadjustment) - delta;
    gtk_adjustment_set_value(signal_list->vadjustment, new_value);
}

// Scroll list downward
//
// page == FALSE -> scroll by one trace
// page == TRUE  -> scroll by one page
static void scroll_down(GwSignalList *signal_list, gboolean page)
{
    gdouble delta = 1.0;
    if (page) {
        delta = gtk_adjustment_get_page_increment(signal_list->vadjustment);
    }

    gdouble new_value = gtk_adjustment_get_value(signal_list->vadjustment) + delta;
    gtk_adjustment_set_value(signal_list->vadjustment, new_value);
}

static gdouble signal_list_scroll_accum_y = 0.0;

// Handle scroll wheel and touchpad scroll events
static gboolean scroll_event(GtkEventControllerScroll *controller,
                             double dx,
                             double dy,
                             gpointer data)
{
    GwSignalList *signal_list = GW_SIGNAL_LIST(data);
    GdkScrollUnit unit = gtk_event_controller_scroll_get_unit(controller);
    GdkModifierType state =
        gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(controller));
    gboolean handled = FALSE;

    /* Shift + vertical wheel scrolls horizontally. */
    if ((state & GDK_SHIFT_MASK) && dx == 0.0 && dy != 0.0) {
        dx = dy;
        dy = 0.0;
    }

    if (dx != 0.0) {
        gdouble hstep = (unit == GDK_SCROLL_UNIT_SURFACE) ? dx : (dx * 32.0);
        gdouble new_h = gtk_adjustment_get_value(signal_list->hadjustment) + hstep;
        gdouble max_h = MAX(0.0,
                            gtk_adjustment_get_upper(signal_list->hadjustment) -
                                gtk_adjustment_get_page_size(signal_list->hadjustment));
        gtk_adjustment_set_value(signal_list->hadjustment, CLAMP(new_h, 0.0, max_h));
        handled = TRUE;
    }

    if (dy != 0.0) {
        if (unit == GDK_SCROLL_UNIT_SURFACE) {
            gdouble row_h = (GLOBALS->fontheight > 0) ? (gdouble)GLOBALS->fontheight : 18.0;
            signal_list_scroll_accum_y += dy / row_h;
            gint rows = (gint)signal_list_scroll_accum_y;
            if (rows != 0) {
                signal_list_scroll_accum_y -= rows;
                gdouble new_v = gtk_adjustment_get_value(signal_list->vadjustment) + rows;
                gtk_adjustment_set_value(signal_list->vadjustment, new_v);
            }
            handled = TRUE;
        } else {
            signal_list_scroll_accum_y = 0.0;
            if (dy < 0.0) {
                scroll_up(signal_list, FALSE);
                handled = TRUE;
            } else if (dy > 0.0) {
                scroll_down(signal_list, FALSE);
                handled = TRUE;
            }
        }
    }

    return handled ? GDK_EVENT_STOP : GDK_EVENT_PROPAGATE;
}

// Timer callback to handle automatic scrolling
//
// This timer gets enabled if a drag operation is active and the cursor is over
// the top or bottom autoscroll area.
static gboolean scroll_timeout(gpointer data)
{
    GwSignalList *signal_list = GW_SIGNAL_LIST(data);

    g_return_val_if_fail(GW_IS_SIGNAL_LIST(signal_list), G_SOURCE_REMOVE);

    if (signal_list->drop.in_scroll_area_top) {
        scroll_up(signal_list, FALSE);

        return G_SOURCE_CONTINUE;
    } else if (signal_list->drop.in_scroll_area_bottom) {
        scroll_down(signal_list, FALSE);

        return G_SOURCE_CONTINUE;
    } else {
        // The cursor has left the autoscoll areas -> disable timer
        signal_list->drop.scroll_timeout_source = 0;
        return G_SOURCE_REMOVE;
    }
}

static void stop_autoscroll(GwSignalList *signal_list)
{
    if (signal_list->drop.scroll_timeout_source != 0) {
        g_source_remove(signal_list->drop.scroll_timeout_source);
        signal_list->drop.scroll_timeout_source = 0;
    }
}

// Sets the cursor trace and make sure the trace is visible.
static void set_cursor(GwSignalList *signal_list, GwTrace *cursor)
{
    GwTrace *old_cursor = get_valid_cursor(signal_list);
    if (old_cursor != NULL) {
        old_cursor->flags &= ~TR_HIGHLIGHT;
    }

    signal_list->cursor = cursor;
    if (signal_list->cursor != NULL) {
        signal_list->cursor->flags |= TR_HIGHLIGHT;

        gw_signal_list_scroll_to_trace(signal_list, signal_list->cursor);

        signal_list->dirty = TRUE;
        gtk_widget_queue_draw(GTK_WIDGET(signal_list));
    }
}

static gboolean key_press_event(GtkEventControllerKey *controller,
                                guint keyval,
                                guint keycode,
                                GdkModifierType modifier,
                                gpointer data)
{
    GwSignalList *signal_list = GW_SIGNAL_LIST(data);

    (void)controller;
    (void)keycode;
    (void)modifier;

    GdkModifierType state = modifier & (GDK_SHIFT_MASK | GW_CONTROL_MASK);

    if (state == GDK_SHIFT_MASK) {
        if (keyval == GDK_KEY_Up || keyval == GDK_KEY_KP_Up) {
            // Shift + Up: Move cursor up one trace
            GwTrace *valid_cursor = get_valid_cursor(signal_list);
            if (valid_cursor != NULL) {
                GwTrace *cursor = GivePrevTrace(valid_cursor);
                if (cursor != NULL) {
                    set_cursor(signal_list, cursor);
                }
            } else {
                set_cursor(signal_list, GLOBALS->traces.first);
            }
            return GDK_EVENT_STOP;
        } else if (keyval == GDK_KEY_Down || keyval == GDK_KEY_KP_Down) {
            // Shift + Down: Move cursor down one trace
            GwTrace *valid_cursor = get_valid_cursor(signal_list);
            if (valid_cursor != NULL) {
                GwTrace *cursor = GiveNextTrace(valid_cursor);
                if (cursor != NULL) {
                    set_cursor(signal_list, cursor);
                }
            } else {
                set_cursor(signal_list, GLOBALS->traces.first);
            }
            return GDK_EVENT_STOP;
        } else if (keyval == GDK_KEY_F10 || keyval == GDK_KEY_Menu) {
            // Shift + F10 / Menu key: open the trace context menu
            do_popup_menu(GTK_WIDGET(signal_list), NULL);
            return GDK_EVENT_STOP;
        }
    } else if (state == GW_CONTROL_MASK) {
        if (keyval == GDK_KEY_A || keyval == GDK_KEY_a) {
            // CTRL + a: Highlight all traces
            menu_dataformat_highlight_all(NULL, 0, NULL);

            signal_list->dirty = TRUE;
            gtk_widget_queue_draw(GTK_WIDGET(signal_list));
            return GDK_EVENT_STOP;
        }
    } else if (state == (GDK_SHIFT_MASK | GW_CONTROL_MASK)) {
        if (keyval == GDK_KEY_A || keyval == GDK_KEY_a) {
            // CTRL + SHIFT + A: UnHighlight all traces
            menu_dataformat_unhighlight_all(NULL, 0, NULL);

            signal_list->dirty = TRUE;
            gtk_widget_queue_draw(GTK_WIDGET(signal_list));
            return GDK_EVENT_STOP;
        }
    } else if (!state) {
        if (keyval == GDK_KEY_Left || keyval == GDK_KEY_KP_Left) {
            // Left: Find next edge to the left
            service_left_edge(NULL, NULL);
            return GDK_EVENT_STOP;
        } else if (keyval == GDK_KEY_Right || keyval == GDK_KEY_KP_Right) {
            // Right: Find next edge to the right
            service_right_edge(NULL, NULL);
            return GDK_EVENT_STOP;
        } else if (keyval == GDK_KEY_Up || keyval == GDK_KEY_KP_Up) {
            // Up: Scroll up by one trace
            scroll_up(signal_list, FALSE);
            return GDK_EVENT_STOP;
        } else if (keyval == GDK_KEY_Down || keyval == GDK_KEY_KP_Down) {
            // Down: Scroll down by one trace
            scroll_down(signal_list, FALSE);
            return GDK_EVENT_STOP;
        } else if (keyval == GDK_KEY_Page_Up || keyval == GDK_KEY_KP_Page_Up) {
            // Page Up: Scroll up by one page
            scroll_up(signal_list, TRUE);
            return GDK_EVENT_STOP;
        } else if (keyval == GDK_KEY_Page_Down || keyval == GDK_KEY_KP_Page_Down) {
            // Page Down: Scroll down by one page
            scroll_down(signal_list, TRUE);
            return GDK_EVENT_STOP;
        }
    }

    return GDK_EVENT_PROPAGATE;
}

static void motion_event(GtkEventControllerMotion *controller, double x, double y, gpointer data)
{
    (void)controller;
    (void)data;

    GLOBALS->cached_mouseover_x = (gint)x;
    GLOBALS->cached_mouseover_y = (gint)y;
}

static int y_to_drop_position(GwSignalList *signal_list, int y)
{
    // Shift the position of the drop targets up by one half row height to make
    // it easier to drop items above or below another row.
    int position = (y - GLOBALS->fontheight / 2) / GLOBALS->fontheight;

    // Limit position to the remaining traces starting from the current scroll offset.
    // Dropping an item on the empty space after the last appends the item at the end of the list.
    int scroll_offset = (int)gtk_adjustment_get_value(signal_list->vadjustment);
    int max_position = MAX(0, GLOBALS->traces.visible - scroll_offset);
    position = CLAMP(position, 0, max_position);

    return position;
}

/* GtkDragSource::prepare is emitted once the pointer has moved past the drag
 * threshold.  Returning NULL vetoes the drag (clicks, empty rows, headers). */
static GdkContentProvider *drag_prepare(GtkDragSource *source, double x, double y, gpointer data)
{
    (void)source;
    (void)x;
    (void)y;

    GwSignalList *signal_list = GW_SIGNAL_LIST(data);

    if (!signal_list->drag.pending) {
        return NULL;
    }

    char *tcl = emit_gtkwave_savefile_formatted_entries_in_tcl_list(GLOBALS->traces.first, TRUE);
    GdkContentProvider *provider =
        gdk_content_provider_new_typed(G_TYPE_STRING, tcl ? tcl : "");
    free_2(tcl);

    return provider;
}

static void drag_begin(GtkDragSource *source, GdkDrag *drag, gpointer data)
{
    GwSignalList *signal_list = GW_SIGNAL_LIST(data);

    (void)drag;

    /* GTK4 resets the widget controllers when a drag starts, so the click
     * gesture will not deliver a release for this press. */
    signal_list->drag.pending = FALSE;
    signal_list_drag_source = GTK_WIDGET(signal_list);
    GLOBALS->dnd_state = 1;

    /* Keep the drop-position indicator visible while dragging, matching the
     * behaviour of the signal search window. */
    GdkPaintable *empty = gdk_paintable_new_empty(1, 1);
    gtk_drag_source_set_icon(source, empty, 0, 0);
    g_object_unref(empty);
}

static void drag_end(GtkDragSource *source, GdkDrag *drag, gboolean delete_data, gpointer data)
{
    GwSignalList *signal_list = GW_SIGNAL_LIST(data);

    (void)source;
    (void)drag;
    (void)delete_data;

    signal_list_drag_source = NULL;
    GLOBALS->dnd_state = 0;
    signal_list->drag.pending = FALSE;

    drop_reset(&signal_list->drop);

    /* The drop handler updates the trace order before drag-end is emitted.
     * Repaint here too, once the drag's grab is released, so the new order is
     * visible even if a draw queued from the drop callback was discarded. */
    signal_list->dirty = TRUE;
    gtk_widget_queue_draw(GTK_WIDGET(signal_list));
    if (GLOBALS->wavearea != NULL) {
        gw_wave_view_force_redraw(GW_WAVE_VIEW(GLOBALS->wavearea));
    }
    queue_surface_render(GTK_WIDGET(signal_list));
}

static GdkDragAction drop_motion(GtkDropTarget *target, double x, double y, gpointer data)
{
    (void)target;
    (void)x;

    GwSignalList *signal_list = GW_SIGNAL_LIST(data);

    // Default to move if a trace is dragged inside the signal list and copy
    // when it comes from the signal search window.
    GdkDragAction action =
        (signal_list_drag_source == GTK_WIDGET(signal_list)) ? GDK_ACTION_MOVE : GDK_ACTION_COPY;

    signal_list->drop.action = action;

    int drop_position = y_to_drop_position(signal_list, (int)y);
    if (signal_list->drop.highlight_position != drop_position) {
        signal_list->drop.highlight_position = drop_position;
        gtk_widget_queue_draw(GTK_WIDGET(signal_list));
    }

    int height = gtk_widget_get_height(GTK_WIDGET(signal_list));
    signal_list->drop.in_scroll_area_top = FALSE;
    signal_list->drop.in_scroll_area_bottom = FALSE;

    if (height > 2 * SCROLL_AREA_HEIGHT) {
        if (y < SCROLL_AREA_HEIGHT + GLOBALS->fontheight) { // include header height
            signal_list->drop.in_scroll_area_top = TRUE;
        } else if (y >= height - SCROLL_AREA_HEIGHT) {
            signal_list->drop.in_scroll_area_bottom = TRUE;
        }
    }

    if (signal_list->drop.scroll_timeout_source == 0 &&
        (signal_list->drop.in_scroll_area_top || signal_list->drop.in_scroll_area_bottom)) {
        signal_list->drop.scroll_timeout_source =
            g_timeout_add(100, scroll_timeout, signal_list);
    }

    return action;
}

/* Only accept text that was dragged from this application.  GDK documents
 * that gdk_drop_get_drag() is non-NULL for drags started in this process and
 * NULL for drops from other applications, which is exactly the provenance we
 * need.  Comparing GdkSurfaces does not work on X11: the drag's surface is the
 * drag-icon surface, not the source toplevel. */
static gboolean drop_is_in_app(GtkDropTarget *target)
{
    GdkDrop *drop = gtk_drop_target_get_current_drop(target);

    return drop != NULL && gdk_drop_get_drag(drop) != NULL;
}

static void drop_leave(GtkDropTarget *target, gpointer data)
{
    (void)target;

    GwSignalList *signal_list = GW_SIGNAL_LIST(data);

    signal_list->drop.action = 0;
    stop_autoscroll(signal_list);

    if (drop_reset(&signal_list->drop)) {
        gtk_widget_queue_draw(GTK_WIDGET(signal_list));
    }
}

/* GTK4 delivers a same-widget drop synchronously while the drag machinery is
 * still unwinding.  A queue_draw issued from that callback can be consumed
 * before the new trace order becomes visible, so repaint once more shortly
 * after the drop completes. */
static gboolean redraw_after_drop(gpointer data)
{
    GwSignalList *signal_list = GW_SIGNAL_LIST(data);

    if (!gtk_widget_get_mapped(GTK_WIDGET(signal_list)) ||
        GLOBALS->signalarea != GTK_WIDGET(signal_list)) {
        return G_SOURCE_REMOVE;
    }

    redraw_signals_and_waves();

    /* Redraw through the widget as well: redraw_signals_and_waves() can be
     * called while GLOBALS temporarily points at the drag context, in which
     * case its early-return leaves the pane showing the pre-drop order. */
    signal_list->dirty = TRUE;
    gtk_widget_queue_draw(GTK_WIDGET(signal_list));
    if (GLOBALS->wavearea != NULL) {
        gw_wave_view_force_redraw(GW_WAVE_VIEW(GLOBALS->wavearea));
    }

    queue_surface_render(GTK_WIDGET(signal_list));

    return G_SOURCE_REMOVE;
}

static gboolean drop_data(GtkDropTarget *target, const GValue *value, double x, double y, gpointer data)
{
    (void)target;
    (void)x;

    GwSignalList *signal_list = GW_SIGNAL_LIST(data);
    gboolean internal = (signal_list_drag_source == GTK_WIDGET(signal_list));

    // Recalculate the drop position (the highlight position may have been
    // cleared by drag-leave).
    int drop_position = y_to_drop_position(signal_list, (int)y);

    stop_autoscroll(signal_list);

    if (!internal && !drop_is_in_app(target)) {
        signal_list->drop.action = 0;
        drop_reset(&signal_list->drop);
        gtk_widget_queue_draw(GTK_WIDGET(signal_list));
        return FALSE;
    }

    if (internal) {
        GdkDragAction action = signal_list->drop.action ? signal_list->drop.action : GDK_ACTION_MOVE;

        if (drop_position == 0) {
            if (action == GDK_ACTION_COPY) {
                char *tcl = emit_gtkwave_savefile_formatted_entries_in_tcl_list(
                    GLOBALS->traces.first,
                    TRUE);
                ClearTraces();
                process_tcl_list(tcl, FALSE);
                free_2(tcl);
            }

            CutBuffer();
            PrependBuffer();
        } else {
            GwTrace *t = gw_signal_list_get_trace(signal_list, drop_position - 1);

            // Search upward for the first non selected trace.
            // CutBuffer would otherwise remove the trace that determines the
            // paste position if traces were dropped on any selected trace.
            while (t != NULL && IsSelected(t)) {
                t = GivePrevTrace(t);
            }

            if (t != NULL) {
                if (action == GDK_ACTION_MOVE) {
                    CutBuffer();

                    t->flags |= TR_HIGHLIGHT;
                    PasteBuffer();
                } else {
                    char *tcl = emit_gtkwave_savefile_formatted_entries_in_tcl_list(
                        GLOBALS->traces.first,
                        TRUE);

                    ClearTraces();
                    t->flags |= TR_HIGHLIGHT;

                    process_tcl_list(tcl, FALSE);
                    free_2(tcl);
                }
            }
        }
    } else if (G_VALUE_HOLDS_STRING(value)) {
        const char *tcl = g_value_get_string(value);

        if (tcl != NULL && *tcl != '\0') {
            ClearTraces();

            GwTrace *t;
            gboolean prepend;
            if (drop_position > 0) {
                t = gw_signal_list_get_trace(signal_list, drop_position - 1);
                prepend = FALSE;
            } else {
                t = GLOBALS->traces.first;
                prepend = TRUE;
            }

            if (t != NULL) {
                t->flags |= TR_HIGHLIGHT;
            }

            process_tcl_list(tcl, prepend);
        }
    } else {
        fprintf(stderr, "GTKWAVE | Invalid DnD data\n");
    }

    signal_list_drag_source = NULL;
    signal_list->drop.action = 0;
    GLOBALS->dnd_state = 0;
    drop_reset(&signal_list->drop);
    redraw_signals_and_waves();

    /* Let GTK finish unwinding the drag before the final repaint; a draw
     * queued synchronously from the drop handler can be discarded.  Keep a
     * reference so closing the window in that short window is safe. */
    g_timeout_add_full(G_PRIORITY_DEFAULT,
                       200,
                       redraw_after_drop,
                       g_object_ref(signal_list),
                       g_object_unref);

    return TRUE;
}

static void gw_signal_list_size_allocate(GtkWidget *widget, int width, int height, int baseline)
{
    GwSignalList *signal_list = GW_SIGNAL_LIST(widget);

    GTK_WIDGET_CLASS(gw_signal_list_parent_class)->size_allocate(widget, width, height, baseline);

    if ((width < 1) || (height < 1)) {
        return;
    }

    if (GLOBALS->signalarea != widget) {
        return;
    }

    if ((signal_list->last_width != width) || (signal_list->last_height != height)) {
        signal_list->last_width = width;
        signal_list->last_height = height;

        /* Scroll bounds and the number of visible traces depend on the new
         * geometry, so repaint and recompute both.  Relying on the size change
         * alone can leave the old frame on screen when a paned position
         * changes without the child being re-snapshotted.  Adjustment changes
         * stay outside the snapshot, where the scrollbar sibling has not yet
         * been allocated. */
        signal_list->dirty = TRUE;
        update_scroll_bounds(signal_list);
        gtk_widget_queue_draw(widget);
    }
}

static void gw_signal_list_dispose(GObject *object)
{
    GwSignalList *signal_list = GW_SIGNAL_LIST(object);

    stop_autoscroll(signal_list);

    g_clear_object(&signal_list->hadjustment);
    g_clear_object(&signal_list->vadjustment);

    G_OBJECT_CLASS(gw_signal_list_parent_class)->dispose(object);
}

static void gw_signal_list_class_init(GwSignalListClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS(klass);
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);

    object_class->dispose = gw_signal_list_dispose;
    widget_class->size_allocate = gw_signal_list_size_allocate;
}

static void scroll_value_changed(GwSignalList *signal_list)
{
    signal_list->dirty = TRUE;
    gtk_widget_queue_draw(GTK_WIDGET(signal_list));
}

static void gw_signal_list_init(GwSignalList *signal_list)
{
    GtkWidget *widget = GTK_WIDGET(signal_list);

    signal_list->dirty = TRUE;
    signal_list->last_width = 0;
    signal_list->last_height = 0;
    signal_list->drop.highlight_position = -1;
    drop_reset(&signal_list->drop);

    gtk_widget_set_focusable(widget, TRUE);

    /* Repaint the focus/drop indicators when the desktop switches between
     * light and dark or enables high contrast.  g_signal_connect_object()
     * disconnects automatically when the pane is finalized. */
    AdwStyleManager *style_manager = adw_style_manager_get_default();
    if (style_manager != NULL) {
        g_signal_connect_object(style_manager,
                                "notify::dark",
                                G_CALLBACK(style_changed),
                                signal_list,
                                0);
        g_signal_connect_object(style_manager,
                                "notify::high-contrast",
                                G_CALLBACK(style_changed),
                                signal_list,
                                0);
    }

    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(signal_list), draw, signal_list, NULL);

    /* Primary click: selection, double-click expansion and drag initiation. */
    GtkGesture *click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_PRIMARY);
    g_signal_connect(click, "pressed", G_CALLBACK(click_pressed), signal_list);
    g_signal_connect(click, "released", G_CALLBACK(click_released), signal_list);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(click));

    /* Secondary click: context menu. */
    GtkGesture *menu_click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(menu_click), GDK_BUTTON_SECONDARY);
    g_signal_connect(menu_click, "pressed", G_CALLBACK(click_pressed), signal_list);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(menu_click));

    GtkEventController *key = gtk_event_controller_key_new();
    g_signal_connect(key, "key-pressed", G_CALLBACK(key_press_event), signal_list);
    gtk_widget_add_controller(widget, key);

    GtkEventController *scroll =
        gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
    g_signal_connect(scroll, "scroll", G_CALLBACK(scroll_event), signal_list);
    gtk_widget_add_controller(widget, scroll);

    GtkEventController *motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "motion", G_CALLBACK(motion_event), signal_list);
    gtk_widget_add_controller(widget, motion);

    GtkDragSource *source = gtk_drag_source_new();
    gtk_drag_source_set_actions(source, GDK_ACTION_MOVE | GDK_ACTION_COPY);
    g_signal_connect(source, "prepare", G_CALLBACK(drag_prepare), signal_list);
    g_signal_connect(source, "drag-begin", G_CALLBACK(drag_begin), signal_list);
    g_signal_connect(source, "drag-end", G_CALLBACK(drag_end), signal_list);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(source));

    GtkDropTarget *target =
        gtk_drop_target_new(G_TYPE_STRING, GDK_ACTION_MOVE | GDK_ACTION_COPY);
    g_signal_connect(target, "motion", G_CALLBACK(drop_motion), signal_list);
    g_signal_connect(target, "leave", G_CALLBACK(drop_leave), signal_list);
    g_signal_connect(target, "drop", G_CALLBACK(drop_data), signal_list);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(target));

    signal_list->hadjustment = gtk_adjustment_new(0, 0, 0, 0, 0, 0);
    signal_list->vadjustment = gtk_adjustment_new(0, 0, 0, 0, 0, 0);
    g_object_ref_sink(signal_list->hadjustment);
    g_object_ref_sink(signal_list->vadjustment);
    g_signal_connect_swapped(signal_list->hadjustment,
                             "value-changed",
                             G_CALLBACK(scroll_value_changed),
                             signal_list);
    g_signal_connect_swapped(signal_list->vadjustment,
                             "value-changed",
                             G_CALLBACK(scroll_value_changed),
                             signal_list);
}

GtkAdjustment *gw_signal_list_get_hadjustment(GwSignalList *signal_list)
{
    g_return_val_if_fail(GW_IS_SIGNAL_LIST(signal_list), NULL);

    return signal_list->hadjustment;
}

GtkAdjustment *gw_signal_list_get_vadjustment(GwSignalList *signal_list)
{
    g_return_val_if_fail(GW_IS_SIGNAL_LIST(signal_list), NULL);

    return signal_list->vadjustment;
}

void gw_signal_list_force_redraw(GwSignalList *signal_list)
{
    g_return_if_fail(GW_IS_SIGNAL_LIST(signal_list));

    MaxSignalLength();

    signal_list->dirty = TRUE;
    update_scroll_bounds(signal_list);
    gtk_widget_queue_draw(GTK_WIDGET(signal_list));
}

GtkWidget *gw_signal_list_new(void)
{
    return GTK_WIDGET(g_object_new(GW_TYPE_SIGNAL_LIST, NULL));
}
