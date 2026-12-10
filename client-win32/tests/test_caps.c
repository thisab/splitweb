/* Host test of caps.c (C2f f2): profiles, the image budget of IMAGES.md
 * 4.1-4.2 with the settings of 4.6, LIMITS, and the library's allocator limit
 * (plan 4.3), with sessions of the 0.4 library made from the client's own
 * parameters (caps_session_params) and its image sink (imgmem.c):
 * - I3: the library's live bytes after init stay within the metadata bound;
 * - I1: registering images up to the budget is refused by the budget
 *   (CACHE_OVERFLOW), never by the allocator limit (OUT_OF_MEMORY). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "caps.h"
#include "imgmem.h"

static int checks, failures;
#define CHECK(c, what) do { checks++; if (!(c)) { failures++; printf("FAIL: %s (line %d)\n", what, __LINE__); } } while (0)

#define MIB CAPS_MIB
#define KIB CAPS_KIB

/* MiB with two decimals, as IMAGES.md 4.7 prints them */
static int near(sw_u32 v, double mib)
{
    double d = (double)v / (double)MIB - mib;
    return d > -0.011 && d < 0.011;
}

static void test_profiles(void)
{
    const caps_profile *p;
    CHECK(caps_profile_for(0, 8UL * MIB)->mib == 2, "8 MiB: profile 2");
    CHECK(caps_profile_for(0, 12UL * MIB - 1)->mib == 2, "below 12 MiB: profile 2");
    CHECK(caps_profile_for(0, 12UL * MIB)->mib == 4, "12 MiB: profile 4");
    CHECK(caps_profile_for(0, 24UL * MIB - 1)->mib == 4, "below 24 MiB: profile 4");
    CHECK(caps_profile_for(0, 24UL * MIB)->mib == 8, "24 MiB: profile 8");
    CHECK(caps_profile_for(4, 128UL * MIB)->mib == 4, "-m overrides");
    CHECK(caps_profile_for(3, 64UL * MIB) == 0, "no profile 3");
    /* the 2.5b values are kept: max_message, document budget, draw_cap, max_images */
    p = caps_profile_for(2, 0);
    CHECK(p->max_message == 16384 && p->doc_kib == 384 && p->draw_cap == 64UL * KIB && p->max_images == 256
          && !p->keep_previous, "profile 2");
    p = caps_profile_for(8, 0);
    CHECK(p->max_message == 65536 && p->doc_kib == 1024 && p->draw_cap == MIB && p->max_images == 1024
          && p->keep_previous, "profile 8");
    /* O of IMAGES.md 4.5: 0.74, 1.59, 3.46 MiB */
    CHECK(near(caps_other(caps_profile_for(2, 0), 64UL * KIB), 0.74), "O, profile 2");
    CHECK(near(caps_other(caps_profile_for(4, 0), 256UL * KIB), 1.59), "O, profile 4");
    CHECK(near(caps_other(caps_profile_for(8, 0), MIB), 3.46), "O, profile 8");
}

static sw_u32 mib(double v)
{
    return (sw_u32)(v * (double)MIB);
}

static void relations(const caps_budget *b, const char *what)
{
    CHECK(b->reserve <= b->budget && b->max_encoded <= b->budget - b->reserve && b->max_decoded <= b->budget
          && b->max_decoded <= CAPS_MAX_DEC, what);
    CHECK(b->budget == 0 || b->budget >= CAPS_A_MIN, what);
    CHECK(b->budget <= b->cap30, what);
    CHECK((b->budget == 0) == (b->tier == 0), what);
    CHECK(b->budget != 0 || (b->codecs == 0 && b->reserve == 0 && b->max_encoded == 0 && b->max_decoded == 0), what);
}

