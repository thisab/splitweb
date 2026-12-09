/* Structural checks of encoded images at completion (PROTOCOL.md 9.4.2 step
 * 3): the zlib header (4.5) and the JPEG marker structure (4.6.1). Nothing
 * here decodes image data. The data is read through a callback, so the
 * checks work on any storage (one block, or blocks of an image store). */
#include "sw_internal.h"

/* ------------------------------------------------------------- reporting */

typedef struct sw_cr {
    sw_check_fn pf;
    void *pu;
    sw_u32 count;
} sw_cr;

static void cr(sw_cr *c, sw_u16 what, sw_u32 a, sw_u32 b, sw_u32 x, sw_u32 d)
{
    c->count++;
    if (c->pf)
        c->pf(c->pu, what, a, b, x, d);
}

/* ------------------------------------------------------------------ zlib */

int sw_zlib_header(const sw_u8 *p, sw_u32 n, sw_check_fn pf, void *pu)
{
    sw_cr c;
    sw_u32 cmf, flg;
    c.pf = pf;
    c.pu = pu;
    c.count = 0;
    if (n < 2 || !p) {
        cr(&c, SW_ZH_MISSING, 0, 0, 0, 0);
        return 0;
    }
    cmf = p[0];
    flg = p[1];
    if ((cmf & 0x0FU) != 8)
        cr(&c, SW_ZH_CM, cmf & 0x0FU, 0, 0, 0);
    if ((cmf >> 4) > 7)
        cr(&c, SW_ZH_CINFO, cmf >> 4, 0, 0, 0);
    if ((cmf * 256U + flg) % 31U)
        cr(&c, SW_ZH_FCHECK, 0, 0, 0, 0);
    if (flg & 0x20U)
        cr(&c, SW_ZH_FDICT, 0, 0, 0, 0);
    return c.count == 0;
}

/* ------------------------------------------------------------------ JPEG */

/* A reading window over the data. Offsets are always below size. */
typedef struct sw_jr {
    sw_read_fn rd;
    void *ru;
    sw_u32 size;
    const sw_u8 *p;
    sw_u32 base, n;
    int bad;
} sw_jr;

static sw_u32 jb(sw_jr *r, sw_u32 off)
{
    if (off >= r->base && off - r->base < r->n)
        return r->p[off - r->base];
    if (r->bad || off >= r->size)
        return r->bad = 1, 0;
    r->p = r->rd(r->ru, off, &r->n);
    if (!r->p || r->n == 0) {
        r->n = 0;
        r->bad = 1;
        return 0;
    }
    if (r->n > r->size - off)
        r->n = r->size - off;
    r->base = off;
    return r->p[0];
}

static sw_u32 jb16(sw_jr *r, sw_u32 off)
{
    sw_u32 hi = jb(r, off);
    return (hi << 8) | jb(r, off + 1);
}

/* DQT (B.2.4.1): 8-bit tables, ids 0-3, no zero value. */
static void j_dqt(sw_jr *r, sw_u32 seg, sw_u32 sl, sw_u32 *qt, sw_cr *c)
{
    sw_u32 i = 0, k;
    while (i < sl) {
        sw_u32 v = jb(r, seg + i), pq = v >> 4, tq = v & 15U;
        int zero = 0;
        i++;
        if (pq != 0) {
            cr(c, SW_JS_DQT_PRECISION, pq, 0, 0, 0);
            return;
        }
        if (tq > 3) {
            cr(c, SW_JS_DQT_ID, tq, 0, 0, 0);
            return;
        }
        if (sl - i < 64) {
            cr(c, SW_JS_DQT_SHORT, 0, 0, 0, 0);
            return;
        }
        for (k = 0; k < 64; k++)
            if (jb(r, seg + i + k) == 0)
                zero = 1;
        if (zero)
            cr(c, SW_JS_DQT_ZERO, tq, 0, 0, 0);
        *qt |= 1UL << tq;
        i += 64;
    }
}

/* DHT (B.2.4.2): baseline classes and ids, 1-256 codes, a prefix code with
 * no all-ones code, DC symbols at most 11. */
