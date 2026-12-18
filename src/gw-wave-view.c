#include <config.h>
#include "cairo.h"
#include "gw-wave-view.h"
#include "gw-wave-view-private.h"
#include "gw-wave-view-traces.h"
#include "globals.h"
#include "wavewindow.h"

G_DEFINE_TYPE(GwWaveView, gw_wave_view, GTK_TYPE_DRAWING_AREA)

static void update_dual(void)
{
    if (GLOBALS->dual_ctx == NULL || GLOBALS->dual_race_lock) {
        return;
    }

    GwMarker *primary_marker = gw_project_get_primary_marker(GLOBALS->project);
    GwMarker *baseline_marker = gw_project_get_baseline_marker(GLOBALS->project);

    // TODO: don't use sentinel values for disabled markers
    GwTime primary_pos =
        gw_marker_is_enabled(primary_marker) ? gw_marker_get_position(primary_marker) : -1;
    GwTime baseline_pos =
        gw_marker_is_enabled(baseline_marker) ? gw_marker_get_position(baseline_marker) : -1;

    GLOBALS->dual_ctx[GLOBALS->dual_id].zoom = GLOBALS->tims.zoom;
    GLOBALS->dual_ctx[GLOBALS->dual_id].marker = primary_pos;
    GLOBALS->dual_ctx[GLOBALS->dual_id].baseline = baseline_pos;
    GLOBALS->dual_ctx[GLOBALS->dual_id].left_margin_time = GLOBALS->tims.start;
    GLOBALS->dual_ctx[GLOBALS->dual_id].use_new_times = 1;
}

static void wave_view_configure(GwWaveView *self, gint width, gint height)
{
    (void)self;

    if ((GLOBALS->wave_hslider == NULL) || (GLOBALS->notebook == NULL)) {
        return;
    }

    DEBUG(printf("WaveWin Configure Event h: %d, w: %d\n", height, width));

    if (GLOBALS->timestart_from_savefile_valid) {
        gdouble pageinc = ((gdouble)GLOBALS->wavewidth) * GLOBALS->nspx;

        if ((GLOBALS->timestart_from_savefile >= GLOBALS->tims.first) &&
            (GLOBALS->timestart_from_savefile <= (GLOBALS->tims.last - pageinc))) {
            GtkAdjustment *hadj = GTK_ADJUSTMENT(GLOBALS->wave_hslider);
            gtk_adjustment_set_value(hadj, (gdouble)(GLOBALS->timestart_from_savefile));
            fix_wavehadj();
            g_signal_emit_by_name(GTK_ADJUSTMENT(GLOBALS->wave_hslider),
                                  "value_changed"); /* force zoom update */
            g_signal_emit_by_name(GTK_ADJUSTMENT(GLOBALS->wave_hslider),
                                  "changed"); /* force zoom update */
        }
        GLOBALS->timestart_from_savefile_valid--; /* for previous gtk toolkit versions could set
                                                     this directly to zero */
    }

    if (GLOBALS->wavewidth > 1) {
        if ((!GLOBALS->do_initial_zoom_fit) || (GLOBALS->do_initial_zoom_fit_used)) {
            calczoom(GLOBALS->tims.zoom);
            fix_wavehadj();
            g_signal_emit_by_name(GTK_ADJUSTMENT(GLOBALS->wave_hslider),
                                  "value_changed"); /* force zoom update */
            g_signal_emit_by_name(GTK_ADJUSTMENT(GLOBALS->wave_hslider),
                                  "changed"); /* force zoom update */
        } else {
            GLOBALS->do_initial_zoom_fit_used = 1;
            service_zoom_fit(NULL, NULL);
        }
    }

    /* tims.timecache=tims.laststart; */
}