/* The rows of IMAGES.md 4.7 */
static void test_worked(void)
{
    caps_over o;
    caps_budget b;
    caps_over_none(&o);
    caps_budget_compute(&b, mib(7.6), mib(1.5), caps_other(caps_profile_for(2, 0), 64UL * KIB), &o);
    CHECK(b.budget == 0 && b.codecs == 0 && b.tier == 0, "8 MiB: A = 0, no codec");
    relations(&b, "8 MiB relations");
    caps_budget_compute(&b, mib(15.6), mib(6), caps_other(caps_profile_for(4, 0), 256UL * KIB), &o);
    CHECK(near(b.budget, 2.04) && near(b.reserve, 0.34) && near(b.max_encoded, 1.70) && near(b.max_decoded, 1.91)
          && b.codecs == (CAPS_DEFLATE | CAPS_JPEG), "16 MiB row");
    caps_budget_compute(&b, mib(31.6), mib(14), caps_other(caps_profile_for(8, 0), MIB), &o);
    CHECK(near(b.budget, 8.16) && near(b.reserve, 1.36) && near(b.max_encoded, 6.80) && near(b.max_decoded, 7.65),
          "32 MiB row (8.17 in IMAGES.md from rounded O)");
    caps_budget_compute(&b, mib(63.5), 21768UL * KIB, caps_other(caps_profile_for(8, 0), MIB), &o);
    CHECK(near(b.budget, 13.45) && near(b.reserve, 2.24) && near(b.max_encoded, 11.21) && near(b.max_decoded, 12.61)
          && near(b.headroom, 3.97), "64 MiB row (measured V)");
    caps_budget_compute(&b, mib(127.5), mib(75), caps_other(caps_profile_for(8, 0), MIB), &o);
    CHECK(near(b.budget, 38.25) && near(b.reserve, 6.38) && near(b.max_encoded, 31.87) && b.max_decoded == CAPS_MAX_DEC,
          "128 MiB row: 30 % of P, max_decoded at its cap");
    relations(&b, "128 MiB relations");
}

static void test_tiers_and_settings(void)
{
    caps_over o;
    caps_budget b, ref;
    sw_u32 other = caps_other(caps_profile_for(4, 0), 256UL * KIB), h = 2UL * MIB, p = 16UL * MIB;
    caps_over_none(&o);
    /* tier 2: room for 128 KiB with the DEFLATE workspace only */
    caps_budget_compute(&b, p, other + h + CAPS_WS_DEFLATE + 200UL * KIB, other, &o);
    CHECK(b.tier == 2 && b.codecs == CAPS_DEFLATE && b.ws_max == CAPS_WS_DEFLATE && b.budget == 200UL * KIB,
          "DEFLATE only");
    caps_budget_compute(&b, p, other + h + CAPS_WS_JPEG + CAPS_A_MIN, other, &o);
    CHECK(b.tier == 1 && b.budget == CAPS_A_MIN && b.ws_max == CAPS_WS_JPEG, "exactly A_min with JPEG");
    caps_budget_compute(&b, p, other + h + CAPS_WS_DEFLATE + CAPS_A_MIN - 1, other, &o);
    CHECK(b.tier == 0 && b.budget == 0, "just below A_min: A = 0");
    caps_budget_compute(&b, p, 0, other, &o);
    CHECK(b.tier == 0 && b.budget == 0, "no available memory");
    /* settings only lower */
    caps_budget_compute(&ref, mib(63.5), mib(40), other, &o);
    o.budget_kib = 4096;
    caps_budget_compute(&b, mib(63.5), mib(40), other, &o);
    CHECK(b.budget == 4UL * MIB && b.lowered && !b.ignored && b.reserve == b.budget / 6, "ImageBudgetKiB lowers");
    o.budget_kib = 1000000;
    caps_budget_compute(&b, mib(63.5), mib(40), other, &o);
    CHECK(b.budget == ref.budget && b.ignored && !b.lowered, "ImageBudgetKiB above: ignored");
    o.budget_kib = 100;
    caps_budget_compute(&b, mib(63.5), mib(40), other, &o);
    CHECK(b.budget == 0 && b.tier == 0, "ImageBudgetKiB below A_min: A = 0");
    caps_over_none(&o);
    o.reserve_kib = 64;
    o.max_enc_kib = 1024;
    o.max_dec_kib = 2048;
    caps_budget_compute(&b, mib(63.5), mib(40), other, &o);
    CHECK(b.budget == ref.budget && b.reserve == 64UL * KIB && b.max_encoded == MIB && b.max_decoded == 2UL * MIB
          && b.lowered, "the other settings lower");
    relations(&b, "lowered relations");
    o.reserve_kib = o.max_enc_kib = o.max_dec_kib = 0x7FFFFFFFUL;
    caps_budget_compute(&b, mib(63.5), mib(40), other, &o);
    CHECK(b.reserve == ref.reserve && b.max_encoded == ref.max_encoded && b.max_decoded == ref.max_decoded
          && b.ignored && !b.lowered, "larger values ignored");
    caps_over_none(&o);
    o.codecs = CAPS_DEFLATE;
    caps_budget_compute(&b, mib(63.5), mib(40), other, &o);
    CHECK(b.codecs == CAPS_DEFLATE && b.ws_max == CAPS_WS_DEFLATE && b.budget == ref.budget, "Codecs=deflate (A at 30 % of P)");
    o.codecs = CAPS_JPEG;
    caps_budget_compute(&b, mib(63.5), mib(40), other, &o);
    CHECK(b.codecs == CAPS_JPEG && b.ws_max == CAPS_WS_JPEG && b.budget == ref.budget, "Codecs=jpeg");
    o.codecs = 0;
    caps_budget_compute(&b, mib(63.5), mib(40), other, &o);
    CHECK(b.codecs == 0 && b.tier == 3 && b.budget > 0, "Codecs empty: RAW only");
    CHECK(caps_parse_codecs("deflate,jpeg") == (CAPS_DEFLATE | CAPS_JPEG) && caps_parse_codecs(" JPEG ") == CAPS_JPEG
          && caps_parse_codecs("") == 0 && caps_parse_codecs("png, deflatex,Deflate") == CAPS_DEFLATE,
          "Codecs parsing");
}