static void j_dht(sw_jr *r, sw_u32 seg, sw_u32 sl, sw_u32 *ht, sw_cr *c)
{
    sw_u32 i = 0, k;
    while (i < sl) {
        sw_u32 v = jb(r, seg + i), tc = v >> 4, th = v & 15U, total = 0, kraft = 0;
        int dcbad = 0;
        i++;
        if (tc > 1 || th > 1) {
            cr(c, SW_JS_DHT_CLASS, tc, th, 0, 0);
            return;
        }
        if (sl - i < 16) {
            cr(c, SW_JS_DHT_COUNTS_TRUNC, 0, 0, 0, 0);
            return;
        }
        for (k = 1; k <= 16; k++) {
            sw_u32 cnt = jb(r, seg + i + k - 1);
            total += cnt;
            kraft += cnt << (16 - k);     /* at most 255 x 65535: fits 32 bits */
        }
        i += 16;
        if (total == 0 || total > 256) {
            cr(c, SW_JS_DHT_TOTAL, tc, th, total, 0);
            return;
        }
        if (sl - i < total) {
            cr(c, SW_JS_DHT_SYMS_TRUNC, 0, 0, 0, 0);
            return;
        }
        if (tc == 0)
            for (k = 0; k < total; k++)
                if (jb(r, seg + i + k) > 11)
                    dcbad = 1;
        i += total;
        /* sum of 2^(16 - length) over the codes: 2^16 means the code is
           complete, so one code is all 1-bits, which JPEG forbids */
        if (kraft >= 0x10000UL)
            cr(c, SW_JS_DHT_PREFIX, tc, th, kraft > 0x10000UL ? 1 : 0, 0);
        if (dcbad)
            cr(c, SW_JS_DHT_DC_SYMBOL, th, 0, 0, 0);
        *ht |= 1UL << (tc * 2 + th);
    }
}

/* From the first byte after SOS to the final EOI: 0xFF only as FF 00, a run
 * of fill bytes only before EOI, nothing after EOI. */
static void j_entropy(sw_jr *r, sw_u32 i, sw_cr *c)
{
    sw_u32 n = r->size;
    while (i < n) {
        sw_u32 b = i, j, m;
        while (b < n && jb(r, b) != 0xFF && !r->bad)
            b++;
        if (r->bad)
            return;
        if (b >= n || b + 1 >= n) {
            cr(c, SW_JS_NO_EOI, 0, 0, 0, 0);
            return;
        }
        if (jb(r, b + 1) == 0x00) {
            i = b + 2;
            continue;
        }
        j = b;
        while (j < n && jb(r, j) == 0xFF)
            j++;
        if (j < n && jb(r, j) == 0xD9) {
            if (j != n - 1)
                cr(c, SW_JS_AFTER_EOI, 0, 0, 0, 0);
            return;
        }
        if (j >= n) {
            cr(c, SW_JS_NO_EOI, 0, 0, 0, 0);
            return;
        }
        m = jb(r, j);
        if (m >= 0xD0 && m <= 0xD7)
            cr(c, SW_JS_RST, m - 0xD0, 0, 0, 0);
        else if (j > b + 1)
            cr(c, SW_JS_FILL, 0, 0, 0, 0);
        else
            cr(c, SW_JS_MARKER_AFTER_SOS, m, 0, 0, 0);
        return;
    }
    cr(c, SW_JS_NO_EOI, 0, 0, 0, 0);
}