static void draw_marker(GwWaveView *self, cairo_t *cr, GwWaveformColors *colors)
{
    (void)self;

    gdouble pixstep;
    gint xl;
    gint primary_x = -1;
    gint ghost_x = -1;

    cairo_set_line_width(cr, GLOBALS->cr_line_width);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_SQUARE);

    GwMarker *baseline_marker = gw_project_get_baseline_marker(GLOBALS->project);
    GwMarker *primary_marker = gw_project_get_primary_marker(GLOBALS->project);
    GwMarker *ghost_marker = gw_project_get_ghost_marker(GLOBALS->project);

    pixstep = ((gdouble)GLOBALS->nsperframe) / ((gdouble)GLOBALS->pixelsperframe);

    /* Shaded rubber-band selection box during right-drag zoom (or ghost drag). */
    if (GLOBALS->in_button_press_wavewindow_c_1 == 3 && gw_marker_is_enabled(primary_marker) &&
        gw_marker_is_enabled(ghost_marker)) {
        GwTime p_pos = gw_marker_get_position(primary_marker);
        GwTime g_pos = gw_marker_get_position(ghost_marker);
        gdouble x1 = ((gdouble)(p_pos - GLOBALS->tims.start)) / pixstep;
        gdouble x2 = ((gdouble)(g_pos - GLOBALS->tims.start)) / pixstep;
        gdouble left = CLAMP(MIN(x1, x2), 0.0, (gdouble)GLOBALS->wavewidth);
        gdouble right = CLAMP(MAX(x1, x2), 0.0, (gdouble)GLOBALS->wavewidth);

        if (right - left >= 1.0) {
            cairo_save(cr);
            cairo_set_source_rgba(cr,
                                  colors->marker_primary.r,
                                  colors->marker_primary.g,
                                  colors->marker_primary.b,
                                  0.16);
            cairo_rectangle(cr,
                            left,
                            GLOBALS->fontheight - 1,
                            right - left,
                            GLOBALS->waveheight - GLOBALS->fontheight + 1);
            cairo_fill(cr);

            /* Draw a compact delta-time pill inside the top of the selection. */
            GwTime delta = ABS(g_pos - p_pos);
            if (delta > 0 && GLOBALS->dump_file != NULL && (right - left) >= 36.0) {
                char deltabuff[48];
                char label[56];
                GwTimeDimension dim = gw_dump_file_get_time_dimension(GLOBALS->dump_file);
                reformat_time(deltabuff, delta, dim);
                g_snprintf(label, sizeof(label), "\316\224 %s", deltabuff);

                gint tw = font_engine_string_measure(GLOBALS->wavefont_smaller, label);
                gint th = GLOBALS->wavefont_smaller->ascent + GLOBALS->wavefont_smaller->descent;
                gint pad_x = 5;
                gint pad_y = 2;
                gint box_w = tw + pad_x * 2;
                gint box_h = th + pad_y * 2;
                gint box_x = (gint)((left + right - box_w) * 0.5);
                gint box_y = GLOBALS->fontheight + 4;

                box_x = CLAMP(box_x, 2, MAX(2, GLOBALS->wavewidth - box_w - 2));

                cairo_set_source_rgba(cr,
                                      colors->timebar_background.r,
                                      colors->timebar_background.g,
                                      colors->timebar_background.b,
                                      0.92);
                cairo_rectangle(cr, box_x, box_y, box_w, box_h);
                cairo_fill(cr);

                cairo_set_source_rgba(cr,
                                      colors->marker_primary.r,
                                      colors->marker_primary.g,
                                      colors->marker_primary.b,
                                      0.85);
                cairo_set_line_width(cr, 1.0);
                cairo_rectangle(cr,
                                box_x + GLOBALS->cairo_050_offset,
                                box_y + GLOBALS->cairo_050_offset,
                                box_w - 1,
                                box_h - 1);
                cairo_stroke(cr);

                XXX_font_engine_draw_string(cr,
                                            GLOBALS->wavefont_smaller,
                                            &colors->marker_primary,
                                            box_x + pad_x,
                                            box_y + pad_y + GLOBALS->wavefont_smaller->ascent,
                                            label);
            }
            cairo_restore(cr);
        }
    }

    if (gw_marker_is_enabled(baseline_marker)) {
        GwTime baseline_pos = gw_marker_get_position(baseline_marker);
        if (baseline_pos >= GLOBALS->tims.start && baseline_pos <= GLOBALS->tims.last &&
            baseline_pos <= GLOBALS->tims.end) {
            xl = ((gdouble)(baseline_pos - GLOBALS->tims.start)) / pixstep; /* snap to integer */
            if ((xl >= 0) && (xl < GLOBALS->wavewidth)) {
                XXX_gdk_draw_line(cr,
                                  colors->marker_baseline,
                                  xl,
                                  GLOBALS->fontheight - 1,
                                  xl,
                                  GLOBALS->waveheight - 1);
            }
        }
    }

    if (gw_marker_is_enabled(primary_marker)) {
        GwTime primary_pos = gw_marker_get_position(primary_marker);
        if (primary_pos >= GLOBALS->tims.start && primary_pos <= GLOBALS->tims.last &&
            primary_pos <= GLOBALS->tims.end) {
            xl = ((gdouble)(primary_pos - GLOBALS->tims.start)) / pixstep; /* snap to integer */
            if ((xl >= 0) && (xl < GLOBALS->wavewidth)) {
                XXX_gdk_draw_line(cr,
                                  colors->marker_primary,
                                  xl,
                                  GLOBALS->fontheight - 1,
                                  xl,
                                  GLOBALS->waveheight - 1);
                primary_x = xl;
            }
        }
    }

    if ((GLOBALS->enable_ghost_marker || GLOBALS->in_button_press_wavewindow_c_1 == 3) &&
        GLOBALS->in_button_press_wavewindow_c_1 && gw_marker_is_enabled(ghost_marker)) {
        GwTime ghost_pos = gw_marker_get_position(ghost_marker);
        if ((ghost_pos >= GLOBALS->tims.start) && (ghost_pos <= GLOBALS->tims.last) &&
            (ghost_pos <= GLOBALS->tims.end)) {
            xl = ((gdouble)(ghost_pos - GLOBALS->tims.start)) / pixstep; /* snap to integer */
            if ((xl >= 0) && (xl < GLOBALS->wavewidth) && (xl != primary_x)) {
                XXX_gdk_draw_line(cr,
                                  colors->marker_primary,
                                  xl,
                                  GLOBALS->fontheight - 1,
                                  xl,
                                  GLOBALS->waveheight - 1);
                ghost_x = xl;
            }
        }
    }

    (void)ghost_x;
}

