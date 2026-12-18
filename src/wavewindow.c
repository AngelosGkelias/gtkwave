/*
 * Copyright (c) Tony Bybell 1999-2019.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include <config.h>
#include "globals.h"
#include "gtk23compat.h"
#include "currenttime.h"
#include "pixmaps.h"
#include "symbol.h"
#include "bsearch.h"
#include "color.h"
#include "rc.h"
#include "strace.h"
#include "debug.h"
#include "main.h"
#include "signal_list.h"
#include "gw-wave-view.h"

#if !defined _ISOC99_SOURCE
#define _ISOC99_SOURCE 1
#endif
#include <math.h>

#define WAVE_CAIRO_050_OFFSET (GLOBALS->cairo_050_offset)

static const GdkModifierType bmask[4] = {0,
                                         GDK_BUTTON1_MASK,
                                         0,
                                         GDK_BUTTON3_MASK}; /* button 1, 3 press/rel encodings */

/******************************************************************/

/******************************************************************/
static int gesture_filter_cnt = 0; /* to prevent floods of gesture events before next draw */
static int gesture_in_zoom = 0; /* for suppression of filtering of redraws: indicates zoom state
                                   change, service_hslider() decrements this */

/******************************************************************/

void XXX_gdk_draw_line(cairo_t *cr, GwColor color, gint _x1, gint _y1, gint _x2, gint _y2)
{
    cairo_set_source_rgba(cr, color.r, color.g, color.b, color.a);
    cairo_move_to(cr, _x1 + WAVE_CAIRO_050_OFFSET, _y1 + WAVE_CAIRO_050_OFFSET);
    cairo_line_to(cr, _x2 + WAVE_CAIRO_050_OFFSET, _y2 + WAVE_CAIRO_050_OFFSET);
    cairo_stroke(cr);
}

void XXX_gdk_set_color(cairo_t *cr, GwColor color)
{
    cairo_set_source_rgba(cr, color.r, color.g, color.b, color.a);
}

void XXX_gdk_draw_line2(cairo_t *cr, gint _x1, gint _y1, gint _x2, gint _y2)
{
    cairo_move_to(cr, _x1 + WAVE_CAIRO_050_OFFSET, _y1 + WAVE_CAIRO_050_OFFSET);
    cairo_line_to(cr, _x2 + WAVE_CAIRO_050_OFFSET, _y2 + WAVE_CAIRO_050_OFFSET);
}

void XXX_gdk_draw_rectangle(cairo_t *cr,
                            GwColor color,
                            gboolean filled,
                            gint _x1,
                            gint _y1,
                            gint _w,
                            gint _h)
{
    cairo_set_source_rgba(cr, color.r, color.g, color.b, color.a);
    if (filled) {
        cairo_rectangle(cr, _x1, _y1, _w, _h);
        cairo_fill(cr);
    } else {
        cairo_rectangle(cr, _x1 + WAVE_CAIRO_050_OFFSET, _y1 + WAVE_CAIRO_050_OFFSET, _w, _h);
        cairo_stroke(cr);
    }
}

/*
 * aldec-like "snap" feature...
 */
