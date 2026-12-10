/* Host tests of the paint pre-pass and the report queue (C2f f4): the want
 * list is the image and mask records the area shows, in paint order; each
 * image is decoded once per paint; the reports of a paint are in the queue
 * when the paint ends and are sent in order as the output has room; a paint
 * is closed on every path and nothing feeds while one is open. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "prepass.h"
#include "caps.h"
#include "imgmem.h"

static int checks, failures;
#define CHECK(c, what) do { checks++; if (!(c)) { failures++; printf("FAIL: %s (line %d)\n", what, __LINE__); } } while (0)

/* ------------------------------------------------------------- stream */

static sw_u8 sb[65536];
static unsigned long sn;

static void le(unsigned long v, int n)
{
    while (n--) {
        sb[sn++] = (sw_u8)(v & 0xFF);
        v >>= 8;
    }
}

static void hdr(unsigned op, unsigned long len)
{
    le(len, 4);
    le(op, 2);
}

static sw_u32 adler(const sw_u8 *p, sw_u32 n)
{
    sw_u32 a = 1, b = 0, i;
    for (i = 0; i < n; i++) {
        a = (a + p[i]) % 65521UL;
        b = (b + a) % 65521UL;
    }
    return (b << 16) | a;
}

/* zlib with one stored block (n < 65536) */
static void put_stored(const sw_u8 *p, sw_u32 n)
{
    sw_u32 ad = adler(p, n);
    le(0x78, 1);
    le(0x01, 1);
    le(1, 1);
    le(n, 2);
    le(~n & 0xFFFFUL, 2);
    memcpy(sb + sn, p, (size_t)n);
    sn += n;
    le((ad >> 24) & 0xFF, 1);
    le((ad >> 16) & 0xFF, 1);
    le((ad >> 8) & 0xFF, 1);
    le(ad & 0xFF, 1);
}

/* An image whose zlib checksum is wrong: complete and AVAILABLE (only the
   header is checked at completion), FAILED when it is decoded. */
static sw_u32 corrupt_id;

/* 32 x 32: RGB555 DEFLATE (stride 64) or MASK1 RAW (stride 4) */
static void put_image(sw_u32 id, int mask)
{
    static sw_u8 px[2048];
    sw_u32 i, n = mask ? 128UL : 2048UL;
    for (i = 0; i < n; i++)
        px[i] = (sw_u8)((i & 1) ? ((id * 7 + i) & 0x7F) : (id * 13 + i));
    hdr(SW_OP_REGISTER_IMAGE, 20);
    le(id, 4);
    le(32, 2);
    le(32, 2);
    le(mask ? SW_PF_MASK1 : SW_PF_RGB555, 1);
    le(mask ? SW_CODEC_RAW : SW_CODEC_DEFLATE, 1);
    le(0, 2);
    le(n, 4);
    le(mask ? n : n + 11, 4);
    hdr(SW_OP_IMAGE_DATA, 8 + (mask ? n : n + 11));
    le(id, 4);
    le(0, 4);
    if (mask) {
        memcpy(sb + sn, px, (size_t)n);
        sn += n;
    } else {
        put_stored(px, n);
        if (id == corrupt_id)
            sb[sn - 1] ^= 1;
    }
}

static sw_u32 next_oid = 1;

static void put_draw(sw_u32 id, int mask, long x, long y)
{
    sw_u32 oid = next_oid++;
    hdr(mask ? SW_OP_DRAW_MASK : SW_OP_DRAW_IMAGE, mask ? 37 : 33);
    le(oid, 4);
    le(0, 4);
    le(oid, 4);
    le(0, 1);
    le(id, 4);
    if (mask)
        le(0x102030UL, 4);
    le((unsigned long)(x * 64), 4);
    le((unsigned long)(y * 64), 4);
    le(32UL * 64, 4);
    le(32UL * 64, 4);
}

static int feed(sw_session *s)
{
    unsigned long pos = 0;
    sw_size used;
    int ev = SW_EV_NEED_INPUT;
    while (pos < sn) {
        ev = sw_session_feed(s, sb + pos, (sw_size)(sn - pos), &used);
        pos += (unsigned long)used;
        if (ev == SW_EV_FATAL || ev == SW_EV_NEED_INPUT || ev == SW_EV_BUSY)
            break;
    }
    sn = 0;
    return ev;
}