int sw_jpeg_structure(sw_read_fn rd, void *ru, sw_u32 size, sw_u16 width, sw_u16 height,
                      sw_check_fn pf, void *pu, sw_jpeg_info *info)
{
    sw_jr r;
    sw_cr c;
    sw_u32 pos = 2, qt = 0, ht = 0, nf = 0, ids[3], lh = 0, lv = 0;
    int have_sof = 0;
    c.pf = pf;
    c.pu = pu;
    c.count = 0;
    r.rd = rd;
    r.ru = ru;
    r.size = size;
    r.p = 0;
    r.base = r.n = 0;
    r.bad = 0;
    if (size < 2 || jb(&r, 0) != 0xFF || jb(&r, 1) != 0xD8) {
        cr(&c, r.bad ? SW_JS_UNREADABLE : SW_JS_NO_SOI, 0, 0, 0, 0);
        return 0;
    }
    for (;;) {
        sw_u32 m, len, seg, sl;
        if (r.bad)
            break;
        if (size - pos < 2) {
            cr(&c, SW_JS_ENDS_BEFORE_SOS, 0, 0, 0, 0);
            return 0;
        }
        if (jb(&r, pos) != 0xFF) {
            cr(&c, SW_JS_NO_MARKER, pos, 0, 0, 0);
            return 0;
        }
        m = jb(&r, pos + 1);
        if (m == 0xD8 || m == 0xD9 || m == 0xFF || (m >= 0xD0 && m <= 0xD7) || m == 0x01) {
            cr(&c, SW_JS_MARKER_BEFORE_SOS, m, 0, 0, 0);
            return 0;
        }
        if (size - pos < 4) {
            cr(&c, SW_JS_SEG_TRUNC, m, 0, 0, 0);
            return 0;
        }
        len = jb16(&r, pos + 2);
        if (len < 2) {
            cr(&c, SW_JS_SEG_LENGTH, m, len, 0, 0);
            return 0;
        }
        if (len > size - pos - 2) {
            cr(&c, SW_JS_SEG_PAST_END, m, len, 0, 0);
            return 0;
        }
        seg = pos + 4;
        sl = len - 2;
        if ((m >= 0xE0 && m <= 0xEF) || m == 0xFE) {
            /* APPn and COM: skipped, never interpreted (4.6.3) */
        } else if (m == 0xDB) {
            j_dqt(&r, seg, sl, &qt, &c);
        } else if (m == 0xC4) {
            j_dht(&r, seg, sl, &ht, &c);
        } else if (m == 0xC0) {
            sw_u32 prec, x, y, k, comp[3][4];
            if (have_sof) {
                cr(&c, SW_JS_SOF_SECOND, 0, 0, 0, 0);
                return 0;
            }
            if (sl < 6) {
                cr(&c, SW_JS_SOF_TRUNC, 0, 0, 0, 0);
                return 0;
            }
            prec = jb(&r, seg);
            y = jb16(&r, seg + 1);
            x = jb16(&r, seg + 3);
            nf = jb(&r, seg + 5);
            if (prec != 8)
                cr(&c, SW_JS_SOF_PRECISION, prec, 0, 0, 0);
            if (x != width || y != height)
                cr(&c, SW_JS_SOF_SIZE, x, y, width, height);
            if (nf != 1 && nf != 3) {
                cr(&c, SW_JS_SOF_NF, nf, 0, 0, 0);
                return 0;
            }
            if (sl != 6 + 3 * nf) {
                cr(&c, SW_JS_SOF_LENGTH, 0, 0, 0, 0);
                return 0;
            }
            for (k = 0; k < nf; k++) {
                sw_u32 hv = jb(&r, seg + 7 + 3 * k);
                comp[k][0] = jb(&r, seg + 6 + 3 * k);
                comp[k][1] = hv >> 4;
                comp[k][2] = hv & 15U;
                comp[k][3] = jb(&r, seg + 8 + 3 * k);
                ids[k] = comp[k][0];
            }
            if (nf == 3 && (ids[0] == ids[1] || ids[0] == ids[2] || ids[1] == ids[2]))
                cr(&c, SW_JS_SOF_IDS, 0, 0, 0, 0);
            if (nf == 1 && (comp[0][1] != 1 || comp[0][2] != 1))
                cr(&c, SW_JS_SOF_GREY_SAMPLING, 0, 0, 0, 0);
            if (nf == 3) {
                sw_u32 h = comp[0][1], v = comp[0][2];
                if (!((h == 1 && v == 1) || (h == 2 && v == 1) || (h == 2 && v == 2)))
                    cr(&c, SW_JS_SOF_LUMA, h, v, 0, 0);
                if (comp[1][1] != 1 || comp[1][2] != 1 || comp[2][1] != 1 || comp[2][2] != 1)
                    cr(&c, SW_JS_SOF_CHROMA, 0, 0, 0, 0);
            }
            for (k = 0; k < nf; k++)
                if (comp[k][3] > 3 || !(qt & (1UL << comp[k][3])))
                    cr(&c, SW_JS_SOF_QT, comp[k][0], comp[k][3], 0, 0);
            lh = comp[0][1];
            lv = comp[0][2];
            have_sof = 1;
        } else if (m == 0xDA) {
            sw_u32 ns, k, same;
            if (!have_sof) {
                cr(&c, SW_JS_SOS_BEFORE_SOF, 0, 0, 0, 0);
                return 0;
            }
            ns = sl ? jb(&r, seg) : 0;
            if (sl != 1 + 2 * ns + 3) {
                cr(&c, SW_JS_SOS_LENGTH, 0, 0, 0, 0);
                return 0;
            }
            same = ns == nf;
            for (k = 0; same && k < ns; k++)
                if (jb(&r, seg + 1 + 2 * k) != ids[k])
                    same = 0;
            if (!same)
                cr(&c, SW_JS_SOS_COMPONENTS, 0, 0, 0, 0);
            for (k = 0; k < ns; k++) {
                sw_u32 t = jb(&r, seg + 2 + 2 * k), td = t >> 4, ta = t & 15U;
                if (td > 1 || ta > 1)
                    cr(&c, SW_JS_SOS_SELECTORS, td, ta, 0, 0);
                if (td > 1 || !(ht & (1UL << td)))
                    cr(&c, SW_JS_SOS_NO_DC, td, 0, 0, 0);
                if (ta > 1 || !(ht & (1UL << (2 + ta))))
                    cr(&c, SW_JS_SOS_NO_AC, ta, 0, 0, 0);
            }
            {
                sw_u32 ss = jb(&r, seg + 1 + 2 * ns), se = jb(&r, seg + 2 + 2 * ns),
                       ahal = jb(&r, seg + 3 + 2 * ns);
                if (ss != 0 || se != 63 || ahal != 0)
                    cr(&c, SW_JS_SOS_PARAMS, ss, se, ahal, 0);
            }
            j_entropy(&r, pos + 2 + len, &c);
            break;
        } else {
            cr(&c, SW_JS_NOT_ALLOWED, m, 0, 0, 0);
            return 0;
        }
        pos += 2 + len;
    }
    if (r.bad) {
        cr(&c, SW_JS_UNREADABLE, 0, 0, 0, 0);
        return 0;
    }
    if (c.count)
        return 0;
    if (info) {
        info->nf = (sw_u8)nf;
        info->h = (sw_u8)lh;
        info->v = (sw_u8)lv;
    }
    return 1;
}
