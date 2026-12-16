/* libsplitweb milestone 2.5a tests. Self-contained (the vectors are
 * embedded), so the same program runs on the development host, under
 * qemu-user and on Windows 98. Exit status 0 when every test passes.
 *
 * Usage: sw_test [-q] [-o OUTFILE] [-e ERRFILE]
 *   -q          print only failures and the summary
 *   -o, -e      write standard output or standard error to a file (the
 *               Windows 98 command interpreter cannot redirect stderr) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "splitweb.h"
#include "describe.h"
#include "testalloc.h"
#include "vectors.h"
#include "codec_data.h"
#include "test_store.h"

static int quiet = 0;
static unsigned long passed = 0, failed = 0;

#define CHECK(cond, what) check((cond) ? 1 : 0, (what), __LINE__)

static void check(int ok, const char *what, int line)
{
    if (ok) {
        passed++;
        return;
    }
    failed++;
    printf("FAIL line %d: %s\n", line, what);
}

/* First differing line of two descriptions, for failure reports. */
static void show_diff(const char *name, const char *want, const char *got)
{
    int line = 1;
    const char *a = want, *b = got;
    while (*a && *b && *a == *b) {
        if (*a == '\n')
            line++;
        a++;
        b++;
    }
    while (a > want && a[-1] != '\n')
        a--;
    while (b > got && b[-1] != '\n')
        b--;
    printf("  %s: first difference at line %d\n  want: %.120s\n  got:  %.120s\n",
           name, line, a, b);
}

/* 0: the decoder alone (2.5a); 1: a session (2.5b). */
static int session_mode = 0;
static unsigned char meta_fonts[512];

/* Nonzero: the session sink's read() returns at most this many bytes per call,
 * so the structural walkers resume across spans (test_images). */
static sw_u32 read_span = 0;
static const sw_u8 *(*span_inner)(void *user, void *image, const sw_image_info *info,
                                  sw_u32 offset, sw_u32 *n);

static const sw_u8 *span_read(void *user, void *image, const sw_image_info *info,
                              sw_u32 offset, sw_u32 *n)
{
    const sw_u8 *p = span_inner(user, image, info, offset, n);
    if (p && *n > read_span)
        *n = read_span;
    return p;
}

/* Describes data with v's metadata, the given allocator and plan. */
static char *run(const sw_vector *v, const unsigned char *data, unsigned long n,
                 const sw_allocator *a, const sw_feed_plan *plan, int *st)
{
    if (session_mode) {
        sw_session_params sp;
        sw_meta_session(v->meta, &sp, meta_fonts, sizeof(meta_fonts));
        if (read_span) {
            span_inner = sp.sink.read;
            sp.sink.read = span_read;
        }
        return sw_describe_session(data, n, &sp, a, plan, st, 0);
    } else {
        sw_params p;
        sw_meta_parse(v->meta, &p);
        return sw_describe(data, n, &p, a, plan, st);
    }
}

static char *describe(const sw_vector *v, const unsigned char *data, unsigned long n,
                      int mode, unsigned long seed, sw_testalloc *ta, int *st)
{
    sw_allocator a;
    sw_testalloc local;
    sw_feed_plan plan;
    if (!ta)
        ta = &local;
    sw_testalloc_init(ta, &a);
    plan.mode = mode;
    plan.seed = seed;
    plan.max_chunk = 1 + (unsigned)(seed % 37);
    return run(v, data, n, &a, &plan, st);
}

/* ------------------------------------------------------------ unit tests */

