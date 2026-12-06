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

static char *describe(const sw_vector *v, const unsigned char *data, unsigned long n,
                      int mode, unsigned long seed, sw_testalloc *ta, int *st)
{
    sw_params p;
    sw_allocator a;
    sw_testalloc local;
    sw_feed_plan plan;
    sw_meta_parse(v->meta, &p);
    if (!ta)
        ta = &local;
    sw_testalloc_init(ta, &a);
    plan.mode = mode;
    plan.seed = seed;
    plan.max_chunk = 1 + (unsigned)(seed % 37);
    return sw_describe(data, n, &p, &a, &plan, st);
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
            sw_params p;
            sw_allocator a;
            sw_feed_plan plan;
            sw_meta_parse(v->meta, &p);
            sw_testalloc_init(&ta, &a);
            ta.fail_at = k;
            plan.mode = SW_FEED_BYTES;
            plan.seed = 0;
            plan.max_chunk = 1;
            out = sw_describe(v->bin, v->bin_len, &p, &a, &plan, &st);
            CHECK(out != 0, "alloc failure: description produced");
            CHECK(out && strstr(out, "!! out of memory buffering") != 0,
                  "alloc failure: reported as out of memory");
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
            sw_params p;
            sw_allocator a;
            sw_feed_plan plan;
            char *out;
            sw_meta_parse(v->meta, &p);
            sw_testalloc_init(&ta, &a);
            ta.budget = b;
            plan.mode = SW_FEED_BYTES;
            plan.seed = 0;
            plan.max_chunk = 1;
            out = sw_describe(v->bin, v->bin_len, &p, &a, &plan, &st);
            CHECK(out != 0, "budget: description produced");
            CHECK(ta.live == 0 && ta.errors == 0, "budget: no leak");
            if (b < peak)
                CHECK(out && strstr(out, "out of memory buffering ") != 0,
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
}

static int usage(void)
{
    fputs("usage: sw_test [-q] [-o OUTFILE] [-e ERRFILE]\n", stderr);
    return 2;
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
    printf("libsplitweb 2.5a tests\n");
    printf("platform: int %u, long %u, size_t %u, pointer %u bytes; %s-endian\n",
           (unsigned)sizeof(int), (unsigned)sizeof(long), (unsigned)sizeof(size_t),
           (unsigned)sizeof(void *), *(unsigned char *)&one ? "little" : "big");
    test_units();
    test_conformance(&applicable, &not_applicable);
    printf("conformance: %d vectors applicable (s2c), %d not applicable (c2s)\n",
           applicable, not_applicable);
    test_fragmentation(1000);
    printf("fragmentation: byte-at-a-time and 1000 random chunkings per vector\n");
    test_truncation();
    printf("truncation: every prefix of every vector\n");
    test_alloc_failure(&points);
    printf("allocation failure: %lu injected failures\n", points);
    test_budgets();
    printf("memory budgets: 1 byte up to each vector's peak\n");
    test_strict();
    printf("strict mode: checked\n");
    test_malformed(&cases);
    printf("malformed input: %lu synthetic streams, 3 feeding patterns each\n", cases);
    test_lifecycle();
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
