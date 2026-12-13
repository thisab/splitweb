/* Splitweb Win32 client: software stretching into transient strips (sstretch.h, D7 E5, D-167). */
#include <string.h>
#include "sstretch.h"

/* (2d + 1) * sn <= (2 * 32766 + 1) * 32767 < 2^31 for d < dn <= SS_MAXDIM, sn <= SS_MAXDIM; the result
   is below sn because 2d + 1 < 2 dn. */
sw_u32 ss_map(sw_u32 d, sw_u32 sn, sw_u32 dn)
{
    return ((2UL * d + 1UL) * sn) / (2UL * dn);
}

/* q, r: the quotient and remainder of (2x + 1) sn by 2 dn; each step adds 2 sn, that is sq and sr
   (sr < 2 dn, so r + sr < 4 dn and one correction suffices). */
void ss_xmap(sw_u16 *xmap, sw_u32 x0, sw_u32 n, sw_u32 sn, sw_u32 dn)
{
    sw_u32 den = 2UL * dn, num = (2UL * x0 + 1UL) * sn, q = num / den, r = num % den;
    sw_u32 sq = (2UL * sn) / den, sr = (2UL * sn) % den, i;
    for (i = 0; i < n; i++) {
        xmap[i] = (sw_u16)q;
        q += sq;
        r += sr;
        if (r >= den) {
            r -= den;
            q++;
        }
    }
}

sw_u32 ss_src_bits(int kind)
{
    return (kind == SS_555_565 || kind == SS_555_888) ? 16UL : 8UL;
}

sw_u32 ss_dst_bytes(int kind)
{
    return (kind == SS_555_565 || kind == SS_PAL_565) ? 2UL : 3UL;
}

sw_u32 ss_stride(sw_u32 n, sw_u32 bytes)
{
    return (n * bytes + 3UL) & ~3UL;
}

void ss_lut_set(sw_u8 *lut, int kind, unsigned i, unsigned r, unsigned g, unsigned b)
{
    i &= 255U;
    if (kind == SS_PAL_565) {
        ((sw_u16 *)lut)[i] = (sw_u16)(((r & 0xF8U) << 8) | ((g & 0xFCU) << 3) | ((b & 0xFFU) >> 3));
    } else {
        ((sw_u32 *)lut)[i] = (sw_u32)(b & 255U) | ((sw_u32)(g & 255U) << 8) | ((sw_u32)(r & 255U) << 16);
    }
}

/* 5 bits to 8 by replication */
static const sw_u8 w5[32] = {
    0, 8, 16, 24, 33, 41, 49, 57, 66, 74, 82, 90, 99, 107, 115, 123,
    132, 140, 148, 156, 165, 173, 181, 189, 198, 206, 214, 222, 231, 239, 247, 255
};

#define B5(p) ((sw_u32)w5[(p) & 31U])
#define G5(p) ((sw_u32)w5[((p) >> 5) & 31U])
#define R5(p) ((sw_u32)w5[((p) >> 10) & 31U])

void ss_row(const sw_u8 *srow, sw_u8 *drow, const sw_u16 *xmap, sw_u32 n, int kind, const sw_u8 *lut)
{
    sw_u32 i = 0;
    if (kind == SS_555_565) {
        const sw_u16 *s = (const sw_u16 *)srow;
        sw_u16 *d = (sw_u16 *)drow;
        for (; i < n; i++) {
            unsigned p = s[xmap[i]];
            d[i] = (sw_u16)(((p & 0x7FE0U) << 1) | (p & 0x1FU) | ((p >> 4) & 0x20U));
        }
    } else if (kind == SS_PAL_565) {
        const sw_u16 *l = (const sw_u16 *)lut;
        sw_u16 *d = (sw_u16 *)drow;
        for (; i < n; i++)
            d[i] = l[srow[xmap[i]]];
    } else if (kind == SS_555_888) {
        /* four pixels B G R B | G R B G | R B G R as three little-endian words, then the tail by bytes */
        const sw_u16 *s = (const sw_u16 *)srow;
        sw_u32 *w = (sw_u32 *)drow;
        for (; i + 4UL <= n; i += 4UL) {
            unsigned p0 = s[xmap[i]], p1 = s[xmap[i + 1UL]], p2 = s[xmap[i + 2UL]], p3 = s[xmap[i + 3UL]];
            w[0] = B5(p0) | (G5(p0) << 8) | (R5(p0) << 16) | (B5(p1) << 24);
            w[1] = G5(p1) | (R5(p1) << 8) | (B5(p2) << 16) | (G5(p2) << 24);
            w[2] = R5(p2) | (B5(p3) << 8) | (G5(p3) << 16) | (R5(p3) << 24);
            w += 3;
        }
        drow += 3UL * i;
        for (; i < n; i++) {
            unsigned p = s[xmap[i]];
            *drow++ = (sw_u8)B5(p);
            *drow++ = (sw_u8)G5(p);
            *drow++ = (sw_u8)R5(p);
        }
    } else {
        /* the same packing from 32-bit table entries B G R 0 */
        const sw_u32 *q = (const sw_u32 *)lut;
        sw_u32 *w = (sw_u32 *)drow;
        for (; i + 4UL <= n; i += 4UL) {
            sw_u32 c0 = q[srow[xmap[i]]], c1 = q[srow[xmap[i + 1UL]]];
            sw_u32 c2 = q[srow[xmap[i + 2UL]]], c3 = q[srow[xmap[i + 3UL]]];
            w[0] = c0 | (c1 << 24);
            w[1] = (c1 >> 8) | (c2 << 16);
            w[2] = (c2 >> 16) | (c3 << 8);
            w += 3;
        }
        drow += 3UL * i;
        for (; i < n; i++) {
            sw_u32 c = q[srow[xmap[i]]];
            *drow++ = (sw_u8)(c & 255U);
            *drow++ = (sw_u8)((c >> 8) & 255U);
            *drow++ = (sw_u8)((c >> 16) & 255U);
        }
    }
}

