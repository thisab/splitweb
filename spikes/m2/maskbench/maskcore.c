/* Mask benchmark core (3.4a): see maskcore.h. */
#include "maskcore.h"

const char *const mc_bg_name[MC_BG_COUNT] = {"white", "cream", "dark", "gradient", "stripes"};

mc_u32 mc_stride(int w, int bpp)
{
    return ((mc_u32)w * (mc_u32)bpp + 31) / 32 * 4;
}

static mc_u32 rd16(const mc_u8 *p)
{
    return (mc_u32)p[0] | ((mc_u32)p[1] << 8);
}

int mc_parse(mc_pack *p, const mc_u8 *d, mc_u32 n, void *(*alloc)(mc_u32))
{
    mc_u32 off = 8, need;
    int i, k;
    if (n < 8 || d[0] != 'S' || d[1] != 'W' || d[2] != 'M' || d[3] != 'P' || rd16(d + 4) != 1)
        return -1;
    p->count = (int)rd16(d + 6);
    if (p->count > MC_MAX_ITEMS)
        return -1;
    for (i = 0; i < p->count; i++) {
        mc_item *it = &p->item[i];
        if (n - off < MC_NAME + 8)
            return -1;
        for (k = 0; k < MC_NAME; k++)
            it->name[k] = (char)d[off + k];
        it->name[MC_NAME] = 0;
        off += MC_NAME;
        it->w = (int)rd16(d + off);
        it->h = (int)rd16(d + off + 2);
        it->r = d[off + 4];
        it->g = d[off + 5];
        it->b = d[off + 6];
        it->flags = d[off + 7];
        off += 8;
        if (it->w < 1 || it->h < 1 || it->w > 4096 || it->h > 4096)
            return -1;
        need = (mc_stride(it->w, 16) + mc_stride(it->w, 1) + mc_stride(it->w, 2) + mc_stride(it->w, 4))
               * (mc_u32)it->h;
        if (n - off < need)
            return -1;
        it->rgb555 = d + off;
        off += mc_stride(it->w, 16) * (mc_u32)it->h;
        it->m1 = d + off;
        off += mc_stride(it->w, 1) * (mc_u32)it->h;
        it->m2 = d + off;
        off += mc_stride(it->w, 2) * (mc_u32)it->h;
        it->m4 = d + off;
        off += mc_stride(it->w, 4) * (mc_u32)it->h;
        it->m2d = (mc_u8 *)alloc(mc_stride(it->w, 1) * (mc_u32)it->h);
        if (!it->m2d)
            return -1;
        mc_dither(it, it->m2d);
    }
    return 0;
}

int mc_cov(const mc_u8 *mask, int w, int h, int bits, int x, int r)
{
    const mc_u8 *row = mask + mc_stride(w, bits) * (mc_u32)(h - 1 - r);
    int per = 8 / bits, shift = 8 - bits * (x % per + 1);
    return (row[x / per] >> shift) & ((1 << bits) - 1);
}

void mc_compose(const mc_item *it, int bits, int r0, int r1, mc_u8 *dst, long dst_step)
{
    mc_compose_px(it, bits, r0, r1, dst, dst_step, 4);
}

void mc_compose_px(const mc_item *it, int bits, int r0, int r1, mc_u8 *dst, long dst_step, int px)
{
    static const int w2[4] = {0, 85, 171, 256};
    int wt[16], max = (1 << bits) - 1, per = 8 / bits, x, r, k;
    const mc_u8 *mask = bits == 1 ? it->m1 : bits == 2 ? it->m2 : it->m4;
    mc_u32 stride = mc_stride(it->w, bits);
    for (k = 0; k <= max; k++)
        wt[k] = bits == 2 ? w2[k] : (k == max ? 256 : k * 256 / max);
    for (r = r0; r < r1; r++, dst += dst_step) {
        const mc_u8 *row = mask + stride * (mc_u32)(it->h - 1 - r);
        for (x = 0; x < it->w; x += per) {
            int byte = row[x / per], n = it->w - x < per ? it->w - x : per, j;
            mc_u8 *p = dst + (long)px * x;
            if (byte == 0)
                continue;           /* no coverage in these pixels */
            for (j = 0; j < n; j++, p += px) {
                int c = (byte >> (8 - bits * (j + 1))) & max;
                if (c == 0)
                    continue;
                if (c == max) {
                    p[0] = it->b;
                    p[1] = it->g;
                    p[2] = it->r;
                } else {
                    int a = wt[c], na = 256 - a;
                    p[0] = (mc_u8)((p[0] * na + it->b * a) >> 8);
                    p[1] = (mc_u8)((p[1] * na + it->g * a) >> 8);
                    p[2] = (mc_u8)((p[2] * na + it->r * a) >> 8);
                }
            }
        }
    }
}