static void renderhash(GwWaveView *self,
                       cairo_t *cr,
                       GwWaveformColors *colors,
                       int x,
                       GwTime tim,
                       int timearray_encountered)
{
    (void)self;

    GwTime rborder;
    int fhminus2;
    int rhs;
    gdouble dx;
    gdouble hashoffset;
    int iter = 0;
    gdouble off = GLOBALS->cairo_050_offset;

    fhminus2 = GLOBALS->fontheight - 2;

    cairo_set_line_width(cr, 1.0);
    cairo_set_source_rgba(cr, colors->grid.r, colors->grid.g, colors->grid.b, colors->grid.a);
    cairo_move_to(cr, x + off, off);
    cairo_line_to(
        cr,
        x + off,
        (((!timearray_encountered) && (GLOBALS->display_grid) && (GLOBALS->enable_vert_grid))
             ? GLOBALS->waveheight
             : fhminus2) +
            off);

    if (tim != GLOBALS->tims.last) {
        rborder = (GLOBALS->tims.last - GLOBALS->tims.start) * GLOBALS->pxns;
        DEBUG(printf("Rborder: %lld, Wavewidth: %d\n", rborder, GLOBALS->wavewidth));
        if (rborder > GLOBALS->wavewidth)
            rborder = GLOBALS->wavewidth;
        if ((rhs = x + GLOBALS->pixelsperframe) > rborder)
            rhs = rborder;

        cairo_move_to(cr, x + off, GLOBALS->wavecrosspiece + off);
        cairo_line_to(cr, rhs + off, GLOBALS->wavecrosspiece + off);

        dx = x + (hashoffset = GLOBALS->hashstep);
        x = dx;

        while ((hashoffset < GLOBALS->pixelsperframe) && (x <= rhs) && (iter < 9)) {
            cairo_move_to(cr, x + off, GLOBALS->wavecrosspiece + off);
            cairo_line_to(cr, x + off, fhminus2 + off);

            hashoffset += GLOBALS->hashstep;
            dx = dx + GLOBALS->hashstep;
            if ((GLOBALS->pixelsperframe != 200) || (GLOBALS->hashstep != 10.0))
                iter++; /* fix any roundoff errors */
            x = dx;
        }
    }

    cairo_stroke(cr);
}

