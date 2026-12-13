/* Codec adapter tests (C2d, D-133): decoding, fragmentation, failures,
 * workspace accounting, allocation failure, cleanup and repetition; the refusal of
 * 12-bit, 16-bit and lossless JPEG input, past every check (D-166). */
#include <setjmp.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "splitweb.h"
#include "testalloc.h"
#include "codec_data.h"
#include "sha256.h"
#include "sw_codec.h"
#include "sw_pal8_inverse.h"
#include "jpeglib.h"
#include "jerror.h"

static codec_check_fn chk;
#define CHECK(cond, what) chk((cond) ? 1 : 0, (what), __LINE__)

/* ------------------------------------------------------------- reading */

#define RD_WHOLE  0
#define RD_BYTE   1
#define RD_RANDOM 2
#define RD_NULL   3

typedef struct reader {
    const unsigned char *p;
    sw_u32 n;
    int mode;
    sw_u32 seed;
} reader;

static const sw_u8 *rd(void *user, sw_u32 off, sw_u32 *n)
{
    reader *r = (reader *)user;
    sw_u32 k;
    if (r->mode == RD_NULL || off >= r->n) {
        *n = 0;
        return 0;
    }
    k = r->n - off;
    if (r->mode == RD_BYTE) {
        k = 1;
    } else if (r->mode == RD_RANDOM) {
        sw_u32 want;
        r->seed = r->seed * 1103515245UL + 12345UL;
        want = 1 + (r->seed >> 16) % 700;
        if (want < k)
            k = want;
    }
    *n = k;
    return r->p + off;
}

/* --------------------------------------------------------- destination */

#define GUARD 64

typedef struct dest {
    unsigned char *buf;       /* GUARD, the copy, GUARD */
    sw_u32 stride, height, size;
    int bottom_up;
} dest;

static sw_u8 *row(void *user, sw_u16 y)
{
    dest *d = (dest *)user;
    sw_u32 r = d->bottom_up ? d->height - 1 - y : y;
    return d->buf + GUARD + r * d->stride;
}

static int dest_open(dest *d, sw_u32 stride, sw_u32 height, int bottom_up)
{
    d->stride = stride;
    d->height = height;
    d->size = stride * height;
    d->bottom_up = bottom_up;
    d->buf = (unsigned char *)malloc((size_t)d->size + 2 * GUARD);
    if (!d->buf)
        return 0;
    memset(d->buf, 0xCC, (size_t)d->size + 2 * GUARD);
    return 1;
}

static int guards_ok(const dest *d)
{
    sw_u32 i;
    for (i = 0; i < GUARD; i++)
        if (d->buf[i] != 0xCC || d->buf[GUARD + d->size + i] != 0xCC)
            return 0;
    return 1;
}

static unsigned bpp_of(unsigned f)
{
    return (unsigned)sw_resource_bpp((sw_u8)f);
}

/* The pattern of gen_codec_data.py, row by row. */
static int pattern_ok(const dest *d, const codec_case *c)
{
    sw_u32 y, x, data = ((sw_u32)c->width * bpp_of(c->format) + 7) / 8;
    for (y = 0; y < c->height; y++) {
        const sw_u8 *p = row((void *)d, (sw_u16)y);
        for (x = 0; x < d->stride; x++) {
            sw_u32 v = 0;
            if (x < data) {
                v = (7 * x + 13 * y + (x >> 3)) & 0xFF;
                if (c->modulus)
                    v %= c->modulus;
            }
            if (p[x] != v)
                return 0;
        }
    }
    return 1;
}

/* ------------------------------------------------------------- decoding */

typedef struct run {
    sw_testalloc ta;
    sw_allocator base;
    sw_mem w;
    sw_decode_result res;
    dest d;
} run;

static void info_of(const codec_case *c, sw_image_info *in, sw_u8 codec)
{
    sw_wide st = sw_image_data_size((sw_u16)c->width, 1, (sw_u8)c->format);
    memset(in, 0, sizeof(*in));
    in->image_id = 1;
    in->width = (sw_u16)c->width;
    in->height = (sw_u16)c->height;
    in->format = (sw_u8)c->format;
    in->codec = codec;
    in->stride = st.lo;
    in->decoded_size = st.lo * c->height;
    in->encoded_size = (sw_u32)c->size;
}

/* Decodes case c; the destination stays open for inspection (run_close). */
static int run_case(run *r, const codec_case *c, int mode, int bottom_up, sw_u32 limit,
                    unsigned long fail_at, int check_pal8)
{
    sw_image_info in;
    sw_decode_req q;
    reader rr;
    static const sw_u8 pal[16 * 3] = { 0 };
    info_of(c, &in, SW_CODEC_DEFLATE);
    sw_testalloc_init(&r->ta, &r->base);
    r->ta.fail_at = fail_at;
    sw_mem_init(&r->w, &r->base, limit, 1, 0);
    if (!dest_open(&r->d, in.stride, in.height, bottom_up))
        return -1;
    rr.p = c->data;
    rr.n = (sw_u32)c->size;
    rr.mode = mode;
    rr.seed = 12345UL + (sw_u32)mode;
    memset(&q, 0, sizeof(q));
    q.info = &in;
    q.read = rd;
    q.read_user = &rr;
    q.row = row;
    q.row_user = &r->d;
    q.ws = &r->w;
    if (check_pal8) {
        q.palette = pal;
        q.palette_n = (sw_u16)c->modulus;
        q.check_pal8 = 1;
    }
    return sw_image_decode(&q, &r->res);
}

static void run_close(run *r)
{
    free(r->d.buf);
    r->d.buf = 0;
}

/* After every decode: the workspace is back to 0 and every block was freed
 * with its size. */
#define clean(r) \
    ((r)->w.live == 0 && (r)->w.blocks == 0 && (r)->ta.live == 0 && (r)->ta.errors == 0)

static const codec_case *find(const char *name)
{
    unsigned i;
    for (i = 0; i < codec_ncases; i++)
        if (strcmp(codec_cases[i].name, name) == 0)
            return &codec_cases[i];
    return 0;
}

static void test_deflate_cases(void)
{
    unsigned i;
    int mode, bu;
    for (i = 0; i < codec_ncases; i++) {
        const codec_case *c = &codec_cases[i];
        for (mode = RD_WHOLE; mode <= RD_RANDOM; mode++) {
            for (bu = 0; bu < 2; bu++) {
                run r;
                int st = run_case(&r, c, mode, bu, 0, 0, 0);
                CHECK(st == c->status && r.res.reason == c->reason, c->name);
                if (st != c->status || r.res.reason != c->reason)
                    printf("  %s mode %d: status %d reason %d\n", c->name, mode, st, r.res.reason);
                CHECK(guards_ok(&r.d), "nothing written outside the copy");
                CHECK(clean(&r), "workspace back to 0");
                if (st == SW_DEC_OK) {
                    if (strcmp(c->name, "pal8_bad_index") != 0)   /* one byte edited */
                        CHECK(pattern_ok(&r.d, c), "decoded form exact, padding included");
                    CHECK(r.res.produced == r.d.size, "produced = decoded_size");
                }
                run_close(&r);
            }
        }
    }
    {   /* the output produced before a short stream ends */
        run r;
        run_case(&r, find("short"), RD_WHOLE, 0, 0, 0, 0);
        CHECK(r.res.produced == 44, "short: 44 of 48 bytes");
        run_close(&r);
        run_case(&r, find("overrun_big"), RD_RANDOM, 1, 0, 0, 0);
        CHECK(r.res.produced == 48 && guards_ok(&r.d), "overrun: output stops at the copy");
        run_close(&r);
    }
}

static void test_pal8_index(void)
{
    run r;
    CHECK(run_case(&r, find("pal8_bad_index"), RD_WHOLE, 0, 0, 0, 1) == SW_DEC_FAILED
          && r.res.reason == SW_DR_PAL8_INDEX && r.res.x == 5 && r.res.y == 2,
          "PAL8 index 16 of 16 fails at (5,2) (D-133, I1)");
    CHECK(clean(&r), "PAL8 check: workspace back to 0");
    run_close(&r);
    CHECK(run_case(&r, find("pal8_13x5"), RD_WHOLE, 0, 0, 0, 1) == SW_DEC_OK,
          "PAL8 indices within the palette pass");
    run_close(&r);
}

/* Allocation failure at every workspace allocation of every valid case:
 * always NOMEM (never FAILED), and nothing left allocated. Then the cap:
 * the peak fits, one byte less does not. */
static void test_deflate_memory(unsigned long *points, sw_u32 *wpeak)
{
    unsigned i;
    *wpeak = 0;
    for (i = 0; i < codec_ncases; i++) {
        const codec_case *c = &codec_cases[i];
        run r;
        unsigned long n, k;
        sw_u32 peak;
        if (c->status != SW_DEC_OK)
            continue;
        run_case(&r, c, RD_RANDOM, 0, 0, 0, 0);
        n = r.ta.attempts;
        peak = r.w.peak;
        if (peak > *wpeak)
            *wpeak = peak;
        run_close(&r);
        /* the state, and the window unless one call decodes everything */
        CHECK(n >= 1 && n <= 2, "inflate: at most two allocations");
        for (k = 1; k <= n; k++) {
            int st = run_case(&r, c, RD_RANDOM, 0, 0, k, 0);
            CHECK(st == SW_DEC_NOMEM && r.res.reason == SW_DR_MEMORY, "injected failure: NOMEM");
            CHECK(clean(&r) && guards_ok(&r.d), "injected failure: clean");
            run_close(&r);
            (*points)++;
        }
        CHECK(run_case(&r, c, RD_WHOLE, 0, peak, 0, 0) == SW_DEC_OK, "cap = peak: decodes");
        run_close(&r);
        CHECK(run_case(&r, c, RD_WHOLE, 0, peak - 1, 0, 0) == SW_DEC_NOMEM && clean(&r),
              "cap = peak - 1: NOMEM, clean");
        run_close(&r);
        CHECK(run_case(&r, c, RD_WHOLE, 0, 1, 0, 0) == SW_DEC_NOMEM && clean(&r),
              "cap 1: NOMEM, clean");
        run_close(&r);
    }
}

/* Successes, data failures and memory failures in turn, on one account:
 * no drift. */
static void test_repetition(void)
{
    const codec_case *ok = find("rgb555_400x300"), *bad = find("adler");
    sw_testalloc ta;
    sw_allocator base;
    sw_mem w;
    sw_u32 peak0 = 0;
    int i, good = 1;
    sw_testalloc_init(&ta, &base);
    sw_mem_init(&w, &base, 0, 1, 0);
    for (i = 0; i < 1000; i++) {
        const codec_case *c = (i % 3 == 1) ? bad : ok;
        sw_image_info in;
        sw_decode_req q;
        sw_decode_result res;
        reader rr;
        dest d;
        int want = (i % 3 == 0) ? SW_DEC_OK : (i % 3 == 1) ? SW_DEC_FAILED : SW_DEC_NOMEM;
        info_of(c, &in, SW_CODEC_DEFLATE);
        if (!dest_open(&d, in.stride, in.height, 0)) {
            good = 0;
            break;
        }
        rr.p = c->data;
        rr.n = (sw_u32)c->size;
        rr.mode = RD_RANDOM;
        rr.seed = (sw_u32)i;
        memset(&q, 0, sizeof(q));
        q.info = &in;
        q.read = rd;
        q.read_user = &rr;
        q.row = row;
        q.row_user = &d;
        q.ws = &w;
        w.limit = (i % 3 == 2) ? 1000 : 0;
        if (sw_image_decode(&q, &res) != want || w.live != 0 || ta.live != 0)
            good = 0;
        if (i == 0)
            peak0 = w.peak;
        free(d.buf);
    }
    CHECK(good && w.peak == peak0 && w.blocks == 0 && ta.errors == 0,
          "1000 decodes: success, data and memory failures, no drift");
}

