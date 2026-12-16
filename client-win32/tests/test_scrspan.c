/* Host test of the scroll-span planning (src/scrspan.c).
 *
 * The oracle simulates the window row by row. A frame holds, for every viewport row, a hash of the
 * ordered list of records covering it, each with the row of the record shown there (so that a row
 * that came from the wrong place differs, not only a row that is missing). A step is what view.c
 * does: copy the old frame by dy (ScrollWindowEx; the strip uncovered is invalid), invalidate the
 * module's spans, repaint the invalid rows from the truth at the new scroll position, and compare
 * every row with the truth. The layer offsets mirror sw_layer_offset (libsplitweb/src/sw_render.c):
 * root and unknown modes move with the document, FIXED stays, STICKY clamps. */
#include <stdio.h>
#include <string.h>
#include "scrspan.h"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); bad++; } } while (0)

#define MAXVH 700
#define MAXREC 72
#define MAXLAY 8

typedef struct { int mode; long b, bh, sticky_top, limit_bottom; } layer; /* mode 0 root/scrolling, 1 FIXED, 2 STICKY */
typedef struct { int layer; long top, bottom; } record;                  /* layer 0: root */

typedef struct {
    long vh;
    layer lay[MAXLAY];
    int nrec;
    record rec[MAXREC];
} scene;

static long layer_off(const scene *sc, int li, long sy)
{
    const layer *l;
    long shift, lim;
    if (li == 0)
        return -sy;
    l = &sc->lay[li];
    if (l->mode == 1)
        return 0;
    if (l->mode != 2)
        return -sy;
    shift = sy + l->sticky_top - l->b;
    lim = l->limit_bottom - l->bh;
    if (lim < 0)
        lim = 0;
    if (shift < 0)
        shift = 0;
    if (shift > lim)
        shift = lim;
    return -sy + shift;
}

/* the truth: what row r shows at scroll position sy */
static unsigned long row_hash(const scene *sc, long sy, long r)
{
    unsigned long h = 0x811C9DC5UL;
    int i;
    for (i = 0; i < sc->nrec; i++) {
        long off = layer_off(sc, sc->rec[i].layer, sy);
        if (r >= sc->rec[i].top + off && r < sc->rec[i].bottom + off)
            h = ((h * 16777619UL) ^ (unsigned long)(i * 100003L + (r - off) + 7)) & 0xFFFFFFFFUL;
    }
    return h;
}

typedef struct {
    unsigned long h[MAXVH];
    char valid[MAXVH];
} frame;

static void paint_truth(const scene *sc, frame *f, long sy)
{
    long r;
    for (r = 0; r < sc->vh; r++) {
        f->h[r] = row_hash(sc, sy, r);
        f->valid[r] = 1;
    }
}

static long rows_of(const scrspan *s)
{
    long t = 0;
    int i;
    for (i = 0; i < s->n; i++)
        t += s->hi[i] - s->lo[i];
    return t;
}

static int well_formed(const scrspan *s)
{
    int i;
    if (s->n < 0 || s->n > SCRSPAN_MAX)
        return 0;
    for (i = 0; i < s->n; i++) {
        if (s->lo[i] < 0 || s->hi[i] > s->vh || s->lo[i] >= s->hi[i])
            return 0;
        if (i && s->lo[i] <= s->hi[i - 1])
            return 0;
    }
    return 1;
}

static unsigned long steps_run, fallbacks_seen, spans_total, rows_total, failed_steps;

/* One scroll from old_sy to old_sy - dy (dy: how far the window content moves). Returns the number
 * of rows that differ from the truth afterwards, and the plan in *out. */
