/*
 * sw_pal8_inverse.c
 *
 * SPDX-License-Identifier: IJG
 *
 * Third-party-derived code, adapted for Splitweb. Derived from libjpeg-turbo
 * 3.2.1, src/jquant2.c (vendored unchanged as
 * third_party/libjpeg-turbo/src/jquant2.c), functions find_nearby_colors,
 * find_best_colors and fill_inverse_cmap (upstream lines 628-880).
 *
 * Upstream notice, as in jquant2.c:
 * This file was part of the Independent JPEG Group's software:
 * Copyright (C) 1991-1996, Thomas G. Lane.
 * libjpeg-turbo Modifications:
 * Copyright (C) 2009, 2014-2015, 2020, 2022-2023, D. R. Commander.
 * For conditions of distribution and use, see the accompanying README.ijg
 * file.
 *
 * Splitweb Modifications:
 * Copyright (C) 2026, Thiago Silva.
 *
 * Licence: the whole file, the Splitweb modifications included, is distributed
 * under the IJG License (third_party/libjpeg-turbo/README.ijg, "LEGAL ISSUES";
 * libjpeg-turbo's summary of its terms: third_party/libjpeg-turbo/LICENSE.md).
 * It is not covered by Splitweb's MIT License. THIRD_PARTY.md records it.
 *
 * Splitweb modifications (2026-12-12), clearly indicated as the IJG License
 * asks:
 * 1. Decoupled from j_decompress_ptr / JQUANT2 state: accepts caller-supplied
 *    interleaved RGB palette[0..palette_n*3-1] and palette_n (1..256) and
 *    writes directly into a flat 32,768-byte RGB555 LUT.
 * 2. Changed distance weighting from NTSC 2:3:1 to equal RGB 1:1:1
 *    (C0_SCALE = C1_SCALE = C2_SCALE = 1) per PROTOCOL.md 4.7.
 * 3. Partitioned the 32x32x32 5-bit RGB cube into 8x8x8 = 512 boxes of
 *    4x4x4 cells (BOX_ELEMS = 4, STEP = 8, minc = 33 * box) so that the
 *    PROTOCOL.md 4.7 expansion e(v) = (v << 3) | (v >> 2) has exact uniform
 *    step 8 across every cell inside a box, eliminating quantization error.
 * 4. Replaced int/JLONG/JSAMPLE with explicit sw_i32/sw_u8/sw_u16 widths so
 *    squared distances up to 3 * 255^2 = 195,075 are safe on 16-bit targets.
 * 5. Preserved strict '<' update in find_best_colors and '<=' pruning in
 *    find_nearby_colors with ascending palette index order so equal-distance
 *    ties always resolve deterministically to the lowest palette index.
 * 6. Added sw_pal8_inverse_fill() to populate all 512 boxes eagerly in a
 *    single pass with zero heap allocations.
 */

#include "sw_pal8_inverse.h"

#define MAXNUMCOLORS 256

/* 8x8x8 boxes of 4x4x4 5-bit RGB cells; within each 4-value box, the upper
 * two bits (box = 0..7) are constant so e(v) = (v << 3) | (v >> 2) steps by
 * an exact constant STEP = 8 starting from minc = 33 * box. */
#define BOX_C0_ELEMS 4
#define BOX_C1_ELEMS 4
#define BOX_C2_ELEMS 4
#define BOX_CELLS    (BOX_C0_ELEMS * BOX_C1_ELEMS * BOX_C2_ELEMS)

#define C0_SCALE 1L
#define C1_SCALE 1L
#define C2_SCALE 1L

#define STEP_C0 (8L * C0_SCALE)
#define STEP_C1 (8L * C1_SCALE)
#define STEP_C2 (8L * C2_SCALE)

static int find_nearby_colors(const sw_u8 *palette, sw_u16 numcolors,
                              int minc0, int minc1, int minc2,
                              sw_u8 colorlist[])