GwTime cook_markertime(GwTime marker, gint x, gint y)
{
    int i, num_traces_displayable;
    GwTrace *t = NULL;
    GwTime lft, rgh;
    char lftinv, rghinv;
    gdouble xlft, xrgh;
    gdouble xlftd, xrghd;
    GwTime closest_named = MAX_HISTENT_TIME;
    gint xold = x, yold = y;
    GwTrace t_trans;

    if (!GLOBALS->cursor_snap)
        return (marker);

    /* potential snapping to a named marker time */
    GwNamedMarkers *markers = gw_project_get_named_markers(GLOBALS->project);
    GwMarker *closest_marker = gw_named_markers_find_closest(markers, marker, &closest_named);
    closest_named = ABS(closest_named);

    gint wavearea_height = GLOBALS->waveheight;

    if (wavearea_height < 1) {
        wavearea_height = gtk_widget_get_height(GLOBALS->wavearea);
    }

    num_traces_displayable = wavearea_height / (GLOBALS->fontheight);
    num_traces_displayable--; /* for the time trace that is always there */

    y -= GLOBALS->fontheight;
    if (y < 0)
        y = 0;
    y /= GLOBALS->fontheight; /* y now indicates the trace in question */
    if (y > num_traces_displayable)
        y = num_traces_displayable;

    t = gw_signal_list_get_trace(GW_SIGNAL_LIST(GLOBALS->signalarea), 0);
    for (i = 0; i < y; i++) {
        if (!t)
            goto bot;
        t = GiveNextTrace(t);
    }

    if (!t)
        goto bot;
    if ((t->flags & (/*TR_BLANK|*/ TR_EXCLUDE))) /* TR_BLANK removed because of transaction handling
                                                    below... */
    {
        t = NULL;
        goto bot;
    }

    if (t->flags & (TR_BLANK | TR_ANALOG_BLANK_STRETCH)) /* seek to real xact trace if present... */
    {
        GwTrace *tscan = t;
        int bcnt = 0;
        while ((tscan) && (tscan = GivePrevTrace(tscan))) {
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

        if ((tscan) && (tscan->vector)) {
            GwBitVector *bv = tscan->n.vec;
            do {
                bv = bv->transaction_chain; /* correlate to blank trace */
            } while (bv && (bcnt--));
            if (bv) {
                memcpy(&t_trans, tscan, sizeof(GwTrace)); /* substitute into a synthetic trace */
                t_trans.n.vec = bv;
                t_trans.vector = 1;

                t_trans.name = bv->bvname;
                if (GLOBALS->hier_max_level)
                    t_trans.name = hier_extract(t_trans.name, GLOBALS->hier_max_level);

                t = &t_trans;
                goto process_trace;
            }
        }
    }

    if ((t->flags & TR_BLANK)) {
        t = NULL;
        goto bot;
    }

    if (t->flags & TR_ANALOG_BLANK_STRETCH) /* seek to real analog trace if present... */
    {
        while ((t) && (t = GivePrevTrace(t))) {
            if (!(t->flags & TR_ANALOG_BLANK_STRETCH)) {
                if (t->flags & TR_ANALOGMASK) {
                    break; /* found it */
                } else {
                    t = NULL;
                }
            }
        }
    }
    if (!t)
        goto bot;

process_trace:
    if (t->vector) {
        GwVectorEnt *v = bsearch_vector(t->n.vec, marker - t->shift);
        GwVectorEnt *v2 = v ? v->next : NULL;

        if ((!v) || (!v2))
            goto bot; /* should never happen */

        lft = v->time;
        rgh = v2->time;
    } else {
        GwHistEnt *h = bsearch_node(t->n.nd, marker - t->shift);
        GwHistEnt *h2 = h ? h->next : NULL;

        if ((!h) || (!h2))
            goto bot; /* should never happen */

        lft = h->time;
        rgh = h2->time;
    }

    lftinv = (lft < (GLOBALS->tims.start - t->shift)) || (lft >= (GLOBALS->tims.end - t->shift)) ||
             (lft >= (GLOBALS->tims.last - t->shift));
    rghinv = (rgh < (GLOBALS->tims.start - t->shift)) || (rgh >= (GLOBALS->tims.end - t->shift)) ||
             (rgh >= (GLOBALS->tims.last - t->shift));

    xlft = (lft + t->shift - GLOBALS->tims.start) * GLOBALS->pxns;
    xrgh = (rgh + t->shift - GLOBALS->tims.start) * GLOBALS->pxns;

    xlftd = xlft - x;
    if (xlftd < (gdouble)0.0)
        xlftd = ((gdouble)0.0) - xlftd;

    xrghd = xrgh - x;
    if (xrghd < (gdouble)0.0)
        xrghd = ((gdouble)0.0) - xrghd;

    if (xlftd <= xrghd) {
        if ((!lftinv) && (xlftd <= GLOBALS->cursor_snap)) {
            if (closest_marker != NULL) {
                if ((closest_named * GLOBALS->pxns) < xlftd) {
                    marker = gw_marker_get_position(closest_marker);
                    goto xit;
                }
            }

            marker = lft + t->shift;
            goto xit;
        }
    } else {
        if ((!rghinv) && (xrghd <= GLOBALS->cursor_snap)) {
            if (closest_marker != NULL) {
                if ((closest_named * GLOBALS->pxns) < xrghd) {
                    marker = gw_marker_get_position(closest_marker);
                    goto xit;
                }
            }

            marker = rgh + t->shift;
            goto xit;
        }
    }

bot:
    if (closest_marker != NULL) {
        if ((closest_named * GLOBALS->pxns) <= GLOBALS->cursor_snap) {
            marker = gw_marker_get_position(closest_marker);
        }
    }

xit:
    GLOBALS->mouseover_counter = -1;
    move_mouseover(t, xold, yold, marker);
    return (marker);
}

static void sync_marker(void)
{
    GwMarker *primary_marker = gw_project_get_primary_marker(GLOBALS->project);

    if ((GLOBALS->tims.prevmarker == -1) && gw_marker_is_enabled(primary_marker)) {
        GLOBALS->signalwindow_width_dirty = 1;
    } else if (gw_marker_is_enabled(primary_marker) && (GLOBALS->tims.prevmarker != -1)) {
        GLOBALS->signalwindow_width_dirty = 1;
    }
    // TODO: don't use sentinel value for disabled marker
    GLOBALS->tims.prevmarker =
        gw_marker_is_enabled(primary_marker) ? gw_marker_get_position(primary_marker) : -1;

    /* additional case for race conditions with MaxSignalLength */
    if (((GLOBALS->tims.resizemarker == -1) || (GLOBALS->tims.resizemarker2 == -1)) &&
        (GLOBALS->tims.resizemarker != GLOBALS->tims.resizemarker2)) {
        GLOBALS->signalwindow_width_dirty = 1;
    }
}

static void service_hslider(GtkWidget *text, gpointer data)
{
    (void)text;
    (void)data;

    DEBUG(printf("Wave HSlider Moved\n"));

    if (GLOBALS->wavewidth < 1) {
        return;
    }

#ifdef WAVE_ALLOW_GTK3_GESTURE_EVENT
    GwTime old_start = GLOBALS->tims.start;
#endif
    GtkAdjustment *hadj = GTK_ADJUSTMENT(GLOBALS->wave_hslider);

    if (!GLOBALS->tims.timecache) {
        GLOBALS->tims.start = time_trunc(gtk_adjustment_get_value(hadj));
    } else {
        GLOBALS->tims.start = time_trunc(GLOBALS->tims.timecache);
        GLOBALS->tims.timecache = 0; /* reset */
    }

    if (GLOBALS->tims.start < GLOBALS->tims.first)
        GLOBALS->tims.start = GLOBALS->tims.first;
    else if (GLOBALS->tims.start > GLOBALS->tims.last)
        GLOBALS->tims.start = GLOBALS->tims.last;

    GLOBALS->tims.laststart = GLOBALS->tims.start;

#ifdef WAVE_ALLOW_GTK3_GESTURE_EVENT
    if ((gesture_in_zoom) || (!GLOBALS->swipe_init_time) ||
        (GLOBALS->wavearea_gesture_swipe_velocity_x == 0.0) ||
        (old_start != GLOBALS->tims.start)) /* cut down on redundant draws when swiping
                                             */
#endif
    {
        gw_wave_view_force_redraw(GW_WAVE_VIEW(GLOBALS->wavearea));
    }
#ifdef WAVE_ALLOW_GTK3_GESTURE_EVENT
    if (gesture_in_zoom)
        gesture_in_zoom--;
#endif
}

#ifndef WAVE_GTK3_SIZE_ALLOCATE_WORKAROUND_WAVE_VSLIDER
static
#endif
    void
    service_vslider(GtkAdjustment *sadj, gpointer data)
{
    (void)data;

    gw_wave_view_force_redraw(GW_WAVE_VIEW(GLOBALS->wavearea));

    GLOBALS->old_wvalue = gtk_adjustment_get_value(sadj);
}

void button_press_release_common(void)
{
    sync_marker();
    gw_signal_list_force_redraw(GW_SIGNAL_LIST(GLOBALS->signalarea));
}

static void button_motion_common(gint xin, gint yin, int pressrel, int is_button_2)
{
    gdouble x, offset, pixstep;
    GwTime newcurr;

    if (xin < 0)
        xin = 0;
    if (xin > (GLOBALS->wavewidth - 1))
        xin = (GLOBALS->wavewidth - 1);

    x = xin; /* for pix time calc */

    pixstep = ((gdouble)GLOBALS->nsperframe) / ((gdouble)GLOBALS->pixelsperframe);
    newcurr = (GwTime)(offset = ((gdouble)GLOBALS->tims.start) + (x * pixstep));

    if (offset - newcurr > 0.5) /* round to nearest integer ns */
    {
        newcurr++;
    }

    if (newcurr > GLOBALS->tims.last) /* sanity checking */
    {
        newcurr = GLOBALS->tims.last;
    }
    if (newcurr > GLOBALS->tims.end) {
        newcurr = GLOBALS->tims.end;
    }
    if (newcurr < GLOBALS->tims.start) {
        newcurr = GLOBALS->tims.start;
    }

    GwTimeRange *time_range = gw_dump_file_get_time_range(GLOBALS->dump_file);

    newcurr = time_trunc(newcurr);
    if (newcurr < 0)
        newcurr = gw_time_range_get_start(time_range); /* prevents marker from disappearing? */

    if (!is_button_2) {
        GwTime markertime = cook_markertime(newcurr, xin, yin);

        GwMarker *primary_marker = gw_project_get_primary_marker(GLOBALS->project);
        GwMarker *ghost_marker = gw_project_get_ghost_marker(GLOBALS->project);

        gw_marker_set_position(primary_marker, markertime);
        gw_marker_set_enabled(primary_marker, markertime >= 0); // TODO: don't use sentinel values

        update_time_box();
        if (!gw_marker_is_enabled(ghost_marker)) {
            gw_marker_set_position(ghost_marker, time_trunc(newcurr));
            gw_marker_set_enabled(ghost_marker, TRUE);
        }

        if ((pressrel) || (GLOBALS->constant_marker_update)) {
            button_press_release_common();
        }
    } else {
        GwMarker *baseline_marker = gw_project_get_baseline_marker(GLOBALS->project);

        if (!gw_marker_is_enabled(baseline_marker) || is_button_2 < 0) {
            gw_marker_set_position(baseline_marker, cook_markertime(newcurr, xin, yin));
            gw_marker_set_enabled(baseline_marker, TRUE);
        } else {
            gw_marker_set_enabled(baseline_marker, FALSE);
        }

        update_time_box();
        // gw_wave_view_force_redraw(GW_WAVE_VIEW(GLOBALS->wavearea));
    }

    gtk_widget_queue_draw(GLOBALS->wavearea);
}

static gdouble wavearea_pointer_x = 0.0;
static gdouble wavearea_pointer_y = 0.0;

static gdouble wavearea_edge_x = 0.0;
static gdouble wavearea_edge_y = 0.0;
static GdkModifierType wavearea_edge_state = 0;
static guint wavearea_edge_timer = 0;
static struct Global *wavearea_edge_context = NULL;
static gboolean wavearea_drag_active = FALSE;
static GdkModifierType wavearea_drag_state = 0;

static void wavearea_stop_edge_scroll(void)
{
    if (wavearea_edge_timer) {
        g_source_remove(wavearea_edge_timer);
        wavearea_edge_timer = 0;
    }
    wavearea_edge_context = NULL;
}

static gboolean motion_notify_common(gdouble xin, gdouble yin, GdkModifierType state);

static gboolean wavearea_edge_scroll_tick(gpointer user_data)
{
    struct Global *g_old = GLOBALS;
    gboolean scrolled;

    (void)user_data;

    if (wavearea_edge_context == NULL) {
        return G_SOURCE_REMOVE;
    }

    set_GLOBALS(wavearea_edge_context);

    if ((!GLOBALS->in_button_press_wavewindow_c_1) || (!GLOBALS->wave_scrolling)) {
        wavearea_stop_edge_scroll();
        set_GLOBALS(g_old);
        return G_SOURCE_REMOVE;
    }

    scrolled = motion_notify_common(wavearea_edge_x, wavearea_edge_y, wavearea_edge_state);

    if (!scrolled) {
        wavearea_stop_edge_scroll();
        set_GLOBALS(g_old);
        return G_SOURCE_REMOVE;
    }

    set_GLOBALS(g_old);
    return G_SOURCE_CONTINUE;
}

static gboolean motion_notify_common(gdouble xin, gdouble yin, GdkModifierType state)
{
    gdouble x, y, pixstep, offset;
    GwTime newcurr;
    int scrolled = 0;
    gdouble raw_x = xin;

    y = yin;

    if (xin < 0)
        xin = 0;
    if (xin > (GLOBALS->wavewidth - 1))
        xin = (GLOBALS->wavewidth - 1);

    x = xin; /* for pix time calc */

    GwMarker *primary_marker = gw_project_get_primary_marker(GLOBALS->project);
    GwMarker *baseline_marker = gw_project_get_baseline_marker(GLOBALS->project);
    GwMarker *ghost_marker = gw_project_get_ghost_marker(GLOBALS->project);

    if ((state & bmask[GLOBALS->in_button_press_wavewindow_c_1]) && (GLOBALS->in_button_press_wavewindow_c_1)) /* needed for retargeting in AIX/X11 */
    {
        if (raw_x < 0) {
            if (GLOBALS->wave_scrolling)
                if (GLOBALS->tims.start > GLOBALS->tims.first) {
                    if (GLOBALS->nsperframe < 10) {
                        GLOBALS->tims.start -= GLOBALS->nsperframe;
                    } else {
                        GLOBALS->tims.start -= (GLOBALS->nsperframe / 10);
                    }
                    if (GLOBALS->tims.start < GLOBALS->tims.first)
                        GLOBALS->tims.start = GLOBALS->tims.first;

                    GLOBALS->tims.timecache = GLOBALS->tims.start;
                    GwTime markertime = time_trunc(GLOBALS->tims.start);

                    gw_marker_set_position(primary_marker, markertime);
                    gw_marker_set_enabled(primary_marker, TRUE);

                    gtk_adjustment_set_value(GTK_ADJUSTMENT(GLOBALS->wave_hslider), markertime);

                    g_signal_emit_by_name(GTK_ADJUSTMENT(GLOBALS->wave_hslider), "changed");
                    g_signal_emit_by_name(GTK_ADJUSTMENT(GLOBALS->wave_hslider), "value_changed");
                    scrolled = 1;
                }
            x = 0;
        } else if (raw_x > GLOBALS->wavewidth) {
            if (GLOBALS->wave_scrolling)
                if (GLOBALS->tims.start != GLOBALS->tims.last) {
                    gdouble pageinc;

                    pageinc = ((gdouble)GLOBALS->wavewidth) * GLOBALS->nspx;

                    if (GLOBALS->nsperframe < 10) {
                        GLOBALS->tims.start += GLOBALS->nsperframe;
                    } else {
                        GLOBALS->tims.start += (GLOBALS->nsperframe / 10);
                    }

                    if (GLOBALS->tims.start > GLOBALS->tims.last - pageinc + 1)
                        GLOBALS->tims.start = time_trunc(GLOBALS->tims.last - pageinc + 1);
                    if (GLOBALS->tims.start < GLOBALS->tims.first)
                        GLOBALS->tims.start = GLOBALS->tims.first;

                    GwTime markertime = time_trunc(GLOBALS->tims.start + pageinc);
                    if (markertime > GLOBALS->tims.last) {
                        markertime = GLOBALS->tims.last;
                    }

                    gw_marker_set_position(primary_marker, markertime);
                    gw_marker_set_enabled(primary_marker, TRUE);

                    gtk_adjustment_set_value(GTK_ADJUSTMENT(GLOBALS->wave_hslider),
                                             GLOBALS->tims.timecache = GLOBALS->tims.start);

                    g_signal_emit_by_name(GTK_ADJUSTMENT(GLOBALS->wave_hslider), "changed");
                    g_signal_emit_by_name(GTK_ADJUSTMENT(GLOBALS->wave_hslider), "value_changed");
                    scrolled = 1;
                }
            x = GLOBALS->wavewidth - 1;
        }
    } else if ((state & GDK_BUTTON2_MASK) && gw_marker_is_enabled(baseline_marker)) {
        button_motion_common(x, y, 0, -1); /* neg one says don't clear tims.baseline */
    }

    pixstep = ((gdouble)GLOBALS->nsperframe) / ((gdouble)GLOBALS->pixelsperframe);
    offset = x * pixstep;
    newcurr = GLOBALS->tims.start + (GwTime)floor(offset + 0.5);

    if (newcurr > GLOBALS->tims.last)
        newcurr = GLOBALS->tims.last;

    if (newcurr != GLOBALS->prevtim_wavewindow_c_1) {
        update_currenttime(time_trunc(newcurr));
        GLOBALS->prevtim_wavewindow_c_1 = newcurr;
    }

    if (state & bmask[GLOBALS->in_button_press_wavewindow_c_1]) {
        button_motion_common(x, y, 0, 0);
    }

    /* warp selected signals if CTRL is pressed */
#ifdef MAC_INTEGRATION
    if ((state & GDK_ALT_MASK) && (state & GDK_BUTTON1_MASK))
#else
    if ((state & GDK_CONTROL_MASK) && (state & GDK_BUTTON1_MASK))
#endif
    {
        int warp = 0;
        GwTrace *t = (GLOBALS->use_gestures > 0) ? NULL : GLOBALS->traces.first;
        GwTime gt, delta;

        while (t) {
            if (t->flags & TR_HIGHLIGHT) {
                warp++;

                if (!t->shift_drag_valid) {
                    t->shift_drag = t->shift;
                    t->shift_drag_valid = 1;
                }

                gt = t->shift_drag +
                     (gw_marker_get_position(primary_marker) - gw_marker_get_position(ghost_marker));

                if (gt < 0) {
                    delta = GLOBALS->tims.first - GLOBALS->tims.last;
                    if (gt < delta)
                        gt = delta;
                } else if (gt > 0) {
                    delta = GLOBALS->tims.last - GLOBALS->tims.first;
                    if (gt > delta)
                        gt = delta;
                }
                t->shift = gt;
            }

            t = t->t_next;
        }

        if (warp) {
            /* commented out to reduce on visual noise...

                                    GLOBALS->signalwindow_width_dirty = 1;
                                    MaxSignalLength(  );

            ...commented out to reduce on visual noise */

            gw_signal_list_force_redraw(GW_SIGNAL_LIST(GLOBALS->signalarea));
            gw_wave_view_force_redraw(GW_WAVE_VIEW(GLOBALS->wavearea));
        }
    }

    if (scrolled) {
        if (GLOBALS->in_button_press_wavewindow_c_1 && GLOBALS->wave_scrolling) {
            wavearea_edge_x = raw_x;
            wavearea_edge_y = y;
            wavearea_edge_state = state;
            wavearea_edge_context = GLOBALS;
            if (!wavearea_edge_timer) {
                wavearea_edge_timer = g_timeout_add(30, wavearea_edge_scroll_tick, NULL);
            }
        }
    } else if (wavearea_edge_timer && (!wavearea_drag_active)) {
        wavearea_stop_edge_scroll();
    }

    return scrolled;
}

static void wavearea_motion_event(GtkEventControllerMotion *controller,
                                  gdouble x,
                                  gdouble y,
                                  gpointer user_data)
{
    GdkModifierType state;

    (void)user_data;

    wavearea_pointer_x = x;
    wavearea_pointer_y = y;

    if (wavearea_drag_active) {
        return;
    }

    state = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(controller));
    motion_notify_common(x, y, state);
}