static void rendertimes(GwWaveView *self, cairo_t *cr, GwWaveformColors *colors)
{
    int lastx = -1000; /* arbitrary */
    int x, lenhalf;
    GwTime tim, rem;
    char timebuff[32];
    char prevover = 0;
    gdouble realx;
    int s_ctx_iter;
    int timearray_encountered = 0;
    static const double dashed1[] = {8.0, 8.0};

    tim = GLOBALS->tims.start;

    GLOBALS->tims.end = GLOBALS->tims.start + (((gdouble)GLOBALS->wavewidth) * GLOBALS->nspx);

    /***********/
    WAVE_STRACE_ITERATOR_FWD(s_ctx_iter)
    {
        const GwColor *gc;

        if (!s_ctx_iter) {
            gc = &colors->grid;
            cairo_set_dash(cr, dashed1, 0, 0);
        } else {
            gc = &colors->grid2;
            /* gdk_gc_set_line_attributes(gc, 1, GDK_LINE_ON_OFF_DASH, GDK_CAP_BUTT,
             * GDK_JOIN_BEVEL); */
            cairo_set_dash(cr, dashed1, sizeof(dashed1) / sizeof(dashed1[0]), 0);
        }

        cairo_set_source_rgba(cr, gc->r, gc->g, gc->b, gc->a);

        GLOBALS->strace_ctx = &GLOBALS->strace_windows[GLOBALS->strace_current_window = s_ctx_iter];

        if (GLOBALS->strace_ctx->timearray) {
            int pos, pos2;
            GwTime *t, tm;
            int y = GLOBALS->fontheight + 2;
            int oldx = -1;

            timearray_encountered = 1;

            pos = bsearch_timechain(GLOBALS->tims.start);
        top:
            if ((pos >= 0) && (pos < GLOBALS->strace_ctx->timearray_size)) {
                t = GLOBALS->strace_ctx->timearray + pos;
                for (; pos < GLOBALS->strace_ctx->timearray_size; t++, pos++) {
                    tm = *t;
                    if (tm >= GLOBALS->tims.start) {
                        if (tm <= GLOBALS->tims.end) {
                            x = (tm - GLOBALS->tims.start) * GLOBALS->pxns;
                            if (oldx == x) {
                                pos2 = bsearch_timechain(GLOBALS->tims.start +
                                                         (((gdouble)(x + 1)) * GLOBALS->nspx));
                                if (pos2 > pos) {
                                    pos = pos2;
                                    goto top;
                                } else
                                    continue;
                            }
                            oldx = x;

                            cairo_move_to(cr,
                                          x + GLOBALS->cairo_050_offset,
                                          y + GLOBALS->cairo_050_offset);
                            cairo_line_to(cr,
                                          x + GLOBALS->cairo_050_offset,
                                          GLOBALS->waveheight + GLOBALS->cairo_050_offset);
                        } else {
                            break;
                        }
                    }
                }
                cairo_stroke(cr);
            }
        }

        if (s_ctx_iter) {
            /* gdk_gc_set_line_attributes(gc, 1, GDK_LINE_SOLID, GDK_CAP_BUTT, GDK_JOIN_BEVEL); */
        }
    }

    GLOBALS->strace_ctx = &GLOBALS->strace_windows[GLOBALS->strace_current_window = 0];
    /***********/

    cairo_set_dash(cr, dashed1, 0, 0);

    if (GLOBALS->ruler_step && !timearray_encountered) {
        GwTime rhs =
            (GLOBALS->tims.end > GLOBALS->tims.last) ? GLOBALS->tims.last : GLOBALS->tims.end;
        GwTime low_x = (GLOBALS->tims.start - GLOBALS->ruler_origin) / GLOBALS->ruler_step;
        GwTime high_x = (rhs - GLOBALS->ruler_origin) / GLOBALS->ruler_step;
        GwTime iter_x, tm;
        int y = GLOBALS->fontheight + 2;
        int oldx = -1;

        cairo_set_source_rgba(cr, colors->grid.r, colors->grid.g, colors->grid.b, colors->grid.a);

        for (iter_x = low_x; iter_x <= high_x; iter_x++) {
            tm = GLOBALS->ruler_step * iter_x + GLOBALS->ruler_origin;
            x = (tm - GLOBALS->tims.start) * GLOBALS->pxns;
            if (oldx == x) {
                gdouble xd, offset, pixstep;
                GwTime newcurr;

                xd = x + 1; /* for pix time calc */

                pixstep = ((gdouble)GLOBALS->nsperframe) / ((gdouble)GLOBALS->pixelsperframe);
                newcurr = (GwTime)(offset = ((gdouble)GLOBALS->tims.start) + (xd * pixstep));

                if (offset - newcurr > 0.5) /* round to nearest integer ns */
                {
                    newcurr++;
                }

                low_x = (newcurr - GLOBALS->ruler_origin) / GLOBALS->ruler_step;
                if (low_x <= iter_x)
                    low_x = (iter_x + 1);
                iter_x = low_x;
                tm = GLOBALS->ruler_step * iter_x + GLOBALS->ruler_origin;
                x = (tm - GLOBALS->tims.start) * GLOBALS->pxns;
            }

            if (x >= GLOBALS->wavewidth)
                break;
            oldx = x;

            cairo_move_to(cr, x + GLOBALS->cairo_050_offset, y + GLOBALS->cairo_050_offset);
            cairo_line_to(cr,
                          x + GLOBALS->cairo_050_offset,
                          GLOBALS->waveheight + GLOBALS->cairo_050_offset);
        }
        cairo_stroke(cr);
    }

    /***********/

    DEBUG(printf("Ruler Start time: %" GW_TIME_FORMAT ", Finish time: %" GW_TIME_FORMAT "\n",
                 GLOBALS->tims.start,
                 GLOBALS->tims.end));

    x = 0;
    realx = 0;
    if (tim) {
        rem = tim % ((GwTime)GLOBALS->nsperframe);
        if (rem) {
            tim = tim - GLOBALS->nsperframe - rem;
            x = -GLOBALS->pixelsperframe - ((rem * GLOBALS->pixelsperframe) / GLOBALS->nsperframe);
            realx =
                -GLOBALS->pixelsperframe - ((rem * GLOBALS->pixelsperframe) / GLOBALS->nsperframe);
        }
    }

    int hash_timearray_encountered = timearray_encountered || (GLOBALS->ruler_step != 0);
    GwTime global_time_offset = gw_dump_file_get_global_time_offset(GLOBALS->dump_file);
    GwTimeDimension time_dimension = gw_dump_file_get_time_dimension(GLOBALS->dump_file);
    GwTimeRange *time_range = gw_dump_file_get_time_range(GLOBALS->dump_file);
    GwTime time_range_start = gw_time_range_get_start(time_range);

    for (;;) {
        renderhash(self, cr, colors, realx, tim, hash_timearray_encountered);

        if (tim + global_time_offset) {
            if (tim != time_range_start) {
                reformat_time(timebuff, time_trunc(tim) + global_time_offset, time_dimension);
            } else {
                timebuff[0] = 0;
            }
        } else {
            strcpy(timebuff, "0");
        }

        lenhalf = font_engine_string_measure(GLOBALS->wavefont, timebuff) >> 1;

        if (timebuff[0] != '\0' && (x - lenhalf >= lastx + 8)) {
            XXX_font_engine_draw_string(cr,
                                        GLOBALS->wavefont,
                                        &colors->timebar_text,
                                        x - lenhalf,
                                        GLOBALS->wavefont->ascent - 1,
                                        timebuff);
            lastx = x + lenhalf;
        }

        tim += GLOBALS->nsperframe;
        x += GLOBALS->pixelsperframe;
        realx += GLOBALS->pixelsperframe;
        if ((prevover) || (tim > GLOBALS->tims.last))
            break;
        if (x >= GLOBALS->wavewidth)
            prevover = 1;
    }
}