/* Locate the colormap entries close enough to an update box to be candidates
 * for the nearest entry to some cell(s) in the update box.  The update box
 * is specified by the exact PROTOCOL.md 4.7 e(v) coordinates of its first
 * cell.  The number of candidate colormap entries is returned, and their
 * colormap indexes are placed in colorlist[] in ascending order.
 * Uses Heckbert's "locally sorted search" criterion.
 */
{
    int maxc0, maxc1, maxc2;
    int centerc0, centerc1, centerc2;
    sw_u16 i;
    int x, ncolors;
    sw_i32 minmaxdist, min_dist, max_dist, tdist;
    sw_i32 mindist[MAXNUMCOLORS]; /* min distance to colormap entry i */

    /* Upper corner and exact midpoint of the 4x4x4 box (step 8 -> span 24). */
    maxc0 = minc0 + 24;
    centerc0 = (minc0 + maxc0) >> 1;
    maxc1 = minc1 + 24;
    centerc1 = (minc1 + maxc1) >> 1;
    maxc2 = minc2 + 24;
    centerc2 = (minc2 + maxc2) >> 1;

    /* For each color in colormap, find:
     *  1. its minimum squared-distance to any point in the update box
     *     (zero if color is within update box);
     *  2. its maximum squared-distance to any point in the update box.
     * Note: Cast differences to sw_i32 before squaring for 16-bit portability.
     */
    minmaxdist = 0x7FFFFFFFL;

    for (i = 0; i < numcolors; i++) {
        /* Compute squared-c0-distance term, then add in the other two. */
        x = (int)palette[3 * (unsigned)i];
        if (x < minc0) {
            tdist = (sw_i32)(x - minc0) * C0_SCALE;
            min_dist = tdist * tdist;
            tdist = (sw_i32)(x - maxc0) * C0_SCALE;
            max_dist = tdist * tdist;
        } else if (x > maxc0) {
            tdist = (sw_i32)(x - maxc0) * C0_SCALE;
            min_dist = tdist * tdist;
            tdist = (sw_i32)(x - minc0) * C0_SCALE;
            max_dist = tdist * tdist;
        } else {
            min_dist = 0;
            tdist = (sw_i32)((x <= centerc0) ? (x - maxc0) : (x - minc0)) * C0_SCALE;
            max_dist = tdist * tdist;
        }

        x = (int)palette[3 * (unsigned)i + 1];
        if (x < minc1) {
            tdist = (sw_i32)(x - minc1) * C1_SCALE;
            min_dist += tdist * tdist;
            tdist = (sw_i32)(x - maxc1) * C1_SCALE;
            max_dist += tdist * tdist;
        } else if (x > maxc1) {
            tdist = (sw_i32)(x - maxc1) * C1_SCALE;
            min_dist += tdist * tdist;
            tdist = (sw_i32)(x - minc1) * C1_SCALE;
            max_dist += tdist * tdist;
        } else {
            tdist = (sw_i32)((x <= centerc1) ? (x - maxc1) : (x - minc1)) * C1_SCALE;
            max_dist += tdist * tdist;
        }

        x = (int)palette[3 * (unsigned)i + 2];
        if (x < minc2) {
            tdist = (sw_i32)(x - minc2) * C2_SCALE;
            min_dist += tdist * tdist;
            tdist = (sw_i32)(x - maxc2) * C2_SCALE;
            max_dist += tdist * tdist;
        } else if (x > maxc2) {
            tdist = (sw_i32)(x - maxc2) * C2_SCALE;
            min_dist += tdist * tdist;
            tdist = (sw_i32)(x - minc2) * C2_SCALE;
            max_dist += tdist * tdist;
        } else {
            tdist = (sw_i32)((x <= centerc2) ? (x - maxc2) : (x - minc2)) * C2_SCALE;
            max_dist += tdist * tdist;
        }

        mindist[i] = min_dist;
        if (max_dist < minmaxdist)
            minmaxdist = max_dist;
    }

    /* Any entry with mindist[i] <= minmaxdist may win (including equal-distance
     * ties, hence '<=' rather than '<'). Scanning i in 0..numcolors-1 keeps
     * colorlist[] in strictly ascending palette index order. */
    ncolors = 0;
    for (i = 0; i < numcolors; i++) {
        if (mindist[i] <= minmaxdist)
            colorlist[ncolors++] = (sw_u8)i;
    }
    return ncolors;
}


static void find_best_colors(const sw_u8 *palette,
                             int minc0, int minc1, int minc2,
                             int numcolors, const sw_u8 colorlist[],
                             sw_u8 bestcolor[])