static void test_requests(void)
{
    const codec_case *c = find("rgb888_7x3");
    sw_image_info in;
    sw_decode_req q;
    sw_decode_result res;
    sw_testalloc ta;
    sw_allocator base;
    sw_mem w;
    reader rr;
    dest d;
    sw_testalloc_init(&ta, &base);
    sw_mem_init(&w, &base, 0, 1, 0);
    info_of(c, &in, SW_CODEC_DEFLATE);
    if (!dest_open(&d, in.stride, in.height, 0))
        return;
    rr.p = c->data;
    rr.n = (sw_u32)c->size;
    rr.mode = RD_WHOLE;
    memset(&q, 0, sizeof(q));
    q.info = &in;
    q.read = rd;
    q.read_user = &rr;
    q.row = row;
    q.row_user = &d;
    q.ws = &w;
    in.codec = SW_CODEC_JPEG;      /* JPEG needs the registration's layout */
    in.stride++;
    CHECK(sw_image_decode(&q, &res) == SW_DEC_PARAM, "JPEG, wrong stride: PARAM");
    in.stride--;
    in.decoded_size++;
    CHECK(sw_image_decode(&q, &res) == SW_DEC_PARAM, "JPEG, wrong decoded_size: PARAM");
    in.decoded_size--;
    in.codec = SW_CODEC_DEFLATE;
    in.stride = 0;
    CHECK(sw_image_decode(&q, &res) == SW_DEC_PARAM, "DEFLATE, stride 0: PARAM");
    in.stride = 1;
    in.decoded_size = 0x10000UL + 1;
    CHECK(sw_image_decode(&q, &res) == SW_DEC_PARAM, "DEFLATE, over 65536 rows: PARAM");
    info_of(c, &in, SW_CODEC_DEFLATE);
    in.codec = SW_CODEC_RAW;
    CHECK(sw_image_decode(&q, &res) == SW_DEC_UNSUPPORTED, "RAW: UNSUPPORTED");
    in.codec = SW_CODEC_DEFLATE;
    q.check_pal8 = 1;
    CHECK(sw_image_decode(&q, &res) == SW_DEC_PARAM, "PAL8 check on RGB888: PARAM");
    q.check_pal8 = 0;
    rr.mode = RD_NULL;
    CHECK(sw_image_decode(&q, &res) == SW_DEC_FAILED && res.reason == SW_DR_UNREADABLE,
          "no data: FAILED (D-131)");
    CHECK(w.live == 0 && ta.live == 0 && ta.errors == 0, "requests: nothing left");
    free(d.buf);
}

/* ---------------------------------------------------------------- JPEG */

/* The SIMD mode of every JPEG decode below (D4): the JPEG tests run once per mode in the
 * libjpeg-turbo MMX configuration, against the same reference hashes. */
static sw_u8 jsimd = SW_SIMD_AUTO;

/* What res.simd must report for a decode in mode jsimd. */
static int jsimd_expected(void)
{
    return jsimd == SW_SIMD_AUTO && (sw_simd_caps() & SW_SIMD_CAP_MMX) != 0;
}

static const sw_u8 *jcase_ref(const jpeg_case *c)
{
    return c->ref >= 0 ? jpeg_refs[c->ref] : 0;
}

typedef struct jrun {
    sw_testalloc ta;
    sw_allocator base;
    sw_mem w;
    sw_decode_result res;
    dest d;
    sw_image_info in;
} jrun;


/* Decodes JPEG case c to format fmt (width/height overridable). */
static int jrun_case(jrun *r, const jpeg_case *c, unsigned fmt, int mode, sw_u32 limit,
                     unsigned long fail_at, const sw_u8 *pal, sw_u16 pal_n, unsigned w,
                     unsigned h)
{
    sw_decode_req q;
    reader rr;
    codec_case cc;
    memset(&cc, 0, sizeof(cc));
    cc.width = w;
    cc.height = h;
    cc.format = fmt;
    cc.size = c->size;
    info_of(&cc, &r->in, SW_CODEC_JPEG);
    sw_testalloc_init(&r->ta, &r->base);
    r->ta.fail_at = fail_at;
    sw_mem_init(&r->w, &r->base, limit, 1, 0);
    if (!dest_open(&r->d, r->in.stride, r->in.height, 1))
        return -1;
    rr.p = c->data;
    rr.n = (sw_u32)c->size;
    rr.mode = mode;
    rr.seed = 777UL + (sw_u32)mode;
    memset(&q, 0, sizeof(q));
    q.info = &r->in;
    q.read = rd;
    q.read_user = &rr;
    q.row = row;
    q.row_user = &r->d;
    q.ws = &r->w;
    q.palette = pal;
    q.palette_n = pal_n;
    q.simd = jsimd;
    return sw_image_decode(&q, &r->res);
}

static const jpeg_case *jfind(const char *name)
{
    unsigned i;
    for (i = 0; i < jpeg_ncases; i++)
        if (strcmp(jpeg_cases[i].name, name) == 0)
            return &jpeg_cases[i];
    return 0;
}

/* The measures of PROTOCOL.md 4.6.4 for an RGB888 output (b, g, r bytes)
 * against the reference (r, g, b): E_max, E_p999 (the sample at rank
 * ceil(0.999 n)) and E_mean (as sum and count). */
typedef struct emeas {
    unsigned max, p999;
    unsigned long sum, n;
} emeas;

static void measure(const dest *d, const jpeg_case *c, emeas *e)
{
    const sw_u8 *ref = jcase_ref(c);
    unsigned long hist[256], acc = 0, rank;
    sw_u32 x, y;
    int k;
    memset(hist, 0, sizeof(hist));
    for (y = 0; y < c->height; y++) {
        const sw_u8 *p = row((void *)d, (sw_u16)y);
        for (x = 0; x < c->width; x++)
            for (k = 0; k < 3; k++) {
                int a = p[3 * x + 2 - k], b = ref[(y * c->width + x) * 3 + k];
                hist[a > b ? a - b : b - a]++;
            }
    }
    memset(e, 0, sizeof(*e));
    for (k = 0; k < 256; k++) {
        e->n += hist[k];
        e->sum += hist[k] * (unsigned long)k;
        if (hist[k])
            e->max = (unsigned)k;
    }
    rank = (e->n * 999UL + 999UL) / 1000UL;
    for (k = 0; k < 256; k++) {
        acc += hist[k];
        if (acc >= rank) {
            e->p999 = (unsigned)k;
            break;
        }
    }
}

static int targets_met(const emeas *e)
{
    return e->p999 <= 8 && e->sum <= e->n;
}

/* SHA-256 of the RGB888 rows (3 x width bytes each, no padding). */
static void rgb_hash(const dest *d, unsigned w, unsigned h, char *hex)
{
    sha256_ctx sc;
    sw_u8 dg[32];
    unsigned y;
    sha256_init(&sc);
    for (y = 0; y < h; y++)
        sha256_update(&sc, row((void *)d, (sw_u16)y), (sw_u32)(3UL * w));
    sha256_final(&sc, dg);
    for (y = 0; y < 32; y++)
        sprintf(hex + 2 * y, "%02x", dg[y]);
}

/* Outputs of each decoder configuration (islow, library-default upsampling)
 * and the fixture's own SHA-256. IJG references were recorded at C2d. The fixtures are
 * committed files (tests/jpeg/) or byte edits of them, so they do not depend
 * on the installed Pillow; a fixture whose bytes differ fails. */
static const char *const jpeg_hashes[][3] = {
#ifdef SW_JPEG_TURBO
#include "jpeg_turbo_hashes.h"
#else
    { "adobe_transform_0",
      "b273d8726dd97f414483278fa91245730a5230177e417200b6c10fd154990ef8",
      "42908c225e287b053dd4c39a6e723a1794d49c4eb72edd180a4236ac55a2d664" },
    { "com_and_app15",
      "a9c2313d08169a617318439f87e96763b75558c5ebe04e57abcc26ecd0192768",
      "42908c225e287b053dd4c39a6e723a1794d49c4eb72edd180a4236ac55a2d664" },
    { "ids_1_34_35",
      "2ec329de25f3cc2581d59e514bf18541b2823cfeefb49f8696bb2eb36c73b089",
      "42908c225e287b053dd4c39a6e723a1794d49c4eb72edd180a4236ac55a2d664" },
    { "ids_R_G_B",
      "270c42d077b4eff030534d7ccffd8772fd25da6582bf4d9f5f765fa95dde379c",
      "42908c225e287b053dd4c39a6e723a1794d49c4eb72edd180a4236ac55a2d664" },
    { "j420_1x9",
      "12e0eba22a439bd8e765aa19bddab7a18401cb6c807729e9ca525aa8bc48da55",
      "0a9c0af58a1b8c8da53b11b58d19d72a50afe673ef58a0cd7df502907976a3ed" },
    { "j420_4096x8",
      "2ca664ebbfe17a1b135a1548ccb0ca511f517bfb152ec2168c41424b4ff07390",
      "ff64edead4ff940a38279de9acd918211ab59f621c2917b57e55d77f0fd98425" },
    { "j420_7x5",
      "c2d535ab104c88a612a3fbbd246f735871d412e5ebc874e08f0913014ced3e97",
      "9e3d4c4cb3a8abb01b63aa6caa8398e385e6406c2f0cb2a231da827ed646ca7e" },
    { "j420_8x8",
      "1e98137f2bded22000a8c5c000dfa431dccc501e70e3e92d3546956ecf4b8a16",
      "dfbdea68b15b33ace26352ee9d0320641b3bf1c298eea724f8e392ab4d337abc" },
    { "j420_9x3",
      "7de837841e42f3961c79955d57211504a4cbb35abd8619b7c08e9e56a57954d6",
      "303635cdda855b95d54e82ff566702f96f80f3d7ee8a0f745fdcd80c0efb78ca" },
    { "j420_q15_64x48",
      "7c7c43984c052fb5132ee2a8d23d98cd73203a11490a520b1bb796f18853734b",
      "d39420a57195f1482a99933fa6bdda8c6cd2b0ee05b54f9f738a920f5e955f01" },
    { "j420_q50_64x48",
      "ab06d4b9dbcac60bf1a09dcd7858a781809cbbe806eaf4bcc50f59fd231f3984",
      "f00e93a7db300b42333c2f7bb87c55e910a351d8bead11037f10f0feecb92cf2" },
    { "j420_q75_33x17",
      "524c415b6c1e1faa740e16f4f73afd6aba97c8c1d1419f8886014fc262cd089a",
      "42908c225e287b053dd4c39a6e723a1794d49c4eb72edd180a4236ac55a2d664" },
    { "j420_q85_64x48",
      "098750055e88ba05a6a01d0459e9b5e7f0f178f4facd48e3591f94fea232fbdc",
      "1cdb8e41d421453907bac37137adae554d12900f6ea74570f9e86db06256bb24" },
    { "j422_1x1",
      "77f93bc8879b4d4b2a358962031d7d931e1bda5b29dc49bf24d5c4fdcf4faf1d",
      "91147ecbd5b9324a18f381688ca3b992bdc0a7b920f99f5732eb9d5f4245f727" },
    { "j422_q75_33x17",
      "ccba25f39e4f4461032ecf4774028fa311edf576a8876a87d7f3531987407e09",
      "64495e3c3b9def2f4d5b703c94c9ddd4515a8a36e2aac9af00090bb4364a1cbc" },
    { "j444_q75_33x17",
      "a264bfb2f9946334f8addea9dc17ef9e353d945228014e58c80d293ad72efca3",
      "ea4426e4b94e71caf0baf642ad27302a46c3765dacea0a5f9376737aa8f9c4eb" },
    { "jfif_version_9_99",
      "0af9437ddb81606e989cfb82a6ab47596873b5bbf03c63fe79b5b9083872617d",
      "42908c225e287b053dd4c39a6e723a1794d49c4eb72edd180a4236ac55a2d664" },
    { "jgrey_q75_33x17",
      "57843c2ce689d4fb9115dab71ed62861d02779a4db915696f0e62d43992065c1",
      "e5f218c7baedf05d24edfa7f21c59a728005e35ef707913c6627f207e858fe7e" },
#endif
    { 0, 0, 0 }
};

static void sha_hex(const sw_u8 *p, unsigned long n, char *hex)
{
    sha256_ctx sc;
    sw_u8 dg[32];
    int i;
    sha256_init(&sc);
    sha256_update(&sc, p, (sw_u32)n);
    sha256_final(&sc, dg);
    for (i = 0; i < 32; i++)
        sprintf(hex + 2 * i, "%02x", dg[i]);
}

/* The recorded output hash of c; *listed 0: no entry, -1: the fixture's
 * bytes differ from the recorded ones. */
static const char *expected_hash(const jpeg_case *c, int *listed)
{
    char hex[65];
    unsigned i;
    *listed = 0;
    for (i = 0; jpeg_hashes[i][0]; i++)
        if (strcmp(jpeg_hashes[i][0], c->name) == 0) {
            *listed = 1;
            sha_hex(c->data, c->size, hex);
            if (strcmp(jpeg_hashes[i][1], hex) != 0)
                *listed = -1;
            return jpeg_hashes[i][2];
        }
    return 0;
}

