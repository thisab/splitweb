/* Rendering helpers: device rounding, clipping, layer mapping, text
 * positions, vertical extents and hit testing (PROTOCOL.md 2.3, 2.4, 9.6,
 * 10.3; D-071, D-075). Integer only; no allocation. */
#include "sw_internal.h"

#define I32_MAX ((sw_i32)0x7FFFFFFFL)
#define I32_MIN (-I32_MAX - 1)

sw_i32 sw_sat_add(sw_i32 a, sw_i32 b)
{
    if (b > 0 && a > I32_MAX - b)
        return I32_MAX;
    if (b < 0 && a < I32_MIN - b)
        return I32_MIN;
    return a + b;
}

sw_i32 sw_sat_sub(sw_i32 a, sw_i32 b)
{
    if (b < 0 && a > I32_MAX + b)
        return I32_MAX;
    if (b > 0 && a < I32_MIN + b)
        return I32_MIN;
    return a - b;
}

/* v = 64 * *q + *r with 0 <= *r < 64, for any v, without shifting a negative
 * value. */
static void fx_split(sw_i32 v, sw_i32 *q, sw_i32 *r)
{
    if (v >= 0) {
        *q = v / 64;
    } else {
        *q = -((-(v + 1)) / 64) - 1;
    }
    *r = v - *q * 64;
}

/* round(a + b) (2.3), exact: the integer parts are below 2^26 in magnitude. */
static sw_i32 round_sum(sw_i32 a, sw_i32 b)
{
    sw_i32 qa, ra, qb, rb;
    fx_split(a, &qa, &ra);
    fx_split(b, &qb, &rb);
    return qa + qb + (ra + rb + 32) / 64;
}

void sw_rect_device(const sw_rect *r, sw_drect *out)
{
    out->x0 = sw_fx_round(r->x);
    out->y0 = sw_fx_round(r->y);
    out->x1 = round_sum(r->x, r->w);
    out->y1 = round_sum(r->y, r->h);
}

int sw_drect_empty(const sw_drect *r)
{
    return r->x0 >= r->x1 || r->y0 >= r->y1;
}

int sw_drect_intersect(const sw_drect *a, const sw_drect *b, sw_drect *out)
{
    sw_drect t;
    t.x0 = a->x0 > b->x0 ? a->x0 : b->x0;
    t.y0 = a->y0 > b->y0 ? a->y0 : b->y0;
    t.x1 = a->x1 < b->x1 ? a->x1 : b->x1;
    t.y1 = a->y1 < b->y1 ? a->y1 : b->y1;
    if (sw_drect_empty(&t)) {
        t.x1 = t.x0;
        t.y1 = t.y0;
        *out = t;
        return 0;
    }
    *out = t;
    return 1;
}

void sw_drect_offset(sw_drect *r, sw_i32 dy)
{
    r->y0 = sw_sat_add(r->y0, dy);
    r->y1 = sw_sat_add(r->y1, dy);
}

sw_i32 sw_border_px(sw_u16 b)
{
    sw_i32 px;
    if (b == 0)
        return 0;
    px = ((sw_i32)b + 32) / 64;
    return px < 1 ? 1 : px;
}

/* ------------------------------------------------------------- layers */

static const sw_rec_layer *layer_rec(const sw_doc *d, sw_u16 layer)
{
    if (layer == 0 || layer > d->nlayers || !d->layers[layer - 1])
        return 0;
    return (const sw_rec_layer *)sw_rec_body(d->layers[layer - 1]);
}

sw_i32 sw_layer_offset(const sw_doc *d, sw_u16 layer, sw_i32 sy)
{
    const sw_rec_layer *l = layer_rec(d, layer);
    sw_i32 scrolled = sw_sat_sub(0, sy), b, bh, shift, lim;
    if (!l || (l->mode != 1 && l->mode != 2))
        return scrolled;
    if (l->mode == 1)
        return 0;                                   /* FIXED */
    /* STICKY: shift = clamp(sy + round(sticky_top) - B, 0,
                             max(0, round(limit_bottom) - (B + H))) */
    b = sw_fx_round(l->bounds.y);
    bh = round_sum(l->bounds.y, l->bounds.h);       /* B + H */
    shift = sw_sat_sub(sw_sat_add(sy, sw_fx_round(l->sticky_top)), b);
    lim = sw_sat_sub(sw_fx_round(l->limit_bottom), bh);
    if (lim < 0)
        lim = 0;
    if (shift < 0)
        shift = 0;
    if (shift > lim)
        shift = lim;
    return sw_sat_add(scrolled, shift);
}