static void rendertimebar(GwWaveView *self, cairo_t *cr, GwWaveformColors *colors)
{
    gint width = gtk_widget_get_width(GTK_WIDGET(self));

    XXX_gdk_draw_rectangle(cr, colors->timebar_background, TRUE, 0, -1, width, GLOBALS->fontheight);
    rendertimes(self, cr, colors);
}

typedef struct
{
    cairo_t *cr;
    GwWaveformColors *colors;
} RenderBlackoutData;

static void renderblackout(GwTime start, GwTime end, gpointer user_data)
{
    RenderBlackoutData *data = user_data;

    gdouble pageinc = GLOBALS->wavewidth * GLOBALS->nspx;
    GwTime lhs = GLOBALS->tims.start;
    GwTime rhs = pageinc + lhs;

    if (start > rhs || end < lhs) {
        // skip out of bounds regions
        return;
    }

    GwTime lclip = start;
    GwTime rclip = end;

    if (lclip < lhs) {
        lclip = lhs;
    } else if (lclip > rhs) {
        lclip = rhs;
    }

    if (rclip < lhs) {
        rclip = lhs;
    }

    lclip -= lhs;
    rclip -= lhs;
    if (rclip > ((GLOBALS->wavewidth + 1) * GLOBALS->nspx)) {
        rclip = (GLOBALS->wavewidth + 1) * (GLOBALS->nspx);
    }

    XXX_gdk_draw_rectangle(data->cr,
                           data->colors->fill_x,
                           TRUE,
                           (((gdouble)lclip) * GLOBALS->pxns),
                           GLOBALS->fontheight,
                           (((gdouble)(rclip - lclip)) * GLOBALS->pxns),
                           GLOBALS->waveheight - GLOBALS->fontheight);
}

typedef struct
{
    GwWaveView *widget;
    cairo_t *cr;
    GwColor color;
    GwColor locked_color;
    GwColor timebar_bg;
    GwMarker *locked_marker;
    gboolean only_locked;
} DrawNamedMarkerData;

/* Small padlock badge drawn just below the ruler.  It deliberately lives in
 * the waveform overlay rather than behind the marker name so it cannot cover
 * labels belonging to neighbouring named markers. */
static void draw_locked_marker_badge(cairo_t *cr, const GwColor *color, gdouble x)
{
    const gdouble top = GLOBALS->fontheight + 2.0;
    const gdouble width = 8.0;
    const gdouble height = 7.0;

    cairo_save(cr);
    cairo_new_path(cr);
    cairo_set_source_rgba(cr, color->r, color->g, color->b, color->a);
    cairo_set_line_width(cr, 1.0);

    /* Shackle. */
    cairo_arc(cr, x, top + 2.5, 3.0, G_PI, 2.0 * G_PI);
    cairo_stroke(cr);

    /* Body. */
    cairo_rectangle(cr, x - width / 2.0, top + 2.5, width, height);
    cairo_fill(cr);

    cairo_restore(cr);
}