/* The brute-force PAL8 rule of 4.7, written apart from the library's. */
static unsigned pal8_brute(const sw_u8 *pal, unsigned n, unsigned r, unsigned g, unsigned b)
{
    unsigned i, best = 0;
    unsigned long bd = 0;
    unsigned er = ((r >> 3) << 3) | ((r >> 3) >> 2), eg = ((g >> 3) << 3) | ((g >> 3) >> 2),
             eb = ((b >> 3) << 3) | ((b >> 3) >> 2);
    for (i = 0; i < n; i++) {
        long dr = (long)pal[3 * i] - (long)er, dg = (long)pal[3 * i + 1] - (long)eg,
             db = (long)pal[3 * i + 2] - (long)eb;
        unsigned long dd = (unsigned long)(dr * dr + dg * dg + db * db);
        if (i == 0 || dd < bd) {
            bd = dd;
            best = i;
        }
    }
    return best;
}

/* A session-format output equals 4.7 applied to the RGB888 output. */
static int converted_ok(const dest *rgb, const dest *out, unsigned fmt, unsigned w, unsigned h,
                        const sw_u8 *pal, unsigned pal_n)
{
    sw_u32 x, y, bpp = fmt == SW_PF_PAL8 ? 1 : fmt == SW_PF_RGB888 ? 3 : 2;
    for (y = 0; y < h; y++) {
        const sw_u8 *s = row((void *)rgb, (sw_u16)y), *d = row((void *)out, (sw_u16)y);
        for (x = 0; x < w; x++) {
            unsigned b = s[3 * x], g = s[3 * x + 1], r = s[3 * x + 2], v;
            if (fmt == SW_PF_PAL8) {
                if (d[x] != pal8_brute(pal, pal_n, r, g, b))
                    return 0;
                continue;
            }
            v = fmt == SW_PF_RGB555 ? ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)
              : ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
            if (fmt == SW_PF_RGB888) {
                if (d[3 * x] != b || d[3 * x + 1] != g || d[3 * x + 2] != r)
                    return 0;
            } else if (d[2 * x] != (v & 0xFF) || d[2 * x + 1] != (v >> 8)) {
                return 0;
            }
        }
        for (x = w * bpp; x < out->stride; x++)
            if (d[x])
                return 0;                       /* padding */
    }
    return 1;
}

static void make_palette(sw_u8 *pal, unsigned n, sw_u32 seed)
{
    unsigned i;
    for (i = 0; i < n * 3; i++) {
        seed = seed * 1103515245UL + 12345UL;
        pal[i] = (sw_u8)(seed >> 16);
    }
    if (n >= 4) {               /* duplicates: ties go to the lowest index */
        memcpy(pal + 3 * (n - 1), pal, 3);
        memcpy(pal + 3 * (n - 2), pal + 3, 3);
    }
}

static void test_jpeg_cases(unsigned *emax_all, sw_u32 *wpeak)
{
    static sw_u8 pal[256 * 3];
    static const unsigned fmts[3] = { SW_PF_RGB555, SW_PF_RGB565, SW_PF_PAL8 };
    unsigned i, f;
    int mode;
    *emax_all = 0;
    *wpeak = 0;
    make_palette(pal, 216, 99);
    for (i = 0; i < jpeg_ncases; i++) {
        const jpeg_case *c = &jpeg_cases[i];
        for (mode = RD_WHOLE; mode <= RD_RANDOM; mode++) {
            jrun r;
            int st = jrun_case(&r, c, SW_PF_RGB888, mode, 0, 0, 0, 0, c->width, c->height);
            int reason_ok = r.res.reason == c->reason;
            if (c->reason == -1)
                reason_ok = r.res.reason == SW_DR_JPEG_ERROR || r.res.reason == SW_DR_JPEG_WARNING;
            if (c->reason == -2) /* IJG rejects lossless SOF3; turbo reaches the adapter's scan check. */
                reason_ok = r.res.reason == SW_DR_JPEG_ERROR || r.res.reason == SW_DR_GEOMETRY;
            CHECK(st == c->status && reason_ok, c->name);
            if (st != c->status || !reason_ok)
                printf("  %s mode %d: status %d reason %d detail %d\n", c->name, mode, st,
                       r.res.reason, r.res.detail);
            CHECK(guards_ok(&r.d) && clean(&r), "JPEG: nothing outside the copy; workspace 0");
            if (st == SW_DEC_OK) {
                CHECK(r.res.simd == jsimd_expected(), "JPEG: SIMD dispatch as the mode and CPU say");
#ifndef SW_SIMD_NOCOUNT
                CHECK((r.res.simd_calls != 0) == (r.res.simd != 0),
                      "JPEG: the MMX routines ran exactly when enabled");
#else
                CHECK(r.res.simd_calls == 0, "JPEG: no MMX call counting in a performance build");
#endif
            }
            if (r.w.peak > *wpeak)
                *wpeak = r.w.peak;
            if (st == SW_DEC_OK && mode == RD_WHOLE) {
                char hex[65];
                int listed;
                const char *want = expected_hash(c, &listed);
                rgb_hash(&r.d, c->width, c->height, hex);
                CHECK(listed == 1, "JPEG fixture: recorded, with its recorded bytes");
                CHECK(want && strcmp(want, hex) == 0, "JPEG output hash for this decoder configuration");
                if (c->ref >= 0) {
                    emeas e;
                    measure(&r.d, c, &e);
                    if (jsimd == SW_SIMD_AUTO)
                        printf("  JPEG %-18s E_max %3u  E_p999 %3u  E_mean %5.3f%s\n", c->name,
                               e.max, e.p999, (double)e.sum / (double)e.n,
                               targets_met(&e) ? "" : "  (targets missed)");
                    /* Regression guard of this decoder configuration
                     * (libjpeg 9f, islow), not a protocol bound (D-145):
                     * no upsampling, E_p999 <= 8 and E_mean <= 1.0 hold.
                     * Subsampled chroma: measured and reported. */
#ifndef SW_JPEG_TURBO
                    if (!c->subsampled)
                        CHECK(targets_met(&e), "JPEG within E_p999 <= 8, E_mean <= 1.0");
#endif
                    if (e.max > *emax_all)
                        *emax_all = e.max;
                }
                for (f = 0; f < 3; f++) {
                    jrun o;
                    int so = jrun_case(&o, c, fmts[f], RD_RANDOM, 0, 0, pal, 216, c->width,
                                       c->height);
                    CHECK(so == SW_DEC_OK && converted_ok(&r.d, &o.d, fmts[f], c->width,
                                                         c->height, pal, 216),
                          "JPEG: session format = 4.7 of the RGB output");
                    CHECK(guards_ok(&o.d) && clean(&o), "JPEG conversion: clean");
                    free(o.d.buf);
                }
            }
            free(r.d.buf);
        }
    }
}

/* Markers and component ids never change the colour: identical output. */
static void test_jpeg_colour_rules(void)
{
    static const char *const same[5] = {
        "jfif_version_9_99", "ids_R_G_B", "ids_1_34_35", "adobe_transform_0", "com_and_app15"
    };
    jrun a, b;
    int i;
    jrun_case(&a, jfind("j420_q75_33x17"), SW_PF_RGB888, RD_WHOLE, 0, 0, 0, 0, 33, 17);
    for (i = 0; i < 5; i++) {
        int st = jrun_case(&b, jfind(same[i]), SW_PF_RGB888, RD_WHOLE, 0, 0, 0, 0, 33, 17);
        CHECK(st == SW_DEC_OK && memcmp(a.d.buf, b.d.buf, (size_t)a.d.size + 2 * GUARD) == 0,
              same[i]);
        free(b.d.buf);
    }
    free(a.d.buf);
    CHECK(jrun_case(&b, jfind("j420_q75_33x17"), SW_PF_RGB888, RD_WHOLE, 0, 0, 0, 0, 34, 17)
          == SW_DEC_FAILED && b.res.reason == SW_DR_GEOMETRY && clean(&b),
          "JPEG width differs from the registration: GEOMETRY");
    free(b.d.buf);
    CHECK(jrun_case(&b, jfind("j420_q75_33x17"), SW_PF_RGB888, RD_WHOLE, 0, 0, 0, 0, 33, 16)
          == SW_DEC_FAILED && b.res.reason == SW_DR_GEOMETRY && clean(&b),
          "JPEG height differs from the registration: GEOMETRY");
    free(b.d.buf);
    jrun_case(&b, jfind("j420_q75_33x17"), SW_PF_RGB888, RD_NULL, 0, 0, 0, 0, 33, 17);
    CHECK(b.res.status == SW_DEC_FAILED && b.res.reason == SW_DR_UNREADABLE && clean(&b),
          "JPEG, no data: FAILED (D-131)");
    free(b.d.buf);
}

/* Failure at every workspace allocation: NOMEM, never FAILED; the cap. */
static void test_jpeg_memory(unsigned long *points)
{
    static const char *const names[3] = { "j420_q50_64x48", "jgrey_q75_33x17", "j444_q75_33x17" };
    static sw_u8 pal[256 * 3];
    int i;
    make_palette(pal, 256, 5);
    for (i = 0; i < 3; i++) {
        const jpeg_case *c = jfind(names[i]);
        unsigned fmt = i == 0 ? SW_PF_PAL8 : SW_PF_RGB555;
        jrun r;
        unsigned long n, k;
        sw_u32 peak;
        jrun_case(&r, c, fmt, RD_RANDOM, 0, 0, pal, 256, c->width, c->height);
        n = r.ta.attempts;
        peak = r.w.peak;
        free(r.d.buf);
        for (k = 1; k <= n; k++) {
            int st = jrun_case(&r, c, fmt, RD_RANDOM, 0, k, pal, 256, c->width, c->height);
            CHECK(st == SW_DEC_NOMEM && r.res.reason == SW_DR_MEMORY, "JPEG injected failure: NOMEM");
            CHECK(clean(&r) && guards_ok(&r.d), "JPEG injected failure: clean");
            free(r.d.buf);
            (*points)++;
        }
        CHECK(jrun_case(&r, c, fmt, RD_WHOLE, peak, 0, pal, 256, c->width, c->height) == SW_DEC_OK,
              "JPEG cap = peak: decodes");
        free(r.d.buf);
        CHECK(jrun_case(&r, c, fmt, RD_WHOLE, peak - 1, 0, pal, 256, c->width, c->height)
              == SW_DEC_NOMEM && clean(&r), "JPEG cap = peak - 1: NOMEM, clean");
        free(r.d.buf);
    }
}

/* 999 decodes on one workspace account, alternating success, a data
 * failure and a memory failure: the peak stays, nothing is left behind. */
static void test_jpeg_repetition(void)
{
    const jpeg_case *ok = jfind("j420_q50_64x48"), *bad = jfind("huffman_all_ones");
    sw_testalloc ta;
    sw_allocator base;
    sw_mem m;
    sw_u32 peak = 0;
    unsigned i, wrong = 0;
    sw_testalloc_init(&ta, &base);
    sw_mem_init(&m, &base, 0, 1, 0);
    for (i = 0; i < 999; i++) {
        const jpeg_case *c = i % 3 == 1 ? bad : ok;
        sw_decode_req q;
        sw_decode_result res;
        sw_image_info in;
        codec_case cc;
        reader rr;
        dest d;
        int want = i % 3 == 0 ? SW_DEC_OK : i % 3 == 1 ? SW_DEC_FAILED : SW_DEC_NOMEM;
        memset(&cc, 0, sizeof(cc));
        cc.width = c->width;
        cc.height = c->height;
        cc.format = SW_PF_RGB565;
        cc.size = c->size;
        info_of(&cc, &in, SW_CODEC_JPEG);
        if (!dest_open(&d, in.stride, in.height, 0))
            return;
        rr.p = c->data;
        rr.n = (sw_u32)c->size;
        rr.mode = RD_RANDOM;
        rr.seed = i;
        memset(&q, 0, sizeof(q));
        q.info = &in;
        q.read = rd;
        q.read_user = &rr;
        q.row = row;
        q.row_user = &d;
        q.ws = &m;
        q.simd = jsimd;
        m.limit = i % 3 == 2 ? peak - 1 : 0;
        if (sw_image_decode(&q, &res) != want || m.live || m.blocks || !guards_ok(&d))
            wrong++;
        if (i == 0)
            peak = m.peak;
        free(d.buf);
    }
    CHECK(!wrong, "JPEG repetition: every outcome as expected, workspace 0 after each");
    CHECK(m.peak == peak && ta.live == 0 && ta.errors == 0, "JPEG repetition: the peak stays");
}