/* every P and V on a grid: the relations hold, nothing overflows */
static void test_sweep(void)
{
    static const sw_u32 ps[] = { 0, 1, 4UL * MIB, 8UL * MIB, 16UL * MIB, 64UL * MIB, 512UL * MIB,
                                 0x80000000UL, 0xFFFFFFFFUL };
    caps_over o;
    caps_budget b;
    unsigned i, j, k, bad = 0;
    caps_over_none(&o);
    for (i = 0; i < sizeof(ps) / sizeof(ps[0]); i++)
        for (j = 0; j < sizeof(ps) / sizeof(ps[0]); j++)
            for (k = 1; k <= 8; k *= 2) {
                const caps_profile *pf = caps_profile_for(k == 1 ? 0 : k, ps[i]);
                if (!pf)
                    continue;
                caps_budget_compute(&b, ps[i], ps[j], caps_other(pf, pf->draw_cap), &o);
                if (b.reserve > b.budget || b.max_encoded > b.budget - b.reserve || b.max_decoded > b.budget
                    || (b.budget && b.budget < CAPS_A_MIN) || b.budget > b.cap30
                    || (b.budget && b.budget > ps[j]))
                    bad++;
                if (caps_mem_limit(pf, pf->max_message, &b, 80) < b.budget)
                    bad++;
            }
    CHECK(bad == 0, "sweep: relations and no overflow");
}

/* ------------------------------------------------ sessions (I1, I3) */

static unsigned long live, fails;

