/* The client's HELLO on the host (C2f f5; C2F plan 10): for machines of 8,
 * 16, 32 and 64 MiB and displays of 8 and 16 bits, the client preamble and
 * HELLO as net.c sends them over a network session (caps_compute(1) in doc.c:
 * one pixel format, PAL8 with the stand-in palette at 8 bits or in profile 2,
 * the codecs of the budget's tier, both mask features; the faces of doc.c),
 * written to OUTDIR/H<mib>_<bpp>.BIN. Each line of stdout describes one file
 * for tests/check_hello.py, which decodes it with refclient 0.4:
 *   NAME format=N features=a,b,... max_message=N document_budget=N
 *   image_budget=N decode_reserve=N max_encoded=N max_decoded=N max_images=N
 * Usage: hello_dump OUTDIR */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "caps.h"
#include "palcore.h"

static const struct { sw_u16 id; const char *family; sw_u8 style; } faces[12] = {
    { 1, "Arial", 0 }, { 2, "Arial", 1 }, { 3, "Arial", 2 }, { 4, "Arial", 3 },
    { 5, "Times New Roman", 0 }, { 6, "Times New Roman", 1 },
    { 7, "Times New Roman", 2 }, { 8, "Times New Roman", 3 },
    { 9, "Courier New", 0 }, { 10, "Courier New", 1 },
    { 11, "Courier New", 2 }, { 12, "Courier New", 3 }
};

int main(int argc, char **argv)
{
    static const unsigned mibs[4] = { 8, 16, 32, 64 }, avail[4] = { 2, 6, 14, 21 }, bpps[2] = { 8, 16 };
    static sw_u8 fonts[2048 + SW_HEADER_SIZE], out[8192];
    sw_u8 rgb[768];
    pc_rgb pal[PC_N];
    sw_writer w;
    sw_u32 fonts_len;
    int i, m, k;
    if (argc != 2) {
        fprintf(stderr, "usage: hello_dump OUTDIR\n");
        return 2;
    }
    /* the FONT list, as doc_init builds it with every face installed */
    sw_w_init(&w, fonts, sizeof(fonts), 65536UL);
    sw_w_frame_begin(&w, SW_OP_HELLO);
    for (i = 0; i < 12; i++) {
        sw_tlv_font_begin(&w, faces[i].id, faces[i].style, 1, SW_CS_WINDOWS_1252, faces[i].family, 0);
        sw_w_tlv_end(&w);
    }
    sw_w_frame_end(&w);
    if (sw_w_status(&w) != SW_OK)
        return 3;
    fonts_len = w.len - SW_HEADER_SIZE;
    pc_standin(pal, 0);
    for (i = 0; i < PC_N; i++) {
        rgb[3 * i] = pal[i].r;
        rgb[3 * i + 1] = pal[i].g;
        rgb[3 * i + 2] = pal[i].b;
    }
    for (m = 0; m < 4; m++)
        for (k = 0; k < 2; k++) {
            const caps_profile *pf = caps_profile_for(0, mibs[m] * CAPS_MIB);
            caps_over o;
            caps_budget b;
            sw_limits l;
            sw_u16 offer;
            int pal8 = pf->mib <= 2 || bpps[k] <= 8;
            sw_u8 format = (sw_u8)(pal8 ? SW_PF_PAL8 : SW_PF_RGB555);
            char name[64], path[1024];
            FILE *f;
            caps_over_none(&o);
            caps_budget_compute(&b, mibs[m] * CAPS_MIB, avail[m] * CAPS_MIB, caps_other(pf, pf->draw_cap), &o);
            caps_limits(&l, pf, &b);
            offer = (sw_u16)(SW_FEATURE_BIT(SW_FEAT_STICKY_LAYERS) | SW_FEATURE_BIT(SW_FEAT_IMAGE_STRETCH)
                             | SW_FEATURE_BIT(SW_FEAT_DOWNLOADS) | SW_FEATURE_BIT(SW_FEAT_SCROLL_POSITION)
                             | SW_FEATURE_BIT(SW_FEAT_MASKS) | SW_FEATURE_BIT(SW_FEAT_MASKS_2BPP)
                             | caps_codec_features(&b));
            sw_w_init(&w, out, sizeof(out), l.max_message);
            sw_enc_preamble(&w, SW_VERSION_MAJOR, SW_VERSION_MINOR);
            caps_hello(&w, 640, 400, format, pal8 ? rgb : 0, &l, fonts + SW_HEADER_SIZE, fonts_len,
                       "splitweb-win32 test", "windows-98", offer);
            if (sw_w_status(&w) != SW_OK) {
                fprintf(stderr, "HELLO not encoded (%d)\n", sw_w_status(&w));
                return 3;
            }
            sprintf(name, "H%u_%u.BIN", mibs[m], bpps[k]);
            sprintf(path, "%s/%s", argv[1], name);
            f = fopen(path, "wb");
            if (!f || fwrite(out, 1, w.len, f) != w.len) {
                fprintf(stderr, "cannot write %s\n", path);
                return 3;
            }
            fclose(f);
            printf("%s format=%u features=", name, (unsigned)format);
            for (i = 1, o.codecs = 0; i <= SW_FEAT_LAST; i++)
                if (offer & SW_FEATURE_BIT(i))
                    printf(o.codecs++ ? ",%d" : "%d", i);
            printf(" max_message=%lu document_budget=%lu image_budget=%lu decode_reserve=%lu "
                   "max_encoded=%lu max_decoded=%lu max_images=%lu\n", (unsigned long)l.max_message,
                   (unsigned long)l.document_budget, (unsigned long)l.image_budget,
                   (unsigned long)l.decode_reserve, (unsigned long)l.max_encoded,
                   (unsigned long)l.max_decoded, (unsigned long)l.max_images);
        }
    return 0;
}