/* ------------------------------------- 8-bit-only libjpeg-turbo link (D7 E4, D-166) */

/* Synthetic frames written byte by byte: one quantization table of ones, one-code Huffman
 * tables (symbol 0: every coefficient, or every lossless difference, is zero), 16 x 16. */
typedef struct jsyn {
    sw_u8 b[256];
    unsigned n;
} jsyn;

static void js_put(jsyn *j, unsigned v)
{
    if (j->n < sizeof(j->b))
        j->b[j->n++] = (sw_u8)v;
}

static void js_dht(jsyn *j, unsigned tc)
{
    unsigned i;
    js_put(j, 0xFF); js_put(j, 0xC4); js_put(j, 0); js_put(j, 20); js_put(j, tc << 4);
    js_put(j, 1);
    for (i = 1; i < 16; i++)
        js_put(j, 0);
    js_put(j, 0);
}

/* sof: the frame marker; p: precision; nc 1 (grey), 3 (4:2:0) or 4 (three 1x1 components:
 * written as nc 3); ss, se: the scan's Ss and Se (lossless: predictor 1, Se 0). */
static void js_make(jsyn *j, unsigned sof, unsigned p, unsigned nc, unsigned ss, unsigned se,
                    int lossless)
{
    static const sw_u8 samp420[3] = { 0x22, 0x11, 0x11 };
    unsigned i, nbits, comps = nc == 4 ? 3 : nc;
    j->n = 0;
    js_put(j, 0xFF); js_put(j, 0xD8);
    js_put(j, 0xFF); js_put(j, 0xDB); js_put(j, 0); js_put(j, 67); js_put(j, 0);
    for (i = 0; i < 64; i++)
        js_put(j, 1);
    js_dht(j, 0);
    js_dht(j, 1);
    js_put(j, 0xFF); js_put(j, sof); js_put(j, 0); js_put(j, 8 + 3 * comps); js_put(j, p);
    js_put(j, 0); js_put(j, 16); js_put(j, 0); js_put(j, 16); js_put(j, comps);
    for (i = 0; i < comps; i++) {
        js_put(j, i + 1);
        js_put(j, nc == 3 ? samp420[i] : 0x11);
        js_put(j, 0);
    }
    js_put(j, 0xFF); js_put(j, 0xDA); js_put(j, 0); js_put(j, 6 + 2 * comps); js_put(j, comps);
    for (i = 0; i < comps; i++) {
        js_put(j, i + 1);
        js_put(j, 0);
    }
    js_put(j, ss); js_put(j, se); js_put(j, 0);
    /* one '0' bit per DC and per AC block (lossy) or per sample (lossless), padded with 1s */
    nbits = lossless ? 256 * comps : nc == 3 ? 2 * 6 : nc == 1 ? 2 * 4 : 2 * 12;
    for (i = 0; i < nbits / 8; i++)
        js_put(j, 0);
    if (nbits % 8)
        js_put(j, (1U << (8 - nbits % 8)) - 1);
    js_put(j, 0xFF); js_put(j, 0xD9);
}

typedef struct jsyncase {
    const char *name;
    unsigned sof, p, nc, ss, se;
    int lossless;
    int cs;                   /* out_color_space for the direct calls: -1 = jpeg_color_space */
    int merged, quant, raw;   /* direct calls: merged upsampling, colour quantization, raw data */
} jsyncase;

/* The first is the 8-bit baseline control; the rest are unsupported. */
static const jsyncase jsyn_cases[] = {
    { "baseline 8-bit 4:2:0",      0xC0, 8, 3, 0, 63, 0, JCS_RGB, 0, 0, 0 },
    { "12-bit SOF1 4:2:0",         0xC1, 12, 3, 0, 63, 0, JCS_RGB, 0, 0, 0 },
    { "12-bit SOF1, merged",       0xC1, 12, 3, 0, 63, 0, JCS_RGB, 1, 0, 0 },
    { "12-bit SOF1, quantized",    0xC1, 12, 3, 0, 63, 0, JCS_RGB, 0, 1, 0 },
    { "12-bit SOF1, raw data",     0xC1, 12, 3, 0, 63, 0, -1, 0, 0, 1 },
    { "12-bit SOF1 grey",          0xC1, 12, 1, 0, 63, 0, JCS_GRAYSCALE, 0, 0, 0 },
    { "12-bit SOF0",               0xC0, 12, 3, 0, 63, 0, JCS_RGB, 0, 0, 0 },
    { "12-bit lossless grey",      0xC3, 12, 1, 1, 0, 1, -1, 0, 0, 0 },
    { "16-bit lossless grey",      0xC3, 16, 1, 1, 0, 1, -1, 0, 0, 0 },
    { "16-bit lossless 3 comp.",   0xC3, 16, 4, 1, 0, 1, -1, 0, 0, 0 },
    { "8-bit lossless grey",       0xC3, 8, 1, 1, 0, 1, -1, 0, 0, 0 },
    { "8-bit lossless 3 comp.",    0xC3, 8, 4, 1, 0, 1, -1, 0, 0, 0 },
    { "8-bit lossless, Ss 0 Se 63", 0xC3, 8, 3, 0, 63, 1, -1, 0, 0, 0 },
    { "2-bit lossless grey",       0xC3, 2, 1, 1, 0, 1, -1, 0, 0, 0 }
};
#define JSYN_N (sizeof(jsyn_cases) / sizeof(jsyn_cases[0]))

static void js_count(void *user, sw_u16 what, sw_u32 a, sw_u32 b, sw_u32 c, sw_u32 d)
{
    (void)what; (void)a; (void)b; (void)c; (void)d;
    ++*(unsigned *)user;
}

/* A direct libjpeg decoder past the adapter's checks. As in the adapter (sw_jpeg.c),
 * everything that must survive a longjmp is in *x, and the only setjmp is in a function of
 * its own (jx_guard), whose frame stays active while jx_body runs. */
typedef struct jx {
    struct jpeg_decompress_struct ci;
    struct jpeg_error_mgr err;
    struct jpeg_source_mgr src;
    jmp_buf jb;
    const jsyncase *k;
    const jsyn *s;
    int phase;                /* 1 read_header, 2 start_decompress, 3 read_scanlines, 4 done */
    int code;
    sw_u8 rowbuf[16 * 3 + 16];
    JSAMPROW rp;
    unsigned long sum;        /* of the output samples */
} jx;

/* client_data is the workspace (sw_jmem.c), so the probe is found from its error manager. */
#define JX_OF(e) ((jx *)(void *)((char *)(e) - offsetof(jx, err)))

static void jx_exit(j_common_ptr ci)
{
    jx *x = JX_OF(ci->err);
    x->code = ci->err->msg_code;
    longjmp(x->jb, 1);
}

static void jx_emit(j_common_ptr ci, int level)
{
    if (level < 0)
        jx_exit(ci);
}

static void jx_out(j_common_ptr ci) { (void)ci; }
static void jx_fmt(j_common_ptr ci, char *b) { (void)ci; b[0] = 0; }
static void jx_reset(j_common_ptr ci) { ci->err->msg_code = 0; }
static void jx_init(j_decompress_ptr ci) { (void)ci; }
static void jx_term(j_decompress_ptr ci) { (void)ci; }
static boolean jx_fill(j_decompress_ptr ci)
{
    ERREXIT(ci, JERR_INPUT_EOF);
    return FALSE;
}
static void jx_skip(j_decompress_ptr ci, long n)
{
    if (n > 0 && (unsigned long)n <= (unsigned long)ci->src->bytes_in_buffer) {
        ci->src->next_input_byte += n;
        ci->src->bytes_in_buffer -= (size_t)n;
    } else if (n > 0) {
        ERREXIT(ci, JERR_INPUT_EOF);
    }
}

static void jx_setup(jx *x)
{
    memset(&x->err, 0, sizeof(x->err));
    x->err.error_exit = jx_exit;
    x->err.emit_message = jx_emit;
    x->err.output_message = jx_out;
    x->err.format_message = jx_fmt;
    x->err.reset_error_mgr = jx_reset;
    x->ci.err = &x->err;
    x->src.init_source = jx_init;
    x->src.fill_input_buffer = jx_fill;
    x->src.skip_input_data = jx_skip;
    x->src.resync_to_restart = jpeg_resync_to_restart;
    x->src.term_source = jx_term;
}

static void jx_body(jx *x, sw_ws *ws)
{
    x->phase = 0;
    x->ci.client_data = (void *)ws;   /* kept by jpeg_create_decompress, read by sw_jmem.c */
    jpeg_create_decompress(&x->ci);
    x->ci.src = &x->src;
    x->src.next_input_byte = x->s->b;
    x->src.bytes_in_buffer = x->s->n;
    x->phase = 1;
    jpeg_read_header(&x->ci, TRUE);
    x->ci.out_color_space = x->k->cs >= 0 ? (J_COLOR_SPACE)x->k->cs : x->ci.jpeg_color_space;
    x->ci.do_fancy_upsampling = x->k->merged ? FALSE : TRUE;
    x->ci.quantize_colors = x->k->quant ? TRUE : FALSE;
    x->ci.raw_data_out = x->k->raw ? TRUE : FALSE;
    x->phase = 2;
    jpeg_start_decompress(&x->ci);
    x->phase = 3;
    if (!x->k->raw) {
        if ((unsigned long)x->ci.output_width * (unsigned long)x->ci.output_components > 16 * 3)
            ERREXIT(&x->ci, JERR_WIDTH_OVERFLOW);
        while (x->ci.output_scanline < x->ci.output_height) {
            unsigned i;
            x->rp = (JSAMPROW)x->rowbuf;
            if (jpeg_read_scanlines(&x->ci, &x->rp, 1) != 1)
                return;
            for (i = 0; i < x->ci.output_width * (unsigned)x->ci.output_components; i++)
                x->sum += x->rowbuf[i];
        }
        jpeg_finish_decompress(&x->ci);
    }
    x->phase = 4;
}

static int jx_guard(jx *x, sw_ws *ws)
{
    if (setjmp(x->jb))
        return 0;
    jx_body(x, ws);
    return 1;
}

/* Direct call of a precision initialiser past jdmaster.c (for the 8-bit-only link). */
#ifdef SW_JPEG_TURBO
typedef void (*jinit_fn)(j_decompress_ptr);
typedef void (*jinit_b_fn)(j_decompress_ptr, boolean);
/* The 19 initialisers of libsplitweb/src/sw_jprec.c, with upstream's signatures
 * (libjpeg-turbo 3.2.1 src/jpegint.h). */
extern void j12init_inverse_dct(j_decompress_ptr);
extern void j12init_upsampler(j_decompress_ptr);
extern void j12init_color_deconverter(j_decompress_ptr);
extern void j12init_1pass_quantizer(j_decompress_ptr);
extern void j12init_2pass_quantizer(j_decompress_ptr);
extern void j12init_merged_upsampler(j_decompress_ptr);
extern void j12init_lossless_decompressor(j_decompress_ptr);
extern void j16init_upsampler(j_decompress_ptr);
extern void j16init_color_deconverter(j_decompress_ptr);
extern void j16init_lossless_decompressor(j_decompress_ptr);
extern void jinit_lossless_decompressor(j_decompress_ptr);
extern void j12init_d_main_controller(j_decompress_ptr, boolean);
extern void j12init_d_coef_controller(j_decompress_ptr, boolean);
extern void j12init_d_post_controller(j_decompress_ptr, boolean);
extern void j12init_d_diff_controller(j_decompress_ptr, boolean);
extern void j16init_d_main_controller(j_decompress_ptr, boolean);
extern void j16init_d_post_controller(j_decompress_ptr, boolean);
extern void j16init_d_diff_controller(j_decompress_ptr, boolean);
extern void jinit_d_diff_controller(j_decompress_ptr, boolean);

static const jinit_fn jinit1[11] = {
    j12init_inverse_dct, j12init_upsampler, j12init_color_deconverter, j12init_1pass_quantizer,
    j12init_2pass_quantizer, j12init_merged_upsampler, j12init_lossless_decompressor,
    j16init_upsampler, j16init_color_deconverter, j16init_lossless_decompressor,
    jinit_lossless_decompressor
};
static const jinit_b_fn jinit2[8] = {
    j12init_d_main_controller, j12init_d_coef_controller, j12init_d_post_controller,
    j12init_d_diff_controller, j16init_d_main_controller, j16init_d_post_controller,
    j16init_d_diff_controller, jinit_d_diff_controller
};