static void test_units(void)
{
    static const unsigned char minb[4] = { 0, 0, 0, 0x80 };
    static const unsigned char maxb[4] = { 0xFF, 0xFF, 0xFF, 0x7F };
    static const unsigned char m1[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
    sw_u32 r = 0;
    sw_i32 ri = 0;
    sw_wide w;
    const sw_i32 imax = (sw_i32)0x7FFFFFFFL, imin = -imax - 1;
    sw_u32 count, bad;

    CHECK(sw_get_i32(minb) == imin, "get_i32 minimum");
    CHECK(sw_get_i32(maxb) == imax, "get_i32 maximum");
    CHECK(sw_get_i32(m1) == -1, "get_i32 -1");
    CHECK(sw_get_u32(m1) == 0xFFFFFFFFUL, "get_u32 all ones");
    CHECK(!sw_add_u32(0xFFFFFFFFUL, 1, &r), "add_u32 overflow");
    CHECK(sw_add_u32(0xFFFFFFFEUL, 1, &r) && r == 0xFFFFFFFFUL, "add_u32 limit");
    CHECK(!sw_mul_u32(0x10000UL, 0x10000UL, &r), "mul_u32 overflow");
    CHECK(sw_mul_u32(0xFFFFUL, 0x10001UL, &r) && r == 0xFFFFFFFFUL, "mul_u32 limit");
    CHECK(!sw_add_i32(imax, 1, &ri), "add_i32 positive overflow");
    CHECK(!sw_add_i32(imin, -1, &ri), "add_i32 negative overflow");
    CHECK(sw_add_i32(imin, imax, &ri) && ri == -1, "add_i32 limits");
    CHECK(sw_fx_round(0) == 0 && sw_fx_round(31) == 0 && sw_fx_round(32) == 1, "fx_round small");
    CHECK(sw_fx_round(-1) == 0 && sw_fx_round(-32) == 0 && sw_fx_round(-33) == -1,
          "fx_round negative halves");
    CHECK(sw_fx_round(-64) == -1 && sw_fx_round(-96) == -1 && sw_fx_round(-97) == -2,
          "fx_round negative");
    CHECK(sw_fx_round(imax) == 33554432L && sw_fx_round(imin) == -33554432L, "fx_round limits");
    w = sw_wide_mul(0xFFFFFFFFUL, 0xFFFFFFFFUL);
    CHECK(w.hi == 0xFFFFFFFEUL && w.lo == 1, "wide_mul maximum");
    w = sw_wide_add(sw_wide_from(0xFFFFFFFFUL), 1);
    CHECK(w.hi == 1 && w.lo == 0, "wide_add carry");
    w = sw_image_data_size(65535U, 65535U, SW_PF_RGB888);
    CHECK(w.hi == 2 && w.lo == 0xFFFD0000UL, "image size beyond 32 bits");
    w = sw_image_data_size(3, 2, SW_PF_PAL8);
    CHECK(w.hi == 0 && w.lo == 8, "image size PAL8 padding");
    CHECK(!sw_utf8_count((const sw_u8 *)"\xC0\x80", 2, &count, &bad) && bad == 0, "utf8 overlong");
    CHECK(!sw_utf8_count((const sw_u8 *)"\xED\xA0\x80", 3, &count, &bad), "utf8 surrogate");
    CHECK(!sw_utf8_count((const sw_u8 *)"\xF4\x90\x80\x80", 4, &count, &bad), "utf8 above U+10FFFF");
    CHECK(!sw_utf8_count((const sw_u8 *)"a\xE2\x82", 3, &count, &bad) && bad == 1, "utf8 truncated");
    CHECK(sw_utf8_count((const sw_u8 *)"\xF0\x9F\x98\x80\xEF\xBF\xBF", 7, &count, &bad)
          && count == 2, "utf8 valid");
}

/* ------------------------------------------------------------ conformance */

static int is_s2c(const sw_vector *v)
{
    sw_params p;
    return sw_meta_parse(v->meta, &p);
}

static void test_conformance(int *applicable, int *not_applicable)
{
    int i, removed;
    for (i = 0; i < sw_vector_count; i++) {
        const sw_vector *v = &sw_vectors[i];
        char *want, *got;
        int st;
        if (!is_s2c(v)) {
            (*not_applicable)++;
            continue;
        }
        (*applicable)++;
        want = sw_filter_deferred(v->txt, &removed);
        got = describe(v, v->bin, v->bin_len, SW_FEED_WHOLE, 0, 0, &st);
        CHECK(want && got, "conformance: description produced");
        if (want && got) {
            int same = strcmp(want, got) == 0;
            CHECK(same, v->name);
            if (!same)
                show_diff(v->name, want, got);
            else if (!quiet)
                printf("  conformance %-28s ok (%d deferred line%s)\n", v->name, removed,
                       removed == 1 ? "" : "s");
        }
        free(want);
        free(got);
    }
}

/* Session conformance: the complete expected descriptions, nothing deferred. */
static void test_session_conformance(void)
{
    int i, st;
    for (i = 0; i < sw_vector_count; i++) {
        const sw_vector *v = &sw_vectors[i];
        char *got;
        sw_testalloc ta;
        if (!is_s2c(v))
            continue;
        session_mode = 1;
        got = describe(v, v->bin, v->bin_len, SW_FEED_WHOLE, 0, &ta, &st);
        session_mode = 0;
        CHECK(got != 0, "session conformance: description produced");
        if (got) {
            int same = strcmp(v->txt, got) == 0;
            CHECK(same, v->name);
            if (!same)
                show_diff(v->name, v->txt, got);
            else if (!quiet)
                printf("  session conformance %-28s ok\n", v->name);
        }
        CHECK(ta.live == 0 && ta.errors == 0, "session conformance: no leak");
        free(got);
    }
}

/* Every feeding pattern must give the description of a whole-buffer feed. */
static void test_fragmentation(int chunkings)
{
    int i, k, st;
    for (i = 0; i < sw_vector_count; i++) {
        const sw_vector *v = &sw_vectors[i];
        char *ref, *got;
        sw_testalloc ta;
        if (!is_s2c(v))
            continue;
        ref = describe(v, v->bin, v->bin_len, SW_FEED_WHOLE, 0, 0, &st);
        got = describe(v, v->bin, v->bin_len, SW_FEED_BYTES, 0, &ta, &st);
        CHECK(ref && got && strcmp(ref, got) == 0, "byte-at-a-time equals whole");
        CHECK(ta.live == 0 && ta.errors == 0, "byte-at-a-time: no leak");
        free(got);
        for (k = 0; k < chunkings; k++) {
            got = describe(v, v->bin, v->bin_len, SW_FEED_RANDOM, (unsigned long)k + 1, &ta, &st);
            if (!(ref && got && strcmp(ref, got) == 0)) {
                CHECK(0, "random chunking equals whole");
                printf("  %s seed %d\n", v->name, k + 1);
                if (ref && got)
                    show_diff(v->name, ref, got);
                free(got);
                break;
            }
            CHECK(ta.live == 0 && ta.errors == 0, "random chunking: no leak");
            free(got);
        }
        free(ref);
    }
}

/* Every prefix of every vector: a truncated stream. */
static void test_truncation(void)
{
    int i, st;
    unsigned long n;
    for (i = 0; i < sw_vector_count; i++) {
        const sw_vector *v = &sw_vectors[i];
        if (!is_s2c(v))
            continue;
        for (n = 0; n <= v->bin_len; n++) {
            sw_testalloc ta;
            char *a = describe(v, v->bin, n, SW_FEED_WHOLE, 0, &ta, &st);
            char *b = describe(v, v->bin, n, SW_FEED_BYTES, 0, &ta, &st);
            CHECK(a && b && strcmp(a, b) == 0, "truncated: byte feed equals whole");
            CHECK(ta.live == 0 && ta.errors == 0, "truncated: no leak");
            free(a);
            free(b);
        }
    }
}

/* Allocation failure at every allocation point; byte-at-a-time feeding
 * forces the frame buffer to be used. */
static void test_alloc_failure(unsigned long *points)
{
    int i, st;
    unsigned long k, attempts;
    for (i = 0; i < sw_vector_count; i++) {
        const sw_vector *v = &sw_vectors[i];
        sw_testalloc ta;
        char *out;
        if (!is_s2c(v))
            continue;
        out = describe(v, v->bin, v->bin_len, SW_FEED_BYTES, 0, &ta, &st);
        attempts = ta.attempts;
        free(out);
        for (k = 1; k <= attempts; k++) {
            sw_allocator a;
            sw_feed_plan plan;
            sw_testalloc_init(&ta, &a);
            ta.fail_at = k;
            plan.mode = SW_FEED_BYTES;
            plan.seed = 0;
            plan.max_chunk = 1;
            out = run(v, v->bin, v->bin_len, &a, &plan, &st);
            if (session_mode && st == SW_E_NOMEM) {
                /* the session's image table: refused at init */
                CHECK(out == 0 && ta.live == 0, "alloc failure at init: refused, no leak");
                (*points)++;
                continue;
            }
            CHECK(out != 0, "alloc failure: description produced");
            if (out && !(strstr(out, "out of memory") || strstr(out, "OUT_OF_MEMORY"))) {
                CHECK(0, "alloc failure: reported as out of memory");
                printf("  %s: allocation %lu of %lu not reported\n", v->name, k, attempts);
            }
            CHECK(ta.live == 0 && ta.errors == 0, "alloc failure: no leak");
            free(out);
            (*points)++;
        }
    }
    {
        /* failure of the reserve allocation at init */
        sw_decoder d;
        sw_params p;
        sw_allocator a;
        sw_testalloc ta;
        sw_params_default(&p);
        p.reserve = 4096;
        sw_testalloc_init(&ta, &a);
        ta.fail_at = 1;
        CHECK(sw_init(&d, &a, &p) == SW_E_NOMEM, "init: reserve failure reported");
        sw_release(&d);
        CHECK(ta.live == 0, "init: reserve failure, no leak");
        (*points)++;
    }
}

/* The next budget to try: every value up to 16, then steps of a quarter,
 * never stepping over the peak itself. */
static unsigned long next_budget(unsigned long b, unsigned long peak)
{
    unsigned long n = b < 16 ? b + 1 : b + b / 4;
    return b < peak && n > peak ? peak : n;
}

/* Byte budgets from 1 to each vector's peak. */
static void test_budgets(void)
{
    int i, st;
    for (i = 0; i < sw_vector_count; i++) {
        const sw_vector *v = &sw_vectors[i];
        sw_testalloc ta;
        char *ref;
        unsigned long peak, b, at_peak = 0;
        if (!is_s2c(v))
            continue;
        ref = describe(v, v->bin, v->bin_len, SW_FEED_BYTES, 0, &ta, &st);
        peak = ta.peak;
        for (b = 1; b <= peak + 1; b = next_budget(b, peak)) {
            sw_allocator a;
            sw_feed_plan plan;
            char *out;
            sw_testalloc_init(&ta, &a);
            ta.budget = b;
            plan.mode = SW_FEED_BYTES;
            plan.seed = 0;
            plan.max_chunk = 1;
            out = run(v, v->bin, v->bin_len, &a, &plan, &st);
            CHECK(ta.live == 0 && ta.errors == 0, "budget: no leak");
            if (session_mode && st == SW_E_NOMEM) {
                CHECK(out == 0, "budget: init refused");
                continue;
            }
            CHECK(out != 0, "budget: description produced");
            if (b < peak)
                CHECK(out && (strstr(out, "out of memory") || strstr(out, "OUT_OF_MEMORY")),
                      "budget below peak: out of memory reported");
            if (b >= peak) {
                CHECK(out && ref && strcmp(out, ref) == 0, "budget at peak: same result");
                at_peak++;
            }
            free(out);
        }
        CHECK(at_peak > 0, "budget: the peak itself was tried");
        free(ref);
    }
}

/* Strict mode stops exactly when the checker sees a violation. */
typedef struct counts {
    unsigned long violations, fatal;
} counts;

static void count_problem(void *user, const sw_problem *p)
{
    counts *c = (counts *)user;
    if (p->severity == SW_SEV_VIOLATION)
        c->violations++;
    if (p->severity == SW_SEV_FATAL)
        c->fatal++;
}

static int run_decoder(const sw_vector *v, int strict, counts *c, sw_decoder *d, sw_testalloc *ta)
{
    sw_params p;
    sw_allocator a;
    size_t off = 0, used;
    int ev, fatal = 0;
    sw_meta_parse(v->meta, &p);
    p.strict = (sw_u8)strict;
    p.on_problem = count_problem;
    p.problem_user = c;
    memset(c, 0, sizeof(*c));
    sw_testalloc_init(ta, &a);
    if (sw_init(d, &a, &p) != SW_OK)
        return -1;
    do {
        ev = sw_feed(d, v->bin + off, (sw_size)(v->bin_len - off), &used);
        off += used;
        if (ev == SW_EV_FATAL)
            fatal++;
    } while (ev != SW_EV_NEED_INPUT);
    sw_finish(d);
    return fatal;
}

static void test_strict(void)
{
    int i;
    for (i = 0; i < sw_vector_count; i++) {
        const sw_vector *v = &sw_vectors[i];
        sw_decoder d;
        sw_testalloc ta;
        counts loose, strict;
        int f;
        if (!is_s2c(v))
            continue;
        run_decoder(v, 0, &loose, &d, &ta);
        sw_release(&d);
        f = run_decoder(v, 1, &strict, &d, &ta);
        CHECK((f > 0) == (loose.violations + loose.fatal > 0), "strict stops iff checker objects");
        if (f > 0)
            CHECK(d.fatal.client_error != 0 || d.fatal.reason == SW_STOP_PREAMBLE,
                  "strict stop names a CLIENT_ERROR");
        CHECK(strict.violations <= 1 + loose.violations, "strict: no more problems than loose");
        sw_release(&d);
        CHECK(ta.live == 0 && ta.errors == 0, "strict: no leak");
    }
}

/* Synthetic malformed input: every opcode with short and random payloads. */
static void put32(unsigned char *b, unsigned long v)
{
    b[0] = (unsigned char)(v & 0xFF);
    b[1] = (unsigned char)((v >> 8) & 0xFF);
    b[2] = (unsigned char)((v >> 16) & 0xFF);
    b[3] = (unsigned char)((v >> 24) & 0xFF);
}

static void test_malformed(unsigned long *cases)
{
    static const unsigned ops[] = {
        0x0001, 0x0002, 0x0201, 0x0202, 0x0203, 0x0204, 0x0301, 0x0302, 0x0303, 0x0304,
        0x0305, 0x0401, 0x0402, 0x0403, 0x0404, 0x8301, 0x0101, 0x0102, 0x0106, 0x0000,
        0x0500, 0x8500, 0xF00D, 0x7FFF, 0xFFFF
    };
    static const char meta[] = "#! direction=s2c preamble=no max_message=8192 charset=6 features=1,2,3,4";
    sw_vector v;
    unsigned char buf[2 * (6 + 120)];
    unsigned long rng = 12345, len, j;
    unsigned i;
    int st;
    v.name = "synthetic";
    v.meta = meta;
    v.txt = "";
    for (i = 0; i < sizeof(ops) / sizeof(ops[0]); i++) {
        for (len = 0; len <= 120; len++) {
            sw_testalloc ta;
            char *a, *b, *c;
            unsigned long n;
            put32(buf, len);
            buf[4] = (unsigned char)(ops[i] & 0xFF);
            buf[5] = (unsigned char)(ops[i] >> 8);
            for (j = 0; j < len; j++)
                buf[6 + j] = (unsigned char)(sw_test_rand(&rng) & 0xFF);
            /* a second frame after it, to exercise what follows */
            put32(buf + 6 + len, 4);
            buf[10 + len] = 1;
            buf[11 + len] = 0;
            for (j = 0; j < 4; j++)
                buf[12 + len + j] = (unsigned char)j;
            n = 16 + len;
            a = describe(&v, buf, n, SW_FEED_WHOLE, 0, &ta, &st);
            b = describe(&v, buf, n, SW_FEED_BYTES, 0, &ta, &st);
            c = describe(&v, buf, n, SW_FEED_RANDOM, len + 1, &ta, &st);
            CHECK(a && b && c && strcmp(a, b) == 0 && strcmp(a, c) == 0,
                  "malformed: feeding patterns agree");
            CHECK(ta.live == 0 && ta.errors == 0, "malformed: no leak");
            free(a);
            free(b);
            free(c);
            (*cases)++;
        }
    }
    {
        /* length limits: max_message 8192 accepts 8186 payload bytes */
        static unsigned char big[6 + 8187];
        char *out;
        memset(big, 0, sizeof(big));
        put32(big, 8186);
        big[4] = 1;
        out = describe(&v, big, 6 + 8186, SW_FEED_BYTES, 0, 0, &st);
        CHECK(out && strstr(out, "8182 trailing bytes") && !strstr(out, "MESSAGE_TOO_LARGE"),
              "limit: frame of exactly max_message accepted");
        free(out);
        put32(big, 8187);
        out = describe(&v, big, 6 + 8187, SW_FEED_BYTES, 0, 0, &st);
        CHECK(out && strstr(out, "is 8193 bytes, above max_message 8192"),
              "limit: frame one byte above max_message rejected");
        free(out);
        put32(big, 0xFFFFFFFFUL);
        out = describe(&v, big, 6, SW_FEED_WHOLE, 0, 0, &st);
        CHECK(out && strstr(out, "is 4294967301 bytes"), "limit: 32-bit length without overflow");
        free(out);
    }
}

/* Repeated initialization and release. */
/* ------------------------------------------------- session regressions */

/* A stream built in a test. */
typedef struct sbuf {
    unsigned char b[1024];
    unsigned long n, frame;
} sbuf;

static void sb_u8(sbuf *s, unsigned v)
{
    if (s->n < sizeof(s->b))
        s->b[s->n++] = (unsigned char)(v & 0xFF);
}

static void sb_u16(sbuf *s, unsigned long v)
{
    sb_u8(s, (unsigned)(v & 0xFF));
    sb_u8(s, (unsigned)((v >> 8) & 0xFF));
}

static void sb_u32(sbuf *s, unsigned long v)
{
    sb_u16(s, v & 0xFFFFUL);
    sb_u16(s, (v >> 16) & 0xFFFFUL);
}

static void sb_begin(sbuf *s, unsigned op)
{
    s->frame = s->n;
    sb_u32(s, 0);
    sb_u16(s, op);
}

static void sb_end(sbuf *s)
{
    unsigned long len = s->n - s->frame - SW_HEADER_SIZE;
    s->b[s->frame] = (unsigned char)(len & 0xFF);
    s->b[s->frame + 1] = (unsigned char)((len >> 8) & 0xFF);
}

static void sb_doc(sbuf *s, unsigned long cost)
{
    sb_begin(s, SW_OP_BEGIN_DOCUMENT);
    sb_u32(s, 1);
    sb_u32(s, 800UL * 64);
    sb_u32(s, 600UL * 64);
    sb_u32(s, 0xFFFFFFUL);
    sb_u16(s, 0);
    sb_u32(s, cost);
    sb_u16(s, 0);
    sb_u16(s, 0);
    sb_end(s);
}

static void sb_enddoc(sbuf *s, unsigned long count)
{
    sb_begin(s, SW_OP_END_DOCUMENT);
    sb_u32(s, 1);
    sb_u32(s, count);
    sb_u32(s, 0);
    sb_end(s);
}

/* A 3x2 PAL8 image, id 10, with pixel (1,0) = bad, sent in two chunks. */
static void sb_pal8_image(sbuf *s, unsigned bad)
{
    sb_begin(s, SW_OP_REGISTER_IMAGE);
    sb_u32(s, 10);
    sb_u16(s, 3);
    sb_u16(s, 2);
    sb_u8(s, SW_PF_PAL8);
    sb_u8(s, SW_CODEC_RAW);
    sb_u16(s, 0);
    sb_u32(s, 8);
    sb_u32(s, 8);
    sb_end(s);
    sb_begin(s, SW_OP_IMAGE_DATA);
    sb_u32(s, 10);
    sb_u32(s, 0);
    sb_u32(s, 0x00000000UL | ((unsigned long)bad << 8));
    sb_end(s);
    sb_begin(s, SW_OP_IMAGE_DATA);
    sb_u32(s, 10);
    sb_u32(s, 4);
    sb_u32(s, 0x00050403UL);
    sb_end(s);
}

static char *describe_stream_s(const sbuf *sb, const sw_session_params *sp, int mode)
{
    sw_allocator a;
    sw_testalloc ta;
    sw_feed_plan plan;
    int st;
    char *out;
    sw_testalloc_init(&ta, &a);
    plan.mode = mode;
    plan.seed = 0;
    plan.max_chunk = 1;
    out = sw_describe_session(sb->b, sb->n, sp, &a, &plan, &st, 0);
    CHECK(ta.live == 0 && ta.errors == 0, "session regression: no leak");
    return out;
}

/* Strict session over a test stream: the stop offset and the stopping problem. */
static void strict_problem(void *user, const sw_problem *p)
{
    int *code = (int *)user;
    if (p->severity == SW_SEV_VIOLATION && *code < 0)
        *code = p->code;
}

static unsigned long strict_stop(const sbuf *sb, const sw_session_params *sp0, int bytes,
                                 int *code)
{
    sw_session ses;
    sw_session_params sp = *sp0;
    sw_allocator a;
    sw_testalloc ta;
    unsigned long off = 0;
    size_t used;
    int ev = SW_EV_NEED_INPUT;
    *code = -1;
    sp.dec.strict = 1;
    sp.dec.on_problem = strict_problem;
    sp.dec.problem_user = code;
    sw_testalloc_init(&ta, &a);
    if (sw_session_init(&ses, &a, &sp) != SW_OK)
        return 0;
    while (off < sb->n) {
        size_t k = bytes ? 1 : (size_t)(sb->n - off);
        ev = sw_session_feed(&ses, sb->b + off, k, &used);
        off += (unsigned long)used;
        if (ev == SW_EV_FATAL)
            break;
    }
    sw_session_release(&ses);
    CHECK(ta.live == 0 && ta.errors == 0, "strict regression: no leak");
    return off;
}

/* Section 6.4 and 7.1: before HELLO_ACK the server may end the session with a
 * fatal ERROR; any other first frame is still a violation. */
static unsigned long hs_stream(unsigned char *b, sw_u16 op, int code, int fatal)
{
    static const unsigned char pre[8] = { 'S', 'P', 'W', 'B', SW_VERSION_MAJOR, SW_VERSION_MINOR, 0, 0 };
    unsigned long n = 8;
    memcpy(b, pre, 8);
    if (op == SW_OP_ERROR) {        /* code, fatal, reserved, subject, bstr16 "x" */
        put32(b + n, 11); b[n + 4] = 0x04; b[n + 5] = 0x02; n += 6;
        b[n] = (unsigned char)code; b[n + 1] = 0; b[n + 2] = (unsigned char)fatal; b[n + 3] = 0;
        put32(b + n + 4, 0); b[n + 8] = 1; b[n + 9] = 0; b[n + 10] = 'x'; n += 11;
    } else {                        /* PING, token 1 */
        put32(b + n, 4); b[n + 4] = (unsigned char)(op & 0xFF); b[n + 5] = (unsigned char)(op >> 8);
        put32(b + n + 6, 1); n += 10;
    }
    return n;
}

static int hs_strict_reason(const unsigned char *b, unsigned long n)
{
    sw_params p;
    sw_allocator a;
    sw_testalloc ta;
    sw_decoder d;
    size_t off = 0, used;
    int ev, reason;
    counts c;
    sw_meta_parse("direction=s2c preamble=yes max_message=65536", &p);
    p.strict = 1;
    p.on_problem = count_problem;
    p.problem_user = &c;
    memset(&c, 0, sizeof(c));
    sw_testalloc_init(&ta, &a);
    if (sw_init(&d, &a, &p) != SW_OK)
        return -1;
    do {
        ev = sw_feed(&d, b + off, (sw_size)(n - off), &used);
        off += used;
    } while (ev != SW_EV_NEED_INPUT && ev != SW_EV_FATAL);
    reason = d.fatal.reason;
    sw_release(&d);
    CHECK(ta.live == 0 && ta.errors == 0, "handshake end: no leak");
    return reason;
}

/* Placeholder negatives (C2h h4): an undefined reason or an empty destination
   is a violation; strict mode stops on that frame, so the record never reaches
   the display tree (the client's draw guard for reasons outside 1..4 is defence
   in depth behind this stop). */
static unsigned long ph_stream(unsigned char *b, int reason, long w, long h)
{
    unsigned long n = 0;
    /* BEGIN_DOCUMENT: revision 1, 640x400 fx, white, flags 0, cost 32, "" "" */
    put32(b, 26); b[4] = 0x02; b[5] = 0x02; n = 6;
    put32(b + n, 1); put32(b + n + 4, 640); put32(b + n + 8, 400);
    b[n + 12] = 255; b[n + 13] = 255; b[n + 14] = 255; b[n + 15] = 0;
    b[n + 16] = 0; b[n + 17] = 0; put32(b + n + 18, 32);
    b[n + 22] = 0; b[n + 23] = 0; b[n + 24] = 0; b[n + 25] = 0; n += 26;
    /* IMAGE_PLACEHOLDER: object 1, parent 0, order 1, no clip, dest 0 0 w h */
    put32(b + n, 31); b[n + 4] = 0x07; b[n + 5] = 0x03; n += 6;
    put32(b + n, 1); put32(b + n + 4, 0); put32(b + n + 8, 1); b[n + 12] = 0;
    put32(b + n + 13, 0); put32(b + n + 17, 0);
    put32(b + n + 21, (unsigned long)w); put32(b + n + 25, (unsigned long)h);
    b[n + 29] = (unsigned char)reason; b[n + 30] = 0; n += 31;
    return n;
}

typedef struct ph_result {
    int stop;                   /* d.fatal.reason, or -1 without a stop */
    int delivered;              /* IMAGE_PLACEHOLDER messages delivered */
    unsigned long reason_p, empty_p;
} ph_result;

static void ph_problem(void *user, const sw_problem *p)
{
    ph_result *r = (ph_result *)user;
    if (p->code == SW_P_PLACEHOLDER_REASON)
        r->reason_p++;
    if (p->code == SW_P_PLACEHOLDER_EMPTY)
        r->empty_p++;
}

static ph_result ph_run(const unsigned char *b, unsigned long n, int strict)
{
    sw_params p;
    sw_allocator a;
    sw_testalloc ta;
    sw_decoder d;
    size_t off = 0, used;
    int ev;
    ph_result r;
    memset(&r, 0, sizeof(r));
    r.stop = -1;
    sw_meta_parse("direction=s2c preamble=no max_message=65536 features=2", &p);
    p.strict = strict;
    p.on_problem = ph_problem;
    p.problem_user = &r;
    sw_testalloc_init(&ta, &a);
    if (sw_init(&d, &a, &p) != SW_OK) {
        r.stop = -2;
        return r;
    }
    do {
        ev = sw_feed(&d, b + off, (sw_size)(n - off), &used);
        off += used;
        if (ev == SW_EV_MESSAGE && d.msg.op == SW_OP_IMAGE_PLACEHOLDER)
            r.delivered++;
    } while (ev != SW_EV_NEED_INPUT && ev != SW_EV_FATAL);
    if (ev == SW_EV_FATAL)
        r.stop = d.fatal.reason;
    sw_release(&d);
    CHECK(ta.live == 0 && ta.errors == 0, "placeholder negatives: no leak");
    return r;
}

static void test_placeholder_negatives(void)
{
    static const int bad_reasons[] = { 0, 5, 255 };
    static const long empty[][2] = { { 0, 640 }, { 640, 0 }, { 0, 0 } };
    unsigned char b[80];        /* 32 + 37 bytes */
    unsigned long n;
    ph_result r;
    int i;
    for (i = 1; i <= 4; i++) {          /* defined reasons: delivered, no problem */
        n = ph_stream(b, i, 640, 640);
        r = ph_run(b, n, 1);
        CHECK(r.stop == -1 && r.delivered == 1 && r.reason_p == 0 && r.empty_p == 0,
              "placeholder: a defined reason is delivered");
    }
    for (i = 0; i < 3; i++) {
        n = ph_stream(b, bad_reasons[i], 640, 640);
        r = ph_run(b, n, 0);
        CHECK(r.reason_p == 1 && r.empty_p == 0, "placeholder: undefined reason reported");
        r = ph_run(b, n, 1);
        CHECK(r.stop == SW_STOP_PROTOCOL && r.delivered == 0,
              "placeholder: undefined reason stops strict mode before delivery");
    }
    for (i = 0; i < 3; i++) {
        n = ph_stream(b, 1, empty[i][0], empty[i][1]);
        r = ph_run(b, n, 0);
        CHECK(r.empty_p == 1 && r.reason_p == 0, "placeholder: empty dest reported");
        r = ph_run(b, n, 1);
        CHECK(r.stop == SW_STOP_PROTOCOL && r.delivered == 0,
              "placeholder: empty dest stops strict mode before delivery");
    }
}

static void test_handshake_end(void)
{
    static const int codes[4] = { 3, 1, 2, 9 };
    unsigned char b[64];
    sw_params p;
    sw_allocator a;
    sw_testalloc ta;
    sw_feed_plan plan;
    unsigned long n;
    char *out;
    int i, st;
    memset(&plan, 0, sizeof(plan));
    sw_meta_parse("direction=s2c preamble=yes max_message=65536", &p);
    for (i = 0; i < 4; i++) {
        n = hs_stream(b, SW_OP_ERROR, codes[i], 1);
        sw_testalloc_init(&ta, &a);
        out = sw_describe(b, n, &p, &a, &plan, &st);
        CHECK(out && !strstr(out, "first frame must be") && strstr(out, "0 problems"),
              "handshake end: fatal ERROR before HELLO_ACK accepted");
        free(out);
        CHECK(hs_strict_reason(b, n) == SW_STOP_CLOSED,
              "handshake end: strict stops on the server's fatal ERROR, not a violation");
    }
    n = hs_stream(b, SW_OP_ERROR, 7, 0);
    sw_testalloc_init(&ta, &a);
    out = sw_describe(b, n, &p, &a, &plan, &st);
    CHECK(out && strstr(out, "first frame must be HELLO_ACK or a fatal ERROR"),
          "handshake end: non-fatal ERROR first reported");
    free(out);
    CHECK(hs_strict_reason(b, n) == SW_STOP_PROTOCOL, "handshake end: non-fatal ERROR first stops");
    n = hs_stream(b, SW_OP_ERROR, 3, 0);
    sw_testalloc_init(&ta, &a);
    out = sw_describe(b, n, &p, &a, &plan, &st);
    CHECK(out && strstr(out, "first frame must be HELLO_ACK or a fatal ERROR"),
          "handshake end: non-fatal UNSUPPORTED_CAPABILITY first reported");
    free(out);
    n = hs_stream(b, SW_OP_PING, 0, 0);
    sw_testalloc_init(&ta, &a);
    out = sw_describe(b, n, &p, &a, &plan, &st);
    CHECK(out && strstr(out, "first frame must be HELLO_ACK or a fatal ERROR"),
          "handshake end: other first frame reported");
    free(out);
}

static void test_session_regressions(void)
{
    static unsigned char fonts[256];
    sw_session_params sp;
    sbuf sb;
    char *out;
    int i, c1, c2;
    unsigned long o1, o2;
    static const unsigned long bad_ids[3] = { 0, 65, 0xFFFF };

    /* D-074: a DEFINE_FONT outside 1-64 is reported and defines nothing, so a
       TEXT with its id uses an undefined font. 64 is defined. */
    for (i = 0; i < 4; i++) {
        unsigned long fid = i < 3 ? bad_ids[i] : 64;
        memset(&sb, 0, sizeof(sb));
        sb_doc(&sb, 32 + 1 + 4);
        sb_begin(&sb, SW_OP_DEFINE_FONT);
        sb_u16(&sb, fid);
        sb_u16(&sb, 1);
        sb_u32(&sb, 16UL * 64);
        sb_u16(&sb, 0);
        sb_u8(&sb, 0);
        sb_end(&sb);
        sb_begin(&sb, SW_OP_TEXT);
        sb_u32(&sb, 1);
        sb_u32(&sb, 0);
        sb_u32(&sb, 1);
        sb_u8(&sb, 0);
        sb_u16(&sb, fid);
        sb_u32(&sb, 0);
        sb_u32(&sb, 0);
        sb_u32(&sb, 0);
        sb_u8(&sb, 0);
        sb_u16(&sb, 1);
        sb_u16(&sb, 1);
        sb_u8(&sb, 'a');
        sb_u16(&sb, 64);
        sb_end(&sb);
        sb_enddoc(&sb, 1);
        sw_meta_session("faces=1:scalable", &sp, fonts, sizeof(fonts));
        out = describe_stream_s(&sb, &sp, SW_FEED_WHOLE);
        if (i < 3) {
            char want[64];
            sprintf(want, "!! font_id %lu outside 1-64", fid);
            CHECK(out && strstr(out, want), "D-074: out-of-range DEFINE_FONT reported");
            sprintf(want, "!! font_id %lu not defined in this session", fid);
            CHECK(out && strstr(out, want), "D-074: out-of-range font id not defined");
        } else {
            CHECK(out && strstr(out, "-- 4 frames, 0 problems"), "D-074: font id 64 defined");
        }
        free(out);
    }

    /* Rows laid out with the image's own format, not the session format: a
       PAL8 image (stride 4) in an RGB555 session has no padding problem. */
    memset(&sb, 0, sizeof(sb));
    sb_doc(&sb, 0);
    sb_pal8_image(&sb, 7);
    sb_enddoc(&sb, 0);
    sw_meta_session("pixel_format=2", &sp, fonts, sizeof(fonts));
    out = describe_stream_s(&sb, &sp, SW_FEED_WHOLE);
    CHECK(out && strstr(out, "is not the session pixel format"), "image format: mismatch reported");
    CHECK(out && !strstr(out, "padding"), "image format: rows use the image's format");
    free(out);

    /* A bad PAL8 index stops a strict session at the end of the frame that
       completes the image, whole or byte at a time, and the checker reports it
       there too. */
    memset(&sb, 0, sizeof(sb));
    sb_doc(&sb, 0);
    sb_pal8_image(&sb, 0x86);
    sb_enddoc(&sb, 0);
    sw_meta_session("palette=16", &sp, fonts, sizeof(fonts));
    o1 = strict_stop(&sb, &sp, 0, &c1);
    o2 = strict_stop(&sb, &sp, 1, &c2);
    CHECK(c1 == SW_P_PIXEL_PAL8 && c2 == SW_P_PIXEL_PAL8, "strict PAL8: the stopping problem");
    CHECK(o1 == o2 && o1 == sb.n - 18, "strict PAL8: stop at the completing frame's end");
    out = describe_stream_s(&sb, &sp, SW_FEED_BYTES);
    CHECK(out && strstr(out, "offset: 4\n  data: 4 bytes: 03 04 05 00\n"
                             "  image 10 complete: AVAILABLE\n"
                             "  !! image 10: PAL8 index 134 at (1,0)"),
          "checker PAL8: reported on the completing frame");
    free(out);
}

/* ----------------------------------------------------- rendering helpers */

/* A TEXT record built by hand: flags as on the wire, advances (fx) written
 * as ufx16 or, with WIDE, as fx. */
static const sw_rec *make_text(long *store, sw_i32 x, sw_i32 baseline, sw_u8 flags,
                               const char *text, sw_u16 chars, const sw_i32 *adv)
{
    unsigned char *b = (unsigned char *)store;
    sw_rec *r = (sw_rec *)(void *)store;
    sw_rec_text *t = (sw_rec_text *)(void *)(b + sizeof(sw_rec));
    unsigned char *q = b + sizeof(sw_rec) + sizeof(sw_rec_text);
    sw_u16 n = (sw_u16)strlen(text), i;
    memset(store, 0, 160 * sizeof(long));
    r->type = SW_REC_TEXT;
    t->x = x;
    t->baseline = baseline;
    t->font_id = 1;
    t->char_count = chars;
    t->byte_count = n;
    t->flags = flags;
    memcpy(q, text, n);
    q += (n + 3U) & ~3U;
    for (i = 0; adv && !(flags & 1) && i < chars; i++) {
        unsigned long v = (unsigned long)adv[i];
        *q++ = (unsigned char)(v & 0xFF);
        *q++ = (unsigned char)((v >> 8) & 0xFF);
        if (flags & 2) {
            *q++ = (unsigned char)((v >> 16) & 0xFF);
            *q++ = (unsigned char)((v >> 24) & 0xFF);
        }
    }
    r->size = (sw_u32)(q - b + 3) & ~3UL;
    return r;
}

static void put16le(unsigned char *b, unsigned v)
{
    b[0] = (unsigned char)(v & 0xFF);
    b[1] = (unsigned char)((v >> 8) & 0xFF);
}

static void test_render_units(void)
{
    const sw_i32 imax = (sw_i32)0x7FFFFFFFL, imin = -imax - 1;
    static long store[160];
    static unsigned char tab1[512], tab2[12];
    sw_rect rc;
    sw_drect a, b, o;
    sw_font f;
    sw_i32 x0, dx[8], top, bot;
    const sw_rec *r;
    int fl, i;
    static const sw_i32 adv5[5] = { 569, 569, 569, 569, 569 };   /* 8.890625 */

    /* edges, not sizes (2.3), with halves towards +infinity */
    rc.x = -32; rc.y = -33; rc.w = 64; rc.h = 64;
    sw_rect_device(&rc, &a);
    CHECK(a.x0 == 0 && a.x1 == 1 && a.y0 == -1 && a.y1 == 0, "device rect: half edges");
    rc.x = 32; rc.w = 31; rc.y = 0; rc.h = 0;
    sw_rect_device(&rc, &a);
    CHECK(a.x0 == 1 && a.x1 == 1 && sw_drect_empty(&a), "device rect: sub-pixel width is empty");
    rc.x = imax; rc.w = imax; rc.y = imin; rc.h = imin;
    sw_rect_device(&rc, &a);
    CHECK(a.x0 == 33554432L && a.x1 == 67108864L && a.y0 == -33554432L && a.y1 == -67108864L,
          "device rect: exact at the fx limits");
    {
        /* every x in [-256, 256) and w in [0, 192]: edges as 2.3, and every
           pixel the rounded edges include has its centre in [x, x + w] (D-071) */
        sw_i32 x, w, c;
        int ok = 1;
        for (x = -256; x < 256 && ok; x++) {
            for (w = 0; w <= 192 && ok; w++) {
                rc.x = x; rc.w = w; rc.y = 0; rc.h = 64;
                sw_rect_device(&rc, &a);
                if (a.x0 != sw_fx_round(x) || a.x1 != sw_fx_round(x + w))
                    ok = 0;
                for (c = a.x0; c < a.x1; c++)
                    if (c * 64 + 32 < x || c * 64 + 32 > x + w)
                        ok = 0;
            }
        }
        CHECK(ok, "device rect: edges and pixel centres over a range of x and w");
    }
    a.x0 = 0; a.y0 = 0; a.x1 = 10; a.y1 = 10;
    b.x0 = 10; b.y0 = 0; b.x1 = 20; b.y1 = 10;
    CHECK(!sw_drect_intersect(&a, &b, &o) && sw_drect_empty(&o), "intersect: touching is empty");
    b.x0 = 5; b.y0 = -5; b.x1 = 7; b.y1 = 3;
    CHECK(sw_drect_intersect(&a, &b, &o) && o.x0 == 5 && o.x1 == 7 && o.y0 == 0 && o.y1 == 3,
          "intersect: overlap");
    o.y0 = imax - 1; o.y1 = imax;
    sw_drect_offset(&o, 10);
    CHECK(o.y0 == imax && o.y1 == imax, "offset: saturates");
    CHECK(sw_sat_add(imin, -1) == imin && sw_sat_sub(imin, 1) == imin && sw_sat_sub(0, imin) == imax,
          "saturating arithmetic");
    CHECK(sw_border_px(0) == 0 && sw_border_px(1) == 1 && sw_border_px(95) == 1
          && sw_border_px(96) == 2 && sw_border_px(0xFFFF) == 1024, "border widths");

    /* text: rounded accumulated origins (2.4): 0, 8.89, 17.78, ... */
    r = make_text(store, 0, 0, 0, "Hello", 5, adv5);
    fl = sw_text_dx(r, 0, &x0, dx);
    CHECK(fl == 0 && x0 == 0 && dx[0] == 9 && dx[1] == 9 && dx[2] == 9 && dx[3] == 9 && dx[4] == 8,
          "text: device advances from rounded origins");
    {
        static const sw_i32 neg[3] = { 640, -96, 33 };   /* 10, -1.5, 0.515625 */
        r = make_text(store, -32, 0, 2, "abc", 3, neg);
        fl = sw_text_dx(r, 0, &x0, dx);
        /* origins -32, 608, 512, 545: rounded 0, 10, 8, 9 */
        CHECK(fl == 0 && x0 == 0 && dx[0] == 10 && dx[1] == -2 && dx[2] == 1,
              "text: WIDE negative advances, negative origin");
    }
    {
        /* origins are kept in whole pixels plus 1/64 remainders: 65 advances
           of 2^31 - 1 fx (2^25 px each) pass the sw_i32 pixel range */
        static sw_i32 big[70], bdx[70];
        static char t70[71];
        for (i = 0; i < 70; i++) {
            big[i] = imax;
            t70[i] = 'a';
        }
        r = make_text(store, imax, 0, 2, t70, 70, big);
        fl = sw_text_dx(r, 0, &x0, bdx);
        CHECK(fl == SW_TEXT_SATURATED && x0 == 33554432L && bdx[0] == 33554432L
              && bdx[69] == 0, "text: saturation flagged, positions clamped");
        r = make_text(store, imax, 0, 2, t70, 60, big);
        CHECK(sw_text_dx(r, 0, &x0, bdx) == 0, "text: 60 maximal advances are exact");
    }
    /* IMPLICIT, single-byte table: 'A' 9.375 px, 'B' no glyph */
    memset(&f, 0, sizeof(f));
    for (i = 0; i < 256; i++)
        put16le(tab1 + 2 * i, 0xFFFF);
    put16le(tab1 + 2 * 'A', 600);
    f.table = tab1;
    f.table_type = 1;
    r = make_text(store, 0, 0, 1, "AAB", 3, 0);
    fl = sw_text_dx(r, &f, &x0, dx);
    CHECK(fl == SW_TEXT_NO_GLYPH && dx[0] == 9 && dx[1] == 10 && dx[2] == 0,
          "text: IMPLICIT from a single-byte table");
    fl = sw_text_dx(r, 0, &x0, dx);
    CHECK(fl == SW_TEXT_NO_TABLE && dx[0] == 0, "text: IMPLICIT without a table");
    /* IMPLICIT, sparse table keyed by code point: U+00E7 7 px, U+20AC 12 px */
    tab2[0] = 0xE7; tab2[1] = 0; tab2[2] = 0; tab2[3] = 0; put16le(tab2 + 4, 7 * 64);
    tab2[6] = 0xAC; tab2[7] = 0x20; tab2[8] = 0; tab2[9] = 0; put16le(tab2 + 10, 12 * 64);
    f.table = tab2;
    f.table_type = 2;
    f.entries = 2;
    r = make_text(store, 64, 0, 1, "\xC3\xA7\xE2\x82\xAC\xC3", 3, 0);
    fl = sw_text_dx(r, &f, &x0, dx);
    CHECK(fl == SW_TEXT_NO_GLYPH && x0 == 1 && dx[0] == 7 && dx[1] == 12 && dx[2] == 0,
          "text: IMPLICIT from a sparse table, UTF-8, truncated last character");
    {
        /* the cursor (D-077): every piece size gives sw_text_dx exactly, and
           c.x before each piece plus its advances is c.x after it */
        static long st[5][160];
        static sw_i32 big[70], whole[70], part[70];
        static char t70[71];
        static const sw_i32 neg[3] = { 640, -96, 33 };
        const sw_rec *runs[5];
        const sw_font *fonts[5];
        sw_font f1;
        int k, ok = 1;
        sw_u16 max, n, got, m, j;
        sw_text_cursor c;
        memset(&f1, 0, sizeof(f1));
        f1.table = tab1;
        f1.table_type = 1;
        for (i = 0; i < 70; i++) {
            big[i] = (i % 7 == 3) ? imax : 0x123 + 17 * i;
            t70[i] = (char)('A' + i % 3);
        }
        runs[0] = make_text(st[0], -32, 0, 2, "abc", 3, neg);
        runs[1] = make_text(st[1], imax, 0, 2, t70, 70, big);
        runs[2] = make_text(st[2], 0, 0, 0, "Hello", 5, adv5);
        runs[3] = make_text(st[3], 5, 0, 1, t70, 70, 0);
        runs[4] = make_text(st[4], 64, 0, 1, "\xC3\xA7\xE2\x82\xAC\xC3", 3, 0);
        fonts[0] = 0; fonts[1] = 0; fonts[2] = 0; fonts[3] = &f1; fonts[4] = &f;
        for (k = 0; k < 5; k++) {
            int fl0 = sw_text_dx(runs[k], fonts[k], &x0, whole);
            n = ((const sw_rec_text *)sw_rec_body(runs[k]))->char_count;
            for (max = 1; max <= n + 1; max++) {
                sw_text_begin(&c, runs[k], fonts[k]);
                if (c.x != x0)
                    ok = 0;
                got = 0;
                for (;;) {
                    sw_i32 x = c.x;
                    m = sw_text_next(&c, part + got, max);
                    if (m == 0)
                        break;
                    for (j = 0; j < m; j++)
                        x = sw_sat_add(x, part[got + j]);
                    if (m > max || (!(c.flags & SW_TEXT_SATURATED) && x != c.x))
                        ok = 0;
                    got = (sw_u16)(got + m);
                }
                if (got != n || c.flags != fl0 || memcmp(part, whole, n * sizeof(sw_i32)) != 0)
                    ok = 0;
            }
        }
        CHECK(ok, "text cursor: pieces of every size equal sw_text_dx");
    }

    /* rows of text: unbounded without a clip (no estimate, D-075); from the
       backend's metrics with sw_text_rows */
    r = make_text(store, 0, 100 * 64, 0, "Hello", 5, adv5);
    CHECK(sw_rec_rows(r, &top, &bot) && top == imin && bot == imax,
          "rows: text without a clip is never culled");
    CHECK(sw_text_rows(r, 13, 4, &top, &bot) && top == 87 && bot == 105,
          "rows: text from the backend's metrics");
    CHECK(sw_text_rows(r, imax, imax, &top, &bot) && top == imin + 101 && bot == imax,
          "rows: text metrics saturate");
}

/* A document with layers and regions, through a session (features: STICKY). */
static void sb_header(sbuf *s, unsigned op, unsigned long id, unsigned long parent,
                      unsigned long order, const sw_i32 *clip)
{
    sb_begin(s, op);
    sb_u32(s, id);
    sb_u32(s, parent);
    sb_u32(s, order);
    sb_u8(s, clip ? 1 : 0);
    if (clip) {
        int i;
        for (i = 0; i < 4; i++)
            sb_u32(s, (unsigned long)clip[i]);
    }
}

static void sb_rect(sbuf *s, sw_i32 x, sw_i32 y, sw_i32 w, sw_i32 h)
{
    sb_u32(s, (unsigned long)x);
    sb_u32(s, (unsigned long)y);
    sb_u32(s, (unsigned long)w);
    sb_u32(s, (unsigned long)h);
}

static void sb_region(sbuf *s, unsigned long id, unsigned long parent, unsigned long order,
                      const sw_i32 *clip, sw_i32 x, sw_i32 y, sw_i32 w, sw_i32 h)
{
    sb_header(s, SW_OP_INTERACTIVE_REGION, id, parent, order, clip);
    sb_rect(s, x, y, w, h);
    sb_u8(s, 1);
    sb_u8(s, 1);
    sb_u16(s, 0);
    sb_u32(s, 0);
    sb_u16(s, 1);
    sb_u8(s, 'x');
    sb_end(s);
}

static void sb_layer(sbuf *s, unsigned long id, unsigned long order, unsigned mode,
                     sw_i32 y, sw_i32 h, sw_i32 sticky_top, sw_i32 limit_bottom)
{
    sb_header(s, SW_OP_LAYER, id, 0, order, 0);
    sb_rect(s, 0, y, 800 * 64, h);
    sb_u8(s, mode);
    sb_u8(s, 0);
    sb_u32(s, (unsigned long)sticky_top);
    sb_u32(s, (unsigned long)limit_bottom);
    sb_end(s);
}

static void sb_fill(sbuf *s, unsigned long id, unsigned long parent, unsigned long order,
                    sw_i32 x, sw_i32 y, sw_i32 w, sw_i32 h)
{
    int i;
    sb_header(s, SW_OP_RECT, id, parent, order, 0);
    sb_rect(s, x, y, w, h);
    sb_u8(s, 1);                    /* HAS_FILL */
    sb_u32(s, 0x808080UL);
    for (i = 0; i < 4; i++) {
        sb_u16(s, 0);
        sb_u16(s, 0);
        sb_u32(s, 0);
    }
    sb_end(s);
}

static int hit_is(const sw_doc *d, sw_i32 sy, sw_i32 c, sw_i32 r, unsigned long layer,
                  unsigned long rdoc, sw_i32 bounds_x)
{
    sw_hit h;
    if (!sw_hit_test(d, sy, c, r, &h))
        return 0;
    return h.layer_id == layer && h.x == c * 64 + 32 && h.y == (sw_i32)(rdoc * 64 + 32)
           && ((const sw_rec_region *)sw_rec_body(h.region))->bounds.x == bounds_x;
}

static void test_render_document(void)
{
    static unsigned char fonts[16];
    static const sw_i32 clip_b[4] = { 0, 0, 18 * 64, 1000 * 64 };
    sw_session_params sp;
    sw_session ses;
    sw_allocator a;
    sw_testalloc ta;
    sw_feed_plan plan;
    sbuf sb;
    const sw_doc *d;
    sw_hit h;
    char *out;
    int st;
    sw_i32 top, bot;
    sw_iter it;
    const sw_rec *rec;

    memset(&sb, 0, sizeof(sb));
    sb_doc(&sb, 8 * 32 + 5);
    sb_region(&sb, 5, 0, 1, 0, 0, 0, 800 * 64, 100 * 64);          /* E: under F */
    sb_region(&sb, 1, 0, 1, 0, 672, 200 * 64, 640, 20 * 64);       /* A: x 10.5 */
    sb_region(&sb, 2, 0, 2, clip_b, 15 * 64, 200 * 64, 100 * 64, 20 * 64);  /* B */
    sb_layer(&sb, 10, 3, 1, 0, 50 * 64, 0, 0);                     /* F: FIXED */
    sb_region(&sb, 3, 10, 4, 0, 0, 0, 100 * 64, 50 * 64);          /* C in F */
    sb_fill(&sb, 6, 10, 4, 400 * 64, 0, 400 * 64, 50 * 64);        /* opaque part of F */
    sb_layer(&sb, 11, 5, 2, 300 * 64, 40 * 64, 0, 1000 * 64);      /* S: STICKY */
    sb_region(&sb, 4, 11, 6, 0, 0, 300 * 64, 200 * 64, 40 * 64);   /* D in S */
    sb_enddoc(&sb, 8);
    sw_meta_session("features=2", &sp, fonts, sizeof(fonts));
    sw_testalloc_init(&ta, &a);
    plan.mode = SW_FEED_WHOLE;
    plan.seed = 0;
    plan.max_chunk = 1;
    out = sw_describe_session(sb.b, sb.n, &sp, &a, &plan, &st, &ses);
    CHECK(out && strstr(out, "-- 10 frames, 0 problems"), "render document: stream accepted");
    if (out && !strstr(out, "-- 10 frames, 0 problems"))
        printf("%s", out);
    free(out);
    d = sw_session_document(&ses);
    CHECK(d && d->nlayers == 2, "render document: stored");
    if (d && d->nlayers == 2) {
        /* layer mapping (9.6) */
        CHECK(sw_layer_offset(d, 0, 100) == -100 && sw_layer_offset(d, 1, 100) == 0,
              "layer offset: document and FIXED");
        CHECK(sw_layer_offset(d, 2, 100) == -100 && sw_layer_offset(d, 2, 400) == -300
              && sw_layer_offset(d, 2, 1000) == -340, "layer offset: STICKY before, while, after");
        CHECK(sw_layer_offset(d, 0, (sw_i32)(-0x7FFFFFFFL - 1)) == 0x7FFFFFFFL,
              "layer offset: saturates");

        /* rounded-edge boundaries and the pixel-centre CLICK point (D-071) */
        CHECK(!sw_hit_test(d, 0, 10, 205, &h), "hit: left of round(10.5)");
        CHECK(hit_is(d, 0, 11, 205, 0, 205, 672), "hit: first column");
        CHECK(hit_is(d, 0, 20, 219, 0, 219, 672), "hit: last column and row");
        CHECK(!sw_hit_test(d, 0, 21, 205, &h), "hit: right edge exclusive, B clipped");
        CHECK(!sw_hit_test(d, 0, 11, 220, &h), "hit: bottom edge exclusive");
        CHECK(sw_hit_test(d, 0, 11, 205, &h) && h.x >= 672 && h.x <= 672 + 640,
              "hit: the CLICK point lies in the fx bounds");
        /* overlap: the region sent last wins, within its clip */
        CHECK(hit_is(d, 0, 16, 205, 0, 205, 15 * 64), "hit: later region on top");
        CHECK(hit_is(d, 0, 19, 205, 0, 205, 672), "hit: clipped region does not take the hit");
        /* layer priority (D-075): an opaque part of F covers E; a transparent
           part of F lets E through */
        CHECK(!sw_hit_test(d, 0, 500, 10, &h), "hit: opaque layer area covers the document");
        CHECK(hit_is(d, 0, 300, 10, 0, 10, 0), "hit: transparent layer area lets the document through");
        CHECK(hit_is(d, 0, 500, 60, 0, 60, 0), "hit: document below the layer");
        CHECK(hit_is(d, 0, 50, 10, 10, 10, 0), "hit: region in a FIXED layer");
        /* scrolling */
        CHECK(hit_is(d, 100, 12, 105, 0, 205, 672), "hit: scrolled document, CLICK y in document");
        CHECK(hit_is(d, 100, 50, 10, 10, 10, 0), "hit: FIXED does not scroll");
        CHECK(hit_is(d, 400, 50, 10, 11, 310, 0), "hit: STICKY above FIXED, CLICK y through shift");
        CHECK(!sw_hit_test(d, 400, 300, 10, &h), "hit: transparent layers, document region off screen");
        CHECK(!sw_hit_test(d, 400, 500, 10, &h), "hit: opaque FIXED area below a transparent STICKY one");
        CHECK(hit_is(d, 400, 50, 45, 10, 45, 0), "hit: FIXED below the stuck layer's bottom");
        CHECK(hit_is(d, 1000, 50, 10, 10, 10, 0), "hit: STICKY past its limit");
        CHECK(!sw_hit_test(0, 0, 0, 0, &h), "hit: no document");

        /* rows of stored records, within their clips */
        for (rec = sw_doc_first(d, &it); rec; rec = sw_doc_next(&it)) {
            if (rec->type == SW_REC_REGION
                && ((const sw_rec_region *)sw_rec_body(rec))->bounds.x == 15 * 64) {
                CHECK(sw_rec_rows(rec, &top, &bot) && top == 200 && bot == 220,
                      "rows: region within its clip");
            }
        }
    }
    sw_session_release(&ses);
    CHECK(ta.live == 0 && ta.errors == 0, "render document: no leak");
}

/* ------------------------------------------------------------- encoders */

static const sw_vector *vector_named(const char *prefix)
{
    int i;
    for (i = 0; i < sw_vector_count; i++)
        if (strncmp(sw_vectors[i].name, prefix, strlen(prefix)) == 0)
            return &sw_vectors[i];
    return 0;
}

/* The writer's bytes equal the vector's, byte for byte. */
static void check_vector_bytes(const char *prefix, const sw_writer *w)
{
    const sw_vector *v = vector_named(prefix);
    int same = v && sw_w_status(w) == SW_OK && w->len == v->bin_len
               && memcmp(w->p, v->bin, v->bin_len) == 0;
    CHECK(same, prefix);
    if (!same && v) {
        unsigned long i = 0;
        while (i < w->len && i < v->bin_len && w->p[i] == v->bin[i])
            i++;
        printf("  %s: status %d, %lu bytes (want %lu), first difference at %lu\n", prefix,
               sw_w_status(w), (unsigned long)w->len, v->bin_len, i);
    } else if (same && !quiet) {
        printf("  encoder %-28s ok\n", v->name);
    }
}

static void fill_u16(unsigned char *t, int from, int n, unsigned v)
{
    int i;
    for (i = 0; i < n; i++)
        put16le(t + 2 * (from + i), v);
}

static void test_encoders(void)
{
    static unsigned char buf[4096], tab_a[512], tab_f[512];
    static const unsigned char pal16[48] = {
        0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00, 0x80, 0x00, 0x80, 0x80, 0x00,
        0x00, 0x00, 0x80, 0x80, 0x00, 0x80, 0x00, 0x80, 0x80, 0xc0, 0xc0, 0xc0,
        0x80, 0x80, 0x80, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0xff, 0xff, 0x00,
        0x00, 0x00, 0xff, 0xff, 0x00, 0xff, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff };
    static const unsigned char fmt01[3] = { SW_PF_PAL8, SW_PF_RGB565, SW_PF_RGB555 };
    static const unsigned char fmt05[1] = { SW_PF_RGB565 };
    static const sw_u16 cs01[2] = { 1, 4 }, cs05[2] = { 6, 1 };
    static const sw_u16 ft01[4] = { 1, 2, 3, 4 }, ft05[2] = { 4, 0x8003 };
    static const unsigned char plat01[3] = { 1, 2, 3 }, plat05[1] = { 5 };
    static const unsigned char bad_tlv[13] = {
        1, 0, 4, 0, 0, 0, 0x20, 0x03, 0x58, 0x02,     /* VIEWPORT 800x600 */
        2, 0, 50 };                                   /* truncated header */
    static const unsigned char bad_list[9] = { 2, 0, 50, 0, 0, 0, 1, 1, 0 };
    sw_writer w;
    sw_hit hit;
    unsigned long cap;
    int ok;

    /* 01: preamble 0.1 and a full HELLO */
    fill_u16(tab_a, 0, 256, 0xFFFF);
    put16le(tab_a + 2 * 32, 284);              /* 4.4375 */
    put16le(tab_a + 2 * 65, 683);              /* 10.671875 */
    fill_u16(tab_f, 0, 256, 0xFFFF);
    put16le(tab_f + 2 * 32, 512);
    fill_u16(tab_f, 48, 10, 512);
    sw_w_init(&w, buf, sizeof(buf), 65536);
    sw_enc_preamble(&w, SW_VERSION_MAJOR, SW_VERSION_MINOR);
    sw_w_frame_begin(&w, SW_OP_HELLO);
    sw_tlv_viewport(&w, 800, 600);
    sw_tlv_pixel_formats(&w, fmt01, 3);
    sw_tlv_palette(&w, pal16, 16);
    sw_tlv_charsets(&w, cs01, 2);
    {
        sw_limits l;
        l.max_message = 65536UL;
        l.document_budget = 262144UL;
        l.max_images = 1024;
        l.image_budget = l.max_encoded = l.max_decoded = 4194304UL;
        l.decode_reserve = 0;
        sw_tlv_limits(&w, &l);
    }
    sw_tlv_font_begin(&w, 1, 0, 1, 1, "Arial", 1);
    sw_tlv_font_strike(&w, 16, 927, 194, 1, tab_a, 0);
    sw_w_tlv_end(&w);
    sw_tlv_font_begin(&w, 2, 1, 0, 1, "Fixedsys", 1);
    sw_tlv_font_strike(&w, 15, 768, 192, 1, tab_f, 0);
    sw_w_tlv_end(&w);
    sw_tlv_peer_info(&w, "splitweb-refclient 0.4", "linux");
    sw_tlv_features(&w, ft01, 4);
    sw_w_tlv_begin(&w, 0x7123);
    sw_w_bytes(&w, plat01, 3);
    sw_w_tlv_end(&w);
    sw_w_frame_end(&w);
    check_vector_bytes("01_", &w);

    /* every smaller buffer: nothing written past it, the size needed kept */
    ok = 1;
    for (cap = 0; cap < 1200 && ok; cap += 7) {
        static unsigned char small[1200];
        sw_writer s;
        memset(small, 0xAA, sizeof(small));
        sw_w_init(&s, small, cap, 65536);
        sw_enc_preamble(&s, SW_VERSION_MAJOR, SW_VERSION_MINOR);
        sw_w_frame_begin(&s, SW_OP_HELLO);
        sw_tlv_palette(&s, pal16, 16);
        sw_tlv_font_begin(&s, 1, 0, 1, 1, "Arial", 1);
        sw_tlv_font_strike(&s, 16, 927, 194, 1, tab_a, 0);
        sw_w_tlv_end(&s);
        sw_w_frame_end(&s);
        if (s.len > cap) {
            if (sw_w_status(&s) != SW_W_SPACE || small[cap] != 0xAA || s.len != 8 + 6 + 56 + 543)
                ok = 0;
        } else if (sw_w_status(&s) != SW_OK) {
            ok = 0;
        }
    }
    CHECK(ok, "encoder: short buffers report the size needed and stay in bounds");

    /* 04: a 2.1 preamble, then an empty HELLO frame */
    sw_w_init(&w, buf, sizeof(buf), 65536);
    sw_enc_preamble(&w, 2, 1);
    sw_w_frame_begin(&w, SW_OP_HELLO);
    sw_w_frame_end(&w);
    check_vector_bytes("04_", &w);

    /* 05: a 0.4 preamble (the previous version), then an empty HELLO frame */
    sw_w_init(&w, buf, sizeof(buf), 65536);
    sw_enc_preamble(&w, 0, 4);
    sw_w_frame_begin(&w, SW_OP_HELLO);
    sw_w_frame_end(&w);
    check_vector_bytes("05_", &w);

    /* 25: a longer LIMITS, an undefined standard TLV, platform and experimental TLVs
       (the encoder writes them; the receiver reports the first two) */
    sw_w_init(&w, buf, sizeof(buf), 65536);
    sw_enc_preamble(&w, SW_VERSION_MAJOR, SW_VERSION_MINOR);
    sw_w_frame_begin(&w, SW_OP_HELLO);
    sw_tlv_viewport(&w, 640, 480);
    sw_tlv_pixel_formats(&w, fmt05, 1);
    sw_tlv_charsets(&w, cs05 + 1, 1);
    sw_w_tlv_begin(&w, SW_TLV_LIMITS);
    sw_w_u32(&w, 65536UL);
    sw_w_u32(&w, 0);
    sw_w_u32(&w, 1024UL);
    sw_w_u32(&w, 1048576UL);
    sw_w_u32(&w, 0);
    sw_w_u32(&w, 1048576UL);
    sw_w_u32(&w, 1048576UL);
    sw_w_u32(&w, 7);
    sw_w_tlv_end(&w);
    sw_w_tlv_begin(&w, 9);
    sw_w_u16(&w, 0xBEEF);
    sw_w_tlv_end(&w);
    sw_w_tlv_begin(&w, 0x7001);
    sw_w_bytes(&w, plat05, 1);
    sw_w_tlv_end(&w);
    sw_w_tlv_begin(&w, 0x8001);
    sw_w_tlv_end(&w);
    sw_w_frame_end(&w);
    check_vector_bytes("25_", &w);

    /* 14: requests after the handshake */
    sw_w_init(&w, buf, sizeof(buf), 65536);
    sw_enc_navigate(&w, SW_CS_WINDOWS_1252, (const sw_u8 *)"example.org/caf\xe9", 16);
    sw_enc_click_at(&w, 3, 0, 7712, 130576L, 0, 0, 0, 0, 1800L * 64);   /* 120.5, 2040.25 */
    hit.region = 0;
    hit.layer_id = 1;
    hit.x = 30 * 64;
    hit.y = 15 * 64;
    sw_enc_click(&w, 3, &hit, 0, 0, 1800L * 64);
    sw_enc_resize(&w, 1024, 768);
    sw_enc_back(&w);
    sw_enc_ping(&w, 1);
    sw_enc_pong(&w, 0x99);
    check_vector_bytes("14_", &w);

    /* 85: 0.5 CLICKs with INTERACTION (seq, target, scroll) */
    sw_w_init(&w, buf, sizeof(buf), 65536);
    sw_enc_click_at(&w, 3, 0, 7712, 130576L, 0, 1, 102, 0, 1800L * 64);
    sw_enc_click_at(&w, 3, 1, 30 * 64, 15 * 64, 0, 2, 107, 0, 1800L * 64);
    sw_enc_click_at(&w, 4, 0, 10 * 64, 10 * 64, 0, 9, 101, 0, 0);
    check_vector_bytes("85_", &w);

    /* 87: INPUT_TEXT (10.10) */
    sw_w_init(&w, buf, sizeof(buf), 65536);
    sw_enc_input_text(&w, SW_CS_WINDOWS_1252, 3, 1, 104, 0, (const sw_u8 *)"caf\xe9", 4);
    sw_enc_input_text(&w, SW_CS_WINDOWS_1252, 3, 2, 104, SW_INPUT_SUBMIT, (const sw_u8 *)"pentium mmx", 11);
    sw_enc_input_text(&w, SW_CS_WINDOWS_1252, 3, 3, 105, 0, (const sw_u8 *)"first\r\nsecond", 13);
    sw_enc_input_text(&w, SW_CS_WINDOWS_1252, 2, 4, 104, 0, (const sw_u8 *)"", 0);
    sw_enc_input_text(&w, SW_CS_WINDOWS_1252, 3, 5, 104, 0, (const sw_u8 *)"\x80 5", 3);
    check_vector_bytes("87_", &w);

    /* 16: client errors, the fatal flag from the code */
    sw_w_init(&w, buf, sizeof(buf), 65536);
    sw_enc_client_error(&w, SW_ERR_CACHE_OVERFLOW, 10, "image cache full");
    sw_enc_client_error(&w, SW_ERR_DOCUMENT_OVERFLOW, 4, "document over budget");
    sw_enc_client_error(&w, SW_ERR_OUT_OF_MEMORY, 5, "allocation failed");
    sw_enc_client_error(&w, SW_ERR_MESSAGE_TOO_LARGE, 0, "frame of 70000 bytes");
    check_vector_bytes("16_", &w);

    /* 20: the malformed TLV list cannot be produced */
    sw_w_init(&w, buf, sizeof(buf), 65536);
    sw_enc_preamble(&w, SW_VERSION_MAJOR, SW_VERSION_MINOR);
    sw_w_frame_begin(&w, SW_OP_HELLO);
    sw_tlv_list(&w, bad_tlv, 10);
    CHECK(sw_w_status(&w) == SW_W_STATE, "encoder: a valid TLV list is copied");
    sw_tlv_list(&w, bad_list, 9);
    CHECK(w.err == SW_W_RANGE, "encoder: vector 20's TLV list is refused");
    sw_w_init(&w, buf, sizeof(buf), 65536);
    sw_w_frame_begin(&w, SW_OP_HELLO);
    sw_tlv_list(&w, bad_tlv, 13);
    CHECK(w.err == SW_W_RANGE, "encoder: a truncated TLV header is refused");

    /* ranges (5.2-5.9, 10) */
#define REFUSED(call, code, what) do { sw_w_init(&w, buf, sizeof(buf), 65536); \
        sw_w_frame_begin(&w, SW_OP_HELLO); call; CHECK(w.err == (code), what); } while (0)
#define REFUSED_TOP(call, code, what) do { sw_w_init(&w, buf, sizeof(buf), 65536); \
        call; CHECK(w.err == (code), what); } while (0)
    REFUSED(sw_tlv_viewport(&w, 63, 600), SW_W_RANGE, "viewport width below 64");
    REFUSED(sw_tlv_viewport(&w, 800, 8193), SW_W_RANGE, "viewport height above 8192");
    REFUSED(sw_tlv_viewport(&w, 64, 48), 0, "viewport minimum");
    REFUSED(sw_tlv_pixel_formats(&w, (const sw_u8 *)"\x05", 1), SW_W_RANGE, "reserved pixel format");
    REFUSED(sw_tlv_pixel_formats(&w, fmt01, 0), SW_W_RANGE, "no pixel format");
    REFUSED(sw_tlv_palette(&w, pal16, 257), SW_W_RANGE, "palette above 256");
    REFUSED(sw_tlv_charsets(&w, ft05 + 1, 1), 0, "experimental charset");
    REFUSED(sw_tlv_charsets(&w, ft01 + 3, 1), 0, "charset 4");
    {
        static const sw_u16 c7[1] = { 7 };
        REFUSED(sw_tlv_charsets(&w, c7, 1), SW_W_RANGE, "reserved charset");
    }
    {
        sw_limits l;
        l.max_message = 8191;
        l.document_budget = 0;
        l.max_images = 1;
        l.image_budget = 1000;
        l.decode_reserve = 200;
        l.max_encoded = 800;
        l.max_decoded = 1000;
        REFUSED(sw_tlv_limits(&w, &l), SW_W_RANGE, "max_message below 8192");
        l.max_message = 8192;
        CHECK(sw_limits_valid(&l), "LIMITS relations: at every bound");
        l.max_encoded = 801;
        REFUSED(sw_tlv_limits(&w, &l), SW_W_RANGE, "max_encoded above A - R");
        l.max_encoded = 800;
        l.max_decoded = 1001;
        REFUSED(sw_tlv_limits(&w, &l), SW_W_RANGE, "max_decoded above A");
        l.max_decoded = 1000;
        l.decode_reserve = 1001;
        REFUSED(sw_tlv_limits(&w, &l), SW_W_RANGE, "decode_reserve above A");
        l.decode_reserve = 200;
        l.max_images = 0;
        REFUSED(sw_tlv_limits(&w, &l), SW_W_RANGE, "max_images 0");
        l.max_images = 1;
        l.image_budget = l.decode_reserve = l.max_encoded = l.max_decoded = 0;
        CHECK(sw_limits_valid(&l), "LIMITS relations: a zero budget is valid");
        REFUSED(sw_tlv_limits(&w, &l), 0, "LIMITS with a zero budget encodes");
    }
    REFUSED(sw_tlv_font_begin(&w, 0, 0, 1, 1, "A", 0), SW_W_RANGE, "face_id 0");
    REFUSED(sw_tlv_font_begin(&w, 1, 0, 0, 1, "A", 0), SW_W_RANGE, "bitmap face without strikes");
    REFUSED(sw_tlv_font_begin(&w, 1, 4, 1, 1, "A", 0), SW_W_RANGE, "undefined style bit");
    REFUSED((sw_tlv_font_begin(&w, 1, 0, 1, 1, "A", 1), sw_w_tlv_end(&w)), SW_W_STATE,
            "FONT closed before its strikes");
    REFUSED((sw_tlv_font_begin(&w, 1, 0, 1, 6, "A", 1),
             sw_tlv_font_strike(&w, 16, 64, 0, 1, tab_a, 0)), SW_W_RANGE,
            "table 1 in a utf-8 face");
    REFUSED((sw_tlv_font_begin(&w, 1, 0, 1, 1, "A", 1),
             sw_tlv_font_strike(&w, 16, 0, 0, 0, 0, 0)), SW_W_RANGE, "ascent 0");
    {
        static unsigned char t2[12];
        t2[0] = 0x41; put16le(t2 + 4, 64);
        t2[6] = 0x41; put16le(t2 + 10, 64);   /* not ascending */
        REFUSED((sw_tlv_font_begin(&w, 1, 0, 1, 6, "A", 1),
                 sw_tlv_font_strike(&w, 16, 64, 0, 2, t2, 2)), SW_W_RANGE,
                "sparse table not ascending");
        t2[6] = 0x42;
        REFUSED((sw_tlv_font_begin(&w, 1, 0, 1, 6, "A", 1),
                 sw_tlv_font_strike(&w, 16, 64, 0, 2, t2, 2), sw_w_tlv_end(&w)), 0,
                "sparse table");
    }
    REFUSED(sw_tlv_peer_info(&w, "a\nb", "x"), SW_W_RANGE, "control byte in an ascii string");
    REFUSED(sw_tlv_features(&w, cs01 + 0, 0), 0, "no features");
    REFUSED(sw_tlv_viewport(&w, 64, 48), 0, "TLV inside a frame");
    REFUSED_TOP(sw_tlv_viewport(&w, 64, 48), SW_W_STATE, "TLV outside a frame");
    REFUSED(sw_enc_ping(&w, 1), SW_W_STATE, "frame inside a frame");
    REFUSED_TOP(sw_enc_resize(&w, 64, 47), SW_W_RANGE, "RESIZE height below 48");
    REFUSED_TOP(sw_enc_click_at(&w, 1, 0, 0, 0, 1, 0, 0, 0, 0), SW_W_RANGE, "CLICK reserved button");
    REFUSED_TOP(sw_enc_click_at(&w, 1, 0, (sw_i32)(-0x7FFFFFFFL - 1), 0x7FFFFFFFL, 0, 0, 0, 0, 0), 0,
                "CLICK at the fx limits");
    REFUSED_TOP(sw_enc_click_at(&w, 1, 0, 0, 0, 0, 0, 0, 0, -1), SW_W_RANGE, "CLICK negative scroll");
    REFUSED_TOP(sw_enc_click_at(&w, 1, 0, 0, 0, 0, 1, 0, 0, 0), SW_W_RANGE, "CLICK seq without target");
    REFUSED_TOP(sw_enc_click_at(&w, 1, 0, 0, 0, 0, 0, 5, 0, 0), SW_W_RANGE, "CLICK target without seq");
    REFUSED_TOP(sw_enc_input_text(&w, SW_CS_WINDOWS_1252, 1, 0, 5, 0, (const sw_u8 *)"a", 1), SW_W_RANGE,
                "INPUT_TEXT seq 0");
    REFUSED_TOP(sw_enc_input_text(&w, SW_CS_WINDOWS_1252, 1, 1, 0, 0, (const sw_u8 *)"a", 1), SW_W_RANGE,
                "INPUT_TEXT target 0");
    REFUSED_TOP(sw_enc_input_text(&w, SW_CS_WINDOWS_1252, 1, 1, 5, 2, (const sw_u8 *)"a", 1), SW_W_RANGE,
                "INPUT_TEXT reserved flag");
    REFUSED_TOP(sw_enc_input_text(&w, SW_CS_WINDOWS_1252, 1, 1, 5, 0, (const sw_u8 *)"a\nb", 3), SW_W_RANGE,
                "INPUT_TEXT lone LF");
    REFUSED_TOP(sw_enc_input_text(&w, SW_CS_WINDOWS_1252, 1, 1, 5, 0, (const sw_u8 *)"a\rb", 3), SW_W_RANGE,
                "INPUT_TEXT lone CR");
    REFUSED_TOP(sw_enc_input_text(&w, SW_CS_WINDOWS_1252, 1, 1, 5, 0, (const sw_u8 *)"a\x81", 2), SW_W_RANGE,
                "INPUT_TEXT undefined byte");
    REFUSED_TOP(sw_enc_input_text(&w, SW_CS_UTF8, 1, 1, 5, 0, (const sw_u8 *)"a\xc2\x85", 3), SW_W_RANGE,
                "INPUT_TEXT C1 control");
    REFUSED_TOP(sw_enc_input_text(&w, SW_CS_UTF8, 1, 1, 5, 0, (const sw_u8 *)"\xc3\r\n\xa9", 4), SW_W_RANGE,
                "INPUT_TEXT CR LF inside a sequence");
    REFUSED_TOP(sw_enc_input_text(&w, SW_CS_UTF8, 1, 1, 5, 0, (const sw_u8 *)"\xc3\xa9\r\n", 4), 0,
                "INPUT_TEXT utf-8 and CR LF");
    CHECK(!sw_input_text_valid(SW_CS_WINDOWS_1252, (const sw_u8 *)"a\r\nb", 4, 0),
          "INPUT_TEXT: a line break for a single-line field");
    {
        static sw_u8 big[SW_INPUT_TEXT_MAX + 1];
        memset(big, 'a', sizeof(big));
        CHECK(sw_input_text_valid(SW_CS_WINDOWS_1252, big, SW_INPUT_TEXT_MAX, 0), "INPUT_TEXT 1024 bytes");
        REFUSED_TOP(sw_enc_input_text(&w, SW_CS_WINDOWS_1252, 1, 1, 5, 0, big, SW_INPUT_TEXT_MAX + 1),
                    SW_W_RANGE, "INPUT_TEXT 1025 bytes");
    }
    REFUSED_TOP(sw_enc_client_error(&w, SW_ERR_SERVER_BUSY, 0, 0), SW_W_RANGE,
                "CLIENT_ERROR with a server's code");
    REFUSED_TOP(sw_enc_client_error(&w, SW_ERR_UNSUPPORTED_MESSAGE, 0x0399, 0), 0,
                "CLIENT_ERROR without a message");
    CHECK(w.len == 16 && buf[8] == 1, "CLIENT_ERROR: UNSUPPORTED_MESSAGE is fatal");
    REFUSED_TOP(sw_enc_navigate(&w, SW_CS_WINDOWS_1252, (const sw_u8 *)"a\x81", 2), SW_W_RANGE,
                "NAVIGATE: undefined windows-1252 byte");
    REFUSED_TOP(sw_enc_navigate(&w, SW_CS_UTF8, (const sw_u8 *)"caf\xc3", 4), SW_W_RANGE,
                "NAVIGATE: truncated UTF-8");
    REFUSED_TOP(sw_enc_navigate(&w, SW_CS_UTF8, (const sw_u8 *)"caf\xc3\xa9", 5), 0,
                "NAVIGATE: UTF-8");
    REFUSED_TOP(sw_enc_navigate(&w, SW_CS_UTF8, buf, 0x10000UL), SW_W_TOO_BIG,
                "NAVIGATE: URL longer than bstr16");
    {
        /* a frame over the peer's max_message: 8192 before HELLO_ACK */
        static unsigned char url[8200];
        memset(url, 'a', sizeof(url));
        sw_w_init(&w, buf, sizeof(buf), 8192);
        sw_enc_navigate(&w, SW_CS_UTF8, url, 8192 - 6 - 2);
        CHECK(w.err == 0 && w.len == 8192, "NAVIGATE: frame of exactly max_message");
        sw_w_init(&w, buf, sizeof(buf), 8192);
        sw_enc_navigate(&w, SW_CS_UTF8, url, 8192 - 6 - 1);
        CHECK(w.err == SW_W_TOO_BIG, "NAVIGATE: frame over max_message");
    }