int ss_plan_make(ss_plan *p, int kind, sw_u32 iw, sw_u32 ih, sw_u32 dw, sw_u32 dh,
                 sw_u32 vx0, sw_u32 vy0, sw_u32 n, sw_u32 rows, sw_u32 strip_bytes, sw_u32 cols)
{
    if (kind < SS_555_565 || kind > SS_PAL_888)
        return SS_NO_KIND;
    if (!iw || !ih || !dw || !dh || iw > SS_MAXDIM || ih > SS_MAXDIM || dw > SS_MAXDIM || dh > SS_MAXDIM)
        return SS_NO_DIM;
    if (!n || !rows || vx0 >= dw || vy0 >= dh || n > dw - vx0 || rows > dh - vy0)
        return SS_NO_RECT;
    if (n > cols || cols > SS_MAXCOLS)
        return SS_NO_COLS;
    p->kind = kind;
    p->iw = iw;
    p->ih = ih;
    p->dw = dw;
    p->dh = dh;
    p->vx0 = vx0;
    p->vy0 = vy0;
    p->n = n;
    p->rows = rows;
    p->sstride = (iw * ss_src_bits(kind) + 31UL) / 32UL * 4UL;
    p->dstride = ss_stride(n, ss_dst_bytes(kind));
    p->srows = strip_bytes / p->dstride;
    if (!p->srows)
        return SS_NO_STRIP;
    if (p->srows > rows)
        p->srows = rows;
    return SS_OK;
}

/* lut | xmap | strip, each offset a multiple of 4 */
static sw_u32 xmap_bytes(sw_u32 cols)
{
    return (2UL * cols + 3UL) & ~3UL;
}

static sw_u32 strip_for(sw_u32 cols, sw_u32 strip_bytes)
{
    sw_u32 row = ss_stride(cols, 3UL);
    return strip_bytes < row ? row : (strip_bytes + 3UL) & ~3UL;
}

sw_u32 ss_ws_size(sw_u32 cols, sw_u32 strip_bytes)
{
    if (!cols || cols > SS_MAXCOLS || strip_bytes > 1024UL * 1024UL)
        return 0;
    return SS_LUT_BYTES + xmap_bytes(cols) + strip_for(cols, strip_bytes);
}

int ss_ws_acquire(ss_ws *w, sw_u32 cols, sw_u32 strip_bytes, ss_alloc_fn fa, void *user)
{
    sw_u32 size;
    if (w->state == SS_WS_READY)
        return 1;
    if (w->state == SS_WS_FAILED)
        return 0;
    size = ss_ws_size(cols, strip_bytes);
    w->attempts++;
    w->block = size ? (sw_u8 *)fa(user, size) : 0;
    if (!w->block) {
        w->state = SS_WS_FAILED;
        w->failures++;
        return 0;
    }
    w->bytes = size;
    w->lut = w->block;
    w->xmap = (sw_u16 *)(w->block + SS_LUT_BYTES);
    w->cols = cols;
    w->strip = w->block + SS_LUT_BYTES + xmap_bytes(cols);
    w->strip_bytes = strip_for(cols, strip_bytes);
    w->lut_serial = 0;
    w->lut_kind = 0;
    w->state = SS_WS_READY;
    return 1;
}

void ss_ws_release(ss_ws *w, ss_free_fn ff, void *user)
{
    if (w->state == SS_WS_READY && w->block)
        ff(user, w->block, w->bytes);
    w->block = 0;
    w->bytes = 0;
    w->lut = 0;
    w->xmap = 0;
    w->cols = 0;
    w->strip = 0;
    w->strip_bytes = 0;
    w->lut_serial = 0;
    w->lut_kind = 0;
    w->state = SS_WS_NONE;
}

unsigned long ss_run(const ss_plan *p, ss_ws *w, const sw_u8 *src, ss_emit_fn emit, void *user)
{
    sw_u32 y, r, nr, sy, last = 0, rowb = p->n * ss_dst_bytes(p->kind);
    unsigned long strips = 0;
    ss_xmap(w->xmap, p->vx0, p->n, p->iw, p->dw);
    for (y = 0; y < p->rows; y += nr) {
        nr = p->rows - y < p->srows ? p->rows - y : p->srows;
        /* destination row y + r is stored at strip row nr - 1 - r (bottom-up); a row reading the same
           source row as the row above it is a copy of that row */
        for (r = 0; r < nr; r++) {
            sw_u8 *drow = w->strip + (nr - 1UL - r) * p->dstride;
            sy = ss_map(p->vy0 + y + r, p->ih, p->dh);
            if (r > 0 && sy == last)
                memcpy(drow, drow + p->dstride, (size_t)rowb);
            else
                ss_row(src + (p->ih - 1UL - sy) * p->sstride, drow, w->xmap, p->n, p->kind, w->lut);
            last = sy;
        }
        emit(user, w->strip, y, nr);
        strips++;
    }
    return strips;
}
