/*
 * Copyright (c) Tony Bybell 1999-2018.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "globals.h"
#include <config.h>
#include "analyzer.h"
#include "currenttime.h"
#include "symbol.h"
#include "bsearch.h"
#include "strace.h"
#include <ctype.h>

int bsearch_timechain(GwTime key)
{
    GwTime *arr = GLOBALS->strace_ctx->timearray;
    int n = GLOBALS->strace_ctx->timearray_size;

    GLOBALS->max_compare_time_tc_bsearch_c_1 = -2;
    GLOBALS->max_compare_pos_tc_bsearch_c_1 = NULL;

    if (!arr || n <= 0)
        return (-1);

    int lo = 0;
    int hi = n - 1;
    int best = -1;

    while (lo <= hi) {
        int mid = lo + ((hi - lo) >> 1);
        GwTime obj = arr[mid];

        if (obj <= key) {
            best = mid;
            if (obj == key) {
                break;
            }
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }

    if (best >= 0 && arr[best] > -2) {
        GLOBALS->max_compare_time_tc_bsearch_c_1 = arr[best];
        GLOBALS->max_compare_pos_tc_bsearch_c_1 = &arr[best];
    }

    if ((!GLOBALS->max_compare_pos_tc_bsearch_c_1) ||
        (GLOBALS->max_compare_time_tc_bsearch_c_1 < GLOBALS->shift_timebase)) {
        GLOBALS->max_compare_pos_tc_bsearch_c_1 = arr; /* aix bsearch fix */
    }

    return (int)(GLOBALS->max_compare_pos_tc_bsearch_c_1 - arr);
}

/*****************************************************************************************/

GwHistEnt *bsearch_node(GwNode *n, GwTime key)
{
    GwHistEnt **arr = n->harray;
    int count = n->numhist;

    GLOBALS->max_compare_time_bsearch_c_1 = -2;
    GLOBALS->max_compare_pos_bsearch_c_1 = NULL;
    GLOBALS->max_compare_index = NULL;

    if (arr && count > 0) {
        int lo = 0;
        int hi = count - 1;
        int best = -1;

        while (lo <= hi) {
            int mid = lo + ((hi - lo) >> 1);
            GwTime obj = arr[mid]->time;

            if (obj <= key) {
                best = mid;
                if (obj == key) {
                    break;
                }
                lo = mid + 1;
            } else {
                hi = mid - 1;
            }
        }

        if (best >= 0 && arr[best]->time > -2) {
            GLOBALS->max_compare_time_bsearch_c_1 = arr[best]->time;
            GLOBALS->max_compare_pos_bsearch_c_1 = arr[best];
            GLOBALS->max_compare_index = &arr[best];
        }
    }

    if ((!GLOBALS->max_compare_pos_bsearch_c_1) ||
        (GLOBALS->max_compare_time_bsearch_c_1 < GW_TIME_CONSTANT(0))) {
        GLOBALS->max_compare_pos_bsearch_c_1 = n->harray[1]; /* aix bsearch fix */
        GLOBALS->max_compare_index = &(n->harray[1]);
    }

    while (GLOBALS->max_compare_pos_bsearch_c_1->next) /* non-RoSync dumper deglitching fix */
    {
        if (GLOBALS->max_compare_pos_bsearch_c_1->time !=
            GLOBALS->max_compare_pos_bsearch_c_1->next->time)
            break;
        GLOBALS->max_compare_pos_bsearch_c_1 = GLOBALS->max_compare_pos_bsearch_c_1->next;
    }

    return (GLOBALS->max_compare_pos_bsearch_c_1);
}

/*****************************************************************************************/