#undef REFUSED
#undef REFUSED_TOP
    {
        /* an error is sticky: later calls change nothing */
        unsigned long len;
        sw_w_init(&w, buf, sizeof(buf), 65536);
        sw_enc_resize(&w, 1, 1);
        len = w.len;
        sw_enc_ping(&w, 5);
        CHECK(w.err == SW_W_RANGE && w.len == len && len == 0, "encoder: errors are sticky");
    }
}

static void test_lifecycle(void)
{
    int i;
    sw_testalloc ta;
    sw_allocator a;
    sw_params p;
    sw_decoder d;
    sw_params_default(&p);
    p.reserve = 1024;
    sw_testalloc_init(&ta, &a);
    for (i = 0; i < 1000; i++) {
        CHECK(sw_init(&d, &a, &p) == SW_OK, "lifecycle: init");
        sw_release(&d);
    }
    CHECK(ta.count == 1000 && ta.frees == 1000 && ta.live == 0 && ta.errors == 0,
          "lifecycle: every allocation freed");
    p.max_message = 5;
    CHECK(sw_init(&d, &a, &p) == SW_E_PARAM, "init: max_message below the header size");
    p.max_message = 8192;
    p.reserve = 8187;
    CHECK(sw_init(&d, &a, &p) == SW_E_PARAM, "init: reserve above max_message - 6");
}