static int step(const scene *sc, long old_sy, long dy, scrspan *out)
{
    static frame oldf, newf;
    long new_sy = old_sy - dy, r, strip_lo, strip_hi;
    int i, wrong = 0, k;
    paint_truth(sc, &oldf, old_sy);
    /* the copy */
    for (r = 0; r < sc->vh; r++) {
        long from = r - dy;
        if (from >= 0 && from < sc->vh) {
            newf.h[r] = oldf.h[from];
            newf.valid[r] = 1;
        } else {
            newf.h[r] = 0;
            newf.valid[r] = 0;
        }
    }
    strip_lo = dy > 0 ? 0 : sc->vh + dy;
    strip_hi = dy > 0 ? dy : sc->vh;
    CHECK(dy == 0 || strip_lo >= 0);
    /* the module over the non-root records, as move_window does */
    scrspan_init(out, sc->vh);
    for (i = 0; i < sc->nrec; i++) {
        long oo, on;
        if (sc->rec[i].layer == 0)
            continue;
        oo = layer_off(sc, sc->rec[i].layer, old_sy);
        on = layer_off(sc, sc->rec[i].layer, new_sy);
        if (scrspan_follows(oo, on, dy))
            continue;
        scrspan_record(out, sc->rec[i].top, sc->rec[i].bottom, oo, on, dy);
    }
    CHECK(well_formed(out));
    for (k = 0; k < out->n; k++)
        for (r = out->lo[k]; r < out->hi[k]; r++)
            newf.valid[r] = 0;
    /* the repaint, from the truth at the new position */
    for (r = 0; r < sc->vh; r++)
        if (!newf.valid[r]) {
            newf.h[r] = row_hash(sc, new_sy, r);
            newf.valid[r] = 1;
        }
    for (r = 0; r < sc->vh; r++)
        if (newf.h[r] != row_hash(sc, new_sy, r)) {
            if (!wrong)
                printf("  first wrong row %ld (vh %ld, sy %ld -> %ld, dy %ld, %d spans)\n", r, sc->vh, old_sy,
                       new_sy, dy, out->n);
            wrong++;
        }
    steps_run++;
    spans_total += (unsigned long)out->n;
    rows_total += (unsigned long)rows_of(out);
    if (out->fallback)
        fallbacks_seen++;
    if (wrong)
        failed_steps++;
    (void)strip_hi;
    return wrong;
}

/* rows invalidated: the spans and the strip */
static long invalidated(const scene *sc, const scrspan *s, long dy)
{
    long r, t = 0, lo = dy > 0 ? 0 : sc->vh + dy, hi = dy > 0 ? dy : sc->vh;
    int k;
    for (r = 0; r < sc->vh; r++) {
        int in = r >= lo && r < hi;
        for (k = 0; k < s->n && !in; k++)
            in = r >= s->lo[k] && r < s->hi[k];
        t += in;
    }
    return t;
}

static void scene_init(scene *sc, long vh)
{
    memset(sc, 0, sizeof(*sc));
    sc->vh = vh;
}

static void add_rec(scene *sc, int layer, long top, long bottom)
{
    sc->rec[sc->nrec].layer = layer;
    sc->rec[sc->nrec].top = top;
    sc->rec[sc->nrec].bottom = bottom;
    sc->nrec++;
}

/* a page: root content (a column of records), then layers painted over it */
static void root_content(scene *sc)
{
    long y;
    for (y = 0; y < 6000; y += 160)
        add_rec(sc, 0, y, y + 140);
}

static void set_fixed(scene *sc, int li)
{
    sc->lay[li].mode = 1;
}

static void set_sticky(scene *sc, int li, long b, long h, long st, long limit)
{
    sc->lay[li].mode = 2;
    sc->lay[li].b = b;
    sc->lay[li].bh = b + h;
    sc->lay[li].sticky_top = st;
    sc->lay[li].limit_bottom = limit;
}

#define HEAD 50
#define BANNER 30

static void header_banner(scene *sc, long vh)
{
    set_fixed(sc, 1);
    set_fixed(sc, 2);
    add_rec(sc, 1, 0, HEAD);
    add_rec(sc, 2, vh - BANNER, vh);
}