/* The document: records A-G in this order (image, x, y):
   A 1 (10,10)   B 2 (10,600)   C 3 (10,470)   D 4 (700,10)
   E 1 (100,100) F mask 5 (50,50)              G 3 (10,480) */
static void put_document(void)
{
    hdr(SW_OP_BEGIN_DOCUMENT, 26);
    le(1, 4);
    le(640UL * 64, 4);
    le(4000UL * 64, 4);
    le(0xFFFFFFUL, 4);
    le(0, 2);
    le(32UL * 7, 4);
    le(0, 2);
    le(0, 2);
    put_image(1, 0);
    put_image(2, 0);
    put_image(3, 0);
    put_image(4, 0);
    put_image(5, 1);
    put_draw(1, 0, 10, 10);
    put_draw(2, 0, 10, 600);
    put_draw(3, 0, 10, 470);
    put_draw(4, 0, 700, 10);
    put_draw(1, 0, 100, 100);
    put_draw(5, 1, 50, 50);
    put_draw(3, 0, 10, 480);
    hdr(SW_OP_END_DOCUMENT, 12);
    le(1, 4);
    le(7, 4);
    le(0, 4);
}

/* -------------------------------------------------------------- hooks */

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

static sw_u32 wants[32];
static unsigned nwants;

static void t_want(void *u, sw_u32 id)
{
    (void)u;
    if (nwants < 32)
        wants[nwants++] = id;
}

static int guard_says = 1;

static int t_guard(void *u, sw_u32 size)
{
    (void)u;
    (void)size;
    return guard_says;
}

static unsigned decodings;

static void t_decoding(void *u, const sw_image_info *info)
{
    (void)u;
    (void)info;
    decodings++;
}

static unsigned lost_n;

static void t_lost(void *u, const sw_response *r)
{
    (void)u;
    (void)r;
    lost_n++;
}

static unsigned room_left;
static pp_report sent[32];
static unsigned nsent;

static int t_room(void *u)
{
    (void)u;
    return room_left > 0;
}

static void t_send(void *u, sw_u16 code, sw_u32 subject)
{
    (void)u;
    if (nsent < 32) {
        sent[nsent].code = code;
        sent[nsent].subject = subject;
        nsent++;
    }
    room_left--;
}

static int same(const sw_u32 *a, unsigned n, const sw_u32 *b, unsigned m)
{
    return n == m && memcmp(a, b, n * sizeof(sw_u32)) == 0;
}

/* -------------------------------------------------------------- tests */

/* budget: 0, the profile's image budget; else this budget, no reserve */
static sw_session *open_session_budget(im_env *env, sw_u32 budget)
{
    const caps_profile *pf = caps_profile_for(0, 32UL * CAPS_MIB);
    caps_over o;
    caps_budget b;
    sw_limits l;
    sw_session_params p;
    sw_session *s = (sw_session *)malloc(sizeof(sw_session));
    if (!s)
        exit(3);
    caps_over_none(&o);
    caps_budget_compute(&b, 32UL * CAPS_MIB, 14UL * CAPS_MIB, caps_other(pf, pf->draw_cap), &o);
    caps_limits(&l, pf, &b);
    caps_session_params(&p, pf, &b, &l, (sw_u16)(SW_FEATURE_BIT(SW_FEAT_MASKS) | caps_codec_features(&b)),
                        SW_PF_RGB555, SW_FORMAT_BIT(SW_PF_RGB555), 0);
    p.dec.preamble = 0;
    p.dec.features = p.dec.offered;
    if (budget) {
        p.image_budget = budget;
        p.decode_reserve = 0;
    }
    memset(env, 0, sizeof(*env));
    env->guard = t_guard;
    env->guard_min = 1;
    env->decoding = t_decoding;
    im_sink(env, &p.sink);
    im_copy_ops(env, &p.copy);
    if (sw_session_init(s, &A, &p) != SW_OK) {
        CHECK(0, "session");
        exit(3);
    }
    return s;
}

static sw_session *open_session(im_env *env)
{
    return open_session_budget(env, 0);
}

static void area(sw_drect *a, long x0, long y0, long x1, long y1)
{
    a->x0 = x0;
    a->y0 = y0;
    a->x1 = x1;
    a->y1 = y1;
}

