/* libFuzzer target for the libsplitweb decoder (milestone 2.5a) and session
 * (milestone 2.5b).
 *
 * Input layout: byte 0 selects the session parameters, byte 1 sets the
 * document budget and seeds the chunking, the rest is the server-to-client
 * stream. max_message is 4096.
 *   byte 0 bit 0     stream starts with the preamble
 *   byte 0 bits 1-3  session charset (value mod 6, plus 1)
 *   byte 0 bits 4-5  session pixel format (plus 1)
 *   byte 0 bits 6-7  features: 0 none, 1 SEMANTIC_TEXT and STICKY_LAYERS,
 *                  2 all five, 3 IMAGE_STRETCH only
 *   byte 1 bit 7     document budget 200 and viewport width 800
 *   byte 1 bits 0-6  chunking seed
 *
 * Each input is decoded in checker mode three ways (whole, byte at a time,
 * random chunks) and the three descriptions must be identical. It is then
 * decoded in strict mode, whole and in random chunks, which must stop at the
 * same byte. The test allocator checks that every allocation is freed with
 * its own size, and a byte budget bounds the heap.
 *
 * The same checks are then made through a session (sw_fuzz_session: byte 1
 * bits 4-6 add faces, a 16-entry palette and a 4096-byte image cache), with
 * 32 image slots, the default image sink and a 24 KiB session limit, so that
 * document and image storage run out of memory at varying points. The frame
 * buffer is reserved at init, so memory use does not depend on chunking.
 *
 * Build: see the Makefile target "fuzz". Not part of the library. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "splitweb.h"
#include "describe.h"
#include "testalloc.h"

#define FUZZ_BUDGET      8192UL
#define FUZZ_SES_BUDGET  32768UL

static unsigned char fonts[512];

static void fail(const char *what)
{
    fprintf(stderr, "fuzz_decoder: %s\n", what);
    abort();
}

static char *describe(const unsigned char *d, unsigned long n, const sw_params *p,
                      int mode, unsigned long seed)
{
    sw_testalloc t;
    sw_allocator a;
    sw_feed_plan plan;
    int st;
    char *s;
    sw_testalloc_init(&t, &a);
    t.budget = FUZZ_BUDGET;
    plan.mode = mode;
    plan.seed = seed;
    plan.max_chunk = 64;
    s = sw_describe(d, n, p, &a, &plan, &st);
    if (st != SW_OK)
        fail("sw_init failed");
    if (!s)
        fail("describe out of memory");
    if (t.live != 0 || t.errors != 0 || t.count != t.frees)
        fail("allocator imbalance");
    return s;
}

static void session_params(const unsigned char hdr[2], sw_session_params *sp)
{
    sw_fuzz_session(hdr, sp, fonts, sizeof(fonts));
    sp->max_images = 32;
    sp->block_size = 256;
    sp->mem_limit = 24576;      /* the session's own limit trips first */
    /* the frame buffer at init: memory use, and so every OUT_OF_MEMORY,
       must not depend on how the input is chunked */
    sp->dec.reserve = sp->dec.max_message - SW_HEADER_SIZE;
    sw_sink_default(&sp->sink);
}

static char *describe_session(const unsigned char *d, unsigned long n,
                              const sw_session_params *sp, int mode, unsigned long seed)
{
    sw_testalloc t;
    sw_allocator a;
    sw_feed_plan plan;
    int st;
    char *s;
    sw_testalloc_init(&t, &a);
    t.budget = FUZZ_SES_BUDGET;
    plan.mode = mode;
    plan.seed = seed;
    plan.max_chunk = 64;
    s = sw_describe_session(d, n, sp, &a, &plan, &st, 0);
    if (st != SW_OK)
        fail("sw_session_init failed");
    if (!s)
        fail("describe out of memory (session)");
    if (t.live != 0 || t.errors != 0 || t.count != t.frees)
        fail("allocator imbalance (session)");
    return s;
}