/* ----------------------------------------------------------- measurements */

static void measurements(void)
{
    int i;
    printf("measurements:\n  sizeof(sw_decoder) = %lu bytes\n", (unsigned long)sizeof(sw_decoder));
    printf("  %-28s %8s %10s %10s %10s\n", "vector", "bytes", "whole:heap", "bytes:heap",
           "bytes:allocs");
    for (i = 0; i < sw_vector_count; i++) {
        const sw_vector *v = &sw_vectors[i];
        sw_decoder d;
        sw_testalloc whole, bytes;
        sw_params p;
        sw_allocator a;
        size_t used, k;
        int ev;
        if (!is_s2c(v))
            continue;
        sw_meta_parse(v->meta, &p);
        sw_testalloc_init(&whole, &a);
        sw_init(&d, &a, &p);
        k = 0;
        do {
            ev = sw_feed(&d, v->bin + k, (sw_size)(v->bin_len - k), &used);
            k += used;
        } while (ev != SW_EV_NEED_INPUT);
        sw_finish(&d);
        sw_release(&d);
        sw_testalloc_init(&bytes, &a);
        sw_init(&d, &a, &p);
        for (k = 0; k < v->bin_len; k++) {
            size_t off = 0;
            do {
                ev = sw_feed(&d, v->bin + k + off, 1 - off, &used);
                off += used;
            } while (ev != SW_EV_NEED_INPUT);
        }
        sw_finish(&d);
        sw_release(&d);
        printf("  %-28s %8lu %10lu %10lu %10lu\n", v->name, v->bin_len, whole.peak, bytes.peak,
               bytes.count);
    }
    store_measure();
}