static void wavearea_scroll_vertical_rows(gdouble delta_rows)
{
    if (!GLOBALS->signalarea || delta_rows == 0.0) {
        return;
    }

    GtkAdjustment *vadj = gw_signal_list_get_vadjustment(GW_SIGNAL_LIST(GLOBALS->signalarea));
    if (!vadj) {
        return;
    }

    gdouble lower = gtk_adjustment_get_lower(vadj);
    gdouble upper = gtk_adjustment_get_upper(vadj);
    gdouble page = gtk_adjustment_get_page_size(vadj);
    gdouble max_val = MAX(lower, upper - page);
    gdouble target = CLAMP(gtk_adjustment_get_value(vadj) + delta_rows, lower, max_val);

    gtk_adjustment_set_value(vadj, target);
}

static void wavearea_pan_by_time(GwTime delta_time)
{
    if (delta_time == 0 || !GLOBALS->wave_hslider) {
        return;
    }

    GwTime page = (GwTime)(((gdouble)GLOBALS->wavewidth) * GLOBALS->nspx);
    GwTime max_start = GLOBALS->tims.last - page + 1;
    if (max_start < GLOBALS->tims.first) {
        max_start = GLOBALS->tims.first;
    }

    GwTime target = GLOBALS->tims.start + delta_time;
    if (target < GLOBALS->tims.first) {
        target = GLOBALS->tims.first;
    } else if (target > max_start) {
        target = max_start;
    }

    if (target == GLOBALS->tims.start) {
        return;
    }

    GLOBALS->tims.start = target;
    GLOBALS->tims.laststart = target;
    GLOBALS->tims.timecache = target;
    gtk_adjustment_set_value(GTK_ADJUSTMENT(GLOBALS->wave_hslider), (gdouble)target);
    gw_wave_view_force_redraw(GW_WAVE_VIEW(GLOBALS->wavearea));
}

/*
 * Sane code starts here... :)
 * TomB 05Feb2012
 */

#define SANE_INCREMENT 0.25
/* don't want to increment a whole page thereby completely losing where I am... */

void alt_move_left(gboolean fine_scroll)
{
    GwTime ntinc, ntfrac;

    ntinc = (GwTime)(((gdouble)GLOBALS->wavewidth) *
                     GLOBALS->nspx); /* really don't need this var but the speed of ui code is
                                        human dependent.. */
    ntfrac = ntinc * GLOBALS->page_divisor * (SANE_INCREMENT / (fine_scroll ? 8.0 : 1.0));
    if (!ntfrac)
        ntfrac = 1;

    if ((GLOBALS->tims.start - ntfrac) > GLOBALS->tims.first)
        GLOBALS->tims.timecache = GLOBALS->tims.start - ntfrac;
    else
        GLOBALS->tims.timecache = GLOBALS->tims.first;

    gtk_adjustment_set_value(GTK_ADJUSTMENT(GLOBALS->wave_hslider), GLOBALS->tims.timecache);
    time_update();

    DEBUG(printf("Alternate move left\n"));
}

void alt_move_right(gboolean fine_scroll)
{
    GwTime ntinc, ntfrac;

    ntinc = (GwTime)(((gdouble)GLOBALS->wavewidth) * GLOBALS->nspx);
    ntfrac = ntinc * GLOBALS->page_divisor * (SANE_INCREMENT / (fine_scroll ? 8.0 : 1.0));
    if (!ntfrac)
        ntfrac = 1;

    if ((GLOBALS->tims.start + ntfrac) < (GLOBALS->tims.last - ntinc + 1)) {
        GLOBALS->tims.timecache = GLOBALS->tims.start + ntfrac;
    } else {
        GLOBALS->tims.timecache = GLOBALS->tims.last - ntinc + 1;
        if (GLOBALS->tims.timecache < GLOBALS->tims.first)
            GLOBALS->tims.timecache = GLOBALS->tims.first;
    }

    gtk_adjustment_set_value(GTK_ADJUSTMENT(GLOBALS->wave_hslider), GLOBALS->tims.timecache);
    time_update();

    DEBUG(printf("Alternate move right\n"));
}

/* Zoom around an exact screen X coordinate so the timestamp under the pointer
 * stays visually anchored instead of jumping to the viewport center. */
static void wavearea_zoom_at_x(gdouble new_zoom, gdouble anchor_x)
{
    if (GLOBALS->wavewidth < 1) {
        return;
    }

    if (new_zoom > 0.0) {
        new_zoom = 0.0;
    }

    gdouble clamped_x = CLAMP(anchor_x, 0.0, (gdouble)(GLOBALS->wavewidth - 1));
    gboolean use_anchor =
        (anchor_x >= 0.0) && (anchor_x < (gdouble)GLOBALS->wavewidth);
    GwTime anchor_time;

    if (use_anchor) {
        anchor_time = GLOBALS->tims.start + (GwTime)floor(clamped_x * GLOBALS->nspx + 0.5);
    } else {
        GwTime end = MIN(GLOBALS->tims.end, GLOBALS->tims.last);
        anchor_time = (GLOBALS->tims.start / 2) + (end / 2);
        clamped_x = (gdouble)GLOBALS->wavewidth * 0.5;
    }

    anchor_time = CLAMP(anchor_time, GLOBALS->tims.first, GLOBALS->tims.last);

    GLOBALS->tims.prevzoom = GLOBALS->tims.zoom;
    GLOBALS->tims.zoom = new_zoom;
    calczoom(GLOBALS->tims.zoom);

    if (GLOBALS->do_zoom_center) {
        GwTime width = (GwTime)(((gdouble)GLOBALS->wavewidth) * GLOBALS->nspx);
        GLOBALS->tims.start = time_trunc(anchor_time - (GwTime)floor(clamped_x * GLOBALS->nspx + 0.5));
        if (GLOBALS->tims.start + width > GLOBALS->tims.last) {
            GLOBALS->tims.start = time_trunc(GLOBALS->tims.last - width);
        }
        if (GLOBALS->tims.start < GLOBALS->tims.first) {
            GLOBALS->tims.start = GLOBALS->tims.first;
        }
        GLOBALS->tims.timecache = GLOBALS->tims.start;
    } else {
        GLOBALS->tims.timecache = 0;
    }

    fix_wavehadj();
    service_hslider(NULL, NULL);
}

void alt_zoom_out(GtkWidget *text, gpointer data)
{
    (void)text;
    (void)data;

#ifdef WAVE_CTRL_SCROLL_ZOOM_FACTOR
    gdouble step = WAVE_CTRL_SCROLL_ZOOM_FACTOR;
#else
    gdouble step = 1.0;
#endif
    wavearea_zoom_at_x(GLOBALS->tims.zoom - step, wavearea_pointer_x);
    DEBUG(printf("Alternate Zoom out\n"));
}

void alt_zoom_in(GtkWidget *text, gpointer data)
{
    (void)text;
    (void)data;

    if (GLOBALS->tims.zoom < 0) /* otherwise it's ridiculous and can cause overflow problems */
    {
#ifdef WAVE_CTRL_SCROLL_ZOOM_FACTOR
        gdouble step = WAVE_CTRL_SCROLL_ZOOM_FACTOR;
#else
        gdouble step = 1.0;
#endif
        wavearea_zoom_at_x(GLOBALS->tims.zoom + step, wavearea_pointer_x);
        DEBUG(printf("Alternate zoom in\n"));
    }
}

static gdouble wavearea_scroll_accum_y = 0.0;
static gdouble wavearea_scroll_accum_x = 0.0;