/* --------------------------------------------------------------- text */

/* Next character of UTF-8 text at *i (validated on input in strict mode;
 * here, a byte that does not start a valid sequence is one character with no
 * code point). */
static sw_u32 utf8_next(const sw_u8 *p, sw_u16 n, sw_u16 *i)
{
    sw_u8 c = p[*i];
    sw_u32 cp, min;
    int k, j;
    if (c < 0x80) {
        (*i)++;
        return c;
    }
    if (c >= 0xC2 && c <= 0xDF) {
        k = 1;
        cp = c & 0x1FU;
        min = 0x80;
    } else if (c >= 0xE0 && c <= 0xEF) {
        k = 2;
        cp = c & 0x0FU;
        min = 0x800;
    } else if (c >= 0xF0 && c <= 0xF4) {
        k = 3;
        cp = c & 0x07U;
        min = 0x10000UL;
    } else {
        (*i)++;
        return 0xFFFFFFFFUL;
    }
    if ((sw_u32)*i + (sw_u32)k >= (sw_u32)n) {
        (*i)++;
        return 0xFFFFFFFFUL;
    }
    for (j = 1; j <= k; j++) {
        sw_u8 t = p[*i + j];
        if ((t & 0xC0) != 0x80) {
            (*i)++;
            return 0xFFFFFFFFUL;
        }
        cp = (cp << 6) | (sw_u32)(t & 0x3F);
    }
    if (cp < min || cp > 0x10FFFFUL || (cp >= 0xD800 && cp <= 0xDFFF)) {
        (*i)++;
        return 0xFFFFFFFFUL;
    }
    *i = (sw_u16)(*i + k + 1);
    return cp;
}

/* Advance of a code point in a sparse table (2: n x (u32 cp, ufx16)). */
static int sparse_find(const sw_u8 *t, sw_u16 n, sw_u32 cp, sw_i32 *adv)
{
    sw_u16 lo = 0, hi = n;
    while (lo < hi) {
        sw_u16 mid = (sw_u16)(lo + (hi - lo) / 2);
        sw_u32 k = sw_get_u32(t + 6UL * mid);
        if (k == cp) {
            *adv = (sw_i32)sw_get_u16(t + 6UL * mid + 4);
            return 1;
        }
        if (k < cp)
            lo = (sw_u16)(mid + 1);
        else
            hi = mid;
    }
    return 0;
}

void sw_text_begin(sw_text_cursor *c, const sw_rec *r, const sw_font *font)
{
    const sw_rec_text *t = (const sw_rec_text *)sw_rec_body(r);
    c->t = t;
    c->font = font;
    c->text = sw_rec_bytes(r);
    c->adv = c->text + SW_ALIGN4((sw_u32)t->byte_count);
    c->i = 0;
    c->at = 0;
    c->flags = 0;
    c->implicit = (sw_u8)((t->flags & 1) != 0);
    if (c->implicit && (!font || !font->table || font->table_type < 1 || font->table_type > 2))
        c->flags |= SW_TEXT_NO_TABLE;
    fx_split(t->x, &c->q, &c->rem);
    c->x = c->q + (c->rem + 32) / 64;
}

