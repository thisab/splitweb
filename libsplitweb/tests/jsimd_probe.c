/* jsimd_probe: SIMD dispatch probe for the libjpeg-turbo MMX configuration (D4).
 *
 * Usage: jsimd_probe [auto|off]
 *
 * Prints what the CPU reports (a test-only copy of the detection steps: whether the EFLAGS
 * ID bit toggles, the highest CPUID leaf and leaf 1 EDX; the library's own detection is in
 * src/sw_cpu.c), the library's sw_simd_caps(), then decodes three fixtures (4:2:0, greyscale,
 * 4:4:4) to RGB555 in the given mode and prints, for each, whether the MMX routines were
 * enabled and an FNV-1a checksum of the output. Built by "make owlinux" next to sw_test;
 * "make owlinux-trace" runs it under qemu-i386 -d in_asm and counts translated instructions
 * that use MMX registers (emulation only, never hardware evidence). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "splitweb.h"
#include "testalloc.h"
#include "codec_data.h"

#if defined(__WATCOMC__) && defined(__386__)
static unsigned probe_id(void);
#pragma aux probe_id = \
    "pushfd" "pop eax" "mov ecx, eax" "xor eax, 200000h" "push eax" "popfd" \
    "pushfd" "pop eax" "push ecx" "popfd" "xor eax, ecx" "shr eax, 21" "and eax, 1" \
    __value [__eax] __modify __exact [__eax __ecx];
static unsigned probe_leaf0(void);
#pragma aux probe_leaf0 = ".586" "xor eax, eax" "cpuid" \
    __value [__eax] __modify __exact [__eax __ebx __ecx __edx];
static unsigned probe_leaf1_edx(void);
#pragma aux probe_leaf1_edx = ".586" "mov eax, 1" "cpuid" \
    __value [__edx] __modify __exact [__eax __ebx __ecx __edx];
#endif

typedef struct out {
    sw_u8 *buf;
    sw_u32 stride;
} out;

static sw_u8 *row(void *user, sw_u16 y)
{
    out *o = (out *)user;
    return o->buf + (sw_u32)y * o->stride;
}

typedef struct src {
    const sw_u8 *p;
    sw_u32 n;
} src;

static const sw_u8 *rd(void *user, sw_u32 off, sw_u32 *n)
{
    src *s = (src *)user;
    if (off >= s->n) {
        *n = 0;
        return 0;
    }
    *n = s->n - off;
    return s->p + off;
}

int main(int argc, char **argv)
{
    static const char *const names[3] = { "j420_q50_64x48", "jgrey_q75_33x17", "j444_q75_33x17" };
    sw_u8 mode = (sw_u8)(argc > 1 && strcmp(argv[1], "off") == 0 ? SW_SIMD_OFF : SW_SIMD_AUTO);
    unsigned caps = sw_simd_caps();
    unsigned i, k;
    int bad = 0;
#if defined(__WATCOMC__) && defined(__386__)
    if (probe_id()) {
        unsigned max = probe_leaf0();
        printf("cpu: ID bit toggles; highest CPUID leaf %u", max);
        if (max >= 1)
            printf("; leaf 1 EDX %08x (MMX bit %u)", probe_leaf1_edx(),
                   (probe_leaf1_edx() >> 23) & 1U);
        printf("\n");
    } else {
        printf("cpu: ID bit does not toggle (no CPUID)\n");
    }
#endif
    printf("caps: build %u, cpu mmx %u; mode %s\n", (caps & SW_SIMD_CAP_BUILD) != 0,
           (caps & SW_SIMD_CAP_MMX) != 0, mode == SW_SIMD_OFF ? "off" : "auto");
    for (k = 0; k < 3; k++) {
        const jpeg_case *c = 0;
        sw_testalloc ta;
        sw_allocator base;
        sw_mem w;
        sw_image_info in;
        sw_decode_req q;
        sw_decode_result res;
        src s;
        out o;
        unsigned long h = 2166136261UL;
        sw_u32 n;
        for (i = 0; i < jpeg_ncases; i++)
            if (strcmp(jpeg_cases[i].name, names[k]) == 0)
                c = &jpeg_cases[i];
        if (!c)
            return 2;
        memset(&in, 0, sizeof(in));
        in.width = (sw_u16)c->width;
        in.height = (sw_u16)c->height;
        in.format = SW_PF_RGB555;
        in.codec = SW_CODEC_JPEG;
        in.encoded_size = (sw_u32)c->size;
        in.stride = ((sw_u32)c->width * 2 + 3) & ~3UL;
        in.decoded_size = in.stride * c->height;
        o.stride = in.stride;
        o.buf = (sw_u8 *)malloc(in.decoded_size);
        if (!o.buf)
            return 2;
        s.p = c->data;
        s.n = (sw_u32)c->size;
        sw_testalloc_init(&ta, &base);
        sw_mem_init(&w, &base, 0, 1, 0);
        memset(&q, 0, sizeof(q));
        q.info = &in;
        q.read = rd;
        q.read_user = &s;
        q.row = row;
        q.row_user = &o;
        q.ws = &w;
        q.simd = mode;
        if (sw_image_decode(&q, &res) != SW_DEC_OK || ta.errors || ta.live)
            bad = 1;
        for (n = 0; n < in.decoded_size; n++)
            h = (h ^ o.buf[n]) * 16777619UL;
        printf("%-16s simd %u  mmx calls %lu  fnv %08lx\n", c->name, (unsigned)res.simd,
               (unsigned long)res.simd_calls, h & 0xFFFFFFFFUL);
        free(o.buf);
    }
    printf("RESULT: %s\n", bad ? "FAILED" : "ok");
    return bad;
}