static void draw_named_marker(gpointer data, gpointer user_data)
{
    GwMarker *marker = data;
    DrawNamedMarkerData *draw_data = user_data;
    gboolean locked = (marker == draw_data->locked_marker);

    if (locked != draw_data->only_locked) {
        return;
    }

    if (!gw_marker_is_enabled(marker)) {
        return;
    }

    GwTime t = gw_marker_get_position(marker);
    if (t < GLOBALS->tims.start || t > GLOBALS->tims.last || t > GLOBALS->tims.end) {
        return;
    }

    gdouble pixstep = GLOBALS->nsperframe / GLOBALS->pixelsperframe;
    gint x = (t - GLOBALS->tims.start) / pixstep; /* snap to integer */

    if (x < 0 || x > gtk_widget_get_width(GTK_WIDGET(draw_data->widget))) {
        return;
    }

    cairo_t *cr = draw_data->cr;
    const GwColor *color = locked ? &draw_data->locked_color : &draw_data->color;

    static const double DASHES[] = {5.0, 3.0};
    if (locked) {
        /* The locked marker is solid and uses the primary-marker palette so it
         * stands apart from the dashed named markers. */
        cairo_set_dash(cr, NULL, 0, 0.0);
    } else {
        cairo_set_dash(cr, DASHES, G_N_ELEMENTS(DASHES), 0.0);
    }

    XXX_gdk_draw_line(cr, *color, x, GLOBALS->fontheight - 1, x, GLOBALS->waveheight - 1);
    cairo_set_dash(cr, NULL, 0, 0.0);

    const gchar *name = gw_marker_get_display_name(marker);
    gint text_width = font_engine_string_measure(GLOBALS->wavefont_smaller, name);
    gint text_height = GLOBALS->wavefont_smaller->ascent + GLOBALS->wavefont_smaller->descent;
    gint pad_x = 3;
    gint text_x = x - text_width / 2;
    gint text_y = GLOBALS->fontheight - 2;
    gint box_x = text_x - pad_x;
    gint box_y = text_y - GLOBALS->wavefont_smaller->ascent - 1;
    gint box_w = text_width + pad_x * 2;
    gint box_h = text_height + 2;

    /* Draw an opaque pill background matching the timebar so marker names
     * never collide illegibly with ruler timestamps underneath. */
    cairo_save(cr);
    cairo_set_source_rgba(cr,
                          draw_data->timebar_bg.r,
                          draw_data->timebar_bg.g,
                          draw_data->timebar_bg.b,
                          0.94);
    cairo_rectangle(cr, box_x, box_y, box_w, box_h);
    cairo_fill(cr);
    cairo_restore(cr);

    XXX_font_engine_draw_string(cr,
                                GLOBALS->wavefont_smaller,
                                color,
                                text_x,
                                text_y,
                                name);

    if (locked) {
        draw_locked_marker_badge(cr, color, (gdouble)x + GLOBALS->cairo_050_offset);
    }

    // if ((!GLOBALS->marker_names[i]) || (!GLOBALS->marker_names[i][0])) {
    //     XXX_font_engine_draw_string(
    //         cr,
    //         GLOBALS->wavefont_smaller,
    //         &gc,
    //         x - (font_engine_string_measure(GLOBALS->wavefont_smaller, nbuff) >> 1) + offset,
    //         GLOBALS->fontheight - 2 + offset,
    //         nbuff);
    // } else {
    //     int width = font_engine_string_measure(GLOBALS->wavefont_smaller,
    //     GLOBALS->marker_names[i]); if (blackout) /* blackout background so text is legible if
    //     overlaid with other
    //                      marker labels */
    //     {
    //         XXX_gdk_draw_rectangle(cr,
    //                                GLOBALS->rgb_gc.gc_timeb_wavewindow_c_1,
    //                                TRUE,
    //                                x - (width >> 1),
    //                                GLOBALS->fontheight - 2 - GLOBALS->wavefont_smaller->ascent,
    //                                width,
    //                                GLOBALS->wavefont_smaller->ascent +
    //                                    GLOBALS->wavefont_smaller->descent);
    //     }

    //     XXX_font_engine_draw_string(cr,
    //                                 GLOBALS->wavefont_smaller,
    //                                 &gc,
    //                                 xl - (width >> 1) + offset,
    //                                 GLOBALS->fontheight - 2 + offset,
    //                                 GLOBALS->marker_names[i]);
    // }
}

static void draw_named_markers(GwWaveView *self, cairo_t *cr, GwWaveformColors *colors)
{
    GwNamedMarkers *markers = gw_project_get_named_markers(GLOBALS->project);
    guint num_markers = gw_named_markers_get_number_of_markers(markers);
    GwMarker *locked_marker = NULL;

    if ((GLOBALS->named_marker_lock_idx >= 0) &&
        ((guint)GLOBALS->named_marker_lock_idx < num_markers)) {
        locked_marker =
            gw_named_markers_get(markers, (guint)GLOBALS->named_marker_lock_idx);
    }

    DrawNamedMarkerData data = {
        .widget = self,
        .cr = cr,
        .color = colors->marker_named,
        .locked_color = colors->marker_primary,
        .timebar_bg = colors->timebar_background,
        .locked_marker = locked_marker,
        .only_locked = FALSE,
    };

    /* Draw the locked marker last so its line and badge are not covered by
     * another named marker that happens to sit at the same position. */
    gw_named_markers_foreach(markers, draw_named_marker, &data);

    if (locked_marker != NULL) {
        data.only_locked = TRUE;
        draw_named_marker(locked_marker, &data);
    }
}

/* Make sure the offscreen trace surface matches the widget geometry and the
 * current scale factor.  The surface is kept in device pixels and has its
 * device scale set, so drawing and compositing happen in logical widget
 * coordinates while traces stay crisp on HiDPI displays. */