sw_u16 sw_text_next(sw_text_cursor *c, sw_i32 *dx, sw_u16 max)
{
    const sw_rec_text *t = c->t;
    const sw_font *font = c->font;
    sw_i32 q = c->q, rem = c->rem, prev = c->x, cur, a = 0, qa, ra;
    sw_u16 n = 0, at = c->at;
    int flags = c->flags;
    while (n < max && c->i < t->char_count) {
        if (!c->implicit) {
            a = (t->flags & 2) ? sw_get_i32(c->adv + 4UL * c->i)
                               : (sw_i32)sw_get_u16(c->adv + 2UL * c->i);
        } else if (flags & SW_TEXT_NO_TABLE) {
            a = 0;
        } else if (at >= t->byte_count) {
            a = 0;
            flags |= SW_TEXT_NO_GLYPH;
        } else if (font->table_type == 1) {
            sw_u16 v = sw_get_u16(font->table + 2UL * c->text[at]);
            at++;
            if (v == 0xFFFFU) {
                a = 0;
                flags |= SW_TEXT_NO_GLYPH;
            } else {
                a = (sw_i32)v;
            }
        } else {
            sw_u32 cp = utf8_next(c->text, t->byte_count, &at);
            if (!sparse_find(font->table, font->entries, cp, &a)) {
                a = 0;
                flags |= SW_TEXT_NO_GLYPH;
            }
        }
        /* o[i+1] = o[i] + a, exactly, as 64 * q + rem */
        fx_split(a, &qa, &ra);
        rem += ra;
        q = sw_sat_add(q, qa);
        if (rem >= 64) {
            rem -= 64;
            q = sw_sat_add(q, 1);
        }
        if (q == I32_MAX || q == I32_MIN)
            flags |= SW_TEXT_SATURATED;
        cur = sw_sat_add(q, (rem + 32) / 64);
        dx[n++] = sw_sat_sub(cur, prev);
        prev = cur;
        c->i++;
    }
    c->q = q;
    c->rem = rem;
    c->x = prev;
    c->at = at;
    c->flags = (sw_u8)flags;
    return n;
}

int sw_text_dx(const sw_rec *r, const sw_font *font, sw_i32 *x0, sw_i32 *dx)
{
    sw_text_cursor c;
    sw_u16 n = ((const sw_rec_text *)sw_rec_body(r))->char_count;
    sw_text_begin(&c, r, font);
    *x0 = c.x;
    sw_text_next(&c, dx, n);
    return c.flags;
}

/* ------------------------------------------------------------ extents */

/* Bounds of a record with a rectangle (all but TEXT). */
static const sw_rect *rec_bounds(const sw_rec *r)
{
    const void *b = sw_rec_body(r);
    switch (r->type) {
    case SW_REC_RECT: return &((const sw_rec_rect *)b)->bounds;
    case SW_REC_IMAGE: return &((const sw_rec_image *)b)->dest;
    case SW_REC_MASK: return &((const sw_rec_mask *)b)->dest;
    case SW_REC_PLACEHOLDER: return &((const sw_rec_placeholder *)b)->dest;
    case SW_REC_REGION: return &((const sw_rec_region *)b)->bounds;
    case SW_REC_LAYER: return &((const sw_rec_layer *)b)->bounds;
    case SW_REC_SEMANTIC: return &((const sw_rec_semantic *)b)->bounds;
    default: return 0;
    }
}

/* Rows of the clip, if any, narrow [*y0, *y1). */
static void clip_rows(const sw_rec *r, sw_i32 *y0, sw_i32 *y1)
{
    const sw_rect *clip = sw_rec_clip(r);
    if (clip) {
        sw_i32 c0 = sw_fx_round(clip->y), c1 = round_sum(clip->y, clip->h);
        if (c0 > *y0)
            *y0 = c0;
        if (c1 < *y1)
            *y1 = c1;
    }
}

int sw_rec_rows(const sw_rec *r, sw_i32 *top, sw_i32 *bottom)
{
    sw_i32 y0, y1;
    if (r->type == SW_REC_TEXT) {
        /* the protocol gives no bound for glyphs: only the clip limits them */
        y0 = I32_MIN;
        y1 = I32_MAX;
    } else {
        const sw_rect *b = rec_bounds(r);
        if (!b)
            return 0;
        y0 = sw_fx_round(b->y);
        y1 = round_sum(b->y, b->h);
    }
    clip_rows(r, &y0, &y1);
    *top = y0;
    *bottom = y1;
    return y0 < y1;
}