static void test_set(void)
{
    scrspan s;
    scrspan_init(&s, 100);
    CHECK(s.n == 0 && !s.fallback);
    scrspan_add(&s, 10, 10);
    scrspan_add(&s, 20, 10);
    scrspan_add(&s, -5, 0);
    scrspan_add(&s, 100, 120);
    CHECK(s.n == 0);
    scrspan_add(&s, -50, 5);            /* clipped */
    CHECK(s.n == 1 && s.lo[0] == 0 && s.hi[0] == 5);
    scrspan_add(&s, 95, 500);
    CHECK(s.n == 2 && s.lo[1] == 95 && s.hi[1] == 100);
    /* touching merges, a gap of one row does not */
    scrspan_init(&s, 100);
    scrspan_add(&s, 10, 20);
    scrspan_add(&s, 20, 30);
    CHECK(s.n == 1 && s.lo[0] == 10 && s.hi[0] == 30);
    scrspan_add(&s, 31, 40);
    CHECK(s.n == 2);
    scrspan_add(&s, 5, 10);             /* touching below */
    CHECK(s.n == 2 && s.lo[0] == 5 && s.hi[0] == 30 && s.lo[1] == 31);
    scrspan_add(&s, 30, 31);            /* the gap closed: all three */
    CHECK(s.n == 1 && s.lo[0] == 5 && s.hi[0] == 40);
    /* cascade: one span bridging two, with a third left alone, in sorted order */
    scrspan_init(&s, 200);
    scrspan_add(&s, 0, 10);
    scrspan_add(&s, 20, 30);
    scrspan_add(&s, 40, 50);
    scrspan_add(&s, 100, 110);
    CHECK(s.n == 4);
    scrspan_add(&s, 25, 45);            /* bridges [20,30) and [40,50) */
    CHECK(s.n == 3 && s.lo[1] == 20 && s.hi[1] == 50 && s.lo[2] == 100 && s.hi[2] == 110);
    scrspan_add(&s, 5, 150);            /* everything */
    CHECK(s.n == 1 && s.lo[0] == 0 && s.hi[0] == 150);
    scrspan_init(&s, 200);              /* inserted between, and in front */
    scrspan_add(&s, 100, 110);
    scrspan_add(&s, 0, 10);
    scrspan_add(&s, 50, 60);
    CHECK(s.n == 3 && s.lo[0] == 0 && s.lo[1] == 50 && s.lo[2] == 100 && well_formed(&s));
    /* capacity: SCRSPAN_MAX disjoint spans fit, one more collapses to the union and stays so */
    {
        int i;
        scrspan_init(&s, 1000);
        for (i = 0; i < SCRSPAN_MAX; i++)
            scrspan_add(&s, i * 100L, i * 100L + 10);
        CHECK(s.n == SCRSPAN_MAX && !s.fallback && well_formed(&s));
        scrspan_add(&s, SCRSPAN_MAX * 100L, SCRSPAN_MAX * 100L + 10);
        CHECK(s.n == 1 && s.fallback && s.lo[0] == 0 && s.hi[0] == SCRSPAN_MAX * 100L + 10);
        scrspan_add(&s, 990, 995);
        CHECK(s.n == 1 && s.fallback && s.lo[0] == 0 && s.hi[0] == 995);
        /* a merge at capacity does not collapse */
        scrspan_init(&s, 1000);
        for (i = 0; i < SCRSPAN_MAX; i++)
            scrspan_add(&s, i * 100L, i * 100L + 10);
        scrspan_add(&s, 5, 105);
        CHECK(s.n == SCRSPAN_MAX - 1 && !s.fallback);
        /* a new span outside the union at capacity: the union includes it */
        scrspan_init(&s, 1000);
        for (i = 0; i < SCRSPAN_MAX; i++)
            scrspan_add(&s, 100L + i * 100L, 110L + i * 100L);
        scrspan_add(&s, 0, 5);
        CHECK(s.fallback && s.n == 1 && s.lo[0] == 0 && s.hi[0] == 110L + (SCRSPAN_MAX - 1) * 100L);
    }
    /* an empty or negative viewport */
    scrspan_init(&s, -4);
    scrspan_add(&s, -10, 10);
    CHECK(s.n == 0);
}

static void test_header_banner(void)
{
    static const long steps[] = {1, 13, 24, 49, 50, 51, 120, 365};
    unsigned i;
    int dir;
    long vh = 366;
    for (dir = -1; dir <= 1; dir += 2)
        for (i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
            scene sc;
            scrspan sp;
            long dy = dir * steps[i], sy = 1000, inv;
            scene_init(&sc, vh);
            root_content(&sc);
            header_banner(&sc, vh);
            CHECK(step(&sc, sy, dy, &sp) == 0);
            CHECK(!sp.fallback);
            if (steps[i] <= 120) {
                inv = invalidated(&sc, &sp, dy);
                /* strip + the header twice (displaced, new) + the banner twice, far below vh */
                CHECK(inv <= steps[i] + 2 * HEAD + 2 * BANNER);
                CHECK(inv < vh);
                if (steps[i] <= 24)
                    CHECK(inv < vh / 2 + 10);
            }
            /* the header and the banner stay apart, with rows between them untouched: two spans,
               or three when a step is long enough to displace the banner clear of itself */
            CHECK(sp.n >= 2 && sp.n <= 4);
            if (steps[i] <= 24)
                CHECK(sp.n == 2);
            CHECK(sp.hi[0] < sp.lo[1]);
            CHECK(rows_of(&sp) < vh);
        }
    /* the numbers of the diagnosis: one step of 13 rows touches 63 + 30 rows, not the viewport */
    {
        scene sc;
        scrspan sp;
        scene_init(&sc, vh);
        root_content(&sc);
        header_banner(&sc, vh);
        CHECK(step(&sc, 500, 13, &sp) == 0);
        CHECK(sp.n == 2 && sp.lo[0] == 0 && sp.hi[0] == HEAD + 13 && sp.lo[1] == vh - BANNER && sp.hi[1] == vh);
        CHECK(step(&sc, 500, -13, &sp) == 0);
        CHECK(sp.n == 2 && sp.lo[0] == 0 && sp.hi[0] == HEAD && sp.lo[1] == vh - BANNER - 13 && sp.hi[1] == vh);
    }
}