/* Strict session: as strict_run. */
static unsigned long strict_session(const unsigned char *d, unsigned long n,
                                    const sw_session_params *sp0, unsigned long seed,
                                    unsigned max_chunk, int *stop_kind)
{
    sw_testalloc t;
    sw_allocator a;
    sw_session ses;
    sw_session_params sp = *sp0;
    unsigned long off = 0, rs = seed;
    int ev = SW_EV_NEED_INPUT;
    sw_testalloc_init(&t, &a);
    t.budget = FUZZ_SES_BUDGET;
    sp.dec.strict = 1;
    if (sw_session_init(&ses, &a, &sp) != SW_OK)
        fail("sw_session_init failed (strict)");
    while (off < n) {
        size_t chunk = n - off, used = 0;
        if (max_chunk && chunk > max_chunk)
            chunk = (size_t)(sw_test_rand(&rs) % max_chunk) + 1;
        if (chunk > n - off)
            chunk = n - off;
        ev = sw_session_feed(&ses, d + off, chunk, &used);
        if (used > chunk)
            fail("used beyond the chunk (session)");
        off += (unsigned long)used;
        if (ev == SW_EV_FATAL)
            break;
        if (ev == SW_EV_NEED_INPUT && used != chunk)
            fail("NEED_INPUT without consuming the chunk (session)");
    }
    *stop_kind = ev == SW_EV_FATAL ? -1 : sw_session_finish(&ses);
    if (ses.mem.live > ses.mem.limit || ses.mem.peak > ses.mem.limit)
        fail("session accounting over its limit");
    sw_session_release(&ses);
    if (t.live != 0 || t.errors != 0)
        fail("allocator imbalance (strict session)");
    return off;
}

/* Strict mode: feed in chunks of at most max_chunk, return the stop offset. */
static unsigned long strict_run(const unsigned char *d, unsigned long n,
                                const sw_params *p0, unsigned long seed, unsigned max_chunk,
                                int *stop_kind)
{
    sw_testalloc t;
    sw_allocator a;
    sw_decoder dec;
    sw_params p = *p0;
    unsigned long off = 0, rs = seed;
    int ev = SW_EV_NEED_INPUT;
    sw_testalloc_init(&t, &a);
    t.budget = FUZZ_BUDGET;
    p.strict = 1;
    if (sw_init(&dec, &a, &p) != SW_OK)
        fail("sw_init failed (strict)");
    while (off < n) {
        size_t chunk = n - off, used = 0;
        if (max_chunk && chunk > max_chunk)
            chunk = (size_t)(sw_test_rand(&rs) % max_chunk) + 1;
        if (chunk > n - off)
            chunk = n - off;
        ev = sw_feed(&dec, d + off, chunk, &used);
        if (used > chunk)
            fail("used beyond the chunk");
        off += (unsigned long)used;
        if (ev == SW_EV_FATAL)
            break;
        if (ev == SW_EV_NEED_INPUT && used != chunk)
            fail("NEED_INPUT without consuming the chunk");
    }
    *stop_kind = ev == SW_EV_FATAL ? -1 : sw_finish(&dec);
    sw_release(&dec);
    if (t.live != 0 || t.errors != 0)
        fail("allocator imbalance (strict)");
    return off;
}

int LLVMFuzzerTestOneInput(const unsigned char *data, size_t size)
{
    sw_params p;
    sw_session_params sp;
    const unsigned char *s;
    unsigned long n, seed;
    char *whole, *bytes, *chunks;
    int k1, k2;
    unsigned long o1, o2;

    if (size < 2 || size > 65536UL)
        return 0;
    seed = sw_fuzz_params(data, &p);
    s = data + 2;
    n = (unsigned long)(size - 2);

    whole = describe(s, n, &p, SW_FEED_WHOLE, 0);
    bytes = describe(s, n, &p, SW_FEED_BYTES, 0);
    chunks = describe(s, n, &p, SW_FEED_RANDOM, seed);
    if (strcmp(whole, bytes) != 0)
        fail("whole and byte-at-a-time descriptions differ");
    if (strcmp(whole, chunks) != 0)
        fail("whole and chunked descriptions differ");
    free(whole);
    free(bytes);
    free(chunks);

    o1 = strict_run(s, n, &p, 0, 0, &k1);
    o2 = strict_run(s, n, &p, seed, 7, &k2);
    if (k1 != k2 || o1 != o2)
        fail("strict mode: different outcome or stop offset when chunked");

    session_params(data, &sp);
    whole = describe_session(s, n, &sp, SW_FEED_WHOLE, 0);
    bytes = describe_session(s, n, &sp, SW_FEED_BYTES, 0);
    chunks = describe_session(s, n, &sp, SW_FEED_RANDOM, seed);
    if (strcmp(whole, bytes) != 0)
        fail("session: whole and byte-at-a-time descriptions differ");
    if (strcmp(whole, chunks) != 0)
        fail("session: whole and chunked descriptions differ");
    free(whole);
    free(bytes);
    free(chunks);

    o1 = strict_session(s, n, &sp, 0, 0, &k1);
    o2 = strict_session(s, n, &sp, seed, 7, &k2);
    if (k1 != k2 || o1 != o2)
        fail("strict session: different outcome or stop offset when chunked");
    return 0;
}