static void jx_call_body(jx *x, sw_ws *ws, unsigned i, boolean b)
{
    x->ci.client_data = (void *)ws;
    jpeg_create_decompress(&x->ci);
    x->sum = (unsigned long)x->ci.global_state;   /* the state after creation */
    x->phase = 2;
    if (i < 11)
        jinit1[i](&x->ci);
    else
        jinit2[i - 11](&x->ci, b);
    x->phase = 4;             /* returned: never, for a definition that fails closed */
}

static int jx_call_guard(jx *x, sw_ws *ws, unsigned i, boolean b)
{
    if (setjmp(x->jb))
        return 0;
    jx_call_body(x, ws, i, b);
    return 1;
}
#endif

static void jprec_ws(sw_testalloc *ta, sw_allocator *base, sw_mem *m, sw_ws *ws)
{
    sw_testalloc_init(ta, base);
    sw_mem_init(m, base, 0, 1, 0);
    sw_ws_init(ws, m);
}

/* Supported 8-bit baseline input decodes; 12-bit, 16-bit and lossless input is refused by
 * the structure walk (protocol level), by the adapter (sw_image_decode) and, in the
 * libjpeg-turbo builds, by the decoder itself when a caller goes past both: every precision
 * initialiser the link leaves out fails with JERR_NOT_COMPILED, returns nothing, writes no
 * module into the decompressor, and the pools are released. Repeated refusals leave a
 * valid decode on the same workspace exact. */
static void test_jpeg_precision(void)
{
    const jpeg_case *fix = jfind("j420_q50_64x48");
    unsigned i, round;
    jsyn s;
    CHECK(fix != 0, "precision: fixture exists");
    for (i = 0; i < JSYN_N; i++) {
        const jsyncase *k = &jsyn_cases[i];
        reader rr;
        unsigned problems = 0;
        sw_jpeg_info info;
        jrun r;
        jpeg_case jc;
        int st;
        js_make(&s, k->sof, k->p, k->nc, k->ss, k->se, k->lossless);
        rr.p = s.b;
        rr.n = s.n;
        rr.mode = RD_WHOLE;
        rr.seed = 1;
        sw_jpeg_structure(rd, &rr, s.n, 16, 16, js_count, &problems, &info);
        memset(&jc, 0, sizeof(jc));
        jc.name = k->name;
        jc.width = jc.height = 16;
        jc.data = s.b;
        jc.size = s.n;
        jc.ref = -1;
        st = jrun_case(&r, &jc, SW_PF_RGB888, RD_RANDOM, 0, 0, 0, 0, 16, 16);
        if (st != (i == 0 ? SW_DEC_OK : SW_DEC_FAILED) || (i == 0) != (problems == 0))
            printf("  %s: walk problems %u, adapter status %d reason %d detail %d\n", k->name,
                   problems, st, r.res.reason, r.res.detail);
        if (i == 0) {
            unsigned y, x, odd = 0;
            CHECK(problems == 0, "precision: the 8-bit baseline control passes the structure walk");
            CHECK(st == SW_DEC_OK, "precision: the 8-bit baseline control decodes");
            for (y = 0; st == SW_DEC_OK && y < 16; y++)
                for (x = 0; x < 48; x++)
                    odd += row(&r.d, (sw_u16)y)[x] != 128;
            CHECK(st == SW_DEC_OK && odd == 0, "precision: the control decodes to mid-grey");
        } else {
            CHECK(problems > 0, "precision: unsupported frame refused by the structure walk");
            CHECK(st == SW_DEC_FAILED && (r.res.reason == SW_DR_JPEG_ERROR || r.res.reason == SW_DR_GEOMETRY),
                  "precision: unsupported frame refused by the adapter");
        }
        CHECK(guards_ok(&r.d) && clean(&r), "precision: adapter leaves nothing behind");
        free(r.d.buf);
    }

    /* Direct libjpeg calls past the walk and the adapter's checks. */
    for (i = 0; i < JSYN_N; i++) {
        const jsyncase *k = &jsyn_cases[i];
        sw_testalloc ta;
        sw_allocator base;
        sw_mem m;
        sw_ws ws;
        jx *x = (jx *)calloc(1, sizeof(jx));
        int done;
        CHECK(x != 0, "precision: probe allocated");
        if (!x)
            return;
        js_make(&s, k->sof, k->p, k->nc, k->ss, k->se, k->lossless);
        jprec_ws(&ta, &base, &m, &ws);
        jx_setup(x);
        x->k = k;
        x->s = &s;
        done = jx_guard(x, &ws);
        if (i == 0) {
            CHECK(done && x->phase == 4 && x->sum == 16UL * 16 * 3 * 128,
                  "precision: direct control decode completes, mid-grey");
        } else {
#ifdef SW_JPEG_TURBO
            CHECK(!done && x->phase == 2 && x->code == JERR_NOT_COMPILED,
                  "precision: direct decode refused at jpeg_start_decompress with JERR_NOT_COMPILED");
            if (done || x->phase != 2 || x->code != JERR_NOT_COMPILED)
                printf("  %s: direct decode done %d phase %d code %d\n", k->name, done, x->phase,
                       x->code);
#else
            CHECK(!done && x->phase <= 2 && x->code != 0,
                  "precision: direct decode refused before any output (IJG 9f)");
#endif
        }
        jpeg_destroy_decompress(&x->ci);
        CHECK(m.live == 0 && m.blocks == 0 && ta.live == 0 && ta.errors == 0,
              "precision: direct decode releases every pool");
        free(x);
    }

#ifdef SW_JPEG_TURBO
    /* Each omitted initialiser, called directly on a fresh decompressor. */
    for (i = 0; i < 19; i++) {
        sw_testalloc ta;
        sw_allocator base;
        sw_mem m;
        sw_ws ws;
        jx *x = (jx *)calloc(1, sizeof(jx));
        int done, untouched;
        CHECK(x != 0, "precision: probe allocated");
        if (!x)
            return;
        jprec_ws(&ta, &base, &m, &ws);
        jx_setup(x);
        done = jx_call_guard(x, &ws, i, (boolean)(i & 1));
        untouched = x->ci.main == 0 && x->ci.coef == 0 && x->ci.post == 0 && x->ci.idct == 0
                    && x->ci.upsample == 0 && x->ci.cconvert == 0 && x->ci.cquantize == 0
                    && x->ci.entropy == 0 && (unsigned long)x->ci.global_state == x->sum;
        CHECK(!done && x->phase == 2 && x->code == JERR_NOT_COMPILED,
              "precision: every omitted initialiser fails with JERR_NOT_COMPILED, never returns");
        CHECK(untouched, "precision: an omitted initialiser installs no module");
        if (done || x->code != JERR_NOT_COMPILED || !untouched)
            printf("  initialiser %u: returned %d code %d untouched %d\n", i, done, x->code,
                   untouched);
        jpeg_destroy_decompress(&x->ci);
        CHECK(m.live == 0 && ta.live == 0 && ta.errors == 0,
              "precision: nothing left after an omitted initialiser");
        free(x);
    }
#endif

    /* Repeated refusals, then a valid decode on the same workspace: the recorded output. */
    if (fix) {
        sw_testalloc ta;
        sw_allocator base;
        sw_mem m;
        unsigned wrong = 0;
        sw_testalloc_init(&ta, &base);
        sw_mem_init(&m, &base, 0, 1, 0);
        for (round = 0; round < 3 * (JSYN_N - 1); round++) {
            const jsyncase *k = &jsyn_cases[1 + round % (JSYN_N - 1)];
            sw_decode_req q;
            sw_decode_result res;
            sw_image_info in;
            codec_case cc;
            reader rr;
            dest d;
            int bad = round % 3 != 2, st;
            if (bad)
                js_make(&s, k->sof, k->p, k->nc, k->ss, k->se, k->lossless);
            memset(&cc, 0, sizeof(cc));
            cc.width = bad ? 16 : fix->width;
            cc.height = bad ? 16 : fix->height;
            cc.format = SW_PF_RGB888;
            cc.size = bad ? s.n : fix->size;
            info_of(&cc, &in, SW_CODEC_JPEG);
            if (!dest_open(&d, in.stride, in.height, 1))
                return;
            rr.p = bad ? s.b : fix->data;
            rr.n = bad ? s.n : (sw_u32)fix->size;
            rr.mode = RD_RANDOM;
            rr.seed = round;
            memset(&q, 0, sizeof(q));
            q.info = &in;
            q.read = rd;
            q.read_user = &rr;
            q.row = row;
            q.row_user = &d;
            q.ws = &m;
            q.simd = jsimd;
            st = sw_image_decode(&q, &res);
            if (st != (bad ? SW_DEC_FAILED : SW_DEC_OK) || m.live || m.blocks || !guards_ok(&d))
                wrong++;
            if (!bad && st == SW_DEC_OK) {
                char hex[65];
                int listed;
                const char *want = expected_hash(fix, &listed);
                rgb_hash(&d, fix->width, fix->height, hex);
                if (listed != 1 || !want || strcmp(want, hex) != 0)
                    wrong++;
            }
            free(d.buf);
        }
        CHECK(!wrong, "precision: refusals then valid decodes, recorded output, workspace 0 each time");
        CHECK(ta.live == 0 && ta.errors == 0, "precision: repetition leaves nothing behind");
    }
}

/* ------------------------------------------------------- SIMD dispatch (D4) */

#if defined(SW_JPEG_MMX) && defined(__WATCOMC__) && defined(__386__)
#define JSIMD_ASM 1
/* The upstream routine, called directly: the adapter's RGB row is the only output buffer an
 * MMX routine writes that the library did not allocate (and pad) itself. */
extern void __cdecl jsimd_ycc_rgb_convert_mmx(unsigned out_width, unsigned char ***input_buf,
                                              unsigned input_row, unsigned char **output_buf,
                                              int num_rows);

static int clamp255(long v)
{
    return v < 0 ? 0 : v > 255 ? 255 : (int)v;
}

/* Every width 1..70 (the routine works on 8 pixels at once): exact against libjpeg's
 * fixed-point YCbCr to RGB (jdcolor.c: FIX(1.40200), FIX(1.77200), -FIX(0.34414),
 * -FIX(0.71414), 16 fraction bits, rounding by ONE_HALF), and nothing written past
 * width x 3 bytes. Then x87 arithmetic, which needs the EMMS that ends the routine. */
static void test_jsimd_convert(void)
{
    static unsigned char y[72], cb[72], cr[72], out[72 * 3 + 64];
    unsigned char *yr[1], *cbr[1], *crr[1], **img[3], *orow[1];
    unsigned w, i, bad = 0, overrun = 0;
    sw_u32 seed = 12345;
    volatile double a = 1.25, b = 3.0;
    double t;
    yr[0] = y; cbr[0] = cb; crr[0] = cr;
    img[0] = yr; img[1] = cbr; img[2] = crr;
    orow[0] = out;
    for (w = 1; w <= 70; w++) {
        for (i = 0; i < 72; i++) {
            seed = seed * 1103515245UL + 12345UL;
            y[i] = (unsigned char)(seed >> 8);
            cb[i] = (unsigned char)(seed >> 16);
            cr[i] = (unsigned char)(seed >> 24);
        }
        memset(out, 0xC3, sizeof(out));
        jsimd_ycc_rgb_convert_mmx(w, img, 0, orow, 1);
        for (i = 0; i < w; i++) {
            long Y = y[i], Cb = (long)cb[i] - 128, Cr = (long)cr[i] - 128;
            if (out[i * 3] != clamp255(Y + ((91881L * Cr + 32768L) >> 16))
                || out[i * 3 + 1] != clamp255(Y + ((-22554L * Cb - 46802L * Cr + 32768L) >> 16))
                || out[i * 3 + 2] != clamp255(Y + ((116130L * Cb + 32768L) >> 16)))
                bad++;
        }
        for (i = w * 3; i < sizeof(out); i++)
            if (out[i] != 0xC3)
                overrun++;
    }
    CHECK(bad == 0, "MMX YCbCr to RGB: exact at widths 1-70");
    CHECK(overrun == 0, "MMX YCbCr to RGB: nothing written past the row");
    t = a * b + 0.5;
    CHECK(t == 4.25, "x87 after the MMX routine");
}
#else
#define JSIMD_ASM 0
#endif

/* x87 use right after MMX decodes: eight live x87 values (the whole register stack, which
 * MMX aliases) and a division, exact in binary. */
static double x87_stack(volatile double *v)
{
    return ((v[0] + v[1]) * (v[2] + v[3])) / ((v[4] + v[5]) * (v[6] - v[7]))
           + v[0] * v[1] * v[2] * v[3] * v[4] * v[5] * v[6] * v[7];
}