static gboolean scroll_event(GtkEventControllerScroll *controller,
                             gdouble delta_x,
                             gdouble delta_y,
                             gpointer user_data)
{
    GdkModifierType state;
    GdkScrollUnit unit;

    (void)user_data;

    DEBUG(printf("Mouse Scroll Event\n"));

    unit = gtk_event_controller_scroll_get_unit(controller);
    state = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(controller));

    /* Precision touchpads report pixel deltas in GDK_SCROLL_UNIT_SURFACE:
     * - Horizontal 2-finger drag pans time smoothly pixel-for-pixel.
     * - Vertical 2-finger drag scrolls traces vertically.
     * - Ctrl + vertical drag zooms smoothly around the pointer. */
    if (unit == GDK_SCROLL_UNIT_SURFACE) {
        if (state & GDK_CONTROL_MASK) {
            if (delta_y != 0.0) {
                gdouble zoom_delta = -delta_y / 120.0;
                wavearea_zoom_at_x(GLOBALS->tims.zoom + zoom_delta, wavearea_pointer_x);
            }
            return GDK_EVENT_STOP;
        }

        if (delta_x != 0.0) {
            wavearea_scroll_accum_x += delta_x * GLOBALS->nspx;
            GwTime dt = (GwTime)wavearea_scroll_accum_x;
            if (dt != 0) {
                wavearea_scroll_accum_x -= (gdouble)dt;
                wavearea_pan_by_time(dt);
            }
        }

        if (delta_y != 0.0) {
            gdouble row_h = (GLOBALS->fontheight > 0) ? (gdouble)GLOBALS->fontheight : 18.0;
            wavearea_scroll_accum_y += delta_y / row_h;
            gint rows = (gint)wavearea_scroll_accum_y;
            if (rows != 0) {
                wavearea_scroll_accum_y -= (gdouble)rows;
                wavearea_scroll_vertical_rows((gdouble)rows);
            }
        }

        return GDK_EVENT_STOP;
    }

    /* Mouse wheel (discrete detents or wheel units). */
    wavearea_scroll_accum_x = 0.0;

    if (delta_x != 0.0 && !(state & (GDK_CONTROL_MASK | GDK_ALT_MASK))) {
        if (delta_x < 0.0) {
            alt_move_left((state & GDK_SHIFT_MASK) != 0);
        } else {
            alt_move_right((state & GDK_SHIFT_MASK) != 0);
        }
        if (delta_y == 0.0) {
            return GDK_EVENT_STOP;
        }
    }

    gint steps = 0;
    if (unit == GDK_SCROLL_UNIT_WHEEL) {
        wavearea_scroll_accum_y += delta_y;
        if (fabs(wavearea_scroll_accum_y) < 1.0) {
            return GDK_EVENT_STOP;
        }
        steps = (gint)wavearea_scroll_accum_y;
        wavearea_scroll_accum_y -= steps;
        steps = CLAMP(steps, -3, 3);
    } else {
        wavearea_scroll_accum_y = 0.0;
        steps = (delta_y > 0.0) ? 1 : ((delta_y < 0.0) ? -1 : 0);
    }

    if (!steps) {
        return GDK_EVENT_STOP;
    }

    for (gint i = 0; i < ABS(steps); i++) {
        gboolean up = steps < 0;

        if (state & GDK_CONTROL_MASK) {
            /* CTRL+wheel - zoom in/out around current mouse cursor position */
            if (up) {
                alt_zoom_in(NULL, 0);
            } else {
                alt_zoom_out(NULL, 0);
            }
        } else if (state & GDK_ALT_MASK) {
            /* ALT+wheel - edge left/right mode */
            if (up) {
                service_left_edge(NULL, 0);
            } else {
                service_right_edge(NULL, 0);
            }
        } else {
            /* Classic wheel pan along time axis (Shift gives finer steps). */
            if (up) {
                alt_move_left((state & GDK_SHIFT_MASK) != 0);
            } else {
                alt_move_right((state & GDK_SHIFT_MASK) != 0);
            }
        }
    }

    return GDK_EVENT_STOP;
}

static void button_press_common(gdouble x, gdouble y, guint button, GdkModifierType state)
{
    if (GLOBALS->wavearea != NULL) {
        gtk_widget_grab_focus(GLOBALS->wavearea);
    }

    if ((button == 1) || ((button == 3) && (!GLOBALS->in_button_press_wavewindow_c_1))) {
        GLOBALS->in_button_press_wavewindow_c_1 = button;

        DEBUG(printf("Button Press Event\n"));

        GwMarker *primary_marker = gw_project_get_primary_marker(GLOBALS->project);
        GLOBALS->prev_markertime = gw_marker_is_enabled(primary_marker)
                                       ? gw_marker_get_position(primary_marker)
                                       : -1; // TODO: don't use sentinel value

        button_motion_common(x, y, 1, 0);
        GLOBALS->tims.timecache = GLOBALS->tims.start;

#ifdef MAC_INTEGRATION
        if ((state & GDK_ALT_MASK) && (button == 1))
#else
        if ((state & GDK_CONTROL_MASK) && (button == 1))
#endif
        {
            GwTrace *t = (GLOBALS->use_gestures > 0) ? NULL : GLOBALS->traces.first;

            while (t) {
                if ((t->flags & TR_HIGHLIGHT) && (!t->shift_drag_valid)) {
                    t->shift_drag = t->shift; /* cache old value */
                    t->shift_drag_valid = 1;
                }
                t = t->t_next;
            }
        }
    } else if (button == 2) {
        if (!GLOBALS->button2_debounce_flag) {
            GLOBALS->button2_debounce_flag = 1; /* cleared by mouseover_timer() interrupt */
            button_motion_common(x, y, 1, 1);
        }
    }
}

static void button_release_common(gdouble x, gdouble y, guint button, GdkModifierType state)
{
    GwMarker *primary_marker = gw_project_get_primary_marker(GLOBALS->project);
    GwMarker *ghost_marker = gw_project_get_ghost_marker(GLOBALS->project);

    if ((button) && (button == GLOBALS->in_button_press_wavewindow_c_1)) {
        GLOBALS->in_button_press_wavewindow_c_1 = 0;

        DEBUG(printf("Button Release Event\n"));
        button_motion_common(x, y, 1, 0);

        /* warp selected signals if CTRL is pressed */
        if (button == 1) {
            int warp = 0;
            GwTrace *t = (GLOBALS->use_gestures > 0) ? NULL : GLOBALS->traces.first;
#ifdef MAC_INTEGRATION
            if (state & GDK_ALT_MASK)
#else
            if (state & GDK_CONTROL_MASK)
#endif
            {
                GwTime gt, delta;

                while (t) {
                    if (t->flags & TR_HIGHLIGHT) {
                        warp++;

                        gt = (t->shift_drag_valid ? t->shift_drag : t->shift) +
                             (gw_marker_get_position(primary_marker) -
                              gw_marker_get_position(ghost_marker));

                        if (gt < 0) {
                            delta = GLOBALS->tims.first - GLOBALS->tims.last;
                            if (gt < delta)
                                gt = delta;
                        } else if (gt > 0) {
                            delta = GLOBALS->tims.last - GLOBALS->tims.first;
                            if (gt > delta)
                                gt = delta;
                        }
                        t->shift = gt;

                        t->flags &= (~TR_HIGHLIGHT);
                    }

                    t->shift_drag_valid = 0;
                    t = t->t_next;
                }
            } else /* back out warp and keep highlighting */
            {
                while (t) {
                    if (t->shift_drag_valid) {
                        t->shift = t->shift_drag;
                        t->shift_drag_valid = 0;
                        warp++;
                    }
                    t = t->t_next;
                }
            }

            if (warp) {
                GLOBALS->signalwindow_width_dirty = 1;
                redraw_signals_and_waves();
            }
        }

        GLOBALS->tims.timecache = GLOBALS->tims.start;

        if (button == 3) /* oh yeah, dragzoooooooom! */
        {
            GwTime primary_pos = gw_marker_is_enabled(primary_marker)
                                     ? gw_marker_get_position(primary_marker)
                                     : -1; // TODO: don't use sentinel value
            GwTime ghost_pos = gw_marker_is_enabled(ghost_marker)
                                   ? gw_marker_get_position(ghost_marker)
                                   : -1; // TODO: don't use sentinel value

            service_dragzoom(ghost_pos, primary_pos);
        }

        gw_marker_set_enabled(ghost_marker, FALSE);
        update_time_box();
    }

    GLOBALS->mouseover_counter = 11;
    move_mouseover(NULL, 0, 0, GW_TIME_CONSTANT(0));
    GLOBALS->tims.timecache = 0;

    if (GLOBALS->prev_markertime == GW_TIME_CONSTANT(-1)) {
        gw_signal_list_force_redraw(GW_SIGNAL_LIST(GLOBALS->signalarea));
    }

    wavearea_stop_edge_scroll();
}

#ifdef WAVE_ALLOW_GTK3_GESTURE_EVENT

static void wavearea_zero_out_swipe_velocity(void)
{
    GLOBALS->wavearea_gesture_swipe_velocity_x = 0.0;
    if (GLOBALS->swipe_init_time) {
        g_date_time_unref(GLOBALS->swipe_init_time);
        GLOBALS->swipe_init_time = NULL;
    }
}

static guint wavearea_gesture_button(GtkGesture *gesture)
{
    guint button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture));
    return button ? button : 1; /* touch sequences report no button */
}

static GdkModifierType wavearea_gesture_state(GtkGesture *gesture)
{
    return gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(gesture));
}

void wavearea_pressed_event(GtkGestureClick *gesture,
                            gint n_press,
                            gdouble x,
                            gdouble y,
                            gpointer user_data)
{
    guint button;

    (void)user_data;

    if (gesture_filter_cnt) {
        return;
    }

    wavearea_zero_out_swipe_velocity();

    button = wavearea_gesture_button(GTK_GESTURE(gesture));

    if ((n_press != 2) || (button != 1)) {
        button_press_common(x, y, button, wavearea_gesture_state(GTK_GESTURE(gesture)));
    } else {
        delete_unnamed_marker(NULL, 0, NULL); /* double click gesture deletes primary marker */
    }
}

void wavearea_released_event(GtkGestureClick *gesture,
                             gint n_press,
                             gdouble x,
                             gdouble y,
                             gpointer user_data)
{
    (void)n_press;
    (void)user_data;

    button_release_common(x,
                          y,
                          wavearea_gesture_button(GTK_GESTURE(gesture)),
                          wavearea_gesture_state(GTK_GESTURE(gesture)));
}

void wavearea_long_pressed_event(GtkGestureLongPress *gesture,
                                 gdouble x,
                                 gdouble y,
                                 gpointer user_data)
{
    (void)user_data;

    wavearea_zero_out_swipe_velocity();

    button_press_common(x, y, 2, wavearea_gesture_state(GTK_GESTURE(gesture)));
}

void wavearea_drag_begin_event(GtkGestureDrag *gesture,
                               gdouble start_x,
                               gdouble start_y,
                               gpointer user_data)
{
    (void)user_data;

    GLOBALS->wavearea_drag_start_x = start_x;
    GLOBALS->wavearea_drag_start_y = start_y;

    if (gesture_filter_cnt) {
        GLOBALS->wavearea_drag_start_x = GLOBALS->wavearea_drag_start_y = -1.0;
        return;
    }

    wavearea_drag_active = TRUE;
    wavearea_drag_state = wavearea_gesture_state(GTK_GESTURE(gesture));
    wavearea_pointer_x = start_x;
    wavearea_pointer_y = start_y;
    wavearea_stop_edge_scroll();
}