static void test_want_list(void)
{
    static const sw_u32 top[] = { 1, 3, 1, 5 }, lower[] = { 2, 3, 3 }, panned[] = { 4, 1 };
    im_env env;
    sw_session *s;
    const sw_rec *list[16];
    const sw_doc *d;
    const sw_rec *rec;
    sw_iter it;
    int n = 0;
    pp_paint pp;
    pp_queue q;
    pp_report mem[8];
    sw_drect a;
    sw_draw dr;
    memset(&pp, 0, sizeof(pp));
    pp_queue_init(&q, mem, 8);
    live = 0;
    s = open_session(&env);
    put_document();
    CHECK(feed(s) != SW_EV_FATAL, "want: document fed");
    d = sw_session_document(s);
    CHECK(d != 0, "want: document shown");
    for (rec = sw_doc_first(d, &it); rec && n < 16; rec = sw_doc_next(&it))
        list[n++] = rec;
    /* rows 0-480: A, C (partly), E and F; B below, D to the right, G at the edge */
    area(&a, 0, 0, 640, 480);
    nwants = 0;
    decodings = 0;
    CHECK(pp_begin(&pp, s, &a, 0, 0, list, n, t_want, 0) == 1, "want: paint opened");
    CHECK(same(wants, nwants, top, 4) && pp.wanted == 4, "want: images and masks shown, paint order");
    CHECK(decodings == 2, "want: each image decoded once (1 and 3; the mask is RAW)");
    sw_paint_get(s, 1, &dr);
    CHECK(dr.kind == SW_DRAW_PIXELS, "want: drawn from the copy");
    CHECK(pp_begin(&pp, s, &a, 0, 0, list, n, t_want, 0) == 0, "want: no nested paint");
    sn = 0;
    hdr(SW_OP_PING, 4);
    le(9, 4);
    {
        sw_size used = 99;
        CHECK(sw_session_feed(s, sb, (sw_size)sn, &used) == SW_EV_BUSY && used == 0,
              "busy: no feed during a paint, nothing consumed");
    }
    sn = 0;
    pp_end(&pp, s, &q, t_lost, 0);
    CHECK(!pp.open && !s->painting && q.n == 0, "want: closed, no reports");
    pp_end(&pp, s, &q, t_lost, 0);
    CHECK(!pp.open, "want: a second end is harmless");
    /* the walk of the document gives the same list */
    nwants = 0;
    decodings = 0;
    pp_begin(&pp, s, &a, 0, 0, 0, -1, t_want, 0);
    CHECK(same(wants, nwants, top, 4), "want: document walk, same list");
    CHECK(decodings == 0, "want: copies kept, nothing decoded again");
    pp_end(&pp, s, &q, t_lost, 0);
    /* scrolled to rows 500-980 */
    nwants = 0;
    pp_begin(&pp, s, &a, 0, 500, 0, -1, t_want, 0);
    CHECK(same(wants, nwants, lower, 3), "want: scrolled");
    pp_end(&pp, s, &q, t_lost, 0);
    /* panned right by 100 */
    nwants = 0;
    pp_begin(&pp, s, &a, -100, 0, list, n, t_want, 0);
    CHECK(same(wants, nwants, panned, 2), "want: panned (A, C and F leave, D enters)");
    pp_end(&pp, s, &q, t_lost, 0);
    /* an empty area wants nothing, and still opens and closes */
    nwants = 0;
    area(&a, 0, 0, 0, 0);
    CHECK(pp_begin(&pp, s, &a, 0, 0, list, n, t_want, 0) == 1 && nwants == 0, "want: empty area");
    pp_end(&pp, s, &q, t_lost, 0);
    CHECK(!s->painting, "want: closed");
    sn = 0;
    hdr(SW_OP_PING, 4);
    le(9, 4);
    CHECK(feed(s) != SW_EV_BUSY, "want: input continues after the paint");
    sw_session_release(s);
    free(s);
    CHECK(live == 0 && env.blocks == 0 && env.copies == 0, "want: everything freed");
}