static void test_jsimd(void)
{
    static const char *const names[3] = { "j420_q50_64x48", "jgrey_q75_33x17", "j444_q75_33x17" };
    volatile double v[8] = { 1.0, 2.0, 3.0, 4.0, 0.5, 1.5, 4.0, 2.0 };
    unsigned caps = sw_simd_caps();
    unsigned i;
    jrun r;
#ifdef SW_JPEG_MMX
    CHECK((caps & SW_SIMD_CAP_BUILD) ? JSIMD_ASM : !JSIMD_ASM,
          "SIMD caps: MMX routines in the OpenWatcom 32-bit MMX build only");
    printf("codec SIMD: MMX routines %s; CPU MMX %s\n", caps & SW_SIMD_CAP_BUILD ? "built in" : "absent",
           caps & SW_SIMD_CAP_MMX ? "yes" : caps & SW_SIMD_CAP_BUILD ? "no" : "not checked");
#else
    CHECK(caps == 0, "SIMD caps: none outside the MMX configuration");
#endif
    CHECK((caps & SW_SIMD_CAP_MMX) == 0 || (caps & SW_SIMD_CAP_BUILD) != 0,
          "SIMD caps: CPU checked only with the routines built in");
#ifdef SW_SIMD_NOCOUNT
    CHECK((caps & SW_SIMD_CAP_COUNT) == 0, "SIMD caps: no call counting in a performance build");
#else
    CHECK(((caps & SW_SIMD_CAP_COUNT) != 0) == ((caps & SW_SIMD_CAP_BUILD) != 0),
          "SIMD caps: call counting exactly when the routines are built in");
#endif
    /* an invalid mode is a parameter error, in every configuration */
    jsimd = SW_SIMD_OFF + 1;
    CHECK(jrun_case(&r, jfind(names[0]), SW_PF_RGB555, RD_WHOLE, 0, 0, 0, 0, 64, 48)
          == SW_DEC_PARAM, "JPEG: invalid SIMD mode refused");
    free(r.d.buf);
    /* each mode, then x87 at once; repeated, alternating */
    for (i = 0; i < 6; i++) {
        double got;
        const jpeg_case *c = jfind(names[i % 3]);
        jsimd = (sw_u8)(i & 1 ? SW_SIMD_OFF : SW_SIMD_AUTO);
        CHECK(jrun_case(&r, c, SW_PF_RGB555, RD_WHOLE, 0, 0, 0, 0, c->width, c->height)
              == SW_DEC_OK && clean(&r) && r.res.simd == jsimd_expected(), "JPEG: decode per mode");
        free(r.d.buf);
        got = x87_stack(v);
        CHECK(got == 149.25, "x87 after a JPEG decode (MMX or scalar)");
    }
    jsimd = SW_SIMD_AUTO;
#if JSIMD_ASM
    if (caps & SW_SIMD_CAP_MMX)
        test_jsimd_convert();
#endif
}

/* ------------------------------------------------- decoder settings (D5) */

/* FNV-1a over the copy's rows (the unpadded pixels). */
static sw_u32 fnv_rows(const jrun *r)
{
    sw_u32 h = 2166136261UL, y, x, n = (sw_u32)r->in.width * 3;
    for (y = 0; y < r->in.height; y++)
        for (x = 0; x < n; x++)
            h = (h ^ r->d.buf[y * r->in.stride + x]) * 16777619UL;
    return h & 0xFFFFFFFFUL;
}

static sw_u8 jopts;            /* sw_decode_req.jpeg_opts of jopts_case */

static int jopts_case(jrun *r, const jpeg_case *c)
{
    sw_decode_req q;
    reader rr;
    codec_case cc;
    memset(&cc, 0, sizeof(cc));
    cc.width = c->width;
    cc.height = c->height;
    cc.format = SW_PF_RGB888;
    cc.size = c->size;
    info_of(&cc, &r->in, SW_CODEC_JPEG);
    sw_testalloc_init(&r->ta, &r->base);
    sw_mem_init(&r->w, &r->base, 0, 1, 0);
    if (!dest_open(&r->d, r->in.stride, r->in.height, 1))
        return -1;
    rr.p = c->data;
    rr.n = (sw_u32)c->size;
    rr.mode = RD_WHOLE;
    rr.seed = 1;
    memset(&q, 0, sizeof(q));
    q.info = &r->in;
    q.read = rd;
    q.read_user = &rr;
    q.row = row;
    q.row_user = &r->d;
    q.ws = &r->w;
    q.simd = jsimd;
    q.jpeg_opts = jopts;
    return sw_image_decode(&q, &r->res);
}

#define JOPTS_NCASES 8
static const char *const jopts_names[JOPTS_NCASES] = {
    "j420_q50_64x48", "j420_q75_33x17", "j420_7x5", "j420_1x9",
    "j422_q75_33x17", "j422_1x1", "j444_q75_33x17", "jgrey_q75_33x17"
};

/* The RGB888 FNV-1a of each case and setting (SW_JPEG_* = 0..3), per library; the scalar
 * libjpeg-turbo values also hold for the MMX routines (exact equivalence per setting). */
static const sw_u32 jopts_hash[JOPTS_NCASES][4] = {
#ifdef SW_JPEG_TURBO
#include "jpeg_opts_turbo.h"
#else
#include "jpeg_opts_ijg.h"
#endif
};

/* The MMX routines each setting must select (D5: verified, not assumed), for the cases with
 * an ordinary layout (0 for the tiny ones, not checked): the accurate or the fast IDCT; fancy
 * upsampling and the colour conversion, or the merged upsampler that does both. */
static unsigned jopts_routines(unsigned i, unsigned o)
{
    unsigned idct = (o & SW_JPEG_FAST_IDCT) ? SW_SIMD_R_IDCT_IFAST : SW_SIMD_R_IDCT_ISLOW;
    int nofancy = (o & SW_JPEG_NO_FANCY) != 0;
    switch (i) {
    case 0: case 1:                          /* 4:2:0 */
        return idct | (nofancy ? SW_SIMD_R_H2V2_MERGED : SW_SIMD_R_H2V2_FANCY | SW_SIMD_R_YCC_RGB);
    case 4:                                  /* 4:2:2 */
        return idct | (nofancy ? SW_SIMD_R_H2V1_MERGED : SW_SIMD_R_H2V1_FANCY | SW_SIMD_R_YCC_RGB);
    case 6:                                  /* 4:4:4 */
        return idct | SW_SIMD_R_YCC_RGB;
    case 7:                                  /* greyscale: only the IDCT has an MMX routine */
        return idct;
    default:
        return 0;
    }
}

/* Every setting decodes every layout, deterministically, to its recorded hash, in both SIMD
 * modes with identical pixels, and leaves no workspace; with MMX, the expected routines ran.
 * Unknown bits are refused. */
static void test_jpeg_opts(void)
{
    unsigned i, o, m, bad = 0, same444 = 0, seen = 0;
    unsigned rout[JOPTS_NCASES][4];
    jrun r;
    sw_u8 save = jsimd;
    memset(rout, 0, sizeof(rout));
    jopts = (sw_u8)(SW_JPEG_OPTS_ALL + 1);
    CHECK(jopts_case(&r, jfind(jopts_names[0])) == SW_DEC_PARAM, "JPEG: unknown decoder setting refused");
    free(r.d.buf);
    for (i = 0; i < JOPTS_NCASES; i++) {
        const jpeg_case *c = jfind(jopts_names[i]);
        sw_u32 h[4];
        if (!c) {
            bad++;
            continue;
        }
        for (o = 0; o < 4; o++) {
            for (m = 0; m < 2; m++) {
                sw_u32 got;
                jsimd = (sw_u8)(m ? SW_SIMD_OFF : SW_SIMD_AUTO);
                jopts = (sw_u8)o;
                if (jopts_case(&r, c) != SW_DEC_OK || !clean(&r) || !guards_ok(&r.d)) {
                    printf("  jpeg_opts %s %u mode %u: status %d reason %d\n", c->name, o, m,
                           r.res.status, r.res.reason);
                    bad++;
                    free(r.d.buf);
                    continue;
                }
                got = fnv_rows(&r);
                free(r.d.buf);
                if (m == 0)
                    rout[i][o] = r.res.simd_routines;
                if (m == 0 && jsimd_expected() && (sw_simd_caps() & SW_SIMD_CAP_COUNT)
                    && jopts_routines(i, o) && ++seen && r.res.simd_routines != jopts_routines(i, o)) {
                    printf("  jpeg_opts %s %u: MMX routines 0x%03x, expected 0x%03x\n", c->name, o,
                           (unsigned)r.res.simd_routines, jopts_routines(i, o));
                    bad++;
                }
                if (m == 0)
                    h[o] = got;
                else if (got != h[o])
                    bad++;            /* MMX and scalar differ for this setting */
            }
            if (jopts_hash[i][o] != h[o]) {
                bad++;
                printf("  jpeg_opts %s %u: 0x%08lxUL\n", c->name, o, (unsigned long)h[o]);
            }
        }
        if (i >= 6 && h[0] == h[2] && h[1] == h[3])
            same444++;            /* no chroma upsampling: NO_FANCY changes nothing */
    }
    CHECK(!bad, "JPEG settings: recorded hash per setting, MMX = scalar, workspace 0");
    CHECK(same444 == 2, "JPEG settings: NO_FANCY is inert for 4:4:4 and greyscale");
    if (seen)
        printf("codec JPEG settings: MMX routines per setting 0..3 (%u checked): 4:2:0 %03x %03x %03x %03x;"
               " 4:2:2 %03x %03x %03x %03x; 4:4:4 %03x %03x; grey %03x %03x\n", seen,
               rout[0][0], rout[0][1], rout[0][2], rout[0][3], rout[4][0], rout[4][1], rout[4][2],
               rout[4][3], rout[6][0], rout[6][1], rout[7][0], rout[7][1]);
    jsimd = save;
    jopts = 0;
}

/* 4.7 over every 15-bit colour (random low bits), and PAL8 tables against
 * the brute-force rule with random palettes holding duplicates. */