static int usage(void)
{
    fputs("usage: sw_test [-q] [-o OUTFILE] [-e ERRFILE]\n", stderr);
    return 2;
}

/* ------------------------------------------------------------------ downloads */

static unsigned long put_le(sw_u8 *b, unsigned long at, unsigned long v, int n)
{
    int k;
    for (k = 0; k < n; k++)
        b[at + (unsigned long)k] = (sw_u8)((v >> (8 * k)) & 0xFF);
    return at + (unsigned long)n;
}

/* Frame header for a payload of len bytes at b[at]; returns the payload offset. */
static unsigned long put_hdr(sw_u8 *b, unsigned long at, unsigned op, unsigned long len)
{
    at = put_le(b, at, len, 4);
    return put_le(b, at, op, 2);
}

static unsigned long put_offer(sw_u8 *b, unsigned long at, unsigned long id, int known,
                               unsigned long size)
{
    at = put_hdr(b, at, SW_OP_DOWNLOAD_OFFER, 4 + 2 + 8 + 2 + 5 + 2 + 0);
    at = put_le(b, at, id, 4);
    at = put_le(b, at, known ? 1 : 0, 1);
    at = put_le(b, at, 0, 1);
    at = put_le(b, at, size, 4);
    at = put_le(b, at, 0, 4);
    at = put_le(b, at, 5, 2);
    memcpy(b + at, "a.bin", 5);
    at += 5;
    return put_le(b, at, 0, 2);
}

static unsigned long put_data(sw_u8 *b, unsigned long at, unsigned long id, sw_wide off,
                              unsigned long n)
{
    unsigned long k;
    at = put_hdr(b, at, SW_OP_DOWNLOAD_DATA, 12 + n);
    at = put_le(b, at, id, 4);
    at = put_le(b, at, off.lo, 4);
    at = put_le(b, at, off.hi, 4);
    for (k = 0; k < n; k++)
        b[at + k] = (sw_u8)((off.lo + k) * 7 + 1);   /* the byte's own offset */
    return at + n;
}

static unsigned long put_end(sw_u8 *b, unsigned long at, unsigned long id, int status,
                             unsigned long total)
{
    at = put_hdr(b, at, SW_OP_DOWNLOAD_END, 4 + 2 + 8 + 2);
    at = put_le(b, at, id, 4);
    at = put_le(b, at, (unsigned long)status, 1);
    at = put_le(b, at, 0, 1);
    at = put_le(b, at, total, 4);
    at = put_le(b, at, 0, 4);
    return put_le(b, at, 0, 2);
}

static void dl_params(sw_params *p, sw_u16 features)
{
    sw_params_default(p);
    p->preamble = 0;
    p->strict = 1;
    p->features = features;
}

/* Feeds b[0..n) in pieces of step bytes; returns the last event and counts the
 * download bytes delivered. Stops at SW_EV_FATAL. */
typedef struct dl_run {
    unsigned long bytes, bad, chunks, ends, msgs;
    sw_u8 end_state, end_status;
    int fatal;
    sw_u32 credit_after;      /* > 0: grant this much after each DATA frame */
    sw_u8 cancel_at_msg;      /* > 0: cancel after this many messages */
    sw_u8 cancel_reason;
} dl_run;

static void dl_feed(sw_decoder *d, const sw_u8 *b, unsigned long n, unsigned long step, dl_run *r)
{
    unsigned long pos = 0;
    while (pos < n && !r->fatal) {
        unsigned long k = n - pos < step ? n - pos : step;
        size_t off = 0, used;
        int ev;
        do {
            ev = sw_feed(d, b + pos + off, (sw_size)(k - off), &used);
            off += used;
            if (ev == SW_EV_FATAL) {
                r->fatal = 1;
                return;
            }
            if (ev == SW_EV_MESSAGE) {
                r->msgs++;
                if (d->msg.op == SW_OP_DOWNLOAD_END) {
                    r->end_state = d->msg.u.download_end.state;
                    r->end_status = d->msg.u.download_end.status;
                }
                if (r->cancel_at_msg && r->msgs == r->cancel_at_msg)
                    sw_dl_cancel(d, 0, r->cancel_reason);
            } else if (ev == SW_EV_DOWNLOAD_CHUNK) {
                unsigned long j;
                if (d->dl.state != SW_DLS_ACTIVE)
                    continue;        /* CANCELLING: discarded */
                for (j = 0; j < d->chunk_len; j++)
                    if (d->chunk[j] != (sw_u8)((r->bytes + j) * 7 + 1))
                        r->bad++;
                r->bytes += d->chunk_len;
                r->chunks++;
            } else if (ev == SW_EV_DOWNLOAD_END) {
                r->ends++;
                if (r->credit_after && d->dl.state == SW_DLS_ACTIVE)
                    sw_dl_credit(d, 0, r->credit_after);
            }
        } while (ev != SW_EV_NEED_INPUT);
        pos += k;
    }
}

