/* The local fixtures through libsplitweb with the client's fixture-mode
 * parameters (C2f f5; C2F plan 10): each stream (gen_scenes.py) is fed to a
 * session made as the client makes it (caps for a machine of P MiB, the copy
 * operations of imgmem, every format and feature offered, the stand-in
 * palette), every document is painted whole through the pre-pass, and:
 * - no stream stops (the broken scene, S08, stops with a violation), except
 *   with A = 0: the client declares max_encoded 0 and offers no codec, so a
 *   recorded stream's first image (or its HELLO_ACK enabling a codec) exceeds
 *   what it declared, and the stream stops there (a negotiating server sends
 *   placeholders instead);
 * - the store's accounts stay within the budget: U <= A - R, L <= A;
 * - the allocator limit never refuses (mem_limit is not what binds, I1);
 * - every block is freed at release (M8).
 *
 * Usage: test_fixtures DIR NAME...   (NAME: a stream of DIR; S08.BIN must stop) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "prepass.h"
#include "caps.h"
#include "imgmem.h"
#include "palcore.h"

static int checks, failures;
#define CHECK(c, what, name) do { checks++; if (!(c)) { failures++; printf("FAIL: %s: %s (line %d)\n", name, what, __LINE__); } } while (0)

static unsigned long live;

static void *t_alloc(void *user, sw_size n)
{
    void *p;
    (void)user;
    p = malloc(n ? n : 1);
    if (p)
        live += (unsigned long)n;
    return p;
}

static void t_free(void *user, void *p, sw_size n)
{
    (void)user;
    if (p) {
        free(p);
        live -= (unsigned long)n;
    }
}

static const sw_allocator A = { t_alloc, t_free, 0 };

static unsigned char *slurp(const char *path, unsigned long *n)
{
    FILE *f = fopen(path, "rb");
    unsigned char *b;
    long k;
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    k = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = (unsigned char *)malloc((size_t)(k > 0 ? k : 1));
    if (b && k > 0 && fread(b, 1, (size_t)k, f) != (size_t)k) {
        free(b);
        b = 0;
    }
    fclose(f);
    *n = (unsigned long)(k > 0 ? k : 0);
    return b;
}

typedef struct run {
    unsigned long changes, paints, wanted, reports, nomem, overflow, problems;
    int ev;
} run;

static void paint_all(sw_session *s, pp_queue *q, run *r)
{
    const sw_doc *d = sw_session_document(s);
    pp_paint pp;
    sw_drect a;
    sw_response rep;
    if (!d)
        return;
    memset(&pp, 0, sizeof(pp));
    a.x0 = 0;
    a.y0 = 0;
    a.x1 = 32000;
    a.y1 = 32000;
    if (pp_begin(&pp, s, &a, 0, 0, 0, -1, 0, 0)) {
        r->paints++;
        r->wanted += pp.wanted;
        pp_end(&pp, s, q, 0, 0);
    }
    while (q->n) {          /* sent: the next feed follows them */
        rep.code = q->q[q->head].code;
        q->head = (q->head + 1) % q->cap;
        q->n--;
        r->reports++;
        (void)rep;
    }
}