void wavearea_drag_update_event(GtkGestureDrag *gesture,
                                gdouble offset_x,
                                gdouble offset_y,
                                gpointer user_data)
{
    GdkModifierType state;
    guint button;
    gdouble x, y;

    (void)user_data;

    if (GLOBALS->wavearea_drag_start_x < 0.0)
        return;

    button = wavearea_gesture_button(GTK_GESTURE(gesture));
    state = wavearea_gesture_state(GTK_GESTURE(gesture));

    if (button == 3) {
        state |= GDK_BUTTON3_MASK;
    } else if (button == 2) {
        state |= GDK_BUTTON2_MASK;
    } else {
        state |= GDK_BUTTON1_MASK;
    }

    x = GLOBALS->wavearea_drag_start_x + offset_x;
    y = GLOBALS->wavearea_drag_start_y + offset_y;

    wavearea_pointer_x = x;
    wavearea_pointer_y = y;

    GLOBALS->wavearea_drag_active = 1;

    wavearea_drag_state = state;

    motion_notify_common(x, y, state);

#ifdef GDK_WINDOWING_WAYLAND
    if (GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default()))
        gtk_widget_queue_draw(GLOBALS->wavearea);
#endif
}

void wavearea_drag_end_event(GtkGestureDrag *gesture,
                             gdouble offset_x,
                             gdouble offset_y,
                             gpointer user_data)
{
    guint button = wavearea_gesture_button(GTK_GESTURE(gesture));
    gdouble x = GLOBALS->wavearea_drag_start_x + offset_x;
    gdouble y = GLOBALS->wavearea_drag_start_y + offset_y;
    GdkModifierType state;

    wavearea_drag_update_event(gesture, offset_x, offset_y, user_data);
    GLOBALS->wavearea_drag_active = 0;
    wavearea_drag_active = FALSE;
    wavearea_stop_edge_scroll();

    state = wavearea_gesture_state(GTK_GESTURE(gesture));
    if ((state == 0) && (wavearea_drag_state != 0)) {
        /* The current event may already be gone by the time the drag ends;
         * keep the modifiers from the last drag update so Ctrl-drag warps are
         * still committed instead of being reverted. */
        state = wavearea_drag_state;
    }

    /* If the click gesture was cancelled by the drag, it never emitted its
     * release signal, so finish the interaction here.  button_release_common
     * is a no-op when a click already released the button. */
    if (button && (GLOBALS->in_button_press_wavewindow_c_1 == button)) {
        button_release_common(x, y, button, state);
    }
}
#endif

/*
 * screengrab vs normal rendering gcs...
 */
void force_screengrab_gcs(void)
{
    g_error("disabled");
}

void force_normal_gcs(void)
{
    GLOBALS->black_and_white = 0;

    g_error("disabled");

    // memcpy(&GLOBALS->rgb_gc, &GLOBALS->rgb_gccache, sizeof(struct wave_rgbmaster_t));
}

#ifdef WAVE_GTK3_SIZE_ALLOCATE_WORKAROUND_WAVE_VSLIDER
static gboolean wave_vslider_gtc(GtkWidget *widget, GdkFrameClock *frame_clock, gpointer user_data)
{
    if (GLOBALS && GLOBALS->wave_vslider_valid && GLOBALS->wave_vslider &&
        GLOBALS->signal_hslider) {
        GtkAdjustment *wadj = GTK_ADJUSTMENT(GLOBALS->wave_vslider);
        GtkAdjustment *hadj = GTK_ADJUSTMENT(GLOBALS->wave_hslider);

        gtk_adjustment_set_page_size(wadj, GLOBALS->wave_vslider_page_size);
        gtk_adjustment_set_page_increment(wadj, GLOBALS->wave_vslider_page_increment);
        gtk_adjustment_set_step_increment(wadj, GLOBALS->wave_vslider_step_increment);
        gtk_adjustment_set_lower(wadj, GLOBALS->wave_vslider_lower);
        gtk_adjustment_set_upper(wadj, GLOBALS->wave_vslider_upper);
        gtk_adjustment_set_value(wadj, GLOBALS->wave_vslider_value);

        GLOBALS->wave_vslider_valid = 0;

        g_signal_emit_by_name(wadj, "changed"); /* force bar update */
        g_signal_emit_by_name(wadj, "value_changed"); /* force text update */
        g_signal_emit_by_name(hadj, "changed"); /* force bar update */
    }

    return (G_SOURCE_CONTINUE);
}
#endif

#ifdef WAVE_ALLOW_GTK3_GESTURE_EVENT

static gdouble wavearea_pinch_anchor_x = -1.0;

static void wavearea_zoom_begin_event(GtkGesture *gesture,
                                      GdkEventSequence *sequence,
                                      gpointer user_data)
{
    (void)sequence;
    (void)user_data;
    gdouble cx = 0.0, cy = 0.0;

    gesture_in_zoom = 1;
    GLOBALS->wavearea_gesture_initial_zoom = GLOBALS->tims.zoom;

    if (gtk_gesture_get_bounding_box_center(gesture, &cx, &cy)) {
        wavearea_pinch_anchor_x = CLAMP(cx, 0.0, (gdouble)MAX(0, GLOBALS->wavewidth - 1));
    } else if (wavearea_pointer_x >= 0.0 && wavearea_pointer_x < (gdouble)GLOBALS->wavewidth) {
        wavearea_pinch_anchor_x = wavearea_pointer_x;
    } else {
        wavearea_pinch_anchor_x = (gdouble)GLOBALS->wavewidth * 0.5;
    }

    GLOBALS->wavearea_gesture_initial_x1tim =
        GLOBALS->tims.start + (GwTime)floor(wavearea_pinch_anchor_x * GLOBALS->nspx + 0.5);
    GLOBALS->wavearea_gesture_initial_x1tim =
        CLAMP(GLOBALS->wavearea_gesture_initial_x1tim, GLOBALS->tims.first, GLOBALS->tims.last);
}

static void wavearea_zoom_scale_changed_event(GtkGestureZoom *controller,
                                              gdouble scale,
                                              gpointer user_data)
{
    (void)controller;
    (void)user_data;

    if (scale <= 0.0001 || GLOBALS->wavewidth < 1) {
        return;
    }

    gdouble lzb = log(GLOBALS->zoombase);
    if (lzb == 0.0) {
        return;
    }

    gdouble z0 = GLOBALS->wavearea_gesture_initial_zoom + (log(scale) / lzb);
    if (z0 > 0.0) {
        z0 = 0.0;
    }
    if (!isfinite(z0)) {
        return;
    }

    gesture_in_zoom = 1;
    GLOBALS->tims.prevzoom = GLOBALS->wavearea_gesture_initial_zoom;
    GLOBALS->tims.zoom = z0;
    calczoom(z0);

    GwTime width = (GwTime)(((gdouble)GLOBALS->wavewidth) * GLOBALS->nspx);
    gdouble anchor_x = (wavearea_pinch_anchor_x >= 0.0) ? wavearea_pinch_anchor_x
                                                        : ((gdouble)GLOBALS->wavewidth * 0.5);
    GLOBALS->tims.start =
        time_trunc(GLOBALS->wavearea_gesture_initial_x1tim - (GwTime)floor(anchor_x * GLOBALS->nspx + 0.5));
    if (GLOBALS->tims.start + width > GLOBALS->tims.last) {
        GLOBALS->tims.start = time_trunc(GLOBALS->tims.last - width);
    }
    if (GLOBALS->tims.start < GLOBALS->tims.first) {
        GLOBALS->tims.start = GLOBALS->tims.first;
    }
    GLOBALS->tims.timecache = GLOBALS->tims.start;

    fix_wavehadj();
    service_hslider(NULL, NULL);
}

static void wavearea_zoom_end_event(GtkGestureZoom *gesture,
                                    GdkEventSequence *sequence,
                                    gpointer user_data)
{
    (void)gesture;
    (void)sequence;
    (void)user_data;

    GLOBALS->in_button_press_wavewindow_c_1 = 0;
    wavearea_pinch_anchor_x = -1.0;
    gesture_in_zoom = 0;
}

void wavearea_swipe_event(GtkGestureSwipe *gesture,
                          gdouble velocity_x,
                          gdouble velocity_y,
                          gpointer user_data)
{
    (void)gesture;
    (void)user_data;
    (void)velocity_y;

    if (gesture_filter_cnt) {
        wavearea_zero_out_swipe_velocity();
        return;
    }

    GLOBALS->wavearea_gesture_swipe_velocity_x = velocity_x;

    if (GLOBALS->swipe_init_time) {
        g_date_time_unref(GLOBALS->swipe_init_time);
    }
    GLOBALS->swipe_init_time = g_date_time_new_now_utc();

    GLOBALS->swipe_init_start = GLOBALS->tims.start;
}

void wavearea_swipe_update_event(GtkGesture *gesture,
                                 GdkEventSequence *sequence,
                                 gpointer user_data)
{
    (void)gesture;
    (void)sequence;
    (void)user_data;
    gdouble velocity_x, velocity_y;

    gboolean rc = gtk_gesture_swipe_get_velocity(GTK_GESTURE_SWIPE(GLOBALS->wavearea_gesture_swipe),
                                                 &velocity_x,
                                                 &velocity_y);
    if (rc && !gesture_filter_cnt) {
        GLOBALS->wavearea_gesture_swipe_velocity_x = velocity_x;
    }
}

