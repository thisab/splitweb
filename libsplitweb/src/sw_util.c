/* Wire reads, checked and wide arithmetic, rounding, strings, images. */
#include <string.h>
#include "sw_internal.h"

/* Returned by a reader after a failed read: enough zero bytes for any fixed
 * field. Constant data, not state. */
static const sw_u8 sw_zeros[16] = { 0 };
static const sw_u8 sw_empty[1] = { 0 };

/* ------------------------------------------------------------ wire reads */

sw_u16 sw_get_u16(const sw_u8 *b)
{
    return (sw_u16)((sw_u16)b[0] | (sw_u16)((sw_u16)b[1] << 8));
}

sw_u32 sw_get_u32(const sw_u8 *b)
{
    return (sw_u32)b[0] | ((sw_u32)b[1] << 8) | ((sw_u32)b[2] << 16) | ((sw_u32)b[3] << 24);
}

/* Two's complement without implementation-defined conversions. */
sw_i32 sw_get_i32(const sw_u8 *b)
{
    sw_u32 u = sw_get_u32(b);
    if (u <= 0x7FFFFFFFUL)
        return (sw_i32)u;
    return -(sw_i32)(0xFFFFFFFFUL - u) - 1;
}

void sw_rd_init(sw_rd *r, const sw_u8 *p, sw_u32 len)
{
    r->p = p ? p : sw_empty;
    r->len = len;
    r->pos = 0;
    r->bad = 0;
    r->need = r->at = r->have = 0;
}

sw_u32 sw_rd_left(const sw_rd *r)
{
    return r->len - r->pos;
}

const sw_u8 *sw_rd_take(sw_rd *r, sw_u32 n)
{
    const sw_u8 *q;
    if (r->bad)
        return sw_zeros;
    if (n > r->len - r->pos) {
        r->bad = 1;
        r->need = n;
        r->at = r->pos;
        r->have = r->len - r->pos;
        return sw_zeros;
    }
    q = r->p + r->pos;
    r->pos += n;
    return q;
}

sw_u8 sw_rd_u8(sw_rd *r) { return sw_rd_take(r, 1)[0]; }
sw_u16 sw_rd_u16(sw_rd *r) { return sw_get_u16(sw_rd_take(r, 2)); }
sw_u32 sw_rd_u32(sw_rd *r) { return sw_get_u32(sw_rd_take(r, 4)); }
sw_i32 sw_rd_i32(sw_rd *r) { return sw_get_i32(sw_rd_take(r, 4)); }
sw_wide sw_rd_u64(sw_rd *r) { return sw_get_u64(sw_rd_take(r, 8)); }

/* ---------------------------------------------------- checked arithmetic */

int sw_add_u32(sw_u32 a, sw_u32 b, sw_u32 *r)
{
    if (b > 0xFFFFFFFFUL - a)
        return 0;
    *r = a + b;
    return 1;
}

int sw_mul_u32(sw_u32 a, sw_u32 b, sw_u32 *r)
{
    if (a != 0 && b > 0xFFFFFFFFUL / a)
        return 0;
    *r = a * b;
    return 1;
}

int sw_add_i32(sw_i32 a, sw_i32 b, sw_i32 *r)
{
    /* limits written out: INT_MAX may be 16-bit */
    const sw_i32 max = (sw_i32)0x7FFFFFFFL;
    const sw_i32 min = -max - 1;
    if (b > 0 && a > max - b)
        return 0;
    if (b < 0 && a < min - b)
        return 0;
    *r = a + b;
    return 1;
}

sw_i32 sw_fx_round(sw_i32 v)
{
    /* floor((v + 32) / 64) with no overflow and no shift of a negative
     * value. For v < 0, w = -(v + 1) >= 0 and the result is
     * -(floor(w / 64) + floor((w % 64 + 32) / 64)). */
    sw_i32 w;
    if (v >= 0)
        return v / 64 + (v % 64 + 32) / 64;
    w = -(v + 1);
    return -(w / 64 + (w % 64 + 32) / 64);
}

/* ------------------------------------------------------- wide arithmetic */

sw_wide sw_wide_from(sw_u32 v)
{
    sw_wide w;
    w.hi = 0;
    w.lo = v;
    return w;
}

sw_wide sw_wide_add(sw_wide a, sw_u32 b)
{
    sw_u32 lo = (a.lo + b) & 0xFFFFFFFFUL;
    if (lo < a.lo)
        a.hi = (a.hi + 1) & 0xFFFFFFFFUL;
    a.lo = lo;
    return a;
}