GwVectorEnt *bsearch_vector(GwBitVector *b, GwTime key)
{
    GwVectorEnt **arr = b->vectors;
    int count = b->numregions;

    GLOBALS->vmax_compare_time_bsearch_c_1 = -2;
    GLOBALS->vmax_compare_pos_bsearch_c_1 = NULL;
    GLOBALS->vmax_compare_index = NULL;

    if (arr && count > 0) {
        int lo = 0;
        int hi = count - 1;
        int best = -1;

        while (lo <= hi) {
            int mid = lo + ((hi - lo) >> 1);
            GwTime obj = arr[mid]->time;

            if (obj <= key) {
                best = mid;
                if (obj == key) {
                    break;
                }
                lo = mid + 1;
            } else {
                hi = mid - 1;
            }
        }

        if (best >= 0 && arr[best]->time > -2) {
            GLOBALS->vmax_compare_time_bsearch_c_1 = arr[best]->time;
            GLOBALS->vmax_compare_pos_bsearch_c_1 = arr[best];
            GLOBALS->vmax_compare_index = &arr[best];
        }
    }

    if ((!GLOBALS->vmax_compare_pos_bsearch_c_1) ||
        (GLOBALS->vmax_compare_time_bsearch_c_1 < GW_TIME_CONSTANT(0))) {
        /* ignore warning: array index of '1' indexes past the end of an array (that contains 1
         * elements) [-Warray-bounds] */
        /* because this array is allocated with size > that declared in the structure definition via
         * end of structure malloc padding */
        GLOBALS->vmax_compare_pos_bsearch_c_1 = b->vectors[1]; /* aix bsearch fix */
        GLOBALS->vmax_compare_index = &(b->vectors[1]);
    }

    while (GLOBALS->vmax_compare_pos_bsearch_c_1->next) /* non-RoSync dumper deglitching fix */
    {
        if (GLOBALS->vmax_compare_pos_bsearch_c_1->time !=
            GLOBALS->vmax_compare_pos_bsearch_c_1->next->time)
            break;
        GLOBALS->vmax_compare_pos_bsearch_c_1 = GLOBALS->vmax_compare_pos_bsearch_c_1->next;
    }

    return (GLOBALS->vmax_compare_pos_bsearch_c_1);
}

/*****************************************************************************************/

static int compar_trunc(const void *s1, const void *s2)
{
    char *str;
    char vcache[2];
    int key, obj;

    str = (char *)s2;
    key = *((int *)s1);

    vcache[0] = *str;
    vcache[1] = *(str + 1);
    *str = '+';
    *(str + 1) = 0;
    obj = font_engine_string_measure(GLOBALS->wavefont, GLOBALS->trunc_asciibase_bsearch_c_1);
    *str = vcache[0];
    *(str + 1) = vcache[1];

    if ((obj <= key) && (obj > GLOBALS->maxlen_trunc)) {
        GLOBALS->maxlen_trunc = obj;
        GLOBALS->maxlen_trunc_pos_bsearch_c_1 = str;
    }

    return (key - obj);
}

char *bsearch_trunc(char *ascii, int maxlen)
{
    int len;

    if ((maxlen <= 0) || (!ascii) || (!(len = strlen(ascii))))
        return (NULL);

    GLOBALS->maxlen_trunc_pos_bsearch_c_1 = NULL;

    if (GLOBALS->wavefont->is_mono) {
        int adjusted_len = maxlen / GLOBALS->wavefont->mono_width;
        if (adjusted_len)
            adjusted_len--;
        if (GLOBALS->wavefont->mono_width <= maxlen) {
            GLOBALS->maxlen_trunc_pos_bsearch_c_1 = ascii + adjusted_len;
        }
    } else {
        GLOBALS->maxlen_trunc = 0;

        if (bsearch(&maxlen,
                    GLOBALS->trunc_asciibase_bsearch_c_1 = ascii,
                    len,
                    sizeof(char),
                    compar_trunc)) {
            /* nothing, all side effects are in bsearch */
        }
    }

    return (GLOBALS->maxlen_trunc_pos_bsearch_c_1);
}

char *bsearch_trunc_print(char *ascii, int maxlen)
{
    int len;

    if ((maxlen <= 0) || (!ascii) || (!(len = strlen(ascii))))
        return (NULL);

    GLOBALS->maxlen_trunc = 0;
    GLOBALS->maxlen_trunc_pos_bsearch_c_1 = NULL;

    if (bsearch(&maxlen,
                GLOBALS->trunc_asciibase_bsearch_c_1 = ascii,
                len,
                sizeof(char),
                compar_trunc)) {
        /* nothing, all side effects are in bsearch */
    }

    return (GLOBALS->maxlen_trunc_pos_bsearch_c_1);
}

/*****************************************************************************************/