int sw_text_rows(const sw_rec *r, sw_i32 above, sw_i32 below, sw_i32 *top, sw_i32 *bottom)
{
    const sw_rec_text *t = (const sw_rec_text *)sw_rec_body(r);
    sw_i32 base = sw_fx_round(t->baseline), y0, y1;
    if (above < 0)
        above = 0;
    if (below < 0)
        below = 0;
    y0 = sw_sat_sub(base, above);
    y1 = sw_sat_add(sw_sat_add(base, below), 1);
    clip_rows(r, &y0, &y1);
    *top = y0;
    *bottom = y1;
    return y0 < y1;
}

/* -------------------------------------------------------- hit testing */

static int contains(const sw_drect *d, sw_i32 c, sw_i32 r)
{
    return d->x0 <= c && c < d->x1 && d->y0 <= r && r < d->y1;
}

/* 64 * v + 32, clamped to the sw_i32 range. */
static sw_i32 centre(sw_i32 v)
{
    if (v > 33554431L)
        return I32_MAX;
    if (v < -33554432L)
        return I32_MIN;
    return v * 64 + 32;
}

/* Screen rectangle of a record's bounds (or of its clip), through the
 * offset of its layer. */
static void screen_rect(const sw_rect *b, sw_i32 off, sw_drect *dr)
{
    sw_rect_device(b, dr);
    sw_drect_offset(dr, off);
}

/* Whether the pixel is within the record's clip (true without a clip). */
static int in_clip(const sw_rec *rec, sw_i32 off, sw_i32 c, sw_i32 r)
{
    const sw_rect *clip = sw_rec_clip(rec);
    sw_drect dr;
    if (!clip)
        return 1;
    screen_rect(clip, off, &dr);
    return contains(&dr, c, r);
}

int sw_hit_test(const sw_doc *d, sw_i32 sy, sw_i32 c, sw_i32 r, sw_hit *hit)
{
    /* One pass in paint order, no allocation. A layer takes the pixel if its
       screen bounds contain it and one of its regions, or one of its opaque
       records (a filled RECT, a DRAW_IMAGE), covers it there; the layer of
       the highest index (paint order) that takes it wins, else the document.
       Within the winner, the last region sent that covers the pixel is the
       hit; if only opaque records cover it, nothing is hit. */
    sw_i32 best = -1, off = 0, loff = 0;
    sw_u16 lcached = 0xFFFFU;
    int lin = 0;
    sw_iter it;
    const sw_rec *rec, *found = 0;
    sw_drect dr;
    if (!d)
        return 0;
    for (rec = sw_doc_first(d, &it); rec; rec = sw_doc_next(&it)) {
        const sw_rect *b;
        int is_region = rec->type == SW_REC_REGION, opaque;
        opaque = (rec->type == SW_REC_RECT && (rec->flags & SW_RF_FILL))
                 || rec->type == SW_REC_IMAGE
                 || rec->type == SW_REC_PLACEHOLDER;    /* an opaque fill (9.10.2) */
        if (!is_region && !(opaque && rec->layer != 0))
            continue;
        if ((sw_i32)rec->layer < best)
            continue;
        if (rec->layer != lcached) {
            /* offset and containment of this record's layer */
            const sw_rec_layer *l = layer_rec(d, rec->layer);
            lcached = rec->layer;
            loff = sw_layer_offset(d, rec->layer, sy);
            lin = 1;
            if (rec->layer != 0) {
                lin = 0;
                if (l) {
                    screen_rect(&l->bounds, loff, &dr);
                    lin = contains(&dr, c, r);
                }
            }
        }
        if (!lin)
            continue;
        b = rec_bounds(rec);
        screen_rect(b, loff, &dr);
        if (!contains(&dr, c, r) || !in_clip(rec, loff, c, r))
            continue;
        if ((sw_i32)rec->layer > best) {
            best = rec->layer;
            off = loff;
            found = 0;
        }
        if (is_region)
            found = rec;                    /* the last one sent wins */
    }
    if (!found)
        return 0;
    hit->region = found;
    hit->layer_id = found->layer ? layer_rec(d, found->layer)->object_id : 0;
    hit->x = centre(c);
    hit->y = centre(sw_sat_sub(r, off));
    return 1;
}