static gdouble wave_view_get_surface_scale(GwWaveView *self)
{
    GtkNative *native = gtk_widget_get_native(GTK_WIDGET(self));
    if (native != NULL) {
        GdkSurface *surface = gtk_native_get_surface(native);
        if (surface != NULL) {
            gdouble scale = gdk_surface_get_scale(surface);
            if (scale >= 1.0) {
                return scale;
            }
        }
    }

    gint int_scale = gtk_widget_get_scale_factor(GTK_WIDGET(self));
    return (int_scale >= 1) ? (gdouble)int_scale : 1.0;
}

static gboolean ensure_traces_surface(GwWaveView *self, gint width, gint height)
{
    gdouble scale;
    gint device_width;
    gint device_height;

    if ((width < 1) || (height < 1)) {
        return FALSE;
    }

    scale = wave_view_get_surface_scale(self);

    device_width = (gint)ceil((gdouble)width * scale);
    device_height = (gint)ceil((gdouble)height * scale);

    if ((self->traces_surface != NULL) && (self->surface_width == device_width) &&
        (self->surface_height == device_height) && (fabs(self->surface_scale - scale) < 1e-4)) {
        return TRUE;
    }

    g_clear_pointer(&self->traces_surface, cairo_surface_destroy);

    self->traces_surface =
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, device_width, device_height);

    if (cairo_surface_status(self->traces_surface) != CAIRO_STATUS_SUCCESS) {
        g_clear_pointer(&self->traces_surface, cairo_surface_destroy);
        self->surface_width = 0;
        self->surface_height = 0;
        self->surface_scale = 0.0;
        return FALSE;
    }

    cairo_surface_set_device_scale(self->traces_surface, scale, scale);

    self->surface_width = device_width;
    self->surface_height = device_height;
    self->surface_scale = scale;
    self->dirty = TRUE;

    return TRUE;
}

static void gw_wave_view_draw(GtkDrawingArea *area,
                              cairo_t *cr,
                              int width,
                              int height,
                              gpointer user_data)
{
    GwWaveView *self = GW_WAVE_VIEW(area);
    GwWaveformColors *colors;

    (void)user_data;

    if ((GLOBALS->notebook == NULL) || (GLOBALS->contexts == NULL)) {
        return;
    }

    gint page_num = gtk_notebook_get_current_page(GTK_NOTEBOOK(GLOBALS->notebook));

    if ((page_num < 0) || (page_num >= gtk_notebook_get_n_pages(GTK_NOTEBOOK(GLOBALS->notebook)))) {
        return;
    }

    set_GLOBALS((*GLOBALS->contexts)[page_num]);

    /* Keep the globals in sync with the drawing area for the active page. */
    GLOBALS->wavewidth = width;
    GLOBALS->waveheight = height;

    if (GLOBALS->color_theme == NULL) {
        cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
        cairo_paint(cr);
        return;
    }

    colors = gw_color_theme_get_waveform_colors(GLOBALS->color_theme);

    if (GLOBALS->project == NULL || GLOBALS->dump_file == NULL) {
        cairo_set_source_rgba(cr,
                            colors->background.r,
                            colors->background.g,
                            colors->background.b,
                            colors->background.a);
        cairo_paint(cr);

        return;
    }

    if (GLOBALS->black_and_white) {
        colors = gw_waveform_colors_new_black_and_white();
    }

    if (!ensure_traces_surface(self, width, height)) {
        cairo_set_source_rgba(cr,
                              colors->background.r,
                              colors->background.g,
                              colors->background.b,
                              colors->background.a);
        cairo_paint(cr);

        if (GLOBALS->black_and_white) {
            g_free(colors);
        }

        return;
    }

    if (self->dirty) {
        // GTimer *timer = g_timer_new();

        GLOBALS->tims.end = GLOBALS->tims.start + GLOBALS->nspx * GLOBALS->wavewidth;

        cairo_t *traces_cr = cairo_create(self->traces_surface);

        cairo_set_operator(traces_cr, CAIRO_OPERATOR_SOURCE);
        cairo_set_source_rgba(traces_cr, 0.0, 0.0, 0.0, 0.0);
        cairo_paint(traces_cr);
        cairo_set_operator(traces_cr, CAIRO_OPERATOR_OVER);

        cairo_set_line_width(traces_cr, GLOBALS->cr_line_width);
        cairo_set_line_cap(traces_cr, CAIRO_LINE_CAP_SQUARE);

        GwBlackoutRegions *blackout_regions = gw_dump_file_get_blackout_regions(GLOBALS->dump_file);

        RenderBlackoutData data = {.cr = traces_cr, .colors = colors};
        gw_blackout_regions_foreach(blackout_regions, renderblackout, &data);

        if (GLOBALS->disable_antialiasing) {
            cairo_set_antialias(traces_cr, CAIRO_ANTIALIAS_NONE);
        }
        gw_wave_view_render_traces(self, traces_cr);

        cairo_destroy(traces_cr);

        // gdouble time = g_timer_elapsed(timer, NULL);
        // g_printerr("Draw: %f\n", time);
        // g_timer_destroy(timer);

        self->dirty = FALSE;
    }

    if (GLOBALS->disable_antialiasing) {
        cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    }

    cairo_set_source_rgba(cr,
                          colors->background.r,
                          colors->background.g,
                          colors->background.b,
                          colors->background.a);
    cairo_paint(cr);

    rendertimebar(self, cr, colors);

    cairo_set_source_surface(cr, self->traces_surface, 0.0, 0.0);
    cairo_paint(cr);

    cairo_set_line_width(cr, GLOBALS->cr_line_width);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_SQUARE);

    draw_marker(self, cr, colors);
    draw_named_markers(self, cr, colors);

    /* seems to cause a conflict flipping back so don't! */
    /* set_GLOBALS(g_old); */

    update_dual();

    // TODO: check
    // if (gesture_filter_set)
    //     gesture_filter_set = 0;

    if (GLOBALS->black_and_white) {
        g_free(colors);
    }
}