static void test_downloads(void)
{
    static sw_u8 b[140000];
    sw_u8 wb[64];
    sw_writer w;
    sw_decoder d;
    sw_params p;
    sw_allocator a;
    sw_testalloc ta;
    dl_run r;
    sw_wide x, y, z;
    unsigned long at, total, k;
    size_t used;
    const sw_u16 DL = SW_FEATURE_BIT(SW_FEAT_DOWNLOADS);

    /* 64-bit arithmetic in halves */
    x.hi = 0; x.lo = 0xFFFFFFFFUL;
    CHECK(sw_wide_add_ok(x, sw_wide_from(1), &y) && y.hi == 1 && y.lo == 0, "wide add carry");
    CHECK(!sw_wide_add_ok(sw_wide_max(), sw_wide_from(1), &y), "wide add overflow");
    x.hi = 0xFFFFFFFFUL; x.lo = 0;
    y.hi = 0; y.lo = 0xFFFFFFFFUL;
    CHECK(sw_wide_add_ok(x, y, &z) && z.hi == 0xFFFFFFFFUL && z.lo == 0xFFFFFFFFUL, "wide add max");
    x.hi = 1; x.lo = 0;
    CHECK(sw_wide_sub_ok(x, sw_wide_from(1), &z) && z.hi == 0 && z.lo == 0xFFFFFFFFUL, "wide sub borrow");
    CHECK(!sw_wide_sub_ok(sw_wide_from(1), x, &z), "wide sub underflow");
    {
        static const sw_u8 q[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
        z = sw_get_u64(q);
        CHECK(z.lo == 0x04030201UL && z.hi == 0x08070605UL, "get_u64 little-endian");
    }

    /* 100 000 bytes, known size, 16 KiB credit topped up by 8 KiB after each frame
       of 8 KiB: delivered in place, fed in pieces of 1, 7 and 4096 bytes, with
       no buffer for the data. */
    at = put_offer(b, 0, 1, 1, 100000UL);
    for (total = 0; total < 100000UL; total += k) {
        k = 100000UL - total < 8192 ? 100000UL - total : 8192;
        at = put_data(b, at, 1, sw_wide_from(total), k);
    }
    at = put_end(b, at, 1, SW_DL_COMPLETE, 100000UL);
    {
        static const unsigned long steps[3] = { 1, 7, 4096 };
        int i;
        for (i = 0; i < 3; i++) {
            unsigned long off_end;
            dl_params(&p, DL);
            sw_testalloc_init(&ta, &a);
            CHECK(sw_init(&d, &a, &p) == SW_OK, "download: init");
            memset(&r, 0, sizeof(r));
            r.credit_after = 8192;
            /* the offer alone, then the accept */
            off_end = 6 + 4 + 2 + 8 + 2 + 5 + 2;
            dl_feed(&d, b, off_end, steps[i], &r);
            CHECK(d.dl.state == SW_DLS_OFFERED, "download: offered");
            sw_w_init(&w, wb, sizeof(wb), 65536);
            CHECK(sw_dl_accept(&d, &w, 16384, sw_wide_from(0xFFFFFFFFUL)) == SW_OK
                  && w.len == 6 + 16, "download: accepted, ACCEPT encoded");
            dl_feed(&d, b + off_end, at - off_end, steps[i], &r);
            CHECK(!r.fatal && r.bytes == 100000UL && r.bad == 0, "download: every byte in order");
            CHECK(r.end_state == SW_DLS_ACTIVE && r.end_status == SW_DL_COMPLETE
                  && d.dl.state == SW_DLS_IDLE, "download: complete");
            CHECK(ta.peak < 256, "download: no buffer for the data");
            sw_release(&d);
            CHECK(ta.live == 0, "download: no leak");
        }
    }

    /* credit violation: 9 bytes against 8 granted */
    at = put_offer(b, 0, 1, 0, 0);
    at = put_data(b, at, 1, sw_wide_from(0), 9);
    dl_params(&p, DL);
    sw_testalloc_init(&ta, &a);
    sw_init(&d, &a, &p);
    sw_feed(&d, b, at, &used);
    CHECK(sw_dl_accept(&d, 0, 8, sw_wide_max()) == SW_OK, "credit: accept 8");
    CHECK(sw_feed(&d, b + used, at - used, &used) == SW_EV_FATAL
          && d.fatal.problem == SW_P_DL_CREDIT && d.fatal.client_error == SW_ERR_PROTOCOL_VIOLATION,
          "credit: data beyond the credit stops the decoder");
    sw_release(&d);

    /* offset gap */
    at = put_offer(b, 0, 1, 0, 0);
    at = put_data(b, at, 1, sw_wide_from(4), 4);
    sw_init(&d, &a, &p);
    sw_feed(&d, b, at, &used);
    sw_dl_accept(&d, 0, 64, sw_wide_max());
    CHECK(sw_feed(&d, b + used, at - used, &used) == SW_EV_FATAL && d.fatal.problem == SW_P_DL_OFFSET,
          "offset: a gap stops the decoder");
    sw_release(&d);

    /* cancellation race: data in flight is discarded, a crossing COMPLETE ends it */
    at = put_offer(b, 0, 1, 1, 16);
    at = put_data(b, at, 1, sw_wide_from(0), 8);
    at = put_data(b, at, 1, sw_wide_from(8), 8);
    at = put_end(b, at, 1, SW_DL_COMPLETE, 16);
    sw_init(&d, &a, &p);
    memset(&r, 0, sizeof(r));
    dl_feed(&d, b, 6 + 23, 4096, &r);
    sw_dl_accept(&d, 0, 16, sw_wide_max());
    r.cancel_at_msg = 2;            /* after the first DATA frame's header */
    r.cancel_reason = SW_DL_USER;
    dl_feed(&d, b + 29, at - 29, 3, &r);
    CHECK(!r.fatal && r.bytes == 0 && r.end_state == SW_DLS_CANCELLING
          && r.end_status == SW_DL_COMPLETE && d.dl.state == SW_DLS_IDLE,
          "race: COMPLETE after CANCEL ends the download");
    sw_release(&d);

    /* the client's side: states and the bound on outstanding credit */
    at = put_offer(b, 0, 7, 1, 100);
    sw_init(&d, &a, &p);
    CHECK(sw_dl_accept(&d, 0, 1, sw_wide_max()) == SW_E_PARAM, "api: accept without an offer");
    sw_feed(&d, b, at, &used);
    CHECK(sw_dl_credit(&d, 0, 1) == SW_E_PARAM, "api: credit before accept");
    CHECK(sw_dl_accept(&d, 0, 0, sw_wide_max()) == SW_E_PARAM, "api: zero credit");
    CHECK(sw_dl_accept(&d, 0, 10, sw_wide_from(99)) == SW_E_PARAM, "api: size above max_size");
    CHECK(sw_dl_accept(&d, 0, 0xFFFFFFFFUL, sw_wide_from(100)) == SW_OK, "api: accept");
    CHECK(sw_dl_credit(&d, 0, 1) == SW_E_PARAM, "api: outstanding above 2^32 - 1");
    d.dl.received = sw_wide_from(0xFFFFFFFFUL);      /* as if all of it had arrived */
    CHECK(sw_dl_credit(&d, 0, 2) == SW_OK && d.dl.granted.hi == 1 && d.dl.granted.lo == 1,
          "api: credit across 2^32");
    x = sw_dl_outstanding(&d);
    CHECK(x.hi == 0 && x.lo == 2, "api: outstanding G - R");
    sw_w_init(&w, wb, sizeof(wb), 65536);
    CHECK(sw_dl_cancel(&d, &w, 0) == SW_E_PARAM, "api: cancel reason 0");
    CHECK(sw_dl_cancel(&d, &w, SW_DL_USER) == SW_OK && d.dl.state == SW_DLS_CANCELLING
          && w.len == 6 + 6, "api: cancel");
    CHECK(sw_dl_credit(&d, 0, 1) == SW_E_PARAM && sw_dl_cancel(&d, 0, SW_DL_USER) == SW_E_PARAM,
          "api: nothing after cancel");
    sw_release(&d);

    /* offsets beyond 32 bits */
    sw_init(&d, &a, &p);
    sw_feed(&d, b, put_offer(b, 0, 1, 0, 0), &used);
    sw_dl_accept(&d, 0, 100, sw_wide_max());
    d.dl.received.hi = 1; d.dl.received.lo = 0;
    d.dl.granted.hi = 1; d.dl.granted.lo = 100;
    x.hi = 1; x.lo = 0;
    at = put_data(b, 0, 1, x, 10);
    memset(&r, 0, sizeof(r));
    dl_feed(&d, b, at, 5, &r);
    CHECK(!r.fatal && d.dl.received.hi == 1 && d.dl.received.lo == 10, "offset above 2^32");
    sw_release(&d);

    /* without the feature; then the version check (6.2: exact match) */
    at = put_offer(b, 0, 1, 0, 0);
    dl_params(&p, 0);
    sw_init(&d, &a, &p);
    CHECK(sw_feed(&d, b, at, &used) == SW_EV_FATAL && d.fatal.problem == SW_P_FEATURE_MISSING,
          "feature: an offer without DOWNLOADS stops the decoder");
    sw_release(&d);
    {
        static const sw_u8 vers[5][2] = { { 0, 1 }, { 0, 0 }, { 0, 2 }, { 1, 0 }, { 1, 1 } };
        sw_u8 pre[8] = { 'S', 'P', 'W', 'B', 0, 0, 0, 0 };
        int k, ok = 1;
        for (k = 0; k < 5; k++) {
            int want = vers[k][0] == SW_VERSION_MAJOR && vers[k][1] == SW_VERSION_MINOR;
            int ev;
            pre[4] = vers[k][0];
            pre[5] = vers[k][1];
            sw_params_default(&p);
            sw_init(&d, &a, &p);
            ev = sw_feed(&d, pre, 8, &used);
            if (want ? ev != SW_EV_PREAMBLE
                     : (ev != SW_EV_FATAL || d.fatal.problem != SW_P_VERSION_NOT_OFFERED))
                ok = 0;
            sw_release(&d);
        }
        CHECK(ok, "version: only the exact version is accepted");
    }
    CHECK(ta.live == 0 && ta.errors == 0, "downloads: no leak");

    /* encoders against vectors 29 and 35 */
    sw_w_init(&w, b, 4096, 65536);
    sw_enc_navigate(&w, SW_CS_WINDOWS_1252, (const sw_u8 *)"http://a.example/", 17);
    sw_enc_back(&w);
    sw_enc_forward(&w);
    sw_enc_reload(&w);
    sw_enc_stop(&w);
    check_vector_bytes("29_", &w);
    sw_w_init(&w, b, 4096, 65536);
    sw_enc_download_accept(&w, 1, 16384, sw_wide_from(0xFFFFFFFFUL));
    sw_enc_download_credit(&w, 1, 8192);
    sw_enc_download_cancel(&w, 1, SW_DL_USER);
    sw_enc_download_cancel(&w, 2, SW_DL_REJECTED);
    sw_enc_download_accept(&w, 3, 16384, sw_wide_from(0xFFFFFFFFUL));
    sw_enc_download_credit(&w, 3, 8192);
    sw_enc_download_credit(&w, 3, 8192);
    check_vector_bytes("35_", &w);
    sw_w_init(&w, b, 4096, 65536);
    sw_enc_download_cancel(&w, 1, 0);
    CHECK(w.err == SW_W_RANGE, "encoder: cancel reason 0 refused");
    sw_w_init(&w, b, 4096, 65536);
    sw_enc_download_credit(&w, 1, 0);
    CHECK(w.err == SW_W_RANGE, "encoder: zero credit refused");
}

/* SCROLL_TO (10.9): what the decoder says about each message, strict mode and
 * the feature gate. Vectors 39-44 cover the descriptions. */
static unsigned long put_doc(sw_u8 *b, unsigned long at, unsigned long rev, int end)
{
    if (end) {
        at = put_hdr(b, at, SW_OP_END_DOCUMENT, 12);
        at = put_le(b, at, rev, 4);
        at = put_le(b, at, 0, 4);
        return put_le(b, at, 0, 4);
    }
    at = put_hdr(b, at, SW_OP_BEGIN_DOCUMENT, 4 + 8 + 4 + 2 + 4 + 2 + 2);
    at = put_le(b, at, rev, 4);
    at = put_le(b, at, 640UL * 64, 4);
    at = put_le(b, at, 2000UL * 64, 4);
    at = put_le(b, at, 0xFFFFFFUL, 4);
    at = put_le(b, at, 0, 2);
    at = put_le(b, at, 0, 4);
    at = put_le(b, at, 0, 2);
    return put_le(b, at, 0, 2);
}

static unsigned long put_scroll(sw_u8 *b, unsigned long at, unsigned long rev, long x, long y,
                                int reason, int flags, const char *url)
{
    unsigned long n = (unsigned long)strlen(url);
    at = put_hdr(b, at, SW_OP_SCROLL_TO, 16 + n);
    at = put_le(b, at, rev, 4);
    at = put_le(b, at, (unsigned long)x & 0xFFFFFFFFUL, 4);
    at = put_le(b, at, (unsigned long)y & 0xFFFFFFFFUL, 4);
    at = put_le(b, at, (unsigned long)reason, 1);
    at = put_le(b, at, (unsigned long)flags, 1);
    at = put_le(b, at, n, 2);
    memcpy(b + at, url, (size_t)n);
    return at + n;
}

/* Feeds b[0..n) and returns the dispositions of the SCROLL_TO messages, one
 * digit each (SW_SCROLL_*), or "F" at a fatal stop. */
static void scroll_run(const sw_params *p, const sw_u8 *b, unsigned long n, char *out)
{
    sw_decoder d;
    sw_allocator a;
    sw_testalloc ta;
    size_t used;
    unsigned long pos = 0;
    int ev;
    sw_testalloc_init(&ta, &a);
    sw_init(&d, &a, p);
    *out = 0;
    while (pos < n) {
        ev = sw_feed(&d, b + pos, (sw_size)(n - pos), &used);
        pos += (unsigned long)used;
        if (ev == SW_EV_MESSAGE && d.msg.op == SW_OP_SCROLL_TO) {
            *out++ = (char)('0' + d.msg.u.scroll_to.disposition);
            *out = 0;
        } else if (ev == SW_EV_FATAL) {
            *out++ = 'F';
            *out = 0;
            break;
        } else if (ev == SW_EV_NEED_INPUT) {
            break;
        }
    }
    sw_release(&d);
    CHECK(ta.live == 0, "scroll: no leak");
}

/* ------------------------------------------------------- images (0.4) */

static char *describe_meta(const char *meta, const sbuf *sb)
{
    sw_vector v;
    sw_testalloc ta;
    char *out;
    int st;
    v.name = "test";
    v.meta = meta;
    v.bin = sb->b;
    v.bin_len = sb->n;
    v.txt = "";
    session_mode = 1;
    out = describe(&v, sb->b, sb->n, SW_FEED_WHOLE, 0, &ta, &st);
    session_mode = 0;
    CHECK(ta.live == 0 && ta.errors == 0, "images: no leak");
    return out;
}

static void sb_register(sbuf *s, unsigned long id, unsigned w, unsigned h, unsigned fmt,
                        unsigned codec, unsigned long dsize, unsigned long esize)
{
    sb_begin(s, SW_OP_REGISTER_IMAGE);
    sb_u32(s, id);
    sb_u16(s, w);
    sb_u16(s, h);
    sb_u8(s, fmt);
    sb_u8(s, codec);
    sb_u16(s, 0);
    sb_u32(s, dsize);
    sb_u32(s, esize);
    sb_end(s);
}

static void test_images(void)
{
    static const sw_u32 spans[2] = { 1, 3 };
    sbuf sb;
    char *out;
    unsigned long id;
    int i, j, k, st, compared = 0;

    /* The JPEG walker and the zlib check read the stored bytes through the
       sink's read(), which may return any span: 1 and 3 bytes at a time give
       the same description as one span, on every vector with DEFLATE or JPEG
       data. */
    for (i = 0; i < sw_vector_count; i++) {
        const sw_vector *v = &sw_vectors[i];
        char *whole;
        if (!is_s2c(v) || !(strstr(v->name, "jpeg") || strstr(v->name, "deflate")
                            || strstr(v->name, "compressed") || strstr(v->name, "incomplete")))
            continue;
        session_mode = 1;
        whole = describe(v, v->bin, v->bin_len, SW_FEED_WHOLE, 0, 0, &st);
        for (k = 0; k < 2; k++) {
            read_span = spans[k];
            out = describe(v, v->bin, v->bin_len, SW_FEED_WHOLE, 0, 0, &st);
            read_span = 0;
            CHECK(whole && out && strcmp(whole, out) == 0, v->name);
            free(out);
        }
        session_mode = 0;
        free(whole);
        compared++;
    }
    CHECK(compared >= 8, "images: walker span vectors found");

    /* The refusal record is bounded (SW_REFUSED_SLOTS = 16): of 20 refused
       registrations the oldest 4 are forgotten, and their ids then read as
       stale (ignored), the others as refused. */
    memset(&sb, 0, sizeof(sb));
    for (id = 1; id <= 20; id++)
        sb_register(&sb, id, 1, 1, SW_PF_RGB555, SW_CODEC_RAW, 4, 4);
    for (j = 0; j < 2; j++) {
        sb_begin(&sb, SW_OP_IMAGE_DATA);
        sb_u32(&sb, j ? 5 : 4);
        sb_u32(&sb, 0);
        sb_u32(&sb, 0);
        sb_end(&sb);
    }
    out = describe_meta("#! direction=s2c preamble=no max_message=65536 pixel_format=2 "
                        "image_budget=60", &sb);
    CHECK(out && strstr(out, "IMAGE_DATA for image 4, which is not registered (freed)"),
          "refusal record: the oldest forgotten, then stale");
    CHECK(out && strstr(out, "note: image 5 was refused: IMAGE_DATA ignored"),
          "refusal record: the 16 newest kept");
    free(out);

    /* encoded_cost is wide: 64 + 0xFFFFFFFF does not wrap, and is refused
       against A - R = 0xFFFFFFFF. */
    memset(&sb, 0, sizeof(sb));
    sb_register(&sb, 1, 1, 1, SW_PF_RGB555, SW_CODEC_DEFLATE, 4, 0xFFFFFFFFUL);
    out = describe_meta("#! direction=s2c preamble=no max_message=65536 pixel_format=2 "
                        "features=11 image_budget=4294967295", &sb);
    CHECK(out && strstr(out, "image budget: 0 + 4294967359 > image_budget - decode_reserve "
                             "4294967295"), "encoded_cost: wide, no wrap");
    free(out);
    /* ... and accepted exactly at the bound: 64 + 0xFFFFFFBF = 0xFFFFFFFF */
    memset(&sb, 0, sizeof(sb));
    sb_register(&sb, 1, 1, 1, SW_PF_RGB555, SW_CODEC_DEFLATE, 4, 0xFFFFFFBFUL);
    sb_register(&sb, 2, 1, 1, SW_PF_RGB555, SW_CODEC_RAW, 4, 4);
    out = describe_meta("#! direction=s2c preamble=no max_message=65536 pixel_format=2 "
                        "features=11 image_budget=4294967295", &sb);
    CHECK(out && !strstr(out, "image budget: 0 +")
              && strstr(out, "image budget: 4294967295 + 68 >"),
          "encoded_cost: at the bound accepted, then full");
    free(out);
}

/* -------------------------------------- frees of referenced images (10.5) */

static void sb_idata0(sbuf *s, unsigned long id)
{
    sb_begin(s, SW_OP_IMAGE_DATA);
    sb_u32(s, id);
    sb_u32(s, 0);
    sb_u32(s, 0);                 /* 4 bytes: a 1x1 RGB555 pixel 0, or a 1x1 mask */
    sb_end(s);
}

/* A held 1x1 image: RGB555, or MASK1 when mask. */
static void sb_image1(sbuf *s, unsigned long id, int mask)
{
    sb_register(s, id, 1, 1, mask ? SW_PF_MASK1 : SW_PF_RGB555, SW_CODEC_RAW, 4, 4);
    sb_idata0(s, id);
}

static void sb_draw(sbuf *s, int mask, unsigned long oid, unsigned long image_id)
{
    sb_header(s, mask ? SW_OP_DRAW_MASK : SW_OP_DRAW_IMAGE, oid, 0, oid, 0);
    sb_u32(s, image_id);
    if (mask)
        sb_u32(s, 0);             /* colour */
    sb_rect(s, 0, 0, 64, 64);
    sb_end(s);
}

static void sb_free(sbuf *s, unsigned long id)
{
    sb_begin(s, SW_OP_FREE_IMAGE);
    sb_u32(s, id);
    sb_end(s);
}

static const char REF_META[] =
    "#! direction=s2c preamble=no max_message=65536 pixel_format=2 features=9";
#define REF_CUR_TEXT(n) "image " n " freed although the document being sent refers to it"
#define REF_LAST_TEXT(n) "image " n " freed outside a document although the last document refers to it"

/* Strict session over sb: whether it ran to the end, the responses sent, and
 * the image accounting at the end. */
static int ref_strict(const sbuf *sb, unsigned *responses, sw_wide *used_end, int *held1)
{
    sw_session ses;
    sw_session_params sp;
    sw_allocator a;
    sw_testalloc ta;
    unsigned long off = 0;
    size_t used;
    int ev = SW_EV_NEED_INPUT;
    sw_meta_session(REF_META, &sp, meta_fonts, sizeof(meta_fonts));
    sp.dec.strict = 1;
    *responses = 0;
    sw_testalloc_init(&ta, &a);
    if (sw_session_init(&ses, &a, &sp) != SW_OK)
        return 0;
    while (off < sb->n && ev != SW_EV_FATAL) {
        ev = sw_session_feed(&ses, sb->b + off, (size_t)(sb->n - off), &used);
        off += (unsigned long)used;
        *responses += ses.nresp;
    }
    *used_end = ses.image_used;
    *held1 = sw_session_image(&ses, 1) != 0;
    sw_session_release(&ses);
    CHECK(ta.live == 0 && ta.errors == 0, "free referenced: no leak");
    return ev != SW_EV_FATAL && off == sb->n;
}

static void test_free_referenced(void)
{
    sbuf sb;
    char *out, *o2;
    unsigned resp;
    sw_wide u;
    int held, mask;
    unsigned long id;

    /* 1, 2: inside a document, after a DRAW_IMAGE or a DRAW_MASK; a strict client
       neither stops nor answers, and releases the image (12: byte at a time too) */
    for (mask = 0; mask < 2; mask++) {
        memset(&sb, 0, sizeof(sb));
        sb_doc(&sb, 32);
        sb_image1(&sb, 1, mask);
        sb_draw(&sb, mask, 1, 1);
        sb_free(&sb, 1);
        sb_enddoc(&sb, 1);
        out = describe_meta(REF_META, &sb);
        CHECK(out && strstr(out, "  !! " REF_CUR_TEXT("1") "\n"), "free referenced: current document");
        CHECK(out && strstr(out, "-- 6 frames, 1 problems"), "free referenced: the only problem");
        if (!mask) {
            sw_session_params sp;
            sw_meta_session(REF_META, &sp, meta_fonts, sizeof(meta_fonts));
            o2 = describe_stream_s(&sb, &sp, SW_FEED_BYTES);
            CHECK(out && o2 && strcmp(out, o2) == 0, "free referenced: byte at a time");
            free(o2);
        }
        free(out);
        CHECK(ref_strict(&sb, &resp, &u, &held) && resp == 0 && u.hi == 0 && u.lo == 0 && !held,
              "free referenced: strict client runs on, no answer, image released");
    }

    /* 3: a transition: the new document may free an image only the last one names */
    memset(&sb, 0, sizeof(sb));
    sb_doc(&sb, 32);
    sb_image1(&sb, 1, 0);
    sb_draw(&sb, 0, 1, 1);
    sb_enddoc(&sb, 1);
    sb_doc(&sb, 0);
    sb_free(&sb, 1);
    sb_enddoc(&sb, 0);
    out = describe_meta(REF_META, &sb);
    CHECK(out && !strstr(out, "freed"), "free referenced: allowed in a transition");
    free(out);

    /* 4, 7: outside a document, the last document names it; an END_DOCUMENT without
       BEGIN_DOCUMENT in between changes nothing */
    for (mask = 0; mask < 2; mask++) {
        memset(&sb, 0, sizeof(sb));
        sb_doc(&sb, 32);
        sb_image1(&sb, 1, 0);
        sb_draw(&sb, 0, 1, 1);
        sb_enddoc(&sb, 1);
        if (mask)
            sb_enddoc(&sb, 0);
        sb_free(&sb, 1);
        out = describe_meta(REF_META, &sb);
        CHECK(out && strstr(out, "  !! " REF_LAST_TEXT("1") "\n"),
              mask ? "free referenced: END without BEGIN changes nothing"
                   : "free referenced: outside a document");
        if (!mask) {
            sw_session_params sp;
            sw_meta_session(REF_META, &sp, meta_fonts, sizeof(meta_fonts));
            o2 = describe_stream_s(&sb, &sp, SW_FEED_BYTES);
            CHECK(out && o2 && strcmp(out, o2) == 0, "free referenced: outside, byte at a time");
            free(o2);
            CHECK(ref_strict(&sb, &resp, &u, &held) && resp == 0 && !held,
                  "free referenced: outside, strict client runs on");
        }
        free(out);
    }

    /* 5: "will refer to": a free before the reference is not detected here */
    memset(&sb, 0, sizeof(sb));
    sb_doc(&sb, 32);
    sb_image1(&sb, 1, 0);
    sb_free(&sb, 1);
    sb_draw(&sb, 0, 1, 1);
    sb_enddoc(&sb, 1);
    out = describe_meta(REF_META, &sb);
    CHECK(out && !strstr(out, "freed although") && strstr(out, "image 1"),
          "free referenced: a later reference is not detected");
    free(out);

    /* 6: a BEGIN_DOCUMENT inside a document abandons the open one's references */
    memset(&sb, 0, sizeof(sb));
    sb_doc(&sb, 32);
    sb_image1(&sb, 1, 0);
    sb_draw(&sb, 0, 1, 1);
    sb_doc(&sb, 0);
    sb_free(&sb, 1);
    sb_enddoc(&sb, 0);
    out = describe_meta(REF_META, &sb);
    CHECK(out && !strstr(out, "freed although"), "free referenced: abandoned document");
    free(out);
    memset(&sb, 0, sizeof(sb));
    sb_doc(&sb, 32);
    sb_image1(&sb, 1, 0);
    sb_draw(&sb, 0, 1, 1);
    sb_doc(&sb, 0);
    sb_enddoc(&sb, 0);
    sb_free(&sb, 1);
    out = describe_meta(REF_META, &sb);
    CHECK(out && !strstr(out, "freed outside"), "free referenced: abandoned, never the last document");
    free(out);

    /* 8: objects dropped after DOCUMENT_OVERFLOW (cost beyond the announced 0) still refer */
    memset(&sb, 0, sizeof(sb));
    sb_doc(&sb, 0);
    sb_image1(&sb, 1, 0);
    sb_draw(&sb, 0, 1, 1);
    sb_free(&sb, 1);
    sb_enddoc(&sb, 1);
    out = describe_meta(REF_META, &sb);
    CHECK(out && strstr(out, "objects cost 32 but BEGIN_DOCUMENT announced 0") && strstr(out, REF_CUR_TEXT("1")),
          "free referenced: dropped objects refer");
    free(out);

    /* 9: a reference whatever the kind check (checker mode) */
    for (mask = 0; mask < 2; mask++) {
        memset(&sb, 0, sizeof(sb));
        sb_image1(&sb, 1, !mask);   /* DRAW_IMAGE of a mask, DRAW_MASK of a pixel image */
        sb_doc(&sb, 32);
        sb_draw(&sb, mask, 1, 1);
        sb_free(&sb, 1);
        sb_enddoc(&sb, 1);
        out = describe_meta(REF_META, &sb);
        CHECK(out && strstr(out, REF_CUR_TEXT("1")), "free referenced: kind mismatch refers");
        free(out);
    }

    /* 10: ids not held make no reference: refused (kept and forgotten) and stale */
    memset(&sb, 0, sizeof(sb));
    sb_doc(&sb, 64);
    for (id = 1; id <= 17; id++)
        sb_register(&sb, id, 1, 1, SW_PF_RGB555, SW_CODEC_RAW, 4, 4);
    sb_draw(&sb, 0, 1, 1);          /* forgotten refusal: stale */
    sb_draw(&sb, 0, 2, 17);         /* recorded refusal */
    sb_free(&sb, 1);
    sb_free(&sb, 17);
    sb_enddoc(&sb, 2);
    out = describe_meta("#! direction=s2c preamble=no max_message=65536 pixel_format=2 "
                        "features=9 image_budget=60", &sb);
    CHECK(out && !strstr(out, "freed although") && strstr(out, "note: image 17 was refused: FREE_IMAGE ignored")
              && strstr(out, "FREE_IMAGE for image 1, which is not registered"),
          "free referenced: ids not held make no reference");
    free(out);

    /* 11: a slot reused by a new image carries no flag over */
    memset(&sb, 0, sizeof(sb));
    sb_doc(&sb, 32);
    sb_image1(&sb, 1, 0);
    sb_draw(&sb, 0, 1, 1);
    sb_enddoc(&sb, 1);
    sb_doc(&sb, 0);
    sb_free(&sb, 1);                /* transition: allowed */
    sb_image1(&sb, 2, 0);           /* the freed slot, reused */
    sb_enddoc(&sb, 0);
    sb_free(&sb, 2);                /* outside: the last document did not name 2 */
    out = describe_meta("#! direction=s2c preamble=no max_message=65536 pixel_format=2 "
                        "features=9 max_images=1", &sb);
    CHECK(out && !strstr(out, "freed"), "free referenced: no flag carried by a reused slot");
    free(out);

    /* 13: a free ends the id's references; re-registering the id (a violation,
       checker mode) starts without them, while re-registering a held id keeps them */
    for (mask = 0; mask < 2; mask++) {
        memset(&sb, 0, sizeof(sb));
        sb_doc(&sb, 32);
        sb_image1(&sb, 1, 0);
        sb_draw(&sb, 0, 1, 1);
        if (!mask)
            sb_free(&sb, 1);            /* reported */
        sb_image1(&sb, 1, 0);           /* id not above the highest: violation */
        sb_free(&sb, 1);
        sb_enddoc(&sb, 1);
        out = describe_meta(REF_META, &sb);
        o2 = out ? strstr(out, REF_CUR_TEXT("1")) : 0;
        CHECK(o2 && (mask ? 1 : !strstr(o2 + 1, REF_CUR_TEXT("1"))),
              mask ? "free referenced: a held id re-registered keeps its references"
                   : "free referenced: a free ends the references of its id");
        free(out);
    }
}

static void test_scroll(void)
{
    static sw_u8 b[4096];
    char got[32];
    sw_params p;
    unsigned long at;
    const sw_u16 SCROLL = SW_FEATURE_BIT(SW_FEAT_SCROLL_POSITION);

    dl_params(&p, SCROLL);
    p.strict = 0;
    /* FRAGMENT before any document, INITIAL, FRAGMENT now, stale, unseen */
    at = put_scroll(b, 0, 1, 0, 64, 1, 0, "");
    at = put_doc(b, at, 1, 0);
    at = put_scroll(b, at, 1, 0, 800 * 64, 0, 0, "");
    at = put_doc(b, at, 1, 1);
    at = put_scroll(b, at, 1, 0, 64, 1, 0, "http://a.invalid/#x");
    at = put_scroll(b, at, 1, 0, 0, 1, 1, "http://a.invalid/#y");
    at = put_doc(b, at, 2, 0);
    at = put_doc(b, at, 2, 1);
    at = put_scroll(b, at, 1, 0, 64, 1, 0, "");
    at = put_scroll(b, at, 3, 0, 64, 1, 0, "");
    scroll_run(&p, b, at, got);
    CHECK(strcmp(got, "312233") == 0, "scroll: dispositions");

    /* the INITIAL count is per document: a new BEGIN_DOCUMENT resets it */
    at = put_doc(b, 0, 1, 0);
    at = put_scroll(b, at, 1, 0, 64, 0, 0, "");
    at = put_doc(b, at, 2, 0);       /* BEGIN inside a document: a violation, ignored here */
    at = put_scroll(b, at, 2, 0, 64, 0, 0, "");
    at = put_doc(b, at, 2, 1);
    scroll_run(&p, b, at, got);
    CHECK(strcmp(got, "11") == 0, "scroll: INITIAL count per document");

    /* each violation: not applied; strict mode stops at it */
    {
        static const struct { long x, y; int reason, flags; const char *url; int inside; } bad[] = {
            { 0, -1, 1, 0, "", 0 }, { -64, 0, 1, 0, "", 0 }, { 0, 0, 2, 0, "", 0 },
            { 0, 0, 255, 0, "", 0 }, { 0, 0, 1, 2, "", 0 }, { 0, 0, 1, 0x80, "", 0 },
            { 0, 0, 0, 0, "", 0 }, { 0, 0, 1, 0, "", 1 }, { 0, 0, 0, 1, "", 1 },
            { 0, 0, 0, 0, "http://a.invalid/", 1 }, { 0, 0, 1, 0, "http://a.invalid/\x7f\x80", 0 }
        };
        int k, ok_lax = 1, ok_strict = 1;
        for (k = 0; k < (int)(sizeof(bad) / sizeof(bad[0])); k++) {
            at = put_doc(b, 0, 1, 0);
            if (!bad[k].inside)
                at = put_doc(b, at, 1, 1);
            at = put_scroll(b, at, 1, bad[k].x, bad[k].y, bad[k].reason, bad[k].flags, bad[k].url);
            p.strict = 0;
            scroll_run(&p, b, at, got);
            if (strcmp(got, "0") != 0)
                ok_lax = 0;
            p.strict = 1;
            scroll_run(&p, b, at, got);
            if (strcmp(got, "F") != 0)
                ok_strict = 0;
        }
        CHECK(ok_lax, "scroll: violations are not applied");
        CHECK(ok_strict, "scroll: strict mode stops at a violation");
    }
    /* a url of 1025 bytes; 1024 is valid */
    {
        static char url[1026];
        memset(url, 'a', 1025);
        url[1025] = 0;
        at = put_doc(b, 0, 1, 0);
        at = put_doc(b, at, 1, 1);
        at = put_scroll(b, at, 1, 0, 0, 1, 0, url);
        p.strict = 1;
        scroll_run(&p, b, at, got);
        CHECK(strcmp(got, "F") == 0, "scroll: url of 1025 bytes");
        url[1024] = 0;
        at = put_doc(b, 0, 1, 0);
        at = put_doc(b, at, 1, 1);
        at = put_scroll(b, at, 1, 0, 0, 1, 0, url);
        scroll_run(&p, b, at, got);
        CHECK(strcmp(got, "2") == 0, "scroll: url of 1024 bytes");
    }
    /* truncated and over-long payloads */
    at = put_doc(b, 0, 1, 0);
    at = put_doc(b, at, 1, 1);
    at = put_hdr(b, at, SW_OP_SCROLL_TO, 15);
    memset(b + at, 0, 15);
    at += 15;
    p.strict = 0;
    scroll_run(&p, b, at, got);
    CHECK(strcmp(got, "F") == 0, "scroll: truncated payload is fatal");
    at = put_doc(b, 0, 1, 0);
    at = put_doc(b, at, 1, 1);
    at = put_hdr(b, at, SW_OP_SCROLL_TO, 17);
    memset(b + at, 0, 17);
    b[at + 12] = 1;                  /* FRAGMENT, empty url, then one byte more */
    at += 17;
    scroll_run(&p, b, at, got);
    CHECK(strcmp(got, "0") == 0, "scroll: a trailing byte is a violation");

    /* without the feature: a violation, fatal in strict mode */
    dl_params(&p, 0);
    at = put_doc(b, 0, 1, 0);
    at = put_doc(b, at, 1, 1);
    at = put_scroll(b, at, 1, 0, 64, 1, 0, "");
    scroll_run(&p, b, at, got);
    CHECK(strcmp(got, "F") == 0, "scroll: without SCROLL_POSITION, strict");
    p.strict = 0;
    scroll_run(&p, b, at, got);
    CHECK(strcmp(got, "0") == 0, "scroll: without SCROLL_POSITION, not applied");
}

/* ------------------------------------------------------------------ masks */

static unsigned long put_register(sw_u8 *b, unsigned long at, unsigned long id, unsigned w,
                                  unsigned h, unsigned fmt, unsigned long size)
{
    at = put_hdr(b, at, SW_OP_REGISTER_IMAGE, 20);
    at = put_le(b, at, id, 4);
    at = put_le(b, at, w, 2);
    at = put_le(b, at, h, 2);
    at = put_le(b, at, fmt, 1);
    at = put_le(b, at, SW_CODEC_RAW, 1);
    at = put_le(b, at, 0, 2);
    at = put_le(b, at, size, 4);
    return put_le(b, at, size, 4);
}

static unsigned long put_idata(sw_u8 *b, unsigned long at, unsigned long id, unsigned long off,
                              const sw_u8 *p, unsigned long n)
{
    at = put_hdr(b, at, SW_OP_IMAGE_DATA, 8 + n);
    at = put_le(b, at, id, 4);
    at = put_le(b, at, off, 4);
    memcpy(b + at, p, (size_t)n);
    return at + n;
}

/* DRAW_MASK at whole pixels (x, y) of w x h, colour rgb, in layer parent. */
static unsigned long put_mask(sw_u8 *b, unsigned long at, unsigned long oid, unsigned long parent,
                              unsigned long id, unsigned long rgb, long x, long y, long w, long h)
{
    at = put_hdr(b, at, SW_OP_DRAW_MASK, 37);
    at = put_le(b, at, oid, 4);
    at = put_le(b, at, parent, 4);
    at = put_le(b, at, oid, 4);
    at = put_le(b, at, 0, 1);
    at = put_le(b, at, id, 4);
    at = put_le(b, at, rgb & 0xFFFFFFUL, 4);
    at = put_le(b, at, (unsigned long)(x * 64) & 0xFFFFFFFFUL, 4);
    at = put_le(b, at, (unsigned long)(y * 64) & 0xFFFFFFFFUL, 4);
    at = put_le(b, at, (unsigned long)(w * 64) & 0xFFFFFFFFUL, 4);
    return put_le(b, at, (unsigned long)(h * 64) & 0xFFFFFFFFUL, 4);
}

/* BEGIN_DOCUMENT announcing cost, or END_DOCUMENT with count objects. */
static unsigned long put_doc2(sw_u8 *b, unsigned long at, unsigned long rev, int end,
                              unsigned long n)
{
    at = put_doc(b, at, rev, end);
    put_le(b, at - 8, n, 4);                 /* END object_count / BEGIN cost */
    return at;
}

typedef struct mask_run {
    int fatal;
    sw_u16 problem;          /* the stop's problem */
    int missing;             /* SW_P_MASK_MISSING reports */
} mask_run;

static void mask_on_problem(void *user, const sw_problem *p)
{
    mask_run *r = (mask_run *)user;
    if (p->code == SW_P_MASK_MISSING)
        r->missing++;
}

/* Feeds b[0..n) to a strict session with the given features and image cache;
 * keep: leave the session initialized for inspection. */
static void mask_session(sw_session *s, sw_allocator *a, sw_u16 features, sw_u32 cache,
                         const sw_u8 *b, unsigned long n, mask_run *r)
{
    sw_session_params sp;
    size_t used;
    unsigned long pos = 0;
    int ev;
    memset(r, 0, sizeof(*r));
    sw_session_params_default(&sp);
    sp.dec.preamble = 0;
    sp.dec.strict = 1;
    sp.dec.features = features;
    sp.dec.pixel_format = SW_PF_RGB555;
    sp.dec.on_problem = mask_on_problem;
    sp.dec.problem_user = r;
    sp.image_budget = cache;
    sp.budget_check = (sw_u8)(cache != SW_NO_LIMIT);
    sw_sink_default(&sp.sink);
    if (sw_session_init(s, a, &sp) != SW_OK) {
        CHECK(0, "masks: session init");
        return;
    }
    while (pos < n) {
        ev = sw_session_feed(s, b + pos, (sw_size)(n - pos), &used);
        pos += (unsigned long)used;
        if (ev == SW_EV_FATAL) {
            r->fatal = 1;
            r->problem = s->fatal.problem;
            break;
        }
        if (ev == SW_EV_NEED_INPUT)
            break;
    }
}

static void test_masks(void)
{
    static sw_u8 b[4096];
    static const sw_u8 m1[12] = { 0xac, 0xe8, 0, 0, 0x7f, 0xf0, 0, 0, 0x80, 0x08, 0, 0 };
    static const sw_u8 m2[4] = { 0x1b, 0xe0, 0, 0 };
    static const sw_u8 px[4] = { 0xff, 0x7f, 0, 0 };
    const sw_u16 MASKS = SW_FEATURE_BIT(SW_FEAT_MASKS);
    const sw_u16 BOTH = (sw_u16)(MASKS | SW_FEATURE_BIT(SW_FEAT_MASKS_2BPP));
    sw_session s;
    sw_allocator a;
    sw_testalloc ta;
    mask_run r;
    unsigned long at, v, c, d, bad = 0;
    unsigned i;
    sw_wide w;
    const sw_image *im;
    const sw_doc *doc;
    const sw_rec *rec;
    sw_iter it;
    sw_hit hit;
    sw_u32 live0;

    /* formats and sizes (9.9.1) */
    CHECK(sw_resource_bpp(SW_PF_MASK1) == 1 && sw_resource_bpp(SW_PF_MASK2) == 2
          && sw_resource_bpp(SW_PF_RGB888) == 24 && sw_resource_bpp(5) == 0,
          "masks: resource bits per pixel");
    CHECK(sw_format_bpp(SW_PF_MASK1) == 0 && sw_format_bpp(SW_PF_MASK2) == 0,
          "masks: coverage formats are not pixel formats");
    CHECK(sw_format_is_mask(8) && sw_format_is_mask(9) && !sw_format_is_mask(1)
          && !sw_format_is_mask(10), "masks: kinds");
    w = sw_image_data_size(65535, 65535, SW_PF_MASK2);
    CHECK(w.hi == 0 && w.lo == 1073725440UL, "masks: largest MASK2 data_size");
    w = sw_image_data_size(65535, 65535, SW_PF_MASK1);
    CHECK(w.hi == 0 && w.lo == 536862720UL, "masks: largest MASK1 data_size");
    w = sw_image_data_size(13, 3, SW_PF_MASK1);
    CHECK(w.lo == 12, "masks: MASK1 13x3 stride 4");
    w = sw_image_data_size(17, 1, SW_PF_MASK2);
    CHECK(w.lo == 8, "masks: MASK2 17x1 stride 8");

    /* coverage values (vector 48 and 46) */
    {
        static const sw_u8 want2[6] = { 0, 1, 2, 3, 3, 2 };
        static const char *rows[3] = { "1010110011101", "0111111111110", "1000000000001" };
        unsigned y;
        for (i = 0; i < 6; i++)
            CHECK(sw_mask_value(m2, SW_PF_MASK2, i) == want2[i], "masks: MASK2 value");
        for (y = 0; y < 3; y++)
            for (i = 0; i < 13; i++)
                CHECK(sw_mask_value(m1 + 4 * y, SW_PF_MASK1, i) == (sw_u8)(rows[y][i] - '0'),
                      "masks: MASK1 value");
    }

    /* the reference value R (9.9.5), every input */
    for (v = 0; v < 4; v++)
        for (c = 0; c < 256; c++)
            for (d = 0; d < 256; d++)
                if (sw_mask_mix((sw_u8)v, (sw_u8)c, (sw_u8)d) != (v * c + (3 - v) * d + 1) / 3)
                    bad++;
    CHECK(bad == 0, "masks: R for every v, c, d");
    CHECK(sw_mask_mix(1, 255, 0) == 85 && sw_mask_mix(2, 255, 0) == 170
          && sw_mask_mix(0, 9, 200) == 200 && sw_mask_mix(3, 9, 200) == 9, "masks: R values");

    /* storage: compact data, image cost, records, hit testing */
    sw_testalloc_init(&ta, &a);
    at = put_doc2(b, 0, 1, 0, 96);
    at = put_register(b, at, 20, 13, 3, SW_PF_MASK1, 12);
    at = put_idata(b, at, 20, 0, m1, 8);
    at = put_idata(b, at, 20, 8, m1 + 8, 4);
    at = put_register(b, at, 30, 6, 1, SW_PF_MASK2, 4);
    at = put_idata(b, at, 30, 0, m2, 4);
    at = put_hdr(b, at, SW_OP_LAYER, 39);              /* a FIXED layer holding only a mask */
    at = put_le(b, at, 1, 4); at = put_le(b, at, 0, 4); at = put_le(b, at, 1, 4);
    at = put_le(b, at, 0, 1);
    at = put_le(b, at, 0, 4); at = put_le(b, at, 0, 4);
    at = put_le(b, at, 640UL * 64, 4); at = put_le(b, at, 40UL * 64, 4);
    at = put_le(b, at, 1, 1); at = put_le(b, at, 0, 1);
    at = put_le(b, at, 0, 4); at = put_le(b, at, 0, 4);
    at = put_mask(b, at, 2, 1, 20, 0x800000UL, 10, 20, 13, 3);   /* colour 0, 0, 128 */
    at = put_mask(b, at, 3, 0, 30, 0x0000C8UL, 0, 100, 6, 1);
    at = put_doc2(b, at, 1, 1, 3);
    mask_session(&s, &a, BOTH, 64 + 12 + 64 + 4, b, at, &r);
    CHECK(!r.fatal && r.missing == 0, "masks: valid stream accepted");
    im = sw_session_image(&s, 20);
    CHECK(im && im->format == SW_PF_MASK1 && im->decoded_size == 12
          && im->status == SW_IS_AVAILABLE
          && memcmp(im->handle, m1, 12) == 0, "masks: MASK1 stored compactly");
    im = sw_session_image(&s, 30);
    CHECK(im && im->format == SW_PF_MASK2 && im->decoded_size == 4
          && im->status == SW_IS_AVAILABLE,
          "masks: MASK2 stored compactly");
    CHECK(s.image_used.hi == 0 && s.image_used.lo == 64 + 12 + 64 + 4,
          "masks: image cost at the compact size fills the image budget exactly");
    doc = sw_session_document(&s);
    i = 0;
    for (rec = doc ? sw_doc_first(doc, &it) : 0; rec; rec = sw_doc_next(&it)) {
        if (rec->type == SW_REC_MASK) {
            const sw_rec_mask *mk = (const sw_rec_mask *)sw_rec_body(rec);
            if (i == 0)
                CHECK(mk->image_id == 20 && mk->r == 0 && mk->g == 0 && mk->b == 128
                      && mk->dest.x == 640 && mk->dest.w == 13 * 64 && rec->layer == 1,
                      "masks: record of the first DRAW_MASK");
            else
                CHECK(mk->image_id == 30 && mk->r == 200 && rec->layer == 0,
                      "masks: record of the second DRAW_MASK");
            i++;
        }
    }
    CHECK(i == 2, "masks: two mask records");
    CHECK(!sw_hit_test(doc, 0, 12, 21, &hit), "masks: a mask does not take the pointer");
    sw_session_release(&s);
    CHECK(ta.live == 0, "masks: no leak");

    /* the mask's storage is charged at its compact size */
    sw_testalloc_init(&ta, &a);
    at = put_doc(b, 0, 1, 0);
    mask_session(&s, &a, MASKS, SW_NO_LIMIT, b, at, &r);
    live0 = s.mem.live;
    at = put_register(b, 0, 7, 4000, 1000, SW_PF_MASK1, 500UL * 1000);
    {
        size_t used;
        sw_session_feed(&s, b, (sw_size)at, &used);
    }
    CHECK(sw_session_image(&s, 7) != 0
          && s.mem.live - live0 == sw_mem_charge(&s.mem, 500UL * 1000),
          "masks: default sink charges encoded_size");
    sw_session_release(&s);
    CHECK(ta.live == 0, "masks: no leak (charge)");

    /* strict mode: violations stop; a missing mask does not */
    {
        struct { const char *what; sw_u16 features; int kind; sw_u16 problem; } cases[] = {
            { "DRAW_MASK without MASKS", SW_FEATURE_BIT(SW_FEAT_STICKY_LAYERS), 0, SW_P_FEATURE_MISSING },
            { "MASK1 without MASKS", SW_FEATURE_BIT(SW_FEAT_STICKY_LAYERS), 1, SW_P_IMAGE_MASK_FEATURE },
            { "MASK2 without MASKS_2BPP", 0, 2, SW_P_IMAGE_MASK_FEATURE },
            { "DRAW_MASK of a pixel image", 0, 3, SW_P_DRAW_MASK_PIXEL },
            { "DRAW_IMAGE of a mask", 0, 4, SW_P_DRAW_IMAGE_MASK },
            { "DRAW_MASK before all data", 0, 5, SW_P_MASK_INCOMPLETE },
            { "DRAW_MASK of another size", 0, 6, SW_P_MASK_SIZE },
            { "dest past the fx range", 0, 7, SW_P_MASK_DEST_RANGE },
            { "missing mask", 0, 8, 0 }
        };
        for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            sw_u16 f = cases[i].features ? cases[i].features : MASKS;
            int objs = cases[i].kind == 1 || cases[i].kind == 2 ? 0 : 1;
            at = put_doc2(b, 0, 1, 0, 32UL * objs);
            switch (cases[i].kind) {
            case 0:
                at = put_mask(b, at, 1, 0, 99, 0, 0, 0, 1, 1);
                break;
            case 1:
                at = put_register(b, at, 1, 8, 1, SW_PF_MASK1, 4);
                break;
            case 2:
                at = put_register(b, at, 1, 4, 1, SW_PF_MASK2, 4);
                break;
            case 3:
                at = put_register(b, at, 1, 1, 1, SW_PF_RGB555, 4);
                at = put_idata(b, at, 1, 0, px, 4);
                at = put_mask(b, at, 1, 0, 1, 0, 0, 0, 1, 1);
                break;
            case 4:
                at = put_register(b, at, 1, 1, 1, SW_PF_MASK1, 4);
                at = put_idata(b, at, 1, 0, px, 4);
                at = put_hdr(b, at, SW_OP_DRAW_IMAGE, 33);
                at = put_le(b, at, 1, 4); at = put_le(b, at, 0, 4); at = put_le(b, at, 1, 4);
                at = put_le(b, at, 0, 1); at = put_le(b, at, 1, 4);
                at = put_le(b, at, 0, 4); at = put_le(b, at, 0, 4);
                at = put_le(b, at, 64, 4); at = put_le(b, at, 64, 4);
                break;
            case 5:
                at = put_register(b, at, 1, 8, 2, SW_PF_MASK1, 8);
                at = put_idata(b, at, 1, 0, px, 4);
                at = put_mask(b, at, 1, 0, 1, 0, 0, 0, 8, 2);
                break;
            case 6:
                at = put_register(b, at, 1, 8, 1, SW_PF_MASK1, 4);
                at = put_idata(b, at, 1, 0, px, 4);
                at = put_mask(b, at, 1, 0, 1, 0, 0, 0, 9, 1);
                break;
            case 7:
                at = put_register(b, at, 1, 8, 1, SW_PF_MASK1, 4);
                at = put_idata(b, at, 1, 0, px, 4);
                at = put_mask(b, at, 1, 0, 1, 0, 33554431L, 0, 8, 1);
                break;
            default:
                at = put_mask(b, at, 1, 0, 42, 0, 0, 0, 1, 1);
                break;
            }
            at = put_doc2(b, at, 1, 1, objs);
            sw_testalloc_init(&ta, &a);
            mask_session(&s, &a, f, SW_NO_LIMIT, b, at, &r);
            if (cases[i].problem)
                CHECK(r.fatal && r.problem == cases[i].problem && s.fatal.client_error
                      == SW_ERR_PROTOCOL_VIOLATION, cases[i].what);
            else
                CHECK(!r.fatal && r.missing == 1, cases[i].what);
            sw_session_release(&s);
            CHECK(ta.live == 0, "masks: no leak (strict)");
        }
    }
    printf("masks: formats, coverage, R, compact storage, records, strict mode\n");
}