static gboolean wavearea_swipe_tick(GtkWidget *widget,
                                    GdkFrameClock *frame_clock,
                                    gpointer user_data)
{
    (void)widget;
    (void)frame_clock;
    (void)user_data;

    GwMarker *baseline_marker = gw_project_get_baseline_marker(GLOBALS->project);
    GwMarker *ghost_marker = gw_project_get_ghost_marker(GLOBALS->project);

    if (gesture_filter_cnt > 0) /* for X11 */
    {
        wavearea_zero_out_swipe_velocity();
        gesture_filter_cnt--;
        return (G_SOURCE_CONTINUE);
    }

    if (GLOBALS->swipe_init_time) {
        GDateTime *gd2 = g_date_time_new_now_utc();
        GTimeSpan elapsed = g_date_time_difference(gd2, GLOBALS->swipe_init_time);
        gdouble decaying = 0.0;
        g_date_time_unref(gd2);
        if (elapsed < WAVE_GTK3_SWIPE_MICROSECONDS) {
            decaying = exp(-elapsed / ((gdouble)WAVE_GTK3_SWIPE_TIME_CONSTANT));
        }

        if (GLOBALS->wavearea_gesture_swipe_velocity_x < -1.0) {
            GtkAdjustment *hadj;
            gfloat inc;
            GwTime ntinc, pageinc;

            if (!GLOBALS->wavearea_drag_active) {
                GwTime dest = GLOBALS->swipe_init_start -
                              (GLOBALS->wavearea_gesture_swipe_velocity_x * GLOBALS->nspx *
                               WAVE_GTK3_SWIPE_VEL_VS_DIST_FACTOR) *
                                  (1.0 - decaying);
                /* gdouble vp = -GLOBALS->wavearea_gesture_swipe_velocity_x; */
                hadj = GTK_ADJUSTMENT(GLOBALS->wave_hslider);
                ntinc = inc = dest - gtk_adjustment_get_value(hadj);
                if (ntinc) {
                    pageinc = (GwTime)(((gdouble)GLOBALS->wavewidth) * GLOBALS->nspx);

                    if (dest <= (GLOBALS->tims.last - pageinc))
                        gtk_adjustment_set_value(hadj, GLOBALS->tims.timecache = dest);
                    else {
                        gtk_adjustment_set_value(hadj,
                                                 GLOBALS->tims.timecache =
                                                     GLOBALS->tims.last - pageinc);
                        elapsed = WAVE_GTK3_SWIPE_MICROSECONDS;
                    }

                    if (GLOBALS->tims.timecache < GLOBALS->tims.first)
                        GLOBALS->tims.timecache = GLOBALS->tims.first;

                    time_update();
                }
            }

            if (elapsed >= WAVE_GTK3_SWIPE_MICROSECONDS) {
                wavearea_zero_out_swipe_velocity();
                gw_marker_set_enabled(baseline_marker, FALSE);
                gw_marker_set_enabled(ghost_marker, FALSE);
                GLOBALS->in_button_press_wavewindow_c_1 = 0;
            }
        }

        if (GLOBALS->wavearea_gesture_swipe_velocity_x > 1.0) {
            GtkAdjustment *hadj;

            if (!GLOBALS->wavearea_drag_active) {
                GwTime dest = GLOBALS->swipe_init_start -
                              (GLOBALS->wavearea_gesture_swipe_velocity_x * GLOBALS->nspx *
                               WAVE_GTK3_SWIPE_VEL_VS_DIST_FACTOR) *
                                  (1.0 - decaying);
                /* gdouble vp = GLOBALS->wavearea_gesture_swipe_velocity_x; */
                hadj = GTK_ADJUSTMENT(GLOBALS->wave_hslider);

                if (dest >= GLOBALS->tims.first)
                    gtk_adjustment_set_value(hadj, dest);
                else {
                    gtk_adjustment_set_value(hadj, GLOBALS->tims.first);
                    ;
                    elapsed = WAVE_GTK3_SWIPE_MICROSECONDS;
                }

                if (dest >= GLOBALS->tims.first)
                    GLOBALS->tims.timecache = dest;
                else {
                    GLOBALS->tims.timecache = GLOBALS->tims.first;
                    elapsed = WAVE_GTK3_SWIPE_MICROSECONDS;
                }

                time_update();
            }

            if (elapsed >= WAVE_GTK3_SWIPE_MICROSECONDS) {
                wavearea_zero_out_swipe_velocity();
                gw_marker_set_enabled(baseline_marker, FALSE);
                gw_marker_set_enabled(ghost_marker, FALSE);
                GLOBALS->in_button_press_wavewindow_c_1 = 0;
            }
        }
    }

    {
        gdouble x = wavearea_pointer_x;
        gdouble pixstep, offset;
        GwTime newcurr = 0;

        if ((x >= 0) && (x < GLOBALS->wavewidth)) {
            pixstep = ((gdouble)GLOBALS->nsperframe) / ((gdouble)GLOBALS->pixelsperframe);
            offset = x * pixstep;
            newcurr = GLOBALS->tims.start + (GwTime)floor(offset + 0.5);

            if (newcurr > GLOBALS->tims.last)
                newcurr = GLOBALS->tims.last;

            if (newcurr != GLOBALS->prevtim_wavewindow_c_1) {
                update_currenttime(time_trunc(newcurr));
                GLOBALS->prevtim_wavewindow_c_1 = newcurr;
            }
        }
    }

    return (G_SOURCE_CONTINUE);
}

#endif

static gboolean wavearea_key_pressed(GtkEventControllerKey *controller,
                                     guint keyval,
                                     guint keycode,
                                     GdkModifierType modifier,
                                     gpointer user_data)
{
    (void)controller;
    (void)keycode;
    (void)user_data;

    GdkModifierType state = modifier & (GDK_SHIFT_MASK | GDK_CONTROL_MASK | GDK_ALT_MASK);

    if (state == 0) {
        switch (keyval) {
            case GDK_KEY_Left:
            case GDK_KEY_KP_Left:
                service_left_edge(NULL, NULL);
                return GDK_EVENT_STOP;
            case GDK_KEY_Right:
            case GDK_KEY_KP_Right:
                service_right_edge(NULL, NULL);
                return GDK_EVENT_STOP;
            case GDK_KEY_Up:
            case GDK_KEY_KP_Up:
                wavearea_scroll_vertical_rows(-1.0);
                return GDK_EVENT_STOP;
            case GDK_KEY_Down:
            case GDK_KEY_KP_Down:
                wavearea_scroll_vertical_rows(1.0);
                return GDK_EVENT_STOP;
            case GDK_KEY_Page_Up:
            case GDK_KEY_KP_Page_Up: {
                GtkAdjustment *vadj =
                    GLOBALS->signalarea
                        ? gw_signal_list_get_vadjustment(GW_SIGNAL_LIST(GLOBALS->signalarea))
                        : NULL;
                gdouble pg = vadj ? gtk_adjustment_get_page_increment(vadj) : 10.0;
                wavearea_scroll_vertical_rows(-pg);
                return GDK_EVENT_STOP;
            }
            case GDK_KEY_Page_Down:
            case GDK_KEY_KP_Page_Down: {
                GtkAdjustment *vadj =
                    GLOBALS->signalarea
                        ? gw_signal_list_get_vadjustment(GW_SIGNAL_LIST(GLOBALS->signalarea))
                        : NULL;
                gdouble pg = vadj ? gtk_adjustment_get_page_increment(vadj) : 10.0;
                wavearea_scroll_vertical_rows(pg);
                return GDK_EVENT_STOP;
            }
            case GDK_KEY_Home:
            case GDK_KEY_KP_Home:
                service_zoom_left(NULL, NULL);
                return GDK_EVENT_STOP;
            case GDK_KEY_End:
            case GDK_KEY_KP_End:
                service_zoom_right(NULL, NULL);
                return GDK_EVENT_STOP;
            default:
                break;
        }
    } else if (state == GDK_SHIFT_MASK) {
        if (keyval == GDK_KEY_Left || keyval == GDK_KEY_KP_Left) {
            alt_move_left(FALSE);
            return GDK_EVENT_STOP;
        } else if (keyval == GDK_KEY_Right || keyval == GDK_KEY_KP_Right) {
            alt_move_right(FALSE);
            return GDK_EVENT_STOP;
        }
    }

    return GDK_EVENT_PROPAGATE;
}

static void wavearea_destroyed(GtkWidget *widget, gpointer user_data)
{
    (void)widget;
    (void)user_data;

    wavearea_stop_edge_scroll();
}

