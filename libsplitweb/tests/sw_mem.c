/* Memory measurement of the decoder and session (milestone 2.5b) under the
 * provisional client profiles (D-068; docs/BENCHMARKS.md). Test tool only.
 *
 * Usage: sw_mem PROFILE [-r RECV] [-p] [-o OUTFILE] STREAM...
 *   PROFILE   2, 4 or 8 (MiB): the allocator ceiling and the library allotment
 *   -r RECV   bytes per read from the stream file (default 1460)
 *   -p        preallocate the frame buffer (params.reserve): deterministic runs
 *   -o FILE   write the report to FILE
 *   STREAM    a server-to-client stream with its preamble (gen_workload.py)
 *
 * Each stream runs in its own session. Every allocation goes through a
 * capped allocator whose ceiling is the profile size; the session's own
 * limit (mem_limit) is the library's allotment within it, so reaching the
 * ceiling would mean the accounting is wrong: the run is then reported as
 * INVALID. A line per document gives the live charged bytes by component;
 * the summary gives peaks, allocation counts, failures, the client's
 * CLIENT_ERROR answers, time, and what is still live after release.
 *
 * Integer only, like the library. Exit status 0 if every stream ran and was
 * released with nothing live, 1 otherwise, 2 for usage errors. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "splitweb.h"

/* The provisional allotments (KiB), with the modelled heap: 8-byte granule,
 * 8 bytes of overhead per block. */
typedef struct profile {
    unsigned mib;
    unsigned long max_message, doc_kib, cache_kib, allot_kib;
    unsigned max_images;
    unsigned char keep_previous;
} profile;

static const profile profiles[3] = {
    { 2, 16384UL, 384, 640, 1048, 256, 0 },
    { 4, 65536UL, 448, 896, 1882, 1024, 1 },
    { 8, 65536UL, 1024, 3072, 5210, 1024, 1 },
};

#define GRANULE  8
#define OVERHEAD 8

/* --------------------------------------------- the capped host allocator */

typedef struct capped {
    unsigned long cap, live, peak, count, failures;
} capped;

static void *cap_alloc(void *user, sw_size n)
{
    capped *c = (capped *)user;
    void *p;
    if (n > c->cap - c->live) {
        c->failures++;
        return 0;
    }
    p = malloc(n ? n : 1);
    if (!p) {
        c->failures++;
        return 0;
    }
    c->live += (unsigned long)n;
    if (c->live > c->peak)
        c->peak = c->live;
    c->count++;
    return p;
}

static void cap_free(void *user, void *p, sw_size n)
{
    capped *c = (capped *)user;
    if (!p)
        return;
    c->live -= (unsigned long)n;
    free(p);
}

/* ------------------------------------------------------------ the run */

static FILE *out;

static unsigned long kib10(unsigned long bytes)
{
    /* tenths of a KiB, rounded */
    return (bytes * 10UL + 512UL) / 1024UL;
}

static void put_kib(const char *name, unsigned long bytes)
{
    unsigned long t = kib10(bytes);
    fprintf(out, " %s %lu.%lu", name, t / 10, t % 10);
}

typedef struct stats {
    unsigned long docs, responses[12], objects;
    unsigned long live_max_doc_end;
} stats;

/* Live charged bytes by component. */
static void breakdown(const sw_session *s, unsigned long *buf, unsigned long *docs,
                      unsigned long *table, unsigned long *images)
{
    unsigned long known;
    *buf = s->dec.buf_cap ? (unsigned long)sw_mem_charge(&s->mem, s->dec.buf_cap) : 0;
    *docs = (s->shown ? s->shown->charged : 0) + (s->building ? s->building->charged : 0);
    *table = (unsigned long)sw_mem_charge(&s->mem, (sw_size)s->nslots * sizeof(sw_image));
    known = *buf + *docs + *table;
    *images = s->mem.live > known ? s->mem.live - known : 0;
}