static void *t_alloc(void *user, sw_size n)
{
    void *p;
    (void)user;
    p = malloc(n ? n : 1);
    if (p)
        live += (unsigned long)n;
    else
        fails++;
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

static sw_u8 sb[70000];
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

static int feed(sw_session *s, unsigned long *nomem, unsigned long *overflow)
{
    unsigned long pos = 0;
    sw_size used;
    int ev = SW_EV_NEED_INPUT, k;
    while (pos < sn) {
        ev = sw_session_feed(s, sb + pos, (sw_size)(sn - pos), &used);
        pos += (unsigned long)used;
        for (k = 0; k < s->nresp; k++) {
            if (s->resp[k].code == SW_ERR_OUT_OF_MEMORY)
                (*nomem)++;
            else if (s->resp[k].code == SW_ERR_CACHE_OVERFLOW)
                (*overflow)++;
        }
        if (ev == SW_EV_FATAL || ev == SW_EV_NEED_INPUT)
            break;
    }
    sn = 0;
    return ev;
}

static void session_case(unsigned mibp, sw_u32 phys, sw_u32 avail, const char *what)
{
    const caps_profile *pf = caps_profile_for(mibp, phys);
    caps_over o;
    caps_budget b;
    sw_limits l;
    sw_session_params p;
    sw_session *s = (sw_session *)malloc(sizeof(sw_session));
    im_env env;
    static sw_u8 rgb[768];
    unsigned long nomem = 0, overflow = 0, id;
    sw_u32 w = 512, h = 64, size = 1024UL * 64;     /* RGB555 512 x 64: 64 KiB per image */
    int ev = 0;
    if (!s)
        exit(3);
    caps_over_none(&o);
    caps_budget_compute(&b, phys, avail, caps_other(pf, pf->draw_cap), &o);
    caps_limits(&l, pf, &b);
    CHECK(sw_limits_valid(&l), what);
    caps_session_params(&p, pf, &b, &l, (sw_u16)SW_FEATURE_BIT(SW_FEAT_STICKY_LAYERS), SW_PF_RGB555,
                        SW_FORMAT_BIT(SW_PF_RGB555), 0);
    p.dec.preamble = 0;
    memset(&env, 0, sizeof(env));
    im_sink(&env, &p.sink);
    live = 0;
    CHECK(sw_session_init(s, &A, &p) == SW_OK, what);
    /* I3 */
    CHECK(s->mem.live <= caps_meta_bytes(pf->max_images, pf->max_message, (sw_u32)sizeof(sw_image)), what);
    /* I1: RAW images in documents until the budget refuses */
    for (id = 1; id <= 1000 && ev != SW_EV_FATAL && !overflow; id++) {
        sw_u32 off;
        hdr(SW_OP_BEGIN_DOCUMENT, 26);
        le(id, 4);
        le(640UL * 64, 4);
        le(4000UL * 64, 4);
        le(0xFFFFFFUL, 4);
        le(0, 2);
        le(0, 4);
        le(0, 2);
        le(0, 2);
        hdr(SW_OP_REGISTER_IMAGE, 20);
        le(id, 4);
        le(w, 2);
        le(h, 2);
        le(SW_PF_RGB555, 1);
        le(SW_CODEC_RAW, 1);
        le(0, 2);
        le(size, 4);
        le(size, 4);
        ev = feed(s, &nomem, &overflow);
        for (off = 0; off < size && ev != SW_EV_FATAL; off += 32768UL) {
            hdr(SW_OP_IMAGE_DATA, 8 + 32768UL);
            le(id, 4);
            le(off, 4);
            memset(sb + sn, (int)(id & 0x7F), 32768);
            sn += 32768UL;
            ev = feed(s, &nomem, &overflow);
        }
        hdr(SW_OP_END_DOCUMENT, 12);
        le(id, 4);
        le(0, 4);
        le(0, 4);
        ev = feed(s, &nomem, &overflow);
    }
    CHECK(ev != SW_EV_FATAL && nomem == 0 && fails == 0, what);
    CHECK(b.budget == 0 || overflow == 1, what);
    CHECK(sw_wide_cmp(s->image_used, sw_wide_from(b.budget - b.reserve)) <= 0, what);
    CHECK(s->mem.live <= p.mem_limit, what);
    sw_session_release(s);
    CHECK(live == 0 && env.blocks == 0, what);
    free(s);
    (void)rgb;
}

static void test_sessions(void)
{
    session_case(0, mib(15.6), mib(6), "session, 16 MiB");
    session_case(0, mib(31.6), mib(14), "session, 32 MiB");
    session_case(0, mib(63.5), 21768UL * KIB, "session, 64 MiB");
    session_case(2, mib(7.6), mib(1.5), "session, 8 MiB: A = 0");
    session_case(8, mib(127.5), mib(75), "session, 128 MiB");
}

int main(void)
{
    test_profiles();
    test_worked();
    test_tiers_and_settings();
    test_sweep();
    test_sessions();
    printf("caps: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