GtkWidget *create_wavewindow(void)
{
    GLOBALS->wavearea = gw_wave_view_new();
    gtk_widget_set_hexpand(GLOBALS->wavearea, TRUE);
    gtk_widget_set_vexpand(GLOBALS->wavearea, TRUE);

#ifdef EXPERIMENTAL_PLUGIN_SUPPORT
    // TODO: Remove this hack! It doesn't support context changes and will update the waveform too
    // often.
    g_signal_connect_swapped(GLOBALS->project,
                             "unnamed-marker-changed",
                             G_CALLBACK(gw_wave_view_force_redraw),
                             GLOBALS->wavearea);
    g_signal_connect_swapped(gw_project_get_named_markers(GLOBALS->project),
                             "changed",
                             G_CALLBACK(gw_wave_view_force_redraw),
                             GLOBALS->wavearea);
#endif

    if (GLOBALS->use_gestures < 0) /* <0 means "maybe (if available, enable)" */
    {
        GdkDisplay *display = gdk_display_get_default();
        GdkSeat *seat = display ? gdk_display_get_default_seat(display) : NULL;
        GdkSeatCapabilities gsc = seat ? gdk_seat_get_capabilities(seat) : 0;

        if (gsc & GDK_SEAT_CAPABILITY_TOUCH) {
            printf("GTKWAVE | Touch screen detected, enabling gestures.\n");
            GLOBALS->use_gestures = 1;
        } else {
            GLOBALS->use_gestures = 0;
        }
    }

    GtkWidget *wavearea = GLOBALS->wavearea;

    /* Button 0 makes the gesture report presses for every mouse button (and
     * for touch sequences). */
    GtkGesture *click_gesture = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click_gesture), 0);
    gtkwave_signal_connect(click_gesture,
                           "pressed",
                           G_CALLBACK(wavearea_pressed_event),
                           NULL);
    gtkwave_signal_connect(click_gesture,
                           "released",
                           G_CALLBACK(wavearea_released_event),
                           NULL);
    gtk_widget_add_controller(wavearea, GTK_EVENT_CONTROLLER(click_gesture));

    /* The drag gesture keeps receiving updates when the pointer leaves the
     * widget, which the motion controller cannot do in GTK4. */
    GtkGesture *drag_gesture = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag_gesture), 0);
    gtkwave_signal_connect(drag_gesture,
                           "drag-begin",
                           G_CALLBACK(wavearea_drag_begin_event),
                           NULL);
    gtkwave_signal_connect(drag_gesture,
                           "drag-update",
                           G_CALLBACK(wavearea_drag_update_event),
                           NULL);
    gtkwave_signal_connect(drag_gesture,
                           "drag-end",
                           G_CALLBACK(wavearea_drag_end_event),
                           NULL);
    gtk_widget_add_controller(wavearea, GTK_EVENT_CONTROLLER(drag_gesture));

    /* Hover motion (current time display, mouseover). Always attach regardless
     * of touch capability so touchscreen laptops still track mouse hover.
     * Capture phase keeps this controller receiving events even when another
     * gesture has claimed the sequence during a drag. */
    GtkEventController *motion_controller = gtk_event_controller_motion_new();
    gtk_event_controller_set_propagation_phase(motion_controller, GTK_PHASE_CAPTURE);
    gtkwave_signal_connect(motion_controller,
                           "motion",
                           G_CALLBACK(wavearea_motion_event),
                           NULL);
    gtk_widget_add_controller(wavearea, motion_controller);

    GtkEventController *scroll_controller =
        gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
    gtkwave_signal_connect(scroll_controller, "scroll", G_CALLBACK(scroll_event), NULL);
    gtk_widget_add_controller(wavearea, scroll_controller);

    GtkEventController *key_controller = gtk_event_controller_key_new();
    gtkwave_signal_connect(key_controller, "key-pressed", G_CALLBACK(wavearea_key_pressed), NULL);
    gtk_widget_add_controller(wavearea, key_controller);

    /* Always attach GtkGestureZoom so precision touchpads (Wayland/macOS) and
     * touchscreens both get smooth focal-point pinch-to-zoom. */
    {
        GtkGesture *zoom_gs = gtk_gesture_zoom_new();
        GLOBALS->wavearea_gesture_initial_zoom = GLOBALS->tims.zoom;
        gtkwave_signal_connect(zoom_gs, "begin", G_CALLBACK(wavearea_zoom_begin_event), zoom_gs);
        gtkwave_signal_connect(zoom_gs, "end", G_CALLBACK(wavearea_zoom_end_event), zoom_gs);
        gtkwave_signal_connect(zoom_gs,
                               "scale-changed",
                               G_CALLBACK(wavearea_zoom_scale_changed_event),
                               zoom_gs);
        gtk_widget_add_controller(wavearea, GTK_EVENT_CONTROLLER(zoom_gs));
    }

    if (GLOBALS->use_gestures) {
        GtkGesture *gs;

        gs = gtk_gesture_long_press_new();
        gtkwave_signal_connect(gs, "pressed", G_CALLBACK(wavearea_long_pressed_event), NULL);
        gtk_widget_add_controller(wavearea, GTK_EVENT_CONTROLLER(gs));

        GLOBALS->wavearea_gesture_swipe = gtk_gesture_swipe_new();
        gtkwave_signal_connect(GLOBALS->wavearea_gesture_swipe,
                               "swipe",
                               G_CALLBACK(wavearea_swipe_event),
                               GLOBALS);
        gtkwave_signal_connect(GLOBALS->wavearea_gesture_swipe,
                               "update",
                               G_CALLBACK(wavearea_swipe_update_event),
                               GLOBALS);
        gtk_widget_add_controller(wavearea,
                                  GTK_EVENT_CONTROLLER(GLOBALS->wavearea_gesture_swipe));

        gtk_widget_add_tick_callback(GTK_WIDGET(GLOBALS->wavearea),
                                     wavearea_swipe_tick,
                                     NULL,
                                     NULL);
    }

    gtk_widget_set_focusable(GTK_WIDGET(GLOBALS->wavearea), TRUE);

    gtkwave_signal_connect(wavearea, "destroy", G_CALLBACK(wavearea_destroyed), NULL);

    GtkAdjustment *vadj = gw_signal_list_get_vadjustment(GW_SIGNAL_LIST(GLOBALS->signalarea));
    gtkwave_signal_connect(vadj, "value_changed", G_CALLBACK(service_vslider), NULL);
    GLOBALS->vscroll_wavewindow_c_1 = gtk_scrollbar_new(GTK_ORIENTATION_VERTICAL, vadj);

/* this moves GLOBALS->wave_vslider updates out from signalarea_configure_event where it was causing
 * size allocation warnings */
#ifdef WAVE_GTK3_SIZE_ALLOCATE_WORKAROUND_WAVE_VSLIDER
    gtk_widget_add_tick_callback(GTK_WIDGET(GLOBALS->vscroll_wavewindow_c_1),
                                 wave_vslider_gtc,
                                 NULL,
                                 NULL);
#endif

    GLOBALS->wave_hslider = gtk_adjustment_new(0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
    GtkAdjustment *hadj = GTK_ADJUSTMENT(GLOBALS->wave_hslider);
    gtkwave_signal_connect(GLOBALS->wave_hslider,
                           "value_changed",
                           G_CALLBACK(service_hslider),
                           NULL);
    GLOBALS->hscroll_wavewindow_c_2 = gtk_scrollbar_new(GTK_ORIENTATION_HORIZONTAL, hadj);

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_attach(GTK_GRID(grid), GLOBALS->wavearea, 0, 0, 1, 1);
    gtk_grid_attach_next_to(GTK_GRID(grid),
                            GLOBALS->vscroll_wavewindow_c_1,
                            GLOBALS->wavearea,
                            GTK_POS_RIGHT,
                            1,
                            1);
    gtk_grid_attach_next_to(GTK_GRID(grid),
                            GLOBALS->hscroll_wavewindow_c_2,
                            GLOBALS->wavearea,
                            GTK_POS_BOTTOM,
                            1,
                            1);

    return grid;
}

/**********************************************/

void populateBuffer(GwTrace *t, char *altname, char *buf)
{
    char *ptr = buf;
    char *tname = altname ? altname : t->name;

    if (HasWave(t)) {
        if (tname) {
            strcpy(ptr, tname);
            ptr = ptr + strlen(ptr);

            if ((tname) && (t->shift)) {
                ptr[0] = '`';
                GwTimeDimension time_dimension =
                    gw_dump_file_get_time_dimension(GLOBALS->dump_file);
                reformat_time(ptr + 1, t->shift, time_dimension);
                ptr = ptr + strlen(ptr + 1) + 1;
                strcpy(ptr, "\'");
            }
        }

        if (IsGroupBegin(t)) {
            char *pch;
            ptr = buf;
            if (IsClosed(t)) {
                pch = strstr(ptr, "[-]");
                if (pch) {
                    memcpy(pch, "[+]", 3);
                }
            } else {
                pch = strstr(ptr, "[+]");
                if (pch) {
                    memcpy(pch, "[-]", 3);
                }
            }
        }
    } else {
        if (tname) {
            if (IsGroupEnd(t)) {
                strcpy(ptr, "} ");
                ptr = ptr + strlen(ptr);
            }

            strcpy(ptr, tname);
            ptr = ptr + strlen(ptr);

            if (IsGroupBegin(t)) {
                if (IsClosed(t) && IsCollapsed(t->t_match)) {
                    strcpy(ptr, " {}");
                } else {
                    strcpy(ptr, " {");
                }
                /* ptr = ptr + strlen(ptr); */ /* scan-build */
            }
        }
    }
}

/***************************************************************************/