static void doc_line(const sw_session *s, stats *st)
{
    unsigned long buf, docs, table, images;
    const sw_doc *d = s->shown;
    breakdown(s, &buf, &docs, &table, &images);
    fprintf(out, "  doc %lu rev %lu: records %lu%s", st->docs, (unsigned long)(d ? d->revision : 0),
            (unsigned long)(d ? d->records : 0), d && d->incomplete ? " INCOMPLETE" : "");
    put_kib("live", s->mem.live);
    put_kib("buffer", buf);
    put_kib("documents", docs);
    put_kib("table", table);
    put_kib("images", images);
    fprintf(out, " (%u live, cost %lu)", (unsigned)s->live, (unsigned long)s->image_used.lo);
    put_kib("overhead", (unsigned long)s->mem.blocks * OVERHEAD);
    fprintf(out, " KiB\n");
    if (s->mem.live > st->live_max_doc_end)
        st->live_max_doc_end = s->mem.live;
}

static int run(const profile *pf, const char *path, unsigned long recv, int prealloc)
{
    static sw_u8 inbuf[65536];
    FILE *f = fopen(path, "rb");
    capped cap;
    sw_allocator a;
    sw_session_params p;
    sw_session *s;
    stats st;
    unsigned long total = 0, ms = 0, k;
    clock_t t0;
    int ev = SW_EV_NEED_INPUT, ok = 1, fatal = 0, i;
    const char *name = strrchr(path, '/');
    name = name ? name + 1 : path;
    if (!f) {
        fprintf(out, "%s: cannot open\n", name);
        return 0;
    }
    memset(&cap, 0, sizeof(cap));
    memset(&st, 0, sizeof(st));
    cap.cap = (unsigned long)pf->mib * 1024UL * 1024UL;
    a.alloc = cap_alloc;
    a.free = cap_free;
    a.user = &cap;
    /* the session structure is placed by the caller: counted explicitly,
       inside the allotment */
    s = (sw_session *)malloc(sizeof(sw_session));
    if (!s) {
        fclose(f);
        return 0;
    }
    sw_session_params_default(&p);
    p.dec.preamble = 1;
    p.dec.max_message = pf->max_message;
    p.dec.reserve = prealloc ? pf->max_message - SW_HEADER_SIZE : 0;
    /* LIMITS document_budget as the client would declare it: the cost units
       its byte cap holds at about 1.25 bytes per unit */
    p.dec.document_budget = pf->doc_kib * 1024UL / 5UL * 4UL;
    p.dec.viewport_width = 800;
    p.image_budget = pf->cache_kib * 1024UL;    /* A; R = 0 (RAW images only) */
    p.max_images = (sw_u16)pf->max_images;
    p.doc_bytes_max = pf->doc_kib * 1024UL;
    p.keep_previous = pf->keep_previous;
    p.mem_granule = GRANULE;
    p.mem_overhead = OVERHEAD;
    p.mem_limit = pf->allot_kib * 1024UL - (unsigned long)sizeof(sw_session);
    sw_sink_default(&p.sink);
    if (sw_session_init(s, &a, &p) != SW_OK) {
        fprintf(out, "%s: session init failed\n", name);
        free(s);
        fclose(f);
        return 0;
    }
    fprintf(out, "%s: profile %u MiB, read %lu, frame buffer %s\n", name, pf->mib, recv,
            prealloc ? "preallocated" : "on demand");
    t0 = clock();
    while (!fatal && (k = (unsigned long)fread(inbuf, 1, (size_t)recv, f)) > 0) {
        size_t pos = 0, used;
        total += k;
        do {
            ev = sw_session_feed(s, inbuf + pos, (sw_size)(k - pos), &used);
            pos += used;
            for (i = 0; i < s->nresp; i++)
                if (s->resp[i].code < 12)
                    st.responses[s->resp[i].code]++;
            if (ev == SW_EV_MESSAGE) {
                sw_u16 op = s->dec.msg.op;
                if (op >= SW_OP_RECT && op <= SW_OP_SEMANTIC_TEXT)
                    st.objects++;
                if (op == SW_OP_END_DOCUMENT) {
                    st.docs++;
                    doc_line(s, &st);
                }
            } else if (ev == SW_EV_FATAL) {
                fatal = 1;
            }
        } while (ev != SW_EV_NEED_INPUT && !fatal);
    }
    fclose(f);
    if (!fatal)
        sw_session_finish(s);
    if (t0 != (clock_t)-1) {
        unsigned long ticks = (unsigned long)(clock() - t0);
        if ((unsigned long)CLOCKS_PER_SEC >= 1000UL)
            ms = ticks / ((unsigned long)CLOCKS_PER_SEC / 1000UL);
        else
            ms = ticks * (1000UL / (unsigned long)CLOCKS_PER_SEC);
    }
    fprintf(out, "  stream %lu bytes, %lu documents, %lu objects, %lu ms%s\n", total, st.docs,
            st.objects, ms, fatal ? ", STOPPED (fatal)" : "");
    fprintf(out, " ");
    put_kib("session struct", (unsigned long)sizeof(sw_session));
    put_kib("allotment", pf->allot_kib * 1024UL);
    put_kib("limit", p.mem_limit);
    put_kib("peak", s->mem.peak);
    put_kib("steady (largest live at a document end)", st.live_max_doc_end);
    put_kib("final", s->mem.live);
    fprintf(out, " KiB\n  allocations %lu, limit refusals %lu; frame buffer peak %lu bytes in %lu allocations\n",
            (unsigned long)s->mem.allocations, (unsigned long)s->mem.failures,
            (unsigned long)s->dec.buf_peak, (unsigned long)s->dec.allocations);
    fprintf(out, "  answers: CACHE_OVERFLOW %lu, DOCUMENT_OVERFLOW %lu, OUT_OF_MEMORY %lu\n",
            st.responses[SW_ERR_CACHE_OVERFLOW], st.responses[SW_ERR_DOCUMENT_OVERFLOW],
            st.responses[SW_ERR_OUT_OF_MEMORY]);
    fprintf(out, " ");
    put_kib("host allocator peak", cap.peak);
    fprintf(out, " KiB, %lu allocations, %lu refusals at the %u MiB ceiling\n", cap.count,
            cap.failures, pf->mib);
    if (cap.failures) {
        fprintf(out, "  INVALID: the host ceiling was reached\n");
        ok = 0;
    }
    if (fatal) {
        fprintf(out, "  fatal stop: reason %u, problem %u\n", (unsigned)s->fatal.reason,
                (unsigned)s->fatal.problem);
        ok = 0;
    }
    sw_session_release(s);
    fprintf(out, "  after release: %lu bytes live in the host allocator, %lu charged\n",
            cap.live, (unsigned long)s->mem.live);
    if (cap.live || s->mem.live)
        ok = 0;
    free(s);
    return ok;
}

static int usage(void)
{
    fputs("usage: sw_mem 2|4|8 [-r RECV] [-p] [-o OUTFILE] STREAM...\n", stderr);
    return 2;
}

int main(int argc, char **argv)
{
    const profile *pf = 0;
    unsigned long recv = 1460;
    int prealloc = 0, i, ok = 1, n = 0;
    out = stdout;
    if (argc < 3)
        return usage();
    for (i = 0; i < 3; i++)
        if ((unsigned)atoi(argv[1]) == profiles[i].mib)
            pf = &profiles[i];
    if (!pf)
        return usage();
    for (i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-r") == 0 && i + 1 < argc) {
            recv = strtoul(argv[++i], 0, 10);
            if (recv < 1 || recv > 65536UL)
                return usage();
        } else if (strcmp(argv[i], "-p") == 0) {
            prealloc = 1;
        } else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out = fopen(argv[++i], "w");
            if (!out)
                return usage();
        } else {
            n++;
            if (!run(pf, argv[i], recv, prealloc))
                ok = 0;
        }
    }
    if (!n)
        return usage();
    fprintf(out, "RESULT: %s\n", ok ? "ok" : "FAILED");
    return ok ? 0 : 1;
}