/* Find the closest colormap entry for each cell in the update box using
 * Thomas' incremental distance calculation method. Strict '<' preserves
 * deterministic lowest-index tie-breaking because colorlist[] is ascending.
 */
{
    int ic0, ic1, ic2;
    int i;
    sw_u8 icolor;
    sw_i32 *bptr;
    sw_u8 *cptr;
    sw_i32 dist0, dist1, dist2;
    sw_i32 xx0, xx1, xx2;
    sw_i32 inc0, inc1, inc2;
    sw_i32 bestdist[BOX_CELLS];

    bptr = bestdist;
    for (i = BOX_CELLS - 1; i >= 0; i--)
        *bptr++ = 0x7FFFFFFFL;

    for (i = 0; i < numcolors; i++) {
        const sw_u8 *p;
        icolor = colorlist[i];
        p = palette + 3 * (unsigned)icolor;
        /* Square of distance from (minc0, minc1, minc2) to this color */
        inc0 = ((sw_i32)minc0 - (sw_i32)p[0]) * C0_SCALE;
        dist0 = inc0 * inc0;
        inc1 = ((sw_i32)minc1 - (sw_i32)p[1]) * C1_SCALE;
        dist0 += inc1 * inc1;
        inc2 = ((sw_i32)minc2 - (sw_i32)p[2]) * C2_SCALE;
        dist0 += inc2 * inc2;
        /* Initial difference increments */
        inc0 = inc0 * (2 * STEP_C0) + STEP_C0 * STEP_C0;
        inc1 = inc1 * (2 * STEP_C1) + STEP_C1 * STEP_C1;
        inc2 = inc2 * (2 * STEP_C2) + STEP_C2 * STEP_C2;
        /* Loop over all 4x4x4 cells in box, updating distance per Thomas method */
        bptr = bestdist;
        cptr = bestcolor;
        xx0 = inc0;
        for (ic0 = BOX_C0_ELEMS - 1; ic0 >= 0; ic0--) {
            dist1 = dist0;
            xx1 = inc1;
            for (ic1 = BOX_C1_ELEMS - 1; ic1 >= 0; ic1--) {
                dist2 = dist1;
                xx2 = inc2;
                for (ic2 = BOX_C2_ELEMS - 1; ic2 >= 0; ic2--) {
                    if (dist2 < *bptr) {
                        *bptr = dist2;
                        *cptr = icolor;
                    }
                    dist2 += xx2;
                    xx2 += 2 * STEP_C2 * STEP_C2;
                    bptr++;
                    cptr++;
                }
                dist1 += xx1;
                xx1 += 2 * STEP_C1 * STEP_C1;
            }
            dist0 += xx0;
            xx0 += 2 * STEP_C0 * STEP_C0;
        }
    }
}


static void fill_inverse_cmap_box(const sw_u8 *palette, sw_u16 numcolors,
                                  sw_u8 *lut, int box0, int box1, int box2)
/* Adapted from fill_inverse_cmap: fill one 4x4x4 update box directly into the
 * flat 32,768-byte RGB555 LUT indexed by (r5 << 10) | (g5 << 5) | b5. */
{
    int minc0, minc1, minc2;
    int ic0, ic1, ic2;
    const sw_u8 *cptr;
    sw_u8 colorlist[MAXNUMCOLORS];
    int numcolors_near;
    sw_u8 bestcolor[BOX_CELLS];

    /* Start value e(box * 4) = ((box * 4) << 3) | ((box * 4) >> 2) = 33 * box */
    minc0 = box0 * 33;
    minc1 = box1 * 33;
    minc2 = box2 * 33;

    numcolors_near = find_nearby_colors(palette, numcolors, minc0, minc1, minc2, colorlist);
    find_best_colors(palette, minc0, minc1, minc2, numcolors_near, colorlist, bestcolor);

    cptr = bestcolor;
    for (ic0 = 0; ic0 < BOX_C0_ELEMS; ic0++) {
        sw_u16 r_off = (sw_u16)(((sw_u16)box0 << 12) | ((sw_u16)ic0 << 10));
        for (ic1 = 0; ic1 < BOX_C1_ELEMS; ic1++) {
            sw_u16 rg_off = (sw_u16)(r_off | ((sw_u16)box1 << 7)
                                     | ((sw_u16)ic1 << 5) | ((sw_u16)box2 << 2));
            for (ic2 = 0; ic2 < BOX_C2_ELEMS; ic2++)
                lut[rg_off + (sw_u16)ic2] = *cptr++;
        }
    }
}


void sw_pal8_inverse_fill(sw_u8 *lut, const sw_u8 *palette, sw_u16 palette_n)
{
    int box0, box1, box2;
    if (!lut || !palette || palette_n == 0 || palette_n > MAXNUMCOLORS)
        return;
    for (box0 = 0; box0 < 8; box0++)
        for (box1 = 0; box1 < 8; box1++)
            for (box2 = 0; box2 < 8; box2++)
                fill_inverse_cmap_box(palette, palette_n, lut, box0, box1, box2);
}