static void gw_wave_view_size_allocate(GtkWidget *widget, int width, int height, int baseline)
{
    GwWaveView *self = GW_WAVE_VIEW(widget);
    gboolean switched = FALSE;
    struct Global *g_old = GLOBALS;

    GTK_WIDGET_CLASS(gw_wave_view_parent_class)->size_allocate(widget, width, height, baseline);

    if ((width < 1) || (height < 1)) {
        return;
    }

    if ((GLOBALS->notebook != NULL) && (GLOBALS->contexts != NULL)) {
        gint page_num = gtk_notebook_get_current_page(GTK_NOTEBOOK(GLOBALS->notebook));

        if ((page_num >= 0) &&
            (page_num < gtk_notebook_get_n_pages(GTK_NOTEBOOK(GLOBALS->notebook)))) {
            set_GLOBALS((*GLOBALS->contexts)[page_num]);
            switched = TRUE;
        }
    }

    if (GLOBALS->wavearea != widget) {
        if (switched) {
            set_GLOBALS(g_old);
        }
        return;
    }

    gboolean size_changed =
        (GLOBALS->wavewidth != width) || (GLOBALS->waveheight != height);

    GLOBALS->wavewidth = width;
    GLOBALS->waveheight = height;

    if (size_changed) {
        /* The cached traces are tied to the old geometry.  Invalidate them
         * here; they are recreated at the current scale factor by the next
         * draw, which also covers scale-factor changes when the window is
         * moved between monitors. */
        g_clear_pointer(&self->traces_surface, cairo_surface_destroy);
        self->surface_width = 0;
        self->surface_height = 0;
        self->surface_scale = 0;
        self->dirty = TRUE;

        wave_view_configure(self, width, height);

        gtk_widget_queue_draw(widget);
    }

    if (switched) {
        set_GLOBALS(g_old);
    }
}

static void gw_wave_view_dispose(GObject *object)
{
    GwWaveView *self = GW_WAVE_VIEW(object);

    g_clear_pointer(&self->traces_surface, cairo_surface_destroy);
    self->surface_width = 0;
    self->surface_height = 0;
    self->surface_scale = 0;

    G_OBJECT_CLASS(gw_wave_view_parent_class)->dispose(object);
}

static void gw_wave_view_class_init(GwWaveViewClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS(klass);
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);

    object_class->dispose = gw_wave_view_dispose;
    widget_class->size_allocate = gw_wave_view_size_allocate;
}

static void gw_wave_view_scale_factor_changed(GObject *object,
                                              GParamSpec *pspec,
                                              gpointer user_data)
{
    GwWaveView *self = GW_WAVE_VIEW(object);

    (void)pspec;
    (void)user_data;

    /* Moving the window between monitors with different scale factors must
     * recreate the trace cache at the new resolution, otherwise the cached
     * waveform would be resampled and look blurry. */
    g_clear_pointer(&self->traces_surface, cairo_surface_destroy);
    self->surface_width = 0;
    self->surface_height = 0;
    self->surface_scale = 0;
    self->dirty = TRUE;

    gtk_widget_queue_draw(GTK_WIDGET(self));
}

static void gw_wave_view_init(GwWaveView *self)
{
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(self), gw_wave_view_draw, self, NULL);

    g_signal_connect(self,
                     "notify::scale-factor",
                     G_CALLBACK(gw_wave_view_scale_factor_changed),
                     NULL);

    self->dirty = TRUE;
}

GtkWidget *gw_wave_view_new(void)
{
    return g_object_new(GW_TYPE_WAVE_VIEW, NULL);
}

void gw_wave_view_force_redraw(GwWaveView *self)
{
    g_return_if_fail(GW_IS_WAVE_VIEW(self));

    self->dirty = TRUE;
    gtk_widget_queue_draw(GTK_WIDGET(self));
}