static void test_layers(void)
{
    long vh = 366, dy;
    scene sc;
    scrspan sp;
    int dir;
    /* overlapping fixed layers, overlapping the header too */
    for (dir = -1; dir <= 1; dir += 2)
        for (dy = 1; dy < vh; dy += 17) {
            scene_init(&sc, vh);
            root_content(&sc);
            header_banner(&sc, vh);
            set_fixed(&sc, 3);
            set_fixed(&sc, 4);
            add_rec(&sc, 3, 40, 120);
            add_rec(&sc, 4, 100, 160);
            add_rec(&sc, 0, 20, 400);   /* a root record painted over some of them */
            add_rec(&sc, 3, 110, 130);
            CHECK(step(&sc, 777, dir * dy, &sp) == 0);
        }
    /* a layer record partly outside the viewport, above and below */
    for (dir = -1; dir <= 1; dir += 2)
        for (dy = 1; dy < vh; dy += 29) {
            scene_init(&sc, vh);
            root_content(&sc);
            set_fixed(&sc, 1);
            add_rec(&sc, 1, -20, 30);
            add_rec(&sc, 1, vh - 10, vh + 40);
            add_rec(&sc, 1, -500, -400);        /* wholly above */
            add_rec(&sc, 1, vh + 400, vh + 500);    /* wholly below */
            CHECK(step(&sc, 900, dir * dy, &sp) == 0);
            CHECK(sp.n >= 1 && well_formed(&sp));
        }
    /* a sticky layer moving between not sticking, sticking and stopped at its limit */
    for (dir = -1; dir <= 1; dir += 2) {
        long sy;
        for (sy = 900; sy < 1700; sy += 7)
            for (dy = 1; dy < 40; dy += 13) {
                scene_init(&sc, vh);
                root_content(&sc);
                set_sticky(&sc, 1, 1000, 100, 10, 1400);
                add_rec(&sc, 1, 1000, 1100);
                set_sticky(&sc, 2, 1100, 40, 0, 5000);
                add_rec(&sc, 2, 1100, 1140);
                CHECK(step(&sc, sy, dir * dy, &sp) == 0);
            }
    }
    /* a layer of unknown mode scrolls with the document: nothing to repaint */
    scene_init(&sc, vh);
    root_content(&sc);
    sc.lay[1].mode = 0;
    add_rec(&sc, 1, 100, 200);
    CHECK(step(&sc, 400, 30, &sp) == 0 && sp.n == 0);
    /* no layers: no spans at all */
    scene_init(&sc, vh);
    root_content(&sc);
    CHECK(step(&sc, 400, 30, &sp) == 0 && sp.n == 0 && !sp.fallback);
    CHECK(step(&sc, 400, -365, &sp) == 0 && sp.n == 0);
}

static void test_fallback(void)
{
    long vh = 600;
    int n, dir;
    for (n = 1; n <= 12; n++)
        for (dir = -1; dir <= 1; dir += 2) {
            scene sc;
            scrspan sp;
            int i;
            long lo = vh, hi = 0, dy = dir;
            scene_init(&sc, vh);
            root_content(&sc);
            set_fixed(&sc, 1);
            for (i = 0; i < n; i++)
                add_rec(&sc, 1, 40L * i, 40L * i + 10);
            CHECK(step(&sc, 300, dy, &sp) == 0);
            if (n <= SCRSPAN_MAX) {
                CHECK(!sp.fallback && sp.n == n);
            } else {
                scrspan one;
                CHECK(sp.fallback && sp.n == 1);
                /* from the first to the last row the records ask for, and never beyond */
                for (i = 0; i < n; i++) {
                    long t = 40L * i, b = 40L * i + 10;
                    long a1 = t + dy, b1 = b + dy;     /* displaced: oo = 0 */
                    if (a1 < lo) lo = a1 < 0 ? 0 : a1;
                    if (b1 > hi) hi = b1 > vh ? vh : b1;
                    if (t < lo) lo = t;
                    if (b > hi) hi = b;
                }
                CHECK(sp.lo[0] == lo && sp.hi[0] == hi);
                scrspan_init(&one, vh);
                scrspan_add(&one, lo, hi);
                CHECK(rows_of(&sp) == rows_of(&one) && rows_of(&sp) <= vh);
            }
        }
}

