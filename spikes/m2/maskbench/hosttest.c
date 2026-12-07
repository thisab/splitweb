/* Host build of the mask core (3.4a): composes every item of MASKS.PAK over every
 * background with masks of 1, 2 and 4 bits and the dithered mask, in the sheet layout
 * of MASKBENCH.EXE, and writes HOST_<m>.RAW (u32 width, u32 height, top-down BGRX
 * rows). check_host.py compares them with the Python reference. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "maskcore.h"

static void *alloc(mc_u32 n) { return malloc((size_t)n); }

int main(int argc, char **argv)
{
    static const char *const names[4] = {"m1", "m2", "m4", "m2d"};
    static const int bits[4] = {1, 2, 4, 1};
    char path[512];
    mc_pack p;
    FILE *f;
    long n;
    unsigned char *data, *sheet;
    int i, k, m, y, maxw = 0, cw, sw, sh = 0;
    if (argc < 2)
        return 2;
    sprintf(path, "%.400s/MASKS.PAK", argv[1]);
    f = fopen(path, "rb");
    if (!f)
        return 1;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = (unsigned char *)malloc((size_t)n);
    if (!data || fread(data, 1, (size_t)n, f) != (size_t)n || mc_parse(&p, data, (mc_u32)n, alloc))
        return 1;
    fclose(f);
    for (i = 0; i < p.count; i++) {
        if (p.item[i].w > maxw)
            maxw = p.item[i].w;
        sh += p.item[i].h + 4;
    }
    cw = maxw + 4;
    sw = cw * MC_BG_COUNT;
    sheet = (unsigned char *)malloc((size_t)sw * (size_t)sh * 4);
    if (!sheet)
        return 1;
    for (m = 0; m < 4; m++) {
        unsigned char hdr[8];
        memset(sheet, 255, (size_t)sw * (size_t)sh * 4);
        for (i = 0, y = 0; i < p.count; i++) {
            mc_item it = p.item[i];
            if (m == 3)
                it.m1 = it.m2d;
            for (k = 0; k < MC_BG_COUNT; k++) {
                int r, c;
                for (r = 0; r < it.h; r++)
                    for (c = 0; c < it.w; c++) {
                        unsigned char *q = sheet + 4 * ((size_t)(y + r) * (size_t)sw + (size_t)(k * cw + c));
                        mc_bg_pixel(k, c, r, it.w, &q[2], &q[1], &q[0]);
                    }
                mc_compose(&it, bits[m], 0, it.h, sheet + 4 * ((size_t)y * (size_t)sw + (size_t)(k * cw)),
                           4L * sw);
            }
            y += it.h + 4;
        }
        sprintf(path, "%.400s/HOST_%s.RAW", argv[1], names[m]);
        f = fopen(path, "wb");
        if (!f)
            return 1;
        for (k = 0; k < 4; k++) {
            hdr[k] = (unsigned char)((unsigned long)sw >> (8 * k));
            hdr[4 + k] = (unsigned char)((unsigned long)sh >> (8 * k));
        }
        fwrite(hdr, sizeof hdr, 1, f);
        fwrite(sheet, 4, (size_t)sw * (size_t)sh, f);
        fclose(f);
    }
    /* the 24-bit path against the 32-bit one, every item over every background */
    {
        long bad = 0;
        for (i = 0; i < p.count; i++)
            for (m = 0; m < 3; m++)
                for (k = 0; k < MC_BG_COUNT; k++) {
                    mc_item *it = &p.item[i];
                    size_t npx = (size_t)it->w * (size_t)it->h;
                    unsigned char *a = (unsigned char *)malloc(npx * 4), *b = (unsigned char *)malloc(npx * 3);
                    size_t q;
                    int r, c;
                    if (!a || !b)
                        return 1;
                    for (r = 0; r < it->h; r++)
                        for (c = 0; c < it->w; c++) {
                            size_t o = (size_t)r * (size_t)it->w + (size_t)c;
                            mc_bg_pixel(k, c, r, it->w, &a[4 * o + 2], &a[4 * o + 1], &a[4 * o]);
                            b[3 * o] = a[4 * o];
                            b[3 * o + 1] = a[4 * o + 1];
                            b[3 * o + 2] = a[4 * o + 2];
                        }
                    mc_compose_px(it, bits[m], 0, it->h, a, 4L * it->w, 4);
                    mc_compose_px(it, bits[m], 0, it->h, b, 3L * it->w, 3);
                    for (q = 0; q < npx; q++)
                        if (a[4 * q] != b[3 * q] || a[4 * q + 1] != b[3 * q + 1] || a[4 * q + 2] != b[3 * q + 2])
                            bad++;
                    free(a);
                    free(b);
                }
        printf("24-bit composition against 32-bit: %ld pixels differ\n", bad);
        if (bad)
            return 1;
    }
    /* 16-bit composition against the 32-bit one over unpacked pixels, packed again */
    {
        long bad = 0, partial = 0;
        int fmt;
        for (fmt = MC_F555; fmt <= MC_F565; fmt++)
            for (i = 0; i < p.count; i++)
                for (m = 0; m < 3; m++)
                    for (k = 0; k < MC_BG_COUNT; k++) {
                        mc_item *it = &p.item[i];
                        size_t npx = (size_t)it->w * (size_t)it->h, q;
                        unsigned char *a = (unsigned char *)malloc(npx * 4), *b = (unsigned char *)malloc(npx * 2);
                        int r, c;
                        if (!a || !b)
                            return 1;
                        for (r = 0; r < it->h; r++)
                            for (c = 0; c < it->w; c++) {
                                size_t o = (size_t)r * (size_t)it->w + (size_t)c;
                                mc_u8 rr, gg, bb;
                                mc_u16 v;
                                mc_bg_pixel(k, c, r, it->w, &rr, &gg, &bb);
                                v = mc_pack16(fmt, rr, gg, bb);
                                b[2 * o] = (unsigned char)(v & 0xFF);
                                b[2 * o + 1] = (unsigned char)(v >> 8);
                                mc_unpack16(fmt, v, &a[4 * o + 2], &a[4 * o + 1], &a[4 * o]);
                            }
                        mc_compose_px(it, bits[m], 0, it->h, a, 4L * it->w, 4);
                        mc_compose16(it, bits[m], 0, it->h, b, 2L * it->w, fmt);
                        for (q = 0; q < npx; q++) {
                            mc_u16 want = mc_pack16(fmt, a[4 * q + 2], a[4 * q + 1], a[4 * q]);
                            mc_u16 got = (mc_u16)(b[2 * q] | (b[2 * q + 1] << 8));
                            if (want != got)
                                bad++;
                            if (mc_cov(m == 0 ? it->m1 : m == 1 ? it->m2 : it->m4, it->w, it->h, bits[m],
                                       (int)(q % (size_t)it->w), (int)(q / (size_t)it->w)) % ((1 << bits[m]) - 1))
                                partial++;
                        }
                        free(a);
                        free(b);
                    }
        printf("16-bit composition (5-5-5 and 5-6-5) against 32-bit: %ld pixels differ (%ld partly covered"
               " pixels checked)\n", bad, partial);
        if (bad || !partial)
            return 1;
        /* packing round trip: every 16-bit value survives unpack + pack */
        for (fmt = MC_F555; fmt <= MC_F565; fmt++) {
            long v;
            for (v = 0; v < 65536L; v++) {
                mc_u8 rr, gg, bb;
                mc_u16 w = (mc_u16)(fmt == MC_F555 ? v & 0x7FFF : v);
                mc_unpack16(fmt, w, &rr, &gg, &bb);
                if (mc_pack16(fmt, rr, gg, bb) != w)
                    return 1;
            }
        }
        printf("16-bit unpack + pack: identity for every value of both formats\n");
    }
    printf("%d items, sheets %dx%d\n", p.count, sw, sh);
    return 0;
}
