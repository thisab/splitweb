/* Codec adapter tests (C2d, D-133): decoding, fragmentation, failures,
 * workspace accounting, allocation failure, cleanup and repetition. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "splitweb.h"
#include "testalloc.h"
#include "codec_data.h"
#include "sha256.h"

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
static int clean(const run *r)
{
    return r->w.live == 0 && r->w.blocks == 0 && r->ta.live == 0 && r->ta.errors == 0;
}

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
    printf("codec DEFLATE: %u fixtures x 3 readings x 2 row orders; %lu injected failures; "
           "workspace peak %lu bytes\n", codec_ncases, points, (unsigned long)wpeak);
}