static void test_conversion(void)
{
    static sw_u8 rgb[32768 * 3], out[32768 * 3 + 4], pal[256 * 3];
    static const unsigned ns[4] = { 1, 2, 16, 256 };
    sw_testalloc ta;
    sw_allocator base;
    sw_mem m;
    sw_ws ws;
    sw_image_info in;
    sw_conv cv;
    sw_u32 k, seed = 1;
    unsigned f, i, bad = 0;
    for (k = 0; k < 32768; k++) {
        seed = seed * 1103515245UL + 12345UL;
        rgb[3 * k] = (sw_u8)(((k >> 10) << 3) | ((seed >> 16) & 7));
        rgb[3 * k + 1] = (sw_u8)((((k >> 5) & 31) << 3) | ((seed >> 19) & 7));
        rgb[3 * k + 2] = (sw_u8)(((k & 31) << 3) | ((seed >> 22) & 7));
    }
    sw_testalloc_init(&ta, &base);
    sw_mem_init(&m, &base, 0, 1, 0);
    sw_ws_init(&ws, &m);
    memset(&in, 0, sizeof(in));
    in.width = 32768U;
    in.height = 1;
    for (f = 0; f < 3; f++) {
        static const unsigned fm[3] = { SW_PF_RGB555, SW_PF_RGB565, SW_PF_RGB888 };
        in.format = (sw_u8)fm[f];
        in.stride = sw_image_data_size(in.width, 1, in.format).lo;
        sw_conv_open(&cv, &ws, &in, 0, 0, 0);
        sw_conv_row(&cv, rgb, out);
        for (k = 0; k < 32768 && !bad; k++) {
            unsigned r = rgb[3 * k], g = rgb[3 * k + 1], b = rgb[3 * k + 2];
            unsigned v = fm[f] == SW_PF_RGB555 ? ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)
                       : ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
            if (fm[f] == SW_PF_RGB888)
                bad = out[3 * k] != b || out[3 * k + 1] != g || out[3 * k + 2] != r;
            else
                bad = out[2 * k] != (v & 0xFF) || out[2 * k + 1] != (v >> 8);
        }
        sw_conv_close(&cv, &ws);
    }
    CHECK(!bad, "4.7 RGB555, RGB565, RGB888 over every 15-bit colour");
    in.format = SW_PF_PAL8;
    in.stride = 32768;
    for (i = 0; i < 4; i++) {
        make_palette(pal, ns[i], 1000 + i);
        CHECK(sw_conv_open(&cv, &ws, &in, pal, (sw_u16)ns[i], 0), "PAL8 table");
        sw_conv_row(&cv, rgb, out);
        sw_conv_row(&cv, rgb, out + 0);       /* the second pass reads the table */
        for (k = 0; k < 32768 && !bad; k++)
            bad = out[k] != pal8_brute(pal, ns[i], rgb[3 * k], rgb[3 * k + 1], rgb[3 * k + 2]);
        sw_conv_close(&cv, &ws);
    }
    CHECK(!bad, "4.7 PAL8: nearest entry, lowest index on a tie, every 15-bit colour");
    CHECK(m.live == 0 && ta.live == 0 && ta.errors == 0, "conversion: workspace back to 0");
    /* D2: precomputed stand-in LUT equivalence, identity check and all sw_pal8_map modes */
    {
        sw_pal8_map pm;
        sw_u8 mod[768];
        int modes[4];
        modes[0] = SW_PAL8_MAP_AUTO;
        modes[1] = SW_PAL8_MAP_LAZY;
        modes[2] = SW_PAL8_MAP_COMPLETE;
        modes[3] = SW_PAL8_MAP_COMPLETE_FORCE;
        /* stand-in identity verification: exact 768-byte match only */
        CHECK(sw_pal8_is_standin(sw_pal8_standin_rgb, 256), "D2: stand-in palette recognized");
        CHECK(!sw_pal8_is_standin(sw_pal8_standin_rgb, 255), "D2: count != 256 rejected");
        CHECK(!sw_pal8_is_standin(0, 256), "D2: NULL palette rejected");
        memcpy(mod, sw_pal8_standin_rgb, 768);
        mod[3 * 8] ^= 1;        /* modified low static entry (machine-specific static) */
        CHECK(!sw_pal8_is_standin(mod, 256), "D2: modified low static rejected");
        memcpy(mod, sw_pal8_standin_rgb, 768);
        mod[3 * 250 + 2] ^= 1;  /* modified high static entry */
        CHECK(!sw_pal8_is_standin(mod, 256), "D2: modified high static rejected");
        /* all 32 768 entries of precomputed stand-in LUT match brute-force rule */
        bad = 0;
        for (k = 0; k < 32768 && !bad; k++)
            bad = sw_pal8_standin_lut[k]
                  != pal8_brute(sw_pal8_standin_rgb, 256, rgb[3 * k], rgb[3 * k + 1], rgb[3 * k + 2]);
        CHECK(!bad, "D2: stand-in precomputed LUT exact over all 32 768 keys");
        /* all 4 modes on stand-in palette: static uses 0 heap, lazy 36 KiB, complete 32 KiB */
        for (i = 0; i < 4; i++) {
            sw_pal8_map_init(&pm);
            CHECK(sw_pal8_map_prepare(&pm, &base, sw_pal8_standin_rgb, 256, modes[i]),
                  "D2: prepare stand-in");
            if (modes[i] == SW_PAL8_MAP_AUTO || modes[i] == SW_PAL8_MAP_COMPLETE)
                CHECK(pm.kind == SW_PAL8_KIND_STATIC && pm.owned == 0 && ta.live == 0,
                      "D2: stand-in selects static LUT (0 heap)");
            else if (modes[i] == SW_PAL8_MAP_LAZY)
                CHECK(pm.kind == SW_PAL8_KIND_LAZY && pm.owned_bytes == SW_PAL8_MAP_BYTES_LAZY
                      && ta.live == SW_PAL8_MAP_BYTES_LAZY, "D2: lazy allocates 36 KiB");
            else
                CHECK(pm.kind == SW_PAL8_KIND_COMPLETE
                      && pm.owned_bytes == SW_PAL8_MAP_BYTES_COMPLETE
                      && ta.live == SW_PAL8_MAP_BYTES_COMPLETE, "D2: complete allocates 32 KiB");
            CHECK(sw_conv_open(&cv, &ws, &in, sw_pal8_standin_rgb, 256, &pm), "D2: open with map");
            CHECK(m.live == 0, "D2: no duplicate workspace table when map is provided");
            sw_conv_row(&cv, rgb, out);
            sw_conv_row(&cv, rgb, out);
            for (k = 0; k < 32768 && !bad; k++)
                bad = out[k] != sw_pal8_standin_lut[k];
            sw_conv_close(&cv, &ws);
            sw_pal8_map_free(&pm, &base);
            CHECK(ta.live == 0, "D2: map freed cleanly");
        }
        CHECK(!bad, "D2: all modes byte-identical on stand-in palette");
        /* modified stand-in (machine-specific static): AUTO uses eager 32 KiB COMPLETE,
           explicit LAZY uses 36 KiB lazy; both match brute-force across all 32 768 keys */
        sw_pal8_map_init(&pm);
        CHECK(sw_pal8_map_prepare(&pm, &base, mod, 256, SW_PAL8_MAP_AUTO), "D2: mod AUTO");
        CHECK(pm.kind == SW_PAL8_KIND_COMPLETE && pm.owned_bytes == SW_PAL8_MAP_BYTES_COMPLETE
              && ta.live == SW_PAL8_MAP_BYTES_COMPLETE,
              "D2: modified stand-in AUTO builds 32 KiB complete LUT");
        CHECK(sw_pal8_map_prepare(&pm, &base, mod, 256, SW_PAL8_MAP_AUTO)
              && ta.live == SW_PAL8_MAP_BYTES_COMPLETE,
              "D2: repeated prepare is idempotent with no extra allocation");
        CHECK(sw_conv_open(&cv, &ws, &in, mod, 256, &pm), "D2: open mod AUTO complete");
        sw_conv_row(&cv, rgb, out);
        bad = 0;
        for (k = 0; k < 32768 && !bad; k++)
            bad = out[k] != pal8_brute(mod, 256, rgb[3 * k], rgb[3 * k + 1], rgb[3 * k + 2]);
        sw_conv_close(&cv, &ws);
        sw_pal8_map_free(&pm, &base);
        CHECK(!bad && ta.live == 0, "D2: modified stand-in AUTO exact and freed");
        /* explicit SW_PAL8_MAP_LAZY remains lazy (36 KiB) and exact */
        sw_pal8_map_init(&pm);
        CHECK(sw_pal8_map_prepare(&pm, &base, mod, 256, SW_PAL8_MAP_LAZY), "D2: mod LAZY");
        CHECK(pm.kind == SW_PAL8_KIND_LAZY && pm.owned_bytes == SW_PAL8_MAP_BYTES_LAZY
              && ta.live == SW_PAL8_MAP_BYTES_LAZY, "D2: explicit LAZY allocates 36 KiB");
        CHECK(sw_conv_open(&cv, &ws, &in, mod, 256, &pm), "D2: open mod lazy");
        sw_conv_row(&cv, rgb, out);
        for (k = 0; k < 32768 && !bad; k++)
            bad = out[k] != pal8_brute(mod, 256, rgb[3 * k], rgb[3 * k + 1], rgb[3 * k + 2]);
        sw_conv_close(&cv, &ws);
        sw_pal8_map_free(&pm, &base);
        CHECK(!bad && ta.live == 0, "D2: modified stand-in lazy exact and freed");
        /* D5.4: exhaustive 32 768-key oracle verification of sw_pal8_inverse_fill on
           representative and adversarial palettes (Win98 halftone, random, duplicates/ties,
           skewed, degenerate all-identical, extreme RGB corners, 1/2/16/256 entries) */
        {
            static const sw_u8 win98_ht[768] = {
                  0,   0,   0, 128,   0,   0,   0, 128,   0, 128, 128,   0,
                  0,   0, 128, 128,   0, 128,   0, 128, 128, 192, 192, 192,
                192, 220, 192, 166, 202, 240,   4,   4,   4,   8,   8,   8,
                 12,  12,  12,  17,  17,  17,  22,  22,  22,  28,  28,  28,
                 34,  34,  34,  41,  41,  41,  85,  85,  85,  77,  77,  77,
                 66,  66,  66,  57,  57,  57, 255, 124, 128, 255,  80,  80,
                214,   0, 147, 204, 236, 255, 239, 214, 198, 231, 231, 214,
                173, 169, 144,  51,   0,   0, 102,   0,   0, 153,   0,   0,
                204,   0,   0,   0,  51,   0,  51,  51,   0, 102,  51,   0,
                153,  51,   0, 204,  51,   0, 255,  51,   0,   0, 102,   0,
                 51, 102,   0, 102, 102,   0, 153, 102,   0, 204, 102,   0,
                255, 102,   0,   0, 153,   0,  51, 153,   0, 102, 153,   0,
                153, 153,   0, 204, 153,   0, 255, 153,   0,   0, 204,   0,
                 51, 204,   0, 102, 204,   0, 153, 204,   0, 204, 204,   0,
                255, 204,   0, 102, 255,   0, 153, 255,   0, 204, 255,   0,
                  0,   0,  51,  51,   0,  51, 102,   0,  51, 153,   0,  51,
                204,   0,  51, 255,   0,  51,   0,  51,  51,  51,  51,  51,
                102,  51,  51, 153,  51,  51, 204,  51,  51, 255,  51,  51,
                  0, 102,  51,  51, 102,  51, 102, 102,  51, 153, 102,  51,
                204, 102,  51, 255, 102,  51,   0, 153,  51,  51, 153,  51,
                102, 153,  51, 153, 153,  51, 204, 153,  51, 255, 153,  51,
                  0, 204,  51,  51, 204,  51, 102, 204,  51, 153, 204,  51,
                204, 204,  51, 255, 204,  51,  51, 255,  51, 102, 255,  51,
                153, 255,  51, 204, 255,  51, 255, 255,  51,   0,   0, 102,
                 51,   0, 102, 102,   0, 102, 153,   0, 102, 204,   0, 102,
                255,   0, 102,   0,  51, 102,  51,  51, 102, 102,  51, 102,
                153,  51, 102, 204,  51, 102, 255,  51, 102,   0, 102, 102,
                 51, 102, 102, 102, 102, 102, 153, 102, 102, 204, 102, 102,
                  0, 153, 102,  51, 153, 102, 102, 153, 102, 153, 153, 102,
                204, 153, 102, 255, 153, 102,   0, 204, 102,  51, 204, 102,
                153, 204, 102, 204, 204, 102, 255, 204, 102,   0, 255, 102,
                 51, 255, 102, 153, 255, 102, 204, 255, 102, 255,   0, 204,
                204,   0, 255,   0, 153, 153, 153,  51, 153, 153,   0, 153,
                204,   0, 153,   0,   0, 153,  51,  51, 153, 102,   0, 153,
                204,  51, 153, 255,   0, 153,   0, 102, 153,  51, 102, 153,
                102,  51, 153, 153, 102, 153, 204, 102, 153, 255,  51, 153,
                 51, 153, 153, 102, 153, 153, 153, 153, 153, 204, 153, 153,
                255, 153, 153,   0, 204, 153,  51, 204, 153, 102, 204, 102,
                153, 204, 153, 204, 204, 153, 255, 204, 153,   0, 255, 153,
                 51, 255, 153, 102, 204, 153, 153, 255, 153, 204, 255, 153,
                255, 255, 153,   0,   0, 204,  51,   0, 153, 102,   0, 204,
                153,   0, 204, 204,   0, 204,   0,  51, 153,  51,  51, 204,
                102,  51, 204, 153,  51, 204, 204,  51, 204, 255,  51, 204,
                  0, 102, 204,  51, 102, 204, 102, 102, 153, 153, 102, 204,
                204, 102, 204, 255, 102, 153,   0, 153, 204,  51, 153, 204,
                102, 153, 204, 153, 153, 204, 204, 153, 204, 255, 153, 204,
                  0, 204, 204,  51, 204, 204, 102, 204, 204, 153, 204, 204,
                204, 204, 204, 255, 204, 204,   0, 255, 204,  51, 255, 204,
                102, 255, 153, 153, 255, 204, 204, 255, 204, 255, 255, 204,
                 51,   0, 204, 102,   0, 255, 153,   0, 255,   0,  51, 204,
                 51,  51, 255, 102,  51, 255, 153,  51, 255, 204,  51, 255,
                255,  51, 255,   0, 102, 255,  51, 102, 255, 102, 102, 204,
                153, 102, 255, 204, 102, 255, 255, 102, 204,   0, 153, 255,
                 51, 153, 255, 102, 153, 255, 153, 153, 255, 204, 153, 255,
                255, 153, 255,   0, 204, 255,  51, 204, 255, 102, 204, 255,
                153, 204, 255, 204, 204, 255, 255, 204, 255,  51, 255, 255,
                102, 255, 204, 153, 255, 255, 204, 255, 255, 255, 102, 102,
                102, 255, 102, 255, 255, 102, 102, 102, 255, 255, 102, 255,
                102, 255, 255, 165,   0,  33,  95,  95,  95, 119, 119, 119,
                134, 134, 134, 150, 150, 150, 203, 203, 203, 178, 178, 178,
                215, 215, 215, 221, 221, 221, 227, 227, 227, 234, 234, 234,
                241, 241, 241, 248, 248, 248, 255, 251, 240, 160, 160, 164,
                128, 128, 128, 255,   0,   0,   0, 255,   0, 255, 255,   0,
                  0,   0, 255, 255,   0, 255,   0, 255, 255, 255, 255, 255
            };
            static const sw_u8 extremes[6] = { 0, 0, 0, 255, 255, 255 };
            static const sw_u8 skewed16[48] = {
                  0,   0,   0,  10,  12,  14,  10,  12,  14, 255, 255, 255,
                200, 180, 160, 204, 184, 164, 196, 176, 156, 128, 128, 128,
                120, 128, 128, 128, 120, 128, 128, 128, 120,  64,  32,  16,
                 32,  64,  16,  16,  32,  64, 250,  10,  10,  10, 250,  10
            };
            static sw_u8 testpal[768], lut_got[32768];
            unsigned p_idx, mismatches = 0;
            for (p_idx = 0; p_idx < 7; p_idx++) {
                const sw_u8 *pp = 0;
                sw_u16 pn = 256;
                if (p_idx == 0) {
                    pp = win98_ht;
                    pn = 256;
                } else if (p_idx == 1) {
                    make_palette(testpal, 256, 5401UL);
                    pp = testpal;
                    pn = 256;
                } else if (p_idx == 2) {
                    /* deliberate duplicate entries + symmetric ties around e(15)=123, e(16)=132 */
                    unsigned j;
                    memcpy(testpal, win98_ht, 768);
                    for (j = 0; j < 56; j++) {
                        testpal[3 * (200 + j)] = testpal[3 * j];
                        testpal[3 * (200 + j) + 1] = testpal[3 * j + 1];
                        testpal[3 * (200 + j) + 2] = testpal[3 * j + 2];
                    }
                    testpal[3 * 10] = 120; testpal[3 * 10 + 1] = 120; testpal[3 * 10 + 2] = 120;
                    testpal[3 * 11] = 135; testpal[3 * 11 + 1] = 120; testpal[3 * 11 + 2] = 120;
                    testpal[3 * 12] = 120; testpal[3 * 12 + 1] = 135; testpal[3 * 12 + 2] = 120;
                    testpal[3 * 250] = 120; testpal[3 * 250 + 1] = 120; testpal[3 * 250 + 2] = 120;
                    testpal[3 * 251] = 135; testpal[3 * 251 + 1] = 120; testpal[3 * 251 + 2] = 120;
                    pp = testpal;
                    pn = 256;
                } else if (p_idx == 3) {
                    pp = skewed16;
                    pn = 16;
                } else if (p_idx == 4) {
                    /* degenerate: 256 identical entries */
                    unsigned j;
                    for (j = 0; j < 256; j++) {
                        testpal[3 * j] = 128;
                        testpal[3 * j + 1] = 64;
                        testpal[3 * j + 2] = 192;
                    }
                    pp = testpal;
                    pn = 256;
                } else if (p_idx == 5) {
                    /* extreme RGB corners (2 entries) */
                    pp = extremes;
                    pn = 2;
                } else {
                    /* single entry */
                    make_palette(testpal, 1, 99UL);
                    pp = testpal;
                    pn = 1;
                }
                sw_pal8_inverse_fill(lut_got, pp, pn);
                for (k = 0; k < 32768; k++) {
                    sw_u8 want = (sw_u8)pal8_brute(pp, pn, rgb[3 * k], rgb[3 * k + 1], rgb[3 * k + 2]);
                    if (lut_got[k] != want || sw_pal8_nearest(pp, pn, k) != want)
                        mismatches++;
                }
            }
            CHECK(mismatches == 0,
                  "D5.4: sw_pal8_inverse_fill matches reference across all 32 768 x 7 palettes");
        }
        /* allocation failure leaves map uninitialized and leaks nothing (AUTO and LAZY) */
        ta.fail_at = ta.attempts + 1;
        sw_pal8_map_init(&pm);
        CHECK(!sw_pal8_map_prepare(&pm, &base, mod, 256, SW_PAL8_MAP_AUTO), "D2: AUTO alloc fail");
        CHECK(pm.kind == SW_PAL8_KIND_NONE && pm.lut == 0 && ta.live == 0, "D2: clean on AUTO fail");
        ta.fail_at = ta.attempts + 1;
        CHECK(!sw_pal8_map_prepare(&pm, &base, mod, 256, SW_PAL8_MAP_LAZY), "D2: lazy alloc fail");
        CHECK(pm.kind == SW_PAL8_KIND_NONE && pm.lut == 0 && ta.live == 0, "D2: clean on lazy fail");
        ta.fail_at = ta.attempts + 1;
        CHECK(!sw_pal8_map_prepare(&pm, &base, mod, 256, SW_PAL8_MAP_COMPLETE),
              "D2: complete alloc fail");
        CHECK(pm.kind == SW_PAL8_KIND_NONE && pm.lut == 0 && ta.live == 0,
              "D2: clean on complete fail");
        ta.fail_at = 0;
        CHECK(sw_pal8_map_prepare(&pm, &base, mod, 256, SW_PAL8_MAP_AUTO)
              && pm.kind == SW_PAL8_KIND_COMPLETE, "D5.4: retry after alloc failure succeeds");
        sw_pal8_map_free(&pm, &base);
        CHECK(ta.live == 0, "D5.4: retry map freed cleanly");
        CHECK(ta.errors == 0, "D2: zero allocator errors");
    }
}

