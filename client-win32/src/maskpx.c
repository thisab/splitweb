/* Splitweb Win32 client: coverage-mask composition (maskpx.h, D-117). */
#include "maskpx.h"

int mp_bytes(int kind)
{
    switch (kind) {
    case MP_555: case MP_565: return 2;
    case MP_BGR24: return 3;
    case MP_BGRX32: return 4;
    }
    return 0;
}

const char *mp_name(int kind)
{
    switch (kind) {
    case MP_555: return "16-bit 5-5-5";
    case MP_565: return "16-bit 5-6-5";
    case MP_BGR24: return "24-bit BGR";
    case MP_BGRX32: return "32-bit BGRX";
    }
    return "none";
}

static unsigned word16(const mp_u8 *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

int mp_classify(int bits, const mp_u8 *raw)
{
    if (bits == 16) {
        unsigned r = word16(raw), g = word16(raw + 2), b = word16(raw + 4), w = word16(raw + 6);
        if (r == 0xF800U && g == 0x07E0U && b == 0x001FU && w == 0xFFFFU)
            return MP_565;
        if (r == 0x7C00U && g == 0x03E0U && b == 0x001FU && (w & 0x7FFFU) == 0x7FFFU)
            return MP_555;
        return MP_NONE;
    }
    if (bits == 24 || bits == 32) {
        int n = bits / 8, i, ok = 1;
        /* red: B 0, G 0, R 255; green: 0 255 0; blue: 255 0 0; white: all 255 */
        static const mp_u8 want[4][3] = { { 0, 0, 255 }, { 0, 255, 0 }, { 255, 0, 0 }, { 255, 255, 255 } };
        for (i = 0; i < 4; i++)
            if (raw[n * i] != want[i][0] || raw[n * i + 1] != want[i][1] || raw[n * i + 2] != want[i][2])
                ok = 0;
        if (ok)
            return bits == 24 ? MP_BGR24 : MP_BGRX32;
    }
    return MP_NONE;
}

int mp_channel_bits(int kind, int ch)
{
    if (kind == MP_555)
        return 5;
    if (kind == MP_565)
        return ch == 1 ? 6 : 5;
    return 8;
}

void mp_unpack(int kind, const mp_u8 *p, int q[3])
{
    unsigned w;
    switch (kind) {
    case MP_555:
        w = word16(p);
        q[0] = (int)((w >> 10) & 31);
        q[1] = (int)((w >> 5) & 31);
        q[2] = (int)(w & 31);
        break;
    case MP_565:
        w = word16(p);
        q[0] = (int)((w >> 11) & 31);
        q[1] = (int)((w >> 5) & 63);
        q[2] = (int)(w & 31);
        break;
    default:
        q[0] = p[2];
        q[1] = p[1];
        q[2] = p[0];
    }
}

void mp_pack(int kind, mp_u8 *p, const int q[3])
{
    unsigned w;
    switch (kind) {
    case MP_555:
        w = (word16(p) & 0x8000U) | ((unsigned)q[0] << 10) | ((unsigned)q[1] << 5) | (unsigned)q[2];
        p[0] = (mp_u8)(w & 255);
        p[1] = (mp_u8)(w >> 8);
        break;
    case MP_565:
        w = ((unsigned)q[0] << 11) | ((unsigned)q[1] << 5) | (unsigned)q[2];
        p[0] = (mp_u8)(w & 255);
        p[1] = (mp_u8)(w >> 8);
        break;
    default:
        p[0] = (mp_u8)q[2];
        p[1] = (mp_u8)q[1];
        p[2] = (mp_u8)q[0];
    }
}

int mp_widen(int bits, int q)
{
    long m = (1L << bits) - 1;
    /* round(q x 255 / m): never exactly one half, m being odd */
    return (int)((2L * q * 255L + m) / (2L * m));
}

int mp_quantize(int bits, int r)
{
    long m = (1L << bits) - 1;
    /* floor(r x m / 255 + 1/2): 255 is odd, so never a tie */
    return (int)((2L * r * m + 255L) / 510L);
}

/* floor(x / 3) for 0 <= x <= 766 (3 x 255 + 1) */
static mp_u8 div3[767];
static int ready;

static void init(void)
{
    int i;
    for (i = 0; i < 767; i++)
        div3[i] = (mp_u8)(i / 3);
    ready = 1;
}

void mp_ink_prepare(mp_ink *ink, int kind, int r, int g, int b, const mp_u8 *full)
{
    int v, ch, q, n = mp_bytes(kind), c[3];
    if (!ready)
        init();
    ink->r = (mp_u8)r;
    ink->g = (mp_u8)g;
    ink->b = (mp_u8)b;
    ink->kind = (mp_u8)kind;
    ink->full[0] = ink->full[1] = ink->full[2] = ink->full[3] = 0;
    for (q = 0; q < n && q < 4; q++)
        ink->full[q] = full[q];
    c[0] = r;
    c[1] = g;
    c[2] = b;
    for (v = 1; v <= 2; v++)
        for (ch = 0; ch < 3; ch++) {
            int bits = mp_channel_bits(kind, ch);
            ink->vc[v - 1][ch] = (unsigned)(v * c[ch]);
            if (bits < 8)
                for (q = 0; q < (1 << bits); q++)
                    ink->lut[v - 1][ch][q] =
                        (mp_u8)mp_quantize(bits, div3[v * c[ch] + (3 - v) * mp_widen(bits, q) + 1]);
        }
}

int mp_value(const mp_u8 *mrow, int format, mp_u32 x)
{
    if (format == MP_MASK1)
        return (mrow[x >> 3] >> (7 - (int)(x & 7))) & 1;
    return (mrow[x >> 2] >> (6 - 2 * (int)(x & 3))) & 3;
}

/* one partial pixel (v = 1 or 2) */
static void partial(const mp_ink *ink, mp_u8 *p, int v)
{
    const mp_u8 (*t)[64] = ink->lut[v - 1];
    const unsigned *vc = ink->vc[v - 1];
    unsigned w;
    int k = 3 - v;
    switch (ink->kind) {
    case MP_555:
        w = word16(p);
        w = (w & 0x8000U) | ((unsigned)t[0][(w >> 10) & 31] << 10) | ((unsigned)t[1][(w >> 5) & 31] << 5)
            | (unsigned)t[2][w & 31];
        p[0] = (mp_u8)(w & 255);
        p[1] = (mp_u8)(w >> 8);
        break;
    case MP_565:
        w = word16(p);
        w = ((unsigned)t[0][(w >> 11) & 31] << 11) | ((unsigned)t[1][(w >> 5) & 63] << 5)
            | (unsigned)t[2][w & 31];
        p[0] = (mp_u8)(w & 255);
        p[1] = (mp_u8)(w >> 8);
        break;
    default:
        p[0] = div3[vc[2] + (unsigned)k * p[0] + 1];
        p[1] = div3[vc[1] + (unsigned)k * p[1] + 1];
        p[2] = div3[vc[0] + (unsigned)k * p[2] + 1];
    }
}

static void put_full(const mp_ink *ink, mp_u8 *p, int n)
{
    p[0] = ink->full[0];
    p[1] = ink->full[1];
    if (n > 2)
        p[2] = ink->full[2];
    if (n > 3)
        p[3] = ink->full[3];
}

void mp_compose(const mp_ink *ink, mp_u8 *dst, const mp_u8 *mrow, int format, mp_u32 mx, int n)
{
    int bpp = mp_bytes(ink->kind), i = 0;
    if (bpp == 0 || n <= 0)
        return;
    if (format == MP_MASK1) {
        const mp_u8 *m = mrow + (mx >> 3);
        int bit = 7 - (int)(mx & 7);
        mp_u8 byte = *m;
        while (i < n) {
            if (bit == 7 && byte == 0 && n - i >= 8) {
                /* eight uncovered pixels */
                i += 8;
                dst += 8 * bpp;
                if (i < n)
                    byte = *++m;
                continue;
            }
            if ((byte >> bit) & 1)
                put_full(ink, dst, bpp);
            i++;
            dst += bpp;
            if (--bit < 0) {
                bit = 7;
                if (i < n)
                    byte = *++m;
            }
        }
        return;
    }
    if (format == MP_MASK2) {
        const mp_u8 *m = mrow + (mx >> 2);
        int sh = 6 - 2 * (int)(mx & 3), v;
        mp_u8 byte = *m;
        while (i < n) {
            if (sh == 6 && byte == 0 && n - i >= 4) {
                i += 4;
                dst += 4 * bpp;
                if (i < n)
                    byte = *++m;
                continue;
            }
            v = (byte >> sh) & 3;
            if (v == 3)
                put_full(ink, dst, bpp);
            else if (v)
                partial(ink, dst, v);
            i++;
            dst += bpp;
            sh -= 2;
            if (sh < 0) {
                sh = 6;
                if (i < n)
                    byte = *++m;
            }
        }
    }
}

int mp_check(const mp_ink *ink, int format, int v, const mp_u8 *before, const mp_u8 *after)
{
    int n = mp_bytes(ink->kind), i, worst = 0, max = format == MP_MASK1 ? 1 : 3;
    if (v == 0) {
        for (i = 0; i < n; i++)
            if (before[i] != after[i])
                return 99;
        return 0;
    }
    if (v == max) {
        for (i = 0; i < n; i++)
            if (ink->full[i] != after[i])
                return 99;
        return 0;
    }
    {
        int qd[3], qa[3], c[3], ch;
        mp_unpack(ink->kind, before, qd);
        mp_unpack(ink->kind, after, qa);
        c[0] = ink->r;
        c[1] = ink->g;
        c[2] = ink->b;
        for (ch = 0; ch < 3; ch++) {
            int bits = mp_channel_bits(ink->kind, ch);
            long d = mp_widen(bits, qd[ch]);
            long r = ((long)v * c[ch] + (3L - v) * d + 1L) / 3L;
            int e = qa[ch] - mp_quantize(bits, (int)r);
            if (e < 0)
                e = -e;
            if (e > worst)
                worst = e;
        }
        /* bits that are not channels stay as they were */
        if (ink->kind == MP_555 && ((before[1] ^ after[1]) & 0x80))
            return 99;
        if (ink->kind == MP_BGRX32 && before[3] != after[3])
            return 99;
    }
    return worst;
}