/* Protocol 0.5 interaction (9.5, 10.11): records keep the region's target,
 * flags and value; strict mode accepts the valid streams and stops on the
 * first fault of the invalid ones. */
static void test_interaction(void)
{
    sw_session s;
    sw_allocator a;
    sw_testalloc ta;
    mask_run r;
    const sw_vector *v;
    const sw_doc *doc;
    const sw_rec *rec;
    sw_iter it;
    int n = 0, ok = 1;
    sw_u16 feats = (sw_u16)(SW_FEATURE_BIT(SW_FEAT_SCROLL_POSITION) | SW_FEATURE_BIT(SW_FEAT_INTERACTION));
    v = vector_named("83_");
    sw_testalloc_init(&ta, &a);
    mask_session(&s, &a, feats, SW_NO_LIMIT, v->bin, v->bin_len, &r);
    CHECK(!r.fatal, "interaction: vector 83 accepted in strict mode");
    doc = sw_session_document(&s);
    for (rec = doc ? sw_doc_first(doc, &it) : 0; rec; rec = sw_doc_next(&it)) {
        const sw_rec_region *g;
        if (rec->type != SW_REC_REGION)
            continue;
        g = (const sw_rec_region *)sw_rec_body(rec);
        n++;
        if (g->target_node != 100UL + (sw_u32)n)
            ok = 0;
        if (n == 4 && !(g->kind == SW_RK_TEXT_INPUT && g->action == SW_RA_TEXT_ENTRY && g->flags == 0
                        && g->text_len == 4 && memcmp(sw_rec_bytes(rec), "caf\xe9", 4) == 0))
            ok = 0;
        if (n == 5 && g->flags != (SW_RF_MULTILINE | SW_RF_TRUNCATED | SW_RF_LOSSY))
            ok = 0;
        if (n == 6 && (g->flags != SW_RF_PASSWORD || g->text_len != 0))
            ok = 0;
        if (n == 3 && g->flags != (SW_RF_CHECKED | SW_RF_RADIO))
            ok = 0;
    }
    CHECK(n == 7 && ok, "interaction: region records keep target_node, flags and value");
    sw_session_release(&s);
    CHECK(ta.live == 0, "interaction: no leak");
    v = vector_named("89_");
    mask_session(&s, &a, feats, SW_NO_LIMIT, v->bin, v->bin_len, &r);
    CHECK(!r.fatal, "interaction: vector 89 (every outcome) accepted in strict mode");
    sw_session_release(&s);
    v = vector_named("90_");
    mask_session(&s, &a, feats, SW_NO_LIMIT, v->bin, v->bin_len, &r);
    CHECK(r.fatal && r.problem == SW_P_RESULT_INSIDE_DOCUMENT, "interaction: a result inside a document stops");
    sw_session_release(&s);
    v = vector_named("93_");
    mask_session(&s, &a, SW_FEATURE_BIT(SW_FEAT_SCROLL_POSITION), SW_NO_LIMIT, v->bin, v->bin_len, &r);
    CHECK(r.fatal && r.problem == SW_P_REGION_FEATURE, "interaction: a BUTTON without the feature stops");
    sw_session_release(&s);
    CHECK(ta.live == 0 && ta.errors == 0, "interaction: no leak after the strict runs");
    if (!quiet)
        printf("  sizeof(sw_rec_region) %u\n", (unsigned)sizeof(sw_rec_region));
}