static void test_saturation(void)
{
    static const long ext[] = {2147483647L, -2147483647L - 1L, 2147483647L - 5L, -2147483647L, 0L, 1000L, -1000L};
    unsigned a, b, c, d, e;
    scrspan sp;
    unsigned long calls = 0;
    for (a = 0; a < 7; a++)
        for (b = 0; b < 7; b++)
            for (c = 0; c < 7; c++)
                for (d = 0; d < 7; d++)
                    for (e = 0; e < 7; e++) {
                        scrspan_init(&sp, 366);
                        scrspan_record(&sp, ext[a], ext[b], ext[c], ext[d], ext[e]);
                        scrspan_record(&sp, ext[e], ext[a], ext[b], ext[c], ext[d]);
                        CHECK(well_formed(&sp));
                        calls++;
                    }
    CHECK(calls == 16807UL);
    scrspan_init(&sp, 2147483647L);     /* a viewport at the limit */
    scrspan_add(&sp, 0, 2147483647L);
    scrspan_add(&sp, -2147483647L - 1L, 5);
    CHECK(sp.n == 1 && sp.lo[0] == 0 && sp.hi[0] == 2147483647L);
}

/* the deterministic sweep */
static unsigned long rng = 12345UL;
static unsigned long rnd(unsigned long m)
{
    rng = (rng * 1103515245UL + 12345UL) & 0x7FFFFFFFUL;
    return (rng >> 8) % m;
}

static void test_random(void)
{
    int it;
    unsigned long fb0 = fallbacks_seen, multi = 0, sticky_moves = 0;
    for (it = 0; it < 6000; it++) {
        scene sc;
        scrspan sp;
        long vh = 40 + (long)rnd(560), sy, dy;
        int i, nl = 1 + (int)rnd(5), nr = 1 + (int)rnd(8), many = it % 5 == 0;
        if (many)
            nr = 10 + (int)rnd(20);
        scene_init(&sc, vh);
        if (rnd(3))
            root_content(&sc);
        for (i = 1; i <= nl; i++) {
            long b = (long)rnd(3000), h = 10 + (long)rnd(200);
            switch (rnd(4)) {
            case 0: sc.lay[i].mode = 0; break;
            case 1: case 2: set_fixed(&sc, i); break;
            default: set_sticky(&sc, i, b, h, (long)rnd(100), b + h + (long)rnd(800)); break;
            }
        }
        for (i = 0; i < nr; i++) {
            int l = (int)rnd(nl + 1);
            long top = (long)rnd(vh + 200) - 100, h = 1 + (long)rnd(many ? 12 : 150);
            if (l && sc.lay[l].mode == 2)
                top = sc.lay[l].b + (long)rnd(20);  /* sticky records sit at their layer's bounds */
            add_rec(&sc, l, top, top + h);
        }
        sy = (long)rnd(3500);
        dy = 1 + (long)rnd((unsigned long)vh - 1);
        if (rnd(2))
            dy = -dy;
        if (sy - dy < 0)
            sy = dy;
        if (step(&sc, sy, dy, &sp) != 0)
            printf("  random case %d failed\n", it);
        if (sp.n > 1)
            multi++;
        for (i = 1; i <= nl; i++)
            if (sc.lay[i].mode == 2 && layer_off(&sc, i, sy) != layer_off(&sc, i, sy - dy)
                && layer_off(&sc, i, sy) - layer_off(&sc, i, sy - dy) != dy)
                sticky_moves++;
    }
    printf("random sweep: 6000 steps, %lu with several spans, %lu fallbacks, %lu with a sticky layer between "
           "sticking and not (not following the copy)\n", multi, fallbacks_seen - fb0, sticky_moves);
    CHECK(multi > 500);
    CHECK(fallbacks_seen - fb0 > 20);
    CHECK(sticky_moves > 100);
}

int main(void)
{
    test_set();
    test_header_banner();
    test_layers();
    test_fallback();
    test_saturation();
    test_random();
    printf("scrspan: %lu oracle steps (%lu failed), %lu spans and %lu rows planned, %lu fallbacks; %s\n",
           steps_run, failed_steps, spans_total, rows_total, fallbacks_seen, bad ? "FAILED" : "ok");
    return bad || failed_steps ? 1 : 0;
}