sw_wide sw_wide_mul(sw_u32 a, sw_u32 b)
{
    /* schoolbook multiplication in 16-bit halves */
    sw_u32 al = a & 0xFFFFUL, ah = a >> 16;
    sw_u32 bl = b & 0xFFFFUL, bh = b >> 16;
    sw_u32 ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
    sw_u32 mid = (ll >> 16) + (lh & 0xFFFFUL) + (hl & 0xFFFFUL);
    sw_wide w;
    w.lo = ((mid & 0xFFFFUL) << 16) | (ll & 0xFFFFUL);
    w.hi = (hh + (lh >> 16) + (hl >> 16) + (mid >> 16)) & 0xFFFFFFFFUL;
    return w;
}

int sw_wide_cmp(sw_wide a, sw_wide b)
{
    if (a.hi != b.hi)
        return a.hi < b.hi ? -1 : 1;
    if (a.lo != b.lo)
        return a.lo < b.lo ? -1 : 1;
    return 0;
}

int sw_wide_add_ok(sw_wide a, sw_wide b, sw_wide *out)
{
    sw_wide r;
    sw_u32 carry;
    r.lo = (a.lo + b.lo) & 0xFFFFFFFFUL;
    carry = r.lo < a.lo ? 1U : 0U;
    if (b.hi > 0xFFFFFFFFUL - a.hi || (carry && a.hi + b.hi == 0xFFFFFFFFUL))
        return 0;
    r.hi = (a.hi + b.hi + carry) & 0xFFFFFFFFUL;
    *out = r;
    return 1;
}

int sw_wide_sub_ok(sw_wide a, sw_wide b, sw_wide *out)
{
    sw_wide r;
    if (sw_wide_cmp(a, b) < 0)
        return 0;
    r.lo = (a.lo - b.lo) & 0xFFFFFFFFUL;
    r.hi = (a.hi - b.hi - (a.lo < b.lo ? 1U : 0U)) & 0xFFFFFFFFUL;
    *out = r;
    return 1;
}

sw_wide sw_wide_max(void)
{
    sw_wide w;
    w.hi = 0xFFFFFFFFUL;
    w.lo = 0xFFFFFFFFUL;
    return w;
}

sw_wide sw_get_u64(const sw_u8 *p)
{
    sw_wide w;
    w.lo = sw_get_u32(p);
    w.hi = sw_get_u32(p + 4);
    return w;
}

/* ---------------------------------------------------------------- strings */

int sw_charset_defined(sw_u16 charset)
{
    return charset >= 1 && charset <= 6;
}

int sw_sb_byte_class(sw_u16 charset, sw_u8 b)
{
    if (charset == SW_CS_WINDOWS_1252
        && (b == 0x81 || b == 0x8D || b == 0x8F || b == 0x90 || b == 0x9D))
        return 1;
    if (b < 0x20 || b == 0x7F)
        return 2;
    if ((charset == SW_CS_ISO_8859_1 || charset == SW_CS_ISO_8859_15) && b >= 0x80 && b <= 0x9F)
        return 2;
    return 0;
}

int sw_utf8_decode(const sw_u8 *p, sw_u32 n, sw_u32 *cp)
{
    sw_u8 c = p[0];
    sw_u8 lo = 0x80, hi = 0xBF;
    int len, i;
    sw_u32 v;
    if (c < 0x80) {
        *cp = c;
        return 1;
    }
    if (c >= 0xC2 && c <= 0xDF) {
        len = 2;
        v = c & 0x1F;
    } else if (c >= 0xE0 && c <= 0xEF) {
        len = 3;
        v = c & 0x0F;
        if (c == 0xE0)
            lo = 0xA0;       /* no overlong forms */
        else if (c == 0xED)
            hi = 0x9F;       /* no surrogates */
    } else if (c >= 0xF0 && c <= 0xF4) {
        len = 4;
        v = c & 0x07;
        if (c == 0xF0)
            lo = 0x90;       /* no overlong forms */
        else if (c == 0xF4)
            hi = 0x8F;       /* not above U+10FFFF */
    } else {
        return 0;
    }
    if (n < (sw_u32)len)
        return 0;
    for (i = 1; i < len; i++) {
        sw_u8 t = p[i];
        if (t < lo || t > hi)
            return 0;
        lo = 0x80;
        hi = 0xBF;
        v = (v << 6) | (sw_u32)(t & 0x3F);
    }
    *cp = v;
    return len;
}

int sw_utf8_count(const sw_u8 *p, sw_u32 n, sw_u32 *count, sw_u32 *bad)
{
    sw_u32 i = 0, k = 0, cp;
    while (i < n) {
        int l = sw_utf8_decode(p + i, n - i, &cp);
        if (l == 0) {
            *bad = i;
            return 0;
        }
        i += (sw_u32)l;
        k++;
    }
    *count = k;
    return 1;
}