static void fixture(const char *dir, const char *name, sw_u32 phys_mib, sw_u32 avail_mib)
{
    char path[1024];
    unsigned long n, pos = 0;
    unsigned char *data;
    const caps_profile *pf = caps_profile_for(0, phys_mib * CAPS_MIB);
    caps_over o;
    caps_budget b;
    sw_limits l;
    sw_session_params p;
    sw_session *s;
    im_env env;
    pc_rgb pal[PC_N];
    sw_u8 rgb[768];
    pp_queue q;
    pp_report *qmem;
    run r;
    int i, broken = strcmp(name, "S08.BIN") == 0;
    char what[160];
    sprintf(path, "%s/%s", dir, name);
    data = slurp(path, &n);
    sprintf(what, "%s at %lu MiB", name, (unsigned long)phys_mib);
    CHECK(data != 0, "read", what);
    if (!data)
        return;
    memset(&r, 0, sizeof(r));
    pc_standin(pal, 0);
    for (i = 0; i < PC_N; i++) {
        rgb[3 * i] = pal[i].r;
        rgb[3 * i + 1] = pal[i].g;
        rgb[3 * i + 2] = pal[i].b;
    }
    caps_over_none(&o);
    caps_budget_compute(&b, phys_mib * CAPS_MIB, avail_mib * CAPS_MIB, caps_other(pf, pf->draw_cap), &o);
    caps_limits(&l, pf, &b);
    /* fixture mode (doc.c caps_compute(0)): every format and feature */
    caps_session_params(&p, pf, &b, &l,
                        (sw_u16)(SW_FEATURE_BIT(SW_FEAT_STICKY_LAYERS) | SW_FEATURE_BIT(SW_FEAT_IMAGE_STRETCH)
                                 | SW_FEATURE_BIT(SW_FEAT_DOWNLOADS) | SW_FEATURE_BIT(SW_FEAT_SCROLL_POSITION)
                                 | SW_FEATURE_BIT(SW_FEAT_MASKS) | SW_FEATURE_BIT(SW_FEAT_MASKS_2BPP)
                                 | caps_codec_features(&b)),
                        SW_PF_PAL8,
                        (sw_u16)(SW_FORMAT_BIT(SW_PF_PAL8) | SW_FORMAT_BIT(SW_PF_RGB555)
                                 | SW_FORMAT_BIT(SW_PF_RGB888)), rgb);
    memset(&env, 0, sizeof(env));
    env.granule = p.mem_granule;
    env.overhead = p.mem_overhead;
    im_sink(&env, &p.sink);
    im_copy_ops(&env, &p.copy);
    qmem = (pp_report *)malloc(PP_QUEUE_BOUND(p.max_images) * sizeof(pp_report));
    pp_queue_init(&q, qmem, PP_QUEUE_BOUND(p.max_images));
    s = (sw_session *)malloc(sizeof(sw_session));
    live = 0;
    if (!s || !qmem || sw_session_init(s, &A, &p) != SW_OK) {
        CHECK(0, "session", what);
        exit(3);
    }
    while (pos < n) {
        sw_size used;
        int k;
        r.ev = sw_session_feed(s, data + pos, (sw_size)(n - pos), &used);
        pos += (unsigned long)used;
        for (k = 0; k < s->nresp; k++) {
            if (s->resp[k].code == SW_ERR_OUT_OF_MEMORY)
                r.nomem++;
            else if (s->resp[k].code == SW_ERR_CACHE_OVERFLOW)
                r.overflow++;
        }
        if (s->changed) {
            s->changed = 0;
            r.changes++;
            paint_all(s, &q, &r);
        }
        CHECK(sw_wide_cmp(s->image_used, sw_wide_from(b.budget - b.reserve)) <= 0, "U <= A - R", what);
        CHECK(s->l1_used <= b.budget, "L <= A", what);
        CHECK(s->mem.failures == 0, "the allocator limit never refuses", what);
        if (r.ev == SW_EV_FATAL || r.ev == SW_EV_BUSY || r.ev == SW_EV_NEED_INPUT)
            break;
    }
    CHECK(r.ev != SW_EV_BUSY, "never busy outside a paint", what);
    if (b.budget == 0 && r.ev == SW_EV_FATAL && !broken) {
        CHECK(s->fatal.problem == SW_P_IMAGE_MAX_ENCODED || s->fatal.problem == SW_P_IMAGE_MAX_DECODED
              || s->fatal.problem == SW_P_FEATURE_NOT_OFFERED, "A = 0: stops at an image limit", what);
        printf("%-10s %3lu MiB: A = 0, stopped by problem %u\n", name, (unsigned long)phys_mib,
               (unsigned)s->fatal.problem);
    } else {
        CHECK(broken ? r.ev == SW_EV_FATAL : r.ev != SW_EV_FATAL, broken ? "stops" : "no stop", what);
        CHECK(broken || r.changes > 0, "documents shown", what);
    }
    CHECK(s->misuse == 0, "no contract break", what);
    printf("%-10s %3lu MiB: A %8lu tier %d, %5lu changes, %3lu paints, %4lu wanted, %4lu copies made, "
           "%3lu reports, %3lu refused (CACHE_OVERFLOW %lu), peak %lu\n", name, (unsigned long)phys_mib,
           (unsigned long)b.budget, b.tier, r.changes, r.paints, r.wanted, env.copies_made, r.reports,
           r.nomem + r.overflow, r.overflow, (unsigned long)s->mem.peak);
    sw_session_release(s);
    CHECK(live == 0 && env.blocks == 0 && env.copies == 0, "everything freed", what);
    free(s);
    free(qmem);
    free(data);
}

int main(int argc, char **argv)
{
    int i;
    if (argc < 3) {
        fprintf(stderr, "usage: test_fixtures DIR NAME...\n");
        return 2;
    }
    for (i = 2; i < argc; i++) {
        fixture(argv[1], argv[i], 8, 2);         /* A = 0: every image refused */
        fixture(argv[1], argv[i], 16, 6);
        fixture(argv[1], argv[i], 64, 21);
    }
    printf("fixtures: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