static void test_reports(void)
{
    im_env env;
    sw_session *s;
    pp_paint pp;
    pp_queue q;
    pp_report mem[PP_QUEUE_BOUND(2)];
    sw_drect a;
    sw_response r;
    memset(&pp, 0, sizeof(pp));
    pp_queue_init(&q, mem, PP_QUEUE_BOUND(2));
    live = 0;
    s = open_session(&env);
    put_document();
    feed(s);
    area(&a, 0, 0, 640, 480);
    /* the guard refuses: images 1 and 3 are memory failures */
    guard_says = 0;
    lost_n = 0;
    pp_begin(&pp, s, &a, 0, 0, 0, -1, 0, 0);
    pp_end(&pp, s, &q, t_lost, 0);
    CHECK(q.n == 2 && q.queued == 2 && lost_n == 0, "reports: queued when the paint ends");
    CHECK(!sw_paint_report(s, &r), "reports: drained from the library");
    CHECK(q.q[q.head].code == SW_ERR_DECODE_NO_MEMORY && q.q[q.head].subject == 1
          && q.q[(q.head + 1) % q.cap].subject == 3, "reports: DECODE_NO_MEMORY, paint order");
    /* backpressure: no room, nothing sent, input waits */
    nsent = 0;
    room_left = 0;
    CHECK(pp_flush(&q, t_room, t_send, 0) == 0 && nsent == 0 && q.n == 2, "flush: waits for room");
    room_left = 1;
    CHECK(pp_flush(&q, t_room, t_send, 0) == 0 && nsent == 1 && q.n == 1, "flush: one sent");
    room_left = 5;
    CHECK(pp_flush(&q, t_room, t_send, 0) == 1 && nsent == 2 && q.n == 0 && q.sent == 2, "flush: all sent");
    CHECK(sent[0].subject == 1 && sent[1].subject == 3, "flush: in order");
    /* the same revision painted again: no report repeated (4.8) */
    pp_begin(&pp, s, &a, 0, 0, 0, -1, 0, 0);
    pp_end(&pp, s, &q, t_lost, 0);
    CHECK(q.n == 0, "reports: once per image per revision");
    /* a queue smaller than the bound: counted and passed on, never silent */
    {
        pp_queue small;
        pp_report one[1];
        sw_session *s2;
        im_env env2;
        pp_queue_init(&small, one, 1);
        s2 = open_session(&env2);
        put_document();
        feed(s2);
        lost_n = 0;
        pp_begin(&pp, s2, &a, 0, 0, 0, -1, 0, 0);
        pp_end(&pp, s2, &small, t_lost, 0);
        CHECK(small.n == 1 && small.full == 1 && lost_n == 1, "queue: overflow counted and reported");
        sw_session_release(s2);
        free(s2);
        CHECK(env2.blocks == 0 && env2.copies == 0, "queue: session freed");
    }
    guard_says = 1;
    sw_session_release(s);
    free(s);
    CHECK(live == 0 && env.blocks == 0 && env.copies == 0, "reports: everything freed");
}

/* One paint, then a flush while the output stays blocked. */
static void paint_blocked(sw_session *s, pp_queue *q, const sw_drect *a)
{
    pp_paint pp;
    memset(&pp, 0, sizeof(pp));
    pp_begin(&pp, s, a, 0, 0, 0, -1, 0, 0);
    pp_end(&pp, s, q, t_lost, 0);
    room_left = 0;
    CHECK(pp_flush(q, t_room, t_send, 0) == 0 || q->n == 0, "blocked: nothing sent");
}

/* D-136 a: the second report of one image comes from a later paint of the
 * same revision while the queue waits. Image 4: DECODE_NO_MEMORY (the swap
 * guard refuses its copy), then evictions in other paints release enough
 * for a retry (IMAGES.md 4.8), which fails (bad checksum): DECODE_FAILED.
 * Both stay queued and leave in that order. */