void MaxSignalLength(void)
{
    GwTrace *t;
    int len = 0, maxlen = 0;
    int vlen = 0, vmaxlen = 0;
    char buf[2048];
    char dirty_kick;
    GwBitVector *bv;
    GwTrace *tscan;

    DEBUG(printf("signalwindow_width_dirty: %d\n", GLOBALS->signalwindow_width_dirty));

    if ((!GLOBALS->signalwindow_width_dirty) && (GLOBALS->use_nonprop_fonts))
        return;

    GwMarker *primary_marker = gw_project_get_primary_marker(GLOBALS->project);

    dirty_kick = GLOBALS->signalwindow_width_dirty;
    GLOBALS->signalwindow_width_dirty = 0;

    t = GLOBALS->traces.first;

    while (t) {
        char *subname = NULL;
        bv = NULL;
        tscan = NULL;

        if (t->flags &
            (TR_BLANK | TR_ANALOG_BLANK_STRETCH)) /* seek to real xact trace if present... */
        {
            int bcnt = 0;
            tscan = t;
            while ((tscan) && (tscan = GivePrevTrace(tscan))) {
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

            if ((tscan) && (tscan->vector)) {
                bv = tscan->n.vec;
                do {
                    bv = bv->transaction_chain; /* correlate to blank trace */
                } while (bv && (bcnt--));
                if (bv) {
                    subname = bv->bvname;
                    if (GLOBALS->hier_max_level)
                        subname = hier_extract(subname, GLOBALS->hier_max_level);
                }
            }
        }

        populateBuffer(t, subname, buf);

        if (!bv && (t->flags &
                    (TR_BLANK | TR_ANALOG_BLANK_STRETCH))) /* for "comment" style blank traces */
        {
            if (t->name || subname) {
                len = font_engine_string_measure(GLOBALS->signalfont, buf);
                if (len > maxlen)
                    maxlen = len;
            }

            if (t->asciivalue) {
                free_2(t->asciivalue);
                t->asciivalue = NULL;
            }
            t = GiveNextTrace(t);
        } else if (t->name || subname) {
            len = font_engine_string_measure(GLOBALS->signalfont, buf);
            if (len > maxlen)
                maxlen = len;

            if (gw_marker_is_enabled(primary_marker) && (!(t->flags & TR_EXCLUDE))) {
                t->asciitime = gw_marker_get_position(primary_marker);
                if (t->asciivalue) {
                    free_2(t->asciivalue);
                }
                t->asciivalue = NULL;

                if (bv || t->vector) {
                    char *str, *str2;
                    GwVectorEnt *v;
                    GwTrace *ts;
                    GwTrace t_temp;

                    if (bv) {
                        ts = &t_temp;
                        memcpy(ts, tscan, sizeof(GwTrace));
                        ts->vector = 1;
                        ts->n.vec = bv;
                    } else {
                        ts = t;
                        bv = t->n.vec;
                    }

                    v = bsearch_vector(bv, gw_marker_get_position(primary_marker) - ts->shift);
                    str = convert_ascii(ts, v);
                    if (str) {
                        str2 = (char *)malloc_2(strlen(str) + 2);
                        *str2 = '=';
                        strcpy(str2 + 1, str);
                        free_2(str);

                        vlen = font_engine_string_measure(GLOBALS->signalfont, str2);
                        t->asciivalue = str2;
                    } else {
                        vlen = 0;
                        t->asciivalue = NULL;
                    }
                } else {
                    char *str;
                    GwHistEnt *h_ptr;
                    if ((h_ptr = bsearch_node(t->n.nd,
                                              gw_marker_get_position(primary_marker) - t->shift))) {
                        if (!t->n.nd->extvals) {
                            unsigned char h_val = h_ptr->v.h_val;

                            str = (char *)calloc_2(1, 3 * sizeof(char));
                            str[0] = '=';
                            if (t->n.nd->vartype == GW_VAR_TYPE_VCD_EVENT) {
                                h_val = (h_ptr->time >= GLOBALS->tims.first) &&
                                                ((gw_marker_get_position(primary_marker) -
                                                  GLOBALS->shift_timebase) == h_ptr->time)
                                            ? GW_BIT_1
                                            : GW_BIT_0; /* generate impulse */
                            }

                            if (t->flags & TR_INVERT) {
                                h_val = gw_bit_invert(h_val);
                            }

                            str[1] = gw_bit_to_char(h_val);

                            t->asciivalue = str;
                            vlen = font_engine_string_measure(GLOBALS->signalfont, str);
                        } else {
                            char *str2;

                            if (h_ptr->flags & GW_HIST_ENT_FLAG_REAL) {
                                if (!(h_ptr->flags & GW_HIST_ENT_FLAG_STRING)) {
                                    str = convert_ascii_real(t, &h_ptr->v.h_double);
                                } else {
                                    str = convert_ascii_string((char *)h_ptr->v.h_vector);
                                }
                            } else {
                                str = convert_ascii_vec(t, h_ptr->v.h_vector);
                            }

                            if (str) {
                                str2 = (char *)malloc_2(strlen(str) + 2);
                                *str2 = '=';
                                strcpy(str2 + 1, str);

                                free_2(str);

                                vlen = font_engine_string_measure(GLOBALS->signalfont, str2);
                                t->asciivalue = str2;
                            } else {
                                vlen = 0;
                                t->asciivalue = NULL;
                            }
                        }
                    } else {
                        vlen = 0;
                        t->asciivalue = NULL;
                    }
                }

                if (vlen > vmaxlen) {
                    vmaxlen = vlen;
                }
            }

            t = GiveNextTrace(t);
        } else {
            t = GiveNextTrace(t);
        }
    }

    GLOBALS->max_signal_name_pixel_width = maxlen;
    GLOBALS->signal_pixmap_width = maxlen + 6; /* 2 * 3 pixel pad */
    if (gw_marker_is_enabled(primary_marker)) {
        GLOBALS->signal_pixmap_width += (vmaxlen + 6);
        if (GLOBALS->signal_pixmap_width > 32767)
            GLOBALS->signal_pixmap_width = 32767; /* fixes X11 protocol limitation crash */
    }

    GLOBALS->tims.resizemarker2 = GLOBALS->tims.resizemarker;
    GLOBALS->tims.resizemarker = gw_marker_is_enabled(primary_marker)
                                     ? gw_marker_get_position(primary_marker)
                                     : -1; // TODO: don't use sentinel value

    if (GLOBALS->signal_pixmap_width < 60)
        GLOBALS->signal_pixmap_width = 60;

    MaxSignalLength_2(dirty_kick);
}

void MaxSignalLength_2(char dirty_kick)
{
    if (!GLOBALS->in_button_press_wavewindow_c_1) {
        if (!GLOBALS->do_resize_signals) {
            int os;
            os = 48;
            if (GLOBALS->initial_signal_window_width > os) {
                os = GLOBALS->initial_signal_window_width;
            }

            if (GLOBALS->signalwindow) {
                /* printf("VALUES: %d %d %d\n", GLOBALS->initial_signal_window_width,
                 * allocation.width, GLOBALS->max_signal_name_pixel_width); */
                if (GLOBALS->first_unsized_signals && GLOBALS->max_signal_name_pixel_width != 0) {
                    GLOBALS->first_unsized_signals = 0;
                    gtk_paned_set_position(GTK_PANED(GLOBALS->panedwindow),
                                           GLOBALS->max_signal_name_pixel_width + 30);
                } else {
                    gtk_widget_set_size_request(GTK_WIDGET(GLOBALS->signalwindow), os + 30, -1);
                }
            }
        } else if ((GLOBALS->do_resize_signals) && (GLOBALS->signalwindow)) {
            int oldusize;
            int rs;

            if (GLOBALS->initial_signal_window_width > GLOBALS->max_signal_name_pixel_width) {
                rs = GLOBALS->initial_signal_window_width;
            } else {
                rs = GLOBALS->max_signal_name_pixel_width;
            }

            oldusize = gtk_widget_get_width(GLOBALS->signalwindow);
            if ((oldusize != rs) ||
                (dirty_kick)) { /* keep signalwindow from expanding arbitrarily large */
                int wx, wy;
                get_window_size(&wx, &wy);

                if ((3 * rs) < (2 * wx)) /* 2/3 width max */
                {
                    int os = (rs < 48) ? 48 : rs;
                    int desired = os + 30;
                    gtk_widget_set_size_request(GTK_WIDGET(GLOBALS->signalwindow), 80, -1);
                    if (GLOBALS->panedwindow && (dirty_kick || desired > oldusize)) {
                        gtk_paned_set_position(GTK_PANED(GLOBALS->panedwindow), desired);
                    }
                } else {
                    int os = 48;
                    if (GLOBALS->initial_signal_window_width > os) {
                        os = GLOBALS->initial_signal_window_width;
                    }

                    gtk_widget_set_size_request(GTK_WIDGET(GLOBALS->signalwindow), 80, -1);
                    if (GLOBALS->panedwindow && dirty_kick) {
                        gtk_paned_set_position(GTK_PANED(GLOBALS->panedwindow), os + 30);
                    }
                }
            }
        }
    }
}

/***************************************************************************/

void UpdateSigValue(GwTrace *t)
{
    GwBitVector *bv = NULL;
    GwTrace *tscan = NULL;

    GwMarker *primary_marker = gw_project_get_primary_marker(GLOBALS->project);

    if (!t)
        return;
    if ((t->asciivalue) && (t->asciitime == gw_marker_get_position(primary_marker)))
        return;

    if (t->flags & (TR_BLANK | TR_ANALOG_BLANK_STRETCH)) /* seek to real xact trace if present... */
    {
        int bcnt = 0;
        tscan = t;
        while ((tscan) && (tscan = GivePrevTrace(tscan))) {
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

        if ((tscan) && (tscan->vector)) {
            bv = tscan->n.vec;
            do {
                bv = bv->transaction_chain; /* correlate to blank trace */
            } while (bv && (bcnt--));
            if (bv) {
                /* nothing, we just want to set bv */
            }
        }
    }

    if ((t->name || bv) && (bv || !(t->flags & (TR_BLANK | TR_ANALOG_BLANK_STRETCH)))) {
        GLOBALS->shift_timebase = t->shift;
        DEBUG(printf("UpdateSigValue: %s\n", t->name));

        if (gw_marker_is_enabled(primary_marker) && (!(t->flags & TR_EXCLUDE))) {
            t->asciitime = gw_marker_get_position(primary_marker);
            if (t->asciivalue)
                free_2(t->asciivalue);

            if (bv || t->vector) {
                char *str, *str2;
                GwVectorEnt *v;
                GwTrace *ts;
                GwTrace t_temp;

                if (bv) {
                    ts = &t_temp;
                    memcpy(ts, tscan, sizeof(GwTrace));
                    ts->vector = 1;
                    ts->n.vec = bv;
                } else {
                    ts = t;
                    bv = t->n.vec;
                }

                v = bsearch_vector(bv, gw_marker_get_position(primary_marker) - ts->shift);
                str = convert_ascii(ts, v);
                if (str) {
                    str2 = (char *)malloc_2(strlen(str) + 2);
                    *str2 = '=';
                    strcpy(str2 + 1, str);
                    free_2(str);

                    t->asciivalue = str2;
                } else {
                    t->asciivalue = NULL;
                }
            } else {
                char *str;
                GwHistEnt *h_ptr;
                if ((h_ptr = bsearch_node(t->n.nd,
                                          gw_marker_get_position(primary_marker) - t->shift))) {
                    if (!t->n.nd->extvals) {
                        unsigned char h_val = h_ptr->v.h_val;
                        if (t->n.nd->vartype == GW_VAR_TYPE_VCD_EVENT) {
                            h_val = (h_ptr->time >= GLOBALS->tims.first) &&
                                            ((gw_marker_get_position(primary_marker) -
                                              GLOBALS->shift_timebase) == h_ptr->time)
                                        ? GW_BIT_1
                                        : GW_BIT_0; /* generate impulse */
                        }

                        if (t->flags & TR_INVERT) {
                            h_val = gw_bit_invert(h_val);
                        }

                        str = (char *)calloc_2(1, 3 * sizeof(char));
                        str[0] = '=';
                        str[1] = gw_bit_to_char(h_val);

                        t->asciivalue = str;
                    } else {
                        char *str2;

                        if (h_ptr->flags & GW_HIST_ENT_FLAG_REAL) {
                            if (!(h_ptr->flags & GW_HIST_ENT_FLAG_STRING)) {
                                str = convert_ascii_real(t, &h_ptr->v.h_double);
                            } else {
                                str = convert_ascii_string((char *)h_ptr->v.h_vector);
                            }
                        } else {
                            str = convert_ascii_vec(t, h_ptr->v.h_vector);
                        }

                        if (str) {
                            str2 = (char *)malloc_2(strlen(str) + 2);
                            *str2 = '=';
                            strcpy(str2 + 1, str);
                            free_2(str);

                            t->asciivalue = str2;
                        } else {
                            t->asciivalue = NULL;
                        }
                    }
                } else {
                    t->asciivalue = NULL;
                }
            }
        }
    }
}

/***************************************************************************/

void calczoom(gdouble z0)
{
    gdouble ppf, frame;
    ppf = ((gdouble)(GLOBALS->pixelsperframe = 200));
    frame = pow(GLOBALS->zoombase, -z0);

    if (frame > ((gdouble)MAX_HISTENT_TIME / (gdouble)4.0)) {
        GLOBALS->nsperframe = ((gdouble)MAX_HISTENT_TIME / (gdouble)4.0);
    } else if (frame < (gdouble)1.0) {
        GLOBALS->nsperframe = 1.0;
    } else {
        GLOBALS->nsperframe = frame;
    }

    GLOBALS->hashstep = 10.0;

    if (GLOBALS->zoom_pow10_snap)
        if (GLOBALS->nsperframe > 10.0) {
            GwTime nsperframe2;
            gdouble p = 10.0;
            gdouble scale;
            int l;
            l = (int)((log(GLOBALS->nsperframe) / log(p)) + 0.5); /* nearest power of 10 */
            nsperframe2 = pow(p, (gdouble)l);

            scale = (gdouble)nsperframe2 / (gdouble)GLOBALS->nsperframe;
            ppf *= scale;
            GLOBALS->pixelsperframe = ppf;

            GLOBALS->nsperframe = nsperframe2;
            GLOBALS->hashstep = ppf / 10.0;
        }

    GLOBALS->nspx = GLOBALS->nsperframe / ppf;
    GLOBALS->pxns = ppf / GLOBALS->nsperframe;

    time_trunc_set(); /* map nspx to rounding value */

    DEBUG(printf("Zoom: %e Pixelsperframe: %d, nsperframe: %e\n",
                 z0,
                 (int)GLOBALS->pixelsperframe,
                 (float)GLOBALS->nsperframe));
}