mc_u16 mc_pack16(int fmt, int r, int g, int b)
{
    if (fmt == MC_F565)
        return (mc_u16)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    return (mc_u16)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
}

void mc_unpack16(int fmt, mc_u16 v, mc_u8 *r, mc_u8 *g, mc_u8 *b)
{
    int r5, g6, b5 = v & 31;
    if (fmt == MC_F565) {
        r5 = (v >> 11) & 31;
        g6 = (v >> 5) & 63;
        *g = (mc_u8)((g6 << 2) | (g6 >> 4));
    } else {
        r5 = (v >> 10) & 31;
        g6 = (v >> 5) & 31;
        *g = (mc_u8)((g6 << 3) | (g6 >> 2));
    }
    *r = (mc_u8)((r5 << 3) | (r5 >> 2));
    *b = (mc_u8)((b5 << 3) | (b5 >> 2));
}

void mc_compose16(const mc_item *it, int bits, int r0, int r1, mc_u8 *dst, long dst_step, int fmt)
{
    static const int w2[4] = {0, 85, 171, 256};
    int wt[16], max = (1 << bits) - 1, per = 8 / bits, x, r, k;
    const mc_u8 *mask = bits == 1 ? it->m1 : bits == 2 ? it->m2 : it->m4;
    mc_u32 stride = mc_stride(it->w, bits);
    mc_u16 full = mc_pack16(fmt, it->r, it->g, it->b);
    for (k = 0; k <= max; k++)
        wt[k] = bits == 2 ? w2[k] : (k == max ? 256 : k * 256 / max);
    for (r = r0; r < r1; r++, dst += dst_step) {
        const mc_u8 *row = mask + stride * (mc_u32)(it->h - 1 - r);
        for (x = 0; x < it->w; x += per) {
            int byte = row[x / per], n = it->w - x < per ? it->w - x : per, j;
            mc_u8 *p = dst + 2L * x;
            if (byte == 0)
                continue;
            for (j = 0; j < n; j++, p += 2) {
                int c = (byte >> (8 - bits * (j + 1))) & max;
                mc_u16 v;
                if (c == 0)
                    continue;
                if (c == max) {
                    v = full;
                } else {
                    int a = wt[c], na = 256 - a;
                    mc_u8 pr, pg, pb;
                    mc_unpack16(fmt, (mc_u16)(p[0] | (p[1] << 8)), &pr, &pg, &pb);
                    v = mc_pack16(fmt, (pr * na + it->r * a) >> 8, (pg * na + it->g * a) >> 8,
                                  (pb * na + it->b * a) >> 8);
                }
                p[0] = (mc_u8)(v & 0xFF);
                p[1] = (mc_u8)(v >> 8);
            }
        }
    }
}

void mc_dither(const mc_item *it, mc_u8 *out)
{
    static const int bayer[2][2] = {{0, 2}, {3, 1}};
    mc_u32 s1 = mc_stride(it->w, 1);
    int x, r;
    for (r = 0; r < it->h; r++) {
        mc_u8 *row = out + s1 * (mc_u32)(it->h - 1 - r);
        for (x = 0; x < (int)s1; x++)
            row[x] = 0;
        for (x = 0; x < it->w; x++)
            if (mc_cov(it->m2, it->w, it->h, 2, x, r) > bayer[r % 2][x % 2])
                row[x / 8] |= (mc_u8)(0x80 >> (x % 8));
    }
}

void mc_bg_pixel(int kind, int x, int y, int w, mc_u8 *r, mc_u8 *g, mc_u8 *b)
{
    long t;
    switch (kind) {
    case 0: *r = 255; *g = 255; *b = 255; break;
    case 1: *r = 255; *g = 248; *b = 220; break;
    case 2: *r = 34; *g = 51; *b = 68; break;
    case 3:
        t = (long)x * 256 / (w > 0 ? w : 1);
        *r = (mc_u8)(255 - (255 - 153) * t / 256);
        *g = (mc_u8)(255 - (255 - 204) * t / 256);
        *b = 255;
        break;
    default:
        if (((x + y) / 6) % 2) { *r = 170; *g = 119; *b = 68; }
        else { *r = 204; *g = 153; *b = 102; }
    }
}