static void test_second_report(void)
{
    im_env env;
    sw_session *s;
    sw_drect a;
    sw_draw dr;
    pp_queue q;
    pp_report mem[PP_QUEUE_BOUND(8)];
    sw_response r;
    /* U = 4 x (2059 + 64) + (128 + 64) = 8684; one copy (2048 + 64) fits,
       two do not */
    const sw_u32 u = 8684UL, dc = 2112UL;
    pp_queue_init(&q, mem, PP_QUEUE_BOUND(8));
    live = 0;
    s = open_session_budget(&env, u + dc + 1000UL);
    corrupt_id = 4;
    put_document();
    corrupt_id = 0;
    CHECK(feed(s) != SW_EV_FATAL && !s->stopped && s->image_used.lo == u && s->live == 5, "second: document held");
    nsent = 0;
    lost_n = 0;
    /* paint 1: only image 4 (D at 700,10); its copy is refused */
    guard_says = 0;
    area(&a, 690, 0, 740, 50);
    paint_blocked(s, &q, &a);
    CHECK(q.n == 1 && q.q[q.head].code == SW_ERR_DECODE_NO_MEMORY && q.q[q.head].subject == 4,
          "second: DECODE_NO_MEMORY queued, output blocked");
    guard_says = 1;
    /* paint 2: image 1 decoded; paint 3: image 2 evicts it (released grows) */
    area(&a, 0, 0, 50, 50);
    paint_blocked(s, &q, &a);
    area(&a, 0, 590, 50, 640);
    paint_blocked(s, &q, &a);
    CHECK(q.n == 1 && s->stats.evictions == 1, "second: an eviction, no report");
    /* paint 4: image 4 again, same revision: retried, fails */
    area(&a, 690, 0, 740, 50);
    paint_blocked(s, &q, &a);
    CHECK(q.n == 2 && q.queued == 2 && lost_n == 0 && nsent == 0,
          "second: one more report in a later paint, both kept");
    CHECK(q.q[(q.head + 1) % q.cap].code == SW_ERR_DECODE_FAILED && q.q[(q.head + 1) % q.cap].subject == 4,
          "second: DECODE_FAILED after DECODE_NO_MEMORY");
    sw_paint_begin(s);
    sw_paint_get(s, 4, &dr);
    sw_paint_end(s);
    CHECK(!sw_paint_report(s, &r) && dr.kind == SW_DRAW_PLACEHOLDER && dr.placeholder == SW_PH_DECODING_FAILED,
          "second: image 4 FAILED");
    /* paint 5: FAILED is permanent, NO_MEMORY was this revision's: nothing */
    paint_blocked(s, &q, &a);
    area(&a, 0, 0, 800, 800);
    paint_blocked(s, &q, &a);
    CHECK(q.n == 2 && q.queued == 2, "second: no further report in this revision");
    /* the output has room again: both leave, in order */
    room_left = 8;
    CHECK(pp_flush(&q, t_room, t_send, 0) == 1 && q.n == 0 && q.sent == 2 && nsent == 2,
          "second: both sent");
    CHECK(sent[0].code == SW_ERR_DECODE_NO_MEMORY && sent[0].subject == 4 && sent[1].code == SW_ERR_DECODE_FAILED
          && sent[1].subject == 4, "second: in order");
    CHECK(s->misuse == 0 && sw_store_check(s) == 0, "second: store consistent");
    sw_session_release(s);
    free(s);
    CHECK(live == 0 && env.blocks == 0 && env.copies == 0, "second: everything freed");
}

/* R1: reports go only to an open connection of their session. */
static int conn_net, conn_open;
static unsigned long conn_free;

static int c_room(void *u)
{
    (void)u;
    return pp_report_room(conn_net, conn_open, conn_free, 1024UL + 64);
}

static void test_report_room(void)
{
    pp_queue q;
    pp_report mem[4];
    CHECK(pp_report_room(0, 0, 0, 1088) == 1, "room: local fixture always");
    CHECK(pp_report_room(1, 0, 8192, 1088) == 0, "room: no open connection, never");
    CHECK(pp_report_room(1, 1, 8192, 1088) == 1, "room: open with room");
    CHECK(pp_report_room(1, 1, 1088, 1088) == 1 && pp_report_room(1, 1, 1087, 1088) == 0,
          "room: the reserve plus one report");
    /* disconnected or connecting, with an empty output buffer: kept, none
       counted as sent */
    pp_queue_init(&q, mem, 4);
    q.q[0].code = SW_ERR_DECODE_NO_MEMORY;
    q.q[0].subject = 7;
    q.q[1].code = SW_ERR_DECODE_FAILED;
    q.q[1].subject = 9;
    q.n = 2;
    nsent = 0;
    room_left = 100;
    conn_net = 1;
    conn_open = 0;
    conn_free = 8192;
    CHECK(pp_flush(&q, c_room, t_send, 0) == 0 && q.n == 2 && q.sent == 0 && nsent == 0,
          "room: not sent without a connection");
    /* open: sent in order */
    conn_open = 1;
    CHECK(pp_flush(&q, c_room, t_send, 0) == 1 && q.sent == 2 && nsent == 2 && sent[0].subject == 7
          && sent[1].subject == 9, "room: sent once open, in order");
}

int main(void)
{
    CHECK(PP_QUEUE_BOUND(1024) == 2048, "bound: two per image");
    test_want_list();
    test_reports();
    test_second_report();
    test_report_room();
    printf("prepass: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