/* SHA-256 of the test tools (D-133, I4): FIPS 180-2 appendix B examples
 * (also in NIST's SHA examples), block-boundary lengths, and incremental
 * hashing in irregular pieces. */
static void hex32(const sw_u8 *d, char *out)
{
    static const char hx[] = "0123456789abcdef";
    int i;
    for (i = 0; i < 32; i++) {
        out[2 * i] = hx[d[i] >> 4];
        out[2 * i + 1] = hx[d[i] & 15];
    }
    out[64] = 0;
}

static void test_sha256(void)
{
    static const char *const msg[3] = {
        "", "abc", "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"
    };
    static const char *const want[3] = {
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"
    };
    static sw_u8 buf[4096];
    char hex[65];
    sw_u8 d[32];
    sha256_ctx c;
    unsigned i;
    unsigned long k;
    for (i = 0; i < 3; i++) {
        sha256_hex((const sw_u8 *)msg[i], (sw_u32)strlen(msg[i]), hex);
        CHECK(strcmp(hex, want[i]) == 0, "SHA-256 FIPS example");
    }
    memset(buf, 'a', 1000);
    sha256_init(&c);
    for (k = 0; k < 1000; k++)
        sha256_update(&c, buf, 1000);
    sha256_final(&c, d);
    hex32(d, hex);
    CHECK(strcmp(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0") == 0,
          "SHA-256 of one million 'a'");
    for (i = 0; i < sha_ncases; i++) {
        unsigned long n = sha_cases[i].length, at = 0, step = 1;
        for (k = 0; k < n; k++)
            buf[k] = (sw_u8)((31 * k + 7) & 0xFF);
        sha256_hex(buf, (sw_u32)n, hex);
        CHECK(strcmp(hex, sha_cases[i].hex) == 0, "SHA-256 block-boundary length");
        sha256_init(&c);            /* pieces of 1, 2, 3 ... bytes */
        while (at < n) {
            unsigned long m = n - at < step ? n - at : step;
            sha256_update(&c, buf + at, (sw_u32)m);
            at += m;
            step = step % 70 + 1;
        }
        sha256_final(&c, d);
        hex32(d, hex);
        CHECK(strcmp(hex, sha_cases[i].hex) == 0, "SHA-256 incremental");
    }
}

static sw_u32 fake_clock_tick(void *user)
{
    sw_u32 *t = (sw_u32 *)user;
    *t += 10;
    return *t;
}

/* D5.3 diagnostic instrumentation: PAL8 miss count and optional phase clock. */
static void test_decode_phase_inst(void)
{
    const jpeg_case *c = jfind("j420_q50_64x48");
    sw_u8 pal[256 * 3];
    sw_pal8_map map;
    sw_testalloc ta;
    sw_allocator base;
    sw_mem w;
    sw_image_info in;
    codec_case cc;
    dest d;
    reader rr;
    sw_decode_req q;
    sw_decode_result r1, r2;
    sw_u32 clk = 100;
    CHECK(c != 0, "phase inst: fixture exists");
    if (!c)
        return;
    make_palette(pal, 256, 42);
    sw_testalloc_init(&ta, &base);
    sw_mem_init(&w, &base, 0, 1, 0);
    sw_pal8_map_init(&map);
    CHECK(sw_pal8_map_prepare(&map, &base, pal, 256, SW_PAL8_MAP_LAZY), "phase inst: lazy map");
    memset(&cc, 0, sizeof(cc));
    cc.width = c->width;
    cc.height = c->height;
    cc.format = SW_PF_PAL8;
    cc.size = c->size;
    info_of(&cc, &in, SW_CODEC_JPEG);
    CHECK(dest_open(&d, in.stride, in.height, 1), "phase inst: dest");
    rr.p = c->data;
    rr.n = (sw_u32)c->size;
    rr.mode = RD_WHOLE;
    rr.seed = 1;
    memset(&q, 0, sizeof(q));
    q.info = &in;
    q.read = rd;
    q.read_user = &rr;
    q.row = row;
    q.row_user = &d;
    q.ws = &w;
    q.palette = pal;
    q.palette_n = 256;
    q.pal8_map = &map;
    CHECK(sw_image_decode(&q, &r1) == SW_DEC_OK, "phase inst: cold decode");
    CHECK(r1.pal8_new > 0 && r1.clock_calls == 0 && r1.t_setup == 0 && r1.t_scan == 0 && r1.t_conv == 0,
          "phase inst: cold pal8_new > 0 and no clock calls when clock is NULL");
    q.clock = fake_clock_tick;
    q.clock_user = &clk;
    CHECK(sw_image_decode(&q, &r2) == SW_DEC_OK, "phase inst: warm decode with clock");
    CHECK(r2.pal8_new == 0 && r2.clock_calls == (sw_u32)in.height * 2 + 3
          && r2.t_setup > 0 && r2.t_scan > 0 && r2.t_conv > 0,
          "phase inst: warm pal8_new == 0 and phase ticks populated");
    free(d.buf);
    sw_pal8_map_free(&map, &base);
    CHECK(w.live == 0 && ta.live == 0, "phase inst: clean memory");
}

void test_codec(codec_check_fn check)
{
    unsigned long points = 0;
    sw_u32 wpeak = 0;
    chk = check;
    test_sha256();
    test_requests();
    test_deflate_cases();
    test_pal8_index();
    test_deflate_memory(&points, &wpeak);
    test_repetition();
    {
        unsigned emax;
        unsigned long jpoints = 0;
        sw_u32 jpeak;
        test_conversion();
        test_jsimd();
        test_jpeg_opts();
        test_decode_phase_inst();
        test_jpeg_cases(&emax, &jpeak);
        test_jpeg_colour_rules();
        test_jpeg_memory(&jpoints);
        test_jpeg_repetition();
        test_jpeg_precision();
        printf("codec JPEG: %u fixtures x 3 readings, 4 session formats; E_max %u; "
               "%lu injected failures; workspace peak %lu bytes\n", jpeg_ncases, emax, jpoints,
               (unsigned long)jpeak);
#ifdef SW_JPEG_MMX
        /* the scalar path of the same build, against the same reference hashes */
        jsimd = SW_SIMD_OFF;
        jpoints = 0;
        test_jpeg_cases(&emax, &jpeak);
        test_jpeg_colour_rules();
        test_jpeg_memory(&jpoints);
        test_jpeg_repetition();
        test_jpeg_precision();
        jsimd = SW_SIMD_AUTO;
        printf("codec JPEG, SIMD off: the same fixtures, hashes and checks; %lu injected "
               "failures; workspace peak %lu bytes\n", jpoints, (unsigned long)jpeak);
#endif
    }
    printf("codec DEFLATE: %u fixtures x 3 readings x 2 row orders; %lu injected failures; "
           "workspace peak %lu bytes\n", codec_ncases, points, (unsigned long)wpeak);
}
