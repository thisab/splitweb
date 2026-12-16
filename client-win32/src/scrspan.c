/* See scrspan.h. */
#include <string.h>
#include "scrspan.h"

void scrspan_init(scrspan *s, sw_i32 vh)
{
    memset(s, 0, sizeof(*s));
    s->vh = vh > 0 ? vh : 0;
}

void scrspan_add(scrspan *s, sw_i32 a, sw_i32 b)
{
    int first, last, total;
    if (a < 0)
        a = 0;
    if (b > s->vh)
        b = s->vh;
    if (a >= b)
        return;
    if (s->fallback) {              /* the one union span */
        if (a < s->lo[0])
            s->lo[0] = a;
        if (b > s->hi[0])
            s->hi[0] = b;
        return;
    }
    /* spans [first, last) overlap or touch [a, b) */
    for (first = 0; first < s->n && s->hi[first] < a; first++)
        ;
    for (last = first; last < s->n && s->lo[last] <= b; last++)
        ;
    if (last > first) {
        if (s->lo[first] < a)
            a = s->lo[first];
        if (s->hi[last - 1] > b)
            b = s->hi[last - 1];
    }
    total = s->n - (last - first) + 1;
    if (total > SCRSPAN_MAX) {
        if (s->lo[0] < a)
            a = s->lo[0];
        if (s->hi[s->n - 1] > b)
            b = s->hi[s->n - 1];
        s->lo[0] = a;
        s->hi[0] = b;
        s->n = 1;
        s->fallback = 1;
        return;
    }
    if (last == first) {            /* a new span between two: the tail moves up one slot */
        int k;
        for (k = s->n - 1; k >= first; k--) {
            s->lo[k + 1] = s->lo[k];
            s->hi[k + 1] = s->hi[k];
        }
    } else if (last - first > 1) {  /* a bridge: the tail moves down over the spans it replaced */
        int k, d = last - first - 1;
        for (k = last; k < s->n; k++) {
            s->lo[k - d] = s->lo[k];
            s->hi[k - d] = s->hi[k];
        }
    }
    s->lo[first] = a;
    s->hi[first] = b;
    s->n = total;
}

int scrspan_follows(sw_i32 oo, sw_i32 on, sw_i32 dy)
{
    return sw_sat_sub(on, oo) == dy;
}

void scrspan_record(scrspan *s, sw_i32 top, sw_i32 bottom, sw_i32 oo, sw_i32 on, sw_i32 dy)
{
    if (scrspan_follows(oo, on, dy))
        return;
    /* the copy of the old pixels, and the record's new place */
    scrspan_add(s, sw_sat_add(sw_sat_add(top, oo), dy), sw_sat_add(sw_sat_add(bottom, oo), dy));
    scrspan_add(s, sw_sat_add(top, on), sw_sat_add(bottom, on));
}
