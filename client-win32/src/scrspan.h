/* Splitweb Win32 client: the rows a scroll by copy must repaint because of non-root layers.
 * Portable C89 (no windows.h), so that the rule can be checked on the host against a row-by-row
 * simulation of the window (tests/test_scrspan.c).
 *
 * view.c scrolls the window by ScrollWindowEx: what the window shows moves by dy rows and the strip
 * uncovered is invalid. A record of a layer that does not move with the document (FIXED, or STICKY
 * while it sticks) is wrong in two places: where its displaced copy landed, and where it now
 * belongs. This module collects those rows as a short sorted list of disjoint spans, so that a
 * fixed header at the top and a fixed banner at the bottom stay two small spans and do not become
 * one span over the whole viewport. */
#ifndef SCRSPAN_H
#define SCRSPAN_H

#include "splitweb.h"

/* Capacity. The window's update region after a vertical scroll is these spans (full width, so one
 * rectangle each) and the one strip ScrollWindowEx uncovers, and paint() in view.c draws it
 * rectangle by rectangle only up to PAINT_RECTS (8) of them, else by the bounding box (the
 * viewport, if a header and a banner are both invalid). 7 spans + the strip is exactly 8 for a vertical
 * scroll of an unobscured window; anything more (a side strip, areas ScrollWindowEx invalidates because
 * the window is covered) makes paint() use the bounding box: correct, only slower. */
#define SCRSPAN_MAX 7

typedef struct {
    sw_i32 vh;                      /* viewport height: spans are clipped to [0, vh) */
    int n;                          /* spans in use */
    int fallback;                   /* more disjoint spans than SCRSPAN_MAX were asked for */
    sw_i32 lo[SCRSPAN_MAX];         /* sorted; span i is rows [lo[i], hi[i]); disjoint and */
    sw_i32 hi[SCRSPAN_MAX];         /* not touching (lo[i + 1] > hi[i]) */
} scrspan;

void scrspan_init(scrspan *s, sw_i32 vh);

/* Adds rows [a, b): clipped to the viewport, ignored if empty, merged with every span it overlaps
 * or touches (a span bridging two merges both). If it would make more than SCRSPAN_MAX disjoint
 * spans, the set collapses into the one span from the first to the last row and `fallback` is set:
 * the conservative bound (never beyond the first and last rows added), and it stays one
 * span for the rest of the plan. */
void scrspan_add(scrspan *s, sw_i32 a, sw_i32 b);

/* 1 if a layer whose offset goes from oo to on while the window moves by dy rows follows the
 * copy (moves with the document): nothing to repaint for its records. */
int scrspan_follows(sw_i32 oo, sw_i32 on, sw_i32 dy);

/* One record of a non-root layer, with rows [top, bottom) before its layer offset: unless its layer
 * follows the copy, adds where its displaced old pixels landed and where it now belongs
 * (saturating arithmetic: any 32-bit input is safe). */
void scrspan_record(scrspan *s, sw_i32 top, sw_i32 bottom, sw_i32 oo, sw_i32 on, sw_i32 dy);

#endif