/* ----------------------------------------------------- images and costs */

int sw_format_bpp(sw_u8 format)
{
    switch (format) {
    case SW_PF_PAL8: return 8;
    case SW_PF_RGB555: return 16;
    case SW_PF_RGB565: return 16;
    case SW_PF_RGB888: return 24;
    default: return 0;
    }
}

int sw_resource_bpp(sw_u8 format)
{
    switch (format) {
    case SW_PF_MASK1: return 1;
    case SW_PF_MASK2: return 2;
    default: return sw_format_bpp(format);
    }
}

int sw_format_is_mask(sw_u8 format)
{
    return format == SW_PF_MASK1 || format == SW_PF_MASK2;
}

sw_u8 sw_mask_value(const sw_u8 *row, sw_u8 format, sw_u32 x)
{
    if (format == SW_PF_MASK1)
        return (sw_u8)((row[x / 8U] >> (7U - x % 8U)) & 1U);
    return (sw_u8)((row[x / 4U] >> (6U - 2U * (x % 4U))) & 3U);
}

sw_u8 sw_mask_mix(sw_u8 v, sw_u8 c, sw_u8 d)
{
    /* at most 3 * 255 + 1 = 766 before the division (11.1) */
    unsigned n = (unsigned)v * c + (3U - v) * d + 1U;
    return (sw_u8)(n / 3U);
}

sw_wide sw_image_data_size(sw_u16 width, sw_u16 height, sw_u8 format)
{
    /* stride = floor((width * bpp + 31) / 32) * 4; width * 24 + 31 fits */
    sw_u32 bits = (sw_u32)width * (sw_u32)sw_resource_bpp(format) + 31UL;
    sw_u32 stride = (bits / 32UL) * 4UL;
    return sw_wide_mul(stride, (sw_u32)height);
}

sw_i32 sw_text_advance(const sw_msg_text *t, sw_u16 i)
{
    if (t->flags & 2)
        return sw_get_i32(t->advances + 4UL * i);
    return (sw_i32)sw_get_u16(t->advances + 2UL * i);
}

sw_u32 sw_object_cost(const sw_message *m)
{
    /* at most 32 + 65535 + 4 * 65535: fits */
    sw_u32 c = 32;
    switch (m->op) {
    case SW_OP_TEXT:
        c += m->u.text.text.n;
        if (!(m->u.text.flags & 1))
            c += (sw_u32)4 * (sw_u32)m->u.text.char_count;
        break;
    case SW_OP_INTERACTIVE_REGION:
        c += m->u.region.href.n;
        break;
    case SW_OP_SEMANTIC_TEXT:
        c += m->u.semantic.text.n;
        break;
    default:
        break;
    }
    return c;
}

/* --------------------------------------------------- memory accounting */

sw_u32 sw_mem_charge(const sw_mem *m, sw_size n)
{
    sw_u32 v = (sw_u32)n, g = m->granule ? m->granule : 1, r;
    if ((sw_size)v != n || n == 0)
        return 0;
    r = v % g;
    if (r && !sw_add_u32(v, g - r, &v))
        return 0;
    if (!sw_add_u32(v, m->overhead, &v))
        return 0;
    return v;
}

static void *mem_alloc(void *user, sw_size n)
{
    sw_mem *m = (sw_mem *)user;
    sw_u32 c = sw_mem_charge(m, n);
    void *p;
    if (c == 0 || (m->limit && (m->live > m->limit || c > m->limit - m->live))) {
        m->failures++;
        return 0;
    }
    p = m->base.alloc(m->base.user, n);
    if (!p) {
        m->failures++;
        return 0;
    }
    m->live += c;
    if (m->live > m->peak)
        m->peak = m->live;
    m->blocks++;
    m->allocations++;
    return p;
}

static void mem_free(void *user, void *p, sw_size n)
{
    sw_mem *m = (sw_mem *)user;
    if (!p)
        return;
    m->base.free(m->base.user, p, n);
    m->live -= sw_mem_charge(m, n);
    m->blocks--;
}

void sw_mem_init(sw_mem *m, const sw_allocator *base, sw_u32 limit, sw_u32 granule,
                 sw_u32 overhead)
{
    memset(m, 0, sizeof(*m));
    m->base = *base;
    m->limit = limit;
    m->granule = granule ? granule : 1;
    m->overhead = overhead;
}

void sw_mem_allocator(sw_mem *m, sw_allocator *out)
{
    out->alloc = mem_alloc;
    out->free = mem_free;
    out->user = m;
}
