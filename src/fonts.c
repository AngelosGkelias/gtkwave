/*
 * Copyright (c) Tony Bybell 1999-2008
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "globals.h"
#include <config.h>
#include "gtk23compat.h"
#include "currenttime.h"

#ifdef MAC_INTEGRATION
#define WAVE_MONOSPACE_12 "Monaco 16"
#define WAVE_MONOSPACE_10 "Monaco 14"
#define WAVE_MONOSPACE_8 "Monaco 12"
#define WAVE_MONOSPACE_6 "Monaco 10"
#define WAVE_SANS_12 "Sans 22"
#define WAVE_SANS_10 "Sans 16"
#else
#define WAVE_MONOSPACE_12 "Monospace 12"
#define WAVE_MONOSPACE_10 "Monospace 10"
#define WAVE_MONOSPACE_8 "Monospace 8"
#define WAVE_MONOSPACE_6 "Monospace 6"
#define WAVE_SANS_12 "Sans 12"
#define WAVE_SANS_10 "Sans 10"
#endif

static struct font_engine_font_t *do_font_load(const char *name)
{
    struct font_engine_font_t *fef = NULL;
    PangoFontDescription *desc;

    if ((name) && (desc = pango_font_description_from_string(name))) {
        fef = calloc_2(1, sizeof(struct font_engine_font_t));

        fef->desc = desc;
        fef->font = pango_font_map_load_font(pango_cairo_font_map_get_default(),
                                             GLOBALS->fonts_context,
                                             fef->desc);
        fef->metrics = pango_font_get_metrics(fef->font, NULL /*pango_language_get_default()*/);

        fef->ascent = PANGO_PIXELS_CEIL(pango_font_metrics_get_ascent(fef->metrics));
        fef->descent = PANGO_PIXELS_CEIL(pango_font_metrics_get_descent(fef->metrics));

        /* Detect monospace fonts reliably via PangoFontFamily and glyph width
         * checks instead of only matching names starting with "Monospace". */
        gboolean family_is_mono = !strncmp(name, "Monospace", 9);
        if (!family_is_mono && fef->font != NULL) {
            PangoFontFace *face = pango_font_get_face(fef->font);
            if (face != NULL) {
                PangoFontFamily *family = pango_font_face_get_family(face);
                if (family != NULL && pango_font_family_is_monospace(family)) {
                    family_is_mono = TRUE;
                }
            }
        }

        if (family_is_mono) {
            int i_width = font_engine_string_measure(fef, "i");
            int w_width = font_engine_string_measure(fef, "W");
            int zero_width = font_engine_string_measure(fef, "0");
            fef->mono_width = font_engine_string_measure(fef, "O");
            fef->is_mono = (fef->mono_width > 0) && (i_width == fef->mono_width) &&
                           (w_width == fef->mono_width) && (zero_width == fef->mono_width);
        }
    }

    return (fef);
}

static int setup_fonts(void)
{
    /* GTK4 removes GdkScreen.  The default Pango font map is shared with GTK,
     * so it respects the desktop font and DPI settings without a screen. */
    GLOBALS->fonts_context =
        pango_font_map_create_context(pango_cairo_font_map_get_default());
    GLOBALS->fonts_layout = pango_layout_new(GLOBALS->fonts_context);

    return 0;
}

static int my_font_height(struct font_engine_font_t *f)
{
    return (f->ascent + f->descent);
}

static void pango_load_all_fonts(void)
{
    setup_fonts();
    GLOBALS->signalfont = do_font_load(GLOBALS->fontname_signals);

    if (!GLOBALS->signalfont) {
        if (GLOBALS->use_big_fonts) {
            GLOBALS->signalfont =
                do_font_load(GLOBALS->use_nonprop_fonts ? WAVE_MONOSPACE_12 : WAVE_SANS_12);
        } else {
            GLOBALS->signalfont =
                do_font_load(GLOBALS->use_nonprop_fonts ? WAVE_MONOSPACE_10 : WAVE_SANS_10);
        }
    }

    GLOBALS->fontheight = my_font_height(GLOBALS->signalfont) + 4;

    GLOBALS->wavefont = GLOBALS->wavefont_smaller = do_font_load(GLOBALS->fontname_waves);
    if (!GLOBALS->wavefont) {
        if (GLOBALS->use_big_fonts) {
            GLOBALS->wavefont = do_font_load(WAVE_MONOSPACE_12);
            GLOBALS->wavefont_smaller = do_font_load(WAVE_MONOSPACE_10);
        } else {
            GLOBALS->wavefont = do_font_load(WAVE_MONOSPACE_8);
            GLOBALS->wavefont_smaller = do_font_load(WAVE_MONOSPACE_6);
        }
    }

    if (my_font_height(GLOBALS->signalfont) < my_font_height(GLOBALS->wavefont)) {
        fprintf(stderr,
                "Signalfont is smaller than wavefont (%d vs %d).  Exiting!\n",
                my_font_height(GLOBALS->signalfont),
                my_font_height(GLOBALS->wavefont));
        exit(1);
    }

    if (my_font_height(GLOBALS->signalfont) > 100) {
        fprintf(stderr, "Fonts are too big!  Try fonts with a smaller size.  Exiting!\n");
        exit(1);
    }

    GLOBALS->wavecrosspiece = GLOBALS->wavefont->ascent + 1;
}

/***/

static gboolean is_pure_ascii(const gchar *string, gsize *out_len)
{
    const unsigned char *p = (const unsigned char *)string;
    while (*p != '\0') {
        if (*p >= 0x80) {
            return FALSE;
        }
        p++;
    }
    *out_len = (gsize)(p - (const unsigned char *)string);
    return TRUE;
}

gint font_engine_string_measure(struct font_engine_font_t *font, const gchar *string)
{
    gint rc = 1; /* dummy value */

    if (font->is_mono) {
        gsize ascii_len = 0;
        if (is_pure_ascii(string, &ascii_len)) {
            return (gint)(ascii_len * (gsize)font->mono_width);
        }
    }

    PangoRectangle ink, logical;

    pango_layout_set_text(GLOBALS->fonts_layout, string, -1);
    pango_layout_set_font_description(GLOBALS->fonts_layout, font->desc);
    pango_layout_get_extents(GLOBALS->fonts_layout, &ink, &logical);
    rc = PANGO_PIXELS_CEIL(logical.width);

    return (rc);
}

void load_all_fonts(void)
{
    if (GLOBALS->use_pango_fonts) {
        pango_load_all_fonts();
    } else {
        printf("GDK X11 fonts are no longer supported, exiting.\n");
        exit(255);
    }
}

void XXX_font_engine_draw_string(cairo_t *cr,
                                 struct font_engine_font_t *font,
                                 const GwColor *color,
                                 gint x,
                                 gint y,
                                 const gchar *string)
{
    /* PangoRectangle ink,logical; */

    pango_cairo_update_layout(cr, GLOBALS->fonts_layout);
    pango_layout_set_text(GLOBALS->fonts_layout, string, -1);
    pango_layout_set_font_description(GLOBALS->fonts_layout, font->desc);

    cairo_set_source_rgba(cr, color->r, color->g, color->b, color->a);
    cairo_move_to(cr, x, y - font->ascent);
    pango_cairo_show_layout(cr, GLOBALS->fonts_layout);
}