int main(int argc, char **argv)
{
    int applicable = 0, not_applicable = 0, i;
    unsigned long points = 0, cases = 0, one = 1;
    clock_t t0;
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-q") == 0) {
            quiet = 1;
        } else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            if (!freopen(argv[++i], "w", stdout))
                return usage();
        } else if (strcmp(argv[i], "-e") == 0 && i + 1 < argc) {
            if (!freopen(argv[++i], "w", stderr))
                return usage();
        } else {
            return usage();
        }
    }
    /* line buffering: the output so far survives a crash */
    setvbuf(stdout, 0, _IOLBF, BUFSIZ);
    t0 = clock();
    printf("libsplitweb 2.5a and 2.5b tests\n");
    printf("platform: int %u, long %u, size_t %u, pointer %u bytes; %s-endian\n",
           (unsigned)sizeof(int), (unsigned)sizeof(long), (unsigned)sizeof(size_t),
           (unsigned)sizeof(void *), *(unsigned char *)&one ? "little" : "big");
    test_units();
    test_conformance(&applicable, &not_applicable);
    printf("conformance: %d vectors applicable (s2c), %d not applicable (c2s)\n",
           applicable, not_applicable);
    test_session_conformance();
    printf("session conformance: complete descriptions\n");
    for (session_mode = 0; session_mode < 2; session_mode++) {
        const char *w = session_mode ? "session" : "decoder";
        points = 0;
        test_fragmentation(1000);
        printf("%s fragmentation: byte-at-a-time and 1000 random chunkings per vector\n", w);
        test_truncation();
        printf("%s truncation: every prefix of every vector\n", w);
        test_alloc_failure(&points);
        printf("%s allocation failure: %lu injected failures\n", w, points);
        test_budgets();
        printf("%s memory budgets: 1 byte up to each vector's peak\n", w);
    }
    session_mode = 0;
    test_strict();
    test_handshake_end();
    test_placeholder_negatives();
    printf("strict mode: checked\n");
    test_malformed(&cases);
    printf("malformed input: %lu synthetic streams, 3 feeding patterns each\n", cases);
    test_session_regressions();
    printf("session regressions: checked\n");
    test_render_units();
    test_render_document();
    printf("rendering helpers: checked\n");
    test_encoders();
    printf("encoders: c2s vectors byte for byte, ranges and limits\n");
    test_downloads();
    printf("downloads: streaming, credit, races, exact version and feature negotiation\n");
    test_scroll();
    test_masks();
    test_images();
    test_free_referenced();
    printf("frees of referenced images (10.5): current, last, transitions, strict\n");
    printf("images 0.4: walker spans, refusal record, wide costs\n");
    printf("scroll position: dispositions, violations, strict mode, feature gate\n");
    test_interaction();
    printf("interaction 0.5: region records, outcomes, strict stops\n");
    test_lifecycle();
    test_codec(check);
    test_store(check);
    if (!quiet)
        measurements();
    if (t0 != (clock_t)-1) {
        /* integer only: the test program, like the library, needs no FPU */
        unsigned long ticks = (unsigned long)(clock() - t0), ms;
        if ((unsigned long)CLOCKS_PER_SEC >= 1000UL)
            ms = ticks / ((unsigned long)CLOCKS_PER_SEC / 1000UL);
        else
            ms = ticks * (1000UL / (unsigned long)CLOCKS_PER_SEC);
        printf("time: %lu ms (clock)\n", ms);
    }
    printf("RESULT: %lu passed, %lu failed\n", passed, failed);
    return failed ? 1 : 0;
}
