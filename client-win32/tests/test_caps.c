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
#include "palcore.h"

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

/* The Codecs setting as read from an INI file (D-138). These tests check the
 * client's interpretation of the two reads (caps_codecs_setting) against a
 * stand-in for GetPrivateProfileStringA on an INI text held in memory; they
 * are not a test of the Windows profile API. The stand-in has two ways of
 * returning a default: unchanged, and with every byte below 0x21 removed (a
 * model of a profile API that trims a control-character default; the
 * behaviour of Windows 98 itself is not established here). */
static void ini_read(const char *ini, const char *sec, const char *key, const char *def, int trim_def,
                     char *out, unsigned n)
{
    const char *p = ini;
    int in_sec = 0;
    unsigned k;
    while (*p) {
        const char *e = p, *v;
        while (*e && *e != '\n')
            e++;
        if (*p == '[') {
            unsigned l = (unsigned)strlen(sec);
            in_sec = !strncmp(p + 1, sec, l) && p[1 + l] == ']';
        } else if (in_sec && !strncmp(p, key, strlen(key))
                   && p[strlen(key) + strspn(p + strlen(key), " ")] == '=') {
            v = p + strlen(key) + strspn(p + strlen(key), " ") + 1;
            while (v < e && *v == ' ')
                v++;
            for (k = 0; v < e && k + 1 < n; k++)
                out[k] = *v++;
            while (k && out[k - 1] == ' ')
                k--;
            out[k] = 0;
            return;
        }
        p = *e ? e + 1 : e;
    }
    for (k = 0; *def && k + 1 < n; def++)
        if (!trim_def || (unsigned char)*def > ' ')
            out[k++] = *def;
    out[k] = 0;
}

static int read_codecs(const char *ini, int trim_def)
{
    char a[64], b[64];
    ini_read(ini, "images", "Codecs", CAPS_CODECS_DEFAULT_A, trim_def, a, sizeof(a));
    ini_read(ini, "images", "Codecs", CAPS_CODECS_DEFAULT_B, trim_def, b, sizeof(b));
    return caps_codecs_setting(a, b);
}

/* the former reading: one read with the default "\x01" */
static int read_codecs_v1(const char *ini, int trim_def)
{
    char t[64];
    ini_read(ini, "images", "Codecs", "\x01", trim_def, t, sizeof(t));
    return t[0] != 1 ? caps_parse_codecs(t) : -1;
}

static void test_codecs_setting(void)
{
    static const char *no_section = "[network]\nserver=127.0.0.1\nport=8094\n";
    static const char *no_key = "[network]\nport=8094\n[images]\nImageBudgetKiB=4096\n";
    static const char *key_other_section = "[network]\nCodecs=deflate\n[images]\nMaxEncodedKiB=64\n";
    static const char *empty = "[images]\nCodecs=\n";
    static const char *blank = "[images]\nCodecs=   \n";
    static const char *deflate = "[images]\nCodecs=deflate\n";
    static const char *both = "[images]\nCodecs=JPEG, deflate\n";
    static const char *jpeg = "[images]\nCodecs = jpeg\n";
    static const char *unknown = "[images]\nCodecs=png\n";
    static const char *like_a = "[images]\nCodecs=a\n";
    static const char *like_b = "[images]\nCodecs=b\n";
    int trim;
    caps_over o;
    caps_budget b;
    sw_u32 other = caps_other(caps_profile_for(8, 0), MIB);

    for (trim = 0; trim < 2; trim++) {
        const char *how = trim ? " (defaults trimmed)" : " (defaults as given)";
        char what[96];
#define CC(ini, want, name) do { sprintf(what, "Codecs: %s%s", name, how); \
                                 CHECK(read_codecs(ini, trim) == (want), what); } while (0)
        CC(no_section, -1, "no [images] section: not set");
        CC(no_key, -1, "no Codecs key: not set");
        CC(key_other_section, -1, "Codecs in another section: not set");
        CC(empty, 0, "empty value: RAW only");
        CC(blank, 0, "blank value: RAW only");
        CC(deflate, CAPS_DEFLATE, "deflate");
        CC(jpeg, CAPS_JPEG, "jpeg");
        CC(both, CAPS_DEFLATE | CAPS_JPEG, "both, any case and order");
        CC(unknown, 0, "unknown name only: RAW only");
        CC(like_a, 0, "a value equal to one default: present, RAW only");
        CC(like_b, 0, "a value equal to the other default: present, RAW only");
#undef CC
    }
    /* the former sentinel reading: right while the default comes back as given,
       RAW only for a missing key when it is trimmed (the smoke-test symptom) */
    CHECK(read_codecs_v1(no_section, 0) == -1 && read_codecs_v1(empty, 0) == 0, "former reading, defaults as given");
    CHECK(read_codecs_v1(no_section, 1) == 0 && read_codecs_v1(no_key, 1) == 0,
          "former reading, defaults trimmed: a missing key reads as RAW only");
    CHECK(caps_codecs_setting("", "") == 0 && caps_codecs_setting("deflate", "deflate") == CAPS_DEFLATE
          && caps_codecs_setting("a", "b") == -1 && caps_codecs_setting("", "b") == -1
          && caps_codecs_setting("ab", "a") == -1, "caps_codecs_setting directly");

    /* the interpretation feeds the unchanged policy: not set = automatic
       (both codecs at 64 MiB), empty = RAW only (tier 3), explicit = still
       bounded by memory (no codec without room for its W) */
    caps_over_none(&o);
    o.codecs = read_codecs(no_section, 1);
    caps_budget_compute(&b, mib(63.5), mib(40), other, &o);
    CHECK(b.tier == 1 && b.codecs == (CAPS_DEFLATE | CAPS_JPEG), "not set: automatic, both codecs at 64 MiB");
    o.codecs = read_codecs(empty, 1);
    caps_budget_compute(&b, mib(63.5), mib(40), other, &o);
    CHECK(b.tier == 3 && b.codecs == 0 && b.budget > 0, "empty: RAW only");
    o.codecs = read_codecs(both, 1);
    caps_budget_compute(&b, mib(7.6), mib(1.5), caps_other(caps_profile_for(2, 0), 64UL * KIB), &o);
    CHECK(b.budget == 0 && b.codecs == 0 && b.tier == 0, "explicit codecs at 8 MiB: still no image budget");
    o.codecs = read_codecs(jpeg, 1);
    caps_budget_compute(&b, mib(63.5), mib(40), other, &o);
    CHECK(b.codecs == CAPS_JPEG && caps_codec_features(&b) == SW_FEATURE_BIT(SW_FEAT_IMAGE_JPEG), "explicit jpeg: JPEG offered only");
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
                if (caps_mem_limit(pf, pf->max_message, &b, 80, 0) < b.budget
                    || caps_mem_limit(pf, pf->max_message, &b, 80, 1) < b.budget)
                    bad++;
            }
    CHECK(bad == 0, "sweep: relations and no overflow");
}

/* ------------------------------------------------ sessions (I1, I3) */

static unsigned long live, fails, nalloc, fail_at, injected;

static void *t_alloc(void *user, sw_size n)
{
    void *p;
    (void)user;
    if (fail_at && ++nalloc == fail_at) {
        injected++;
        return 0;
    }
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
    CHECK(s->mem.live <= caps_meta_bytes(pf->max_images, pf->max_message, (sw_u32)sizeof(sw_image), 0), what);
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

/* ---------------------------------------- DEFLATE copies (C2f f3) */

#define DW 256U                 /* RGB555 256 x 128: stride 512, 64 KiB decoded */
#define DH 128U
#define DSTRIDE 512UL
#define DSIZE (DSTRIDE * DH)

static sw_u8 raw[DSIZE], enc[DSIZE + 64];

static sw_u8 pat(sw_u32 id, sw_u32 x, sw_u32 y)
{
    sw_u8 v = (sw_u8)((id * 37UL + y * 11UL + x * 3UL) & 0xFF);
    return (sw_u8)((x & 1) ? (v & 0x7F) : v);      /* RGB555: bit 15 clear */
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

/* zlib with stored blocks (RFC 1950/1951) */
static sw_u32 zl_stored(sw_u8 *out, const sw_u8 *p, sw_u32 n)
{
    sw_u32 o = 0, ad = adler(p, n);
    out[o++] = 0x78;
    out[o++] = 0x01;
    do {
        sw_u32 k = n > 65535UL ? 65535UL : n;
        out[o++] = (sw_u8)(k == n ? 1 : 0);
        out[o++] = (sw_u8)(k & 0xFF);
        out[o++] = (sw_u8)(k >> 8);
        out[o++] = (sw_u8)(~k & 0xFF);
        out[o++] = (sw_u8)((~k >> 8) & 0xFF);
        memcpy(out + o, p, (size_t)k);
        o += k;
        p += k;
        n -= k;
    } while (n);
    out[o++] = (sw_u8)(ad >> 24);
    out[o++] = (sw_u8)(ad >> 16);
    out[o++] = (sw_u8)(ad >> 8);
    out[o++] = (sw_u8)ad;
    return o;
}

static int guard_says;
static unsigned long guard_calls;

static int t_guard(void *user, sw_u32 size)
{
    (void)user;
    (void)size;
    guard_calls++;
    return guard_says;
}

static unsigned long decodings;

static void t_decoding(void *user, const sw_image_info *info)
{
    (void)user;
    (void)info;
    decodings++;
}

/* One document of n DEFLATE images, image i at y = i * 200 px, fed as it is
   built. */
static int deflate_doc(sw_session *ses, unsigned n, unsigned long *nomem, unsigned long *overflow)
{
    unsigned i;
    sw_u32 x, y, esize, off;
    hdr(SW_OP_BEGIN_DOCUMENT, 26);
    le(1, 4);
    le(640UL * 64, 4);
    le(4000UL * 64, 4);
    le(0xFFFFFFUL, 4);
    le(0, 2);
    le(32UL * n, 4);
    le(0, 2);
    le(0, 2);
    for (i = 1; i <= n; i++) {
        for (y = 0; y < DH; y++)
            for (x = 0; x < DSTRIDE; x++)
                raw[y * DSTRIDE + x] = pat(i, x, y);
        esize = zl_stored(enc, raw, DSIZE);
        hdr(SW_OP_REGISTER_IMAGE, 20);
        le(i, 4);
        le(DW, 2);
        le(DH, 2);
        le(SW_PF_RGB555, 1);
        le(SW_CODEC_DEFLATE, 1);
        le(0, 2);
        le(DSIZE, 4);
        le(esize, 4);
        for (off = 0; off < esize; off += 30000UL) {
            sw_u32 k = esize - off > 30000UL ? 30000UL : esize - off;
            hdr(SW_OP_IMAGE_DATA, 8 + k);
            le(i, 4);
            le(off, 4);
            memcpy(sb + sn, enc + off, (size_t)k);
            sn += k;
        }
        if (feed(ses, nomem, overflow) == SW_EV_FATAL)
            return SW_EV_FATAL;
    }
    for (i = 1; i <= n; i++) {
        hdr(SW_OP_DRAW_IMAGE, 33);
        le(i, 4);
        le(0, 4);
        le(i, 4);
        le(0, 1);
        le(i, 4);
        le(0, 4);
        le((unsigned long)i * 200UL * 64, 4);
        le((unsigned long)DW * 64, 4);
        le((unsigned long)DH * 64, 4);
    }
    hdr(SW_OP_END_DOCUMENT, 12);
    le(1, 4);
    le(n, 4);
    le(0, 4);
    return feed(ses, nomem, overflow);
}

typedef struct dstat {
    unsigned long pixels, ph_full, ph_other, bad_rows, rep_nomem, rep_other, l1_over, mem_over;
    int init, ev;
} dstat;

/* A session with the client's parameters and DEFLATE images, each painted in
   turn (pass times), checking the decoded rows through im_row. */
static void deflate_session(const caps_profile *pf, const caps_budget *b, unsigned n, int passes,
                            im_env *env, dstat *st)
{
    sw_limits l;
    sw_session_params p;
    sw_session *s = (sw_session *)malloc(sizeof(sw_session));
    unsigned long nomem = 0, overflow = 0;
    unsigned i;
    int pass;
    if (!s)
        exit(3);
    memset(st, 0, sizeof(*st));
    caps_limits(&l, pf, b);
    caps_session_params(&p, pf, b, &l, (sw_u16)(SW_FEATURE_BIT(SW_FEAT_STICKY_LAYERS) | caps_codec_features(b)),
                        SW_PF_RGB555, SW_FORMAT_BIT(SW_PF_RGB555), 0);
    p.dec.preamble = 0;
    p.dec.features = p.dec.offered;     /* no HELLO_ACK: enabled as offered */
    memset(env, 0, sizeof(*env));
    env->guard = t_guard;
    env->guard_min = 1;
    env->decoding = t_decoding;
    im_sink(env, &p.sink);
    im_copy_ops(env, &p.copy);
    st->init = sw_session_init(s, &A, &p);
    if (st->init != SW_OK) {
        free(s);
        return;
    }
    sn = 0;
    st->ev = deflate_doc(s, n, &nomem, &overflow);
    for (pass = 0; pass < passes; pass++)
        for (i = 1; i <= n; i++) {
            sw_draw dr;
            sw_response r;
            if (sw_paint_begin(s) != SW_OK)
                break;
            sw_paint_want(s, i);
            sw_paint_prepare(s);
            sw_paint_get(s, i, &dr);
            if (dr.kind == SW_DRAW_PIXELS) {
                sw_image_info info;
                sw_u32 y;
                memset(&info, 0, sizeof(info));
                info.image_id = i;
                info.width = DW;
                info.height = DH;
                info.format = SW_PF_RGB555;
                info.codec = SW_CODEC_DEFLATE;
                info.stride = DSTRIDE;
                info.decoded_size = DSIZE;
                info.encoded_size = dr.img->encoded_size;
                st->pixels++;
                for (y = 0; y < DH; y += 37) {
                    const sw_u8 *row = im_row(dr.pixels, &info, y);
                    if (!row || row[0] != pat(i, 0, y) || row[DSTRIDE - 1] != pat(i, DSTRIDE - 1, y))
                        st->bad_rows++;
                }
            } else if (dr.placeholder == SW_PH_CACHE_FULL) {
                st->ph_full++;
            } else {
                st->ph_other++;
            }
            if (s->l1_used > b->budget)
                st->l1_over++;
            if (s->mem.live > p.mem_limit)
                st->mem_over++;
            sw_paint_end(s);
            while (sw_paint_report(s, &r))
                if (r.code == SW_ERR_DECODE_NO_MEMORY)
                    st->rep_nomem++;
                else
                    st->rep_other++;
        }
    sw_session_release(s);
    free(s);
}

static void test_deflate(void)
{
    const caps_profile *pf = caps_profile_for(0, mib(31.6));
    caps_over o;
    caps_budget b;
    im_env env;
    dstat st;
    unsigned n;
    unsigned long k, ran;
    caps_over_none(&o);
    caps_budget_compute(&b, mib(31.6), mib(14), caps_other(pf, pf->draw_cap), &o);
    CHECK(caps_codec_features(&b) == (SW_FEATURE_BIT(SW_FEAT_IMAGE_DEFLATE) | SW_FEATURE_BIT(SW_FEAT_IMAGE_JPEG)),
          "codecs: both offered in tier 1");
    /* encoded images fill three quarters of A - R, so the copies cannot all
       stay: the second pass decodes evicted ones again */
    n = (unsigned)((b.budget - b.reserve) / 4 * 3 / (DSIZE + 128));
    CHECK(n >= 8, "deflate: enough images for evictions");
    live = 0;
    fail_at = 0;
    guard_says = 1;
    guard_calls = decodings = 0;
    deflate_session(pf, &b, n, 2, &env, &st);
    CHECK(st.init == SW_OK && st.ev != SW_EV_FATAL, "deflate: session and document");
    CHECK(st.pixels == 2UL * n && st.ph_full == 0 && st.ph_other == 0, "deflate: every image drawn");
    CHECK(st.bad_rows == 0, "deflate: rows bottom-up as decoded");
    CHECK(st.l1_over == 0 && st.mem_over == 0, "deflate: L <= A, mem_limit never binds");
    CHECK(st.rep_nomem == 0 && st.rep_other == 0, "deflate: no reports");
    CHECK(env.copies_made > (unsigned long)n && decodings == env.copies_made && guard_calls == env.copies_made,
          "deflate: evicted copies decoded again; decoding() and the guard once per decode");
    CHECK(env.copies == 0 && env.blocks == 0 && live == 0, "deflate: everything freed");
    /* the swap guard refuses: a memory failure, reported once per image */
    guard_says = 0;
    deflate_session(pf, &b, 4, 1, &env, &st);
    CHECK(st.pixels == 0 && st.ph_full == 4 && st.rep_nomem == 4 && env.guard_refusals == 4,
          "guard: refusal is a memory failure, DECODE_NO_MEMORY");
    CHECK(env.copies == 0 && env.blocks == 0 && live == 0, "guard: everything freed");
    guard_says = 1;
    /* every allocation failing in turn: graceful, everything freed */
    ran = 0;
    for (k = 1; k < 4000; k++) {
        live = 0;
        nalloc = 0;
        injected = 0;
        fail_at = k;
        deflate_session(pf, &b, 3, 1, &env, &st);
        if (st.bad_rows || st.l1_over || st.mem_over || env.copies || env.blocks || live) {
            CHECK(0, "allocation failures: a run left state or bad rows");
            break;
        }
        ran++;
        if (!injected)
            break;
    }
    CHECK(ran > 10 && !injected, "allocation failures: every allocation failed once");
    fail_at = 0;
    /* A = 0 offers no codec */
    caps_budget_compute(&b, mib(7.6), mib(1.5), caps_other(caps_profile_for(2, 0), 64UL * KIB), &o);
    CHECK(b.budget == 0 && caps_codec_features(&b) == 0, "A = 0: no codec offered");
    /* the guard arithmetic (IMAGES.md 4.8) */
    CHECK(caps_guard_ok(10UL * MIB, 1UL * MIB, 2UL * MIB), "guard: room");
    CHECK(caps_guard_ok(3UL * MIB, 1UL * MIB, 2UL * MIB), "guard: exactly H left");
    CHECK(!caps_guard_ok(3UL * MIB - 1, 1UL * MIB, 2UL * MIB), "guard: below H");
    CHECK(!caps_guard_ok(MIB / 2, 1UL * MIB, 0), "guard: less than the copy");
}

/* A DEFLATE MASK1 image (60 x 16: stride 8, two padding bits per row), drawn
   by DRAW_MASK through the copy path: rows bottom-up like a RAW mask. */
static void test_deflate_mask(void)
{
    const caps_profile *pf = caps_profile_for(0, mib(31.6));
    caps_over o;
    caps_budget b;
    sw_limits l;
    sw_session_params p;
    sw_session *s = (sw_session *)malloc(sizeof(sw_session));
    im_env env;
    unsigned long nomem = 0, overflow = 0;
    sw_u32 x, y, esize, bad = 0;
    sw_draw dr;
    int ev;
    sw_u8 m[8 * 16];
    if (!s)
        exit(3);
    caps_over_none(&o);
    caps_budget_compute(&b, mib(31.6), mib(14), caps_other(pf, pf->draw_cap), &o);
    caps_limits(&l, pf, &b);
    caps_session_params(&p, pf, &b, &l, (sw_u16)(SW_FEATURE_BIT(SW_FEAT_MASKS) | caps_codec_features(&b)),
                        SW_PF_RGB555, SW_FORMAT_BIT(SW_PF_RGB555), 0);
    p.dec.preamble = 0;
    p.dec.features = p.dec.offered;
    memset(&env, 0, sizeof(env));
    im_sink(&env, &p.sink);
    im_copy_ops(&env, &p.copy);
    live = 0;
    CHECK(sw_session_init(s, &A, &p) == SW_OK, "mask: session");
    for (y = 0; y < 16; y++)
        for (x = 0; x < 8; x++)
            m[y * 8 + x] = (sw_u8)(x == 7 ? ((y * 29U) & 0xFC) : ((y * 13U + x * 7U) & 0xFF));
    esize = zl_stored(enc, m, sizeof(m));
    sn = 0;
    hdr(SW_OP_BEGIN_DOCUMENT, 26);
    le(1, 4);
    le(640UL * 64, 4);
    le(4000UL * 64, 4);
    le(0xFFFFFFUL, 4);
    le(0, 2);
    le(32, 4);
    le(0, 2);
    le(0, 2);
    hdr(SW_OP_REGISTER_IMAGE, 20);
    le(7, 4);
    le(60, 2);
    le(16, 2);
    le(SW_PF_MASK1, 1);
    le(SW_CODEC_DEFLATE, 1);
    le(0, 2);
    le(sizeof(m), 4);
    le(esize, 4);
    hdr(SW_OP_IMAGE_DATA, 8 + esize);
    le(7, 4);
    le(0, 4);
    memcpy(sb + sn, enc, (size_t)esize);
    sn += esize;
    hdr(SW_OP_DRAW_MASK, 37);
    le(1, 4);
    le(0, 4);
    le(1, 4);
    le(0, 1);
    le(7, 4);
    le(0x102030UL, 4);
    le(0, 4);
    le(0, 4);
    le(60UL * 64, 4);
    le(16UL * 64, 4);
    hdr(SW_OP_END_DOCUMENT, 12);
    le(1, 4);
    le(1, 4);
    le(0, 4);
    ev = feed(s, &nomem, &overflow);
    CHECK(ev != SW_EV_FATAL && nomem == 0, "mask: document");
    CHECK(sw_paint_begin(s) == SW_OK, "mask: paint");
    sw_paint_want(s, 7);
    sw_paint_prepare(s);
    sw_paint_get(s, 7, &dr);
    CHECK(dr.kind == SW_DRAW_PIXELS && env.copies == 1, "mask: decoded into a copy");
    if (dr.kind == SW_DRAW_PIXELS) {
        sw_image_info info;
        memset(&info, 0, sizeof(info));
        info.image_id = 7;
        info.width = 60;
        info.height = 16;
        info.format = SW_PF_MASK1;
        info.codec = SW_CODEC_DEFLATE;
        info.stride = 8;
        info.decoded_size = sizeof(m);
        info.encoded_size = esize;
        for (y = 0; y < 16; y++) {
            const sw_u8 *row = im_row(dr.pixels, &info, y);
            if (!row || memcmp(row, m + y * 8, 8) != 0)
                bad++;
        }
        CHECK(bad == 0, "mask: rows bottom-up");
    }
    sw_paint_end(s);
    sw_session_release(s);
    CHECK(live == 0 && env.blocks == 0 && env.copies == 0, "mask: everything freed");
    free(s);
}

/* Shared 8x8 PAL8 JPEG fixture for the memory-accounting tests. */
static const sw_u8 jpg8x8[] = {
    0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 0x4a, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01,
    0x00, 0x01, 0x00, 0x00, 0xff, 0xdb, 0x00, 0x43, 0x00, 0x08, 0x06, 0x06, 0x07, 0x06, 0x05, 0x08,
    0x07, 0x07, 0x07, 0x09, 0x09, 0x08, 0x0a, 0x0c, 0x14, 0x0d, 0x0c, 0x0b, 0x0b, 0x0c, 0x19, 0x12,
    0x13, 0x0f, 0x14, 0x1d, 0x1a, 0x1f, 0x1e, 0x1d, 0x1a, 0x1c, 0x1c, 0x20, 0x24, 0x2e, 0x27, 0x20,
    0x22, 0x2c, 0x23, 0x1c, 0x1c, 0x28, 0x37, 0x29, 0x2c, 0x30, 0x31, 0x34, 0x34, 0x34, 0x1f, 0x27,
    0x39, 0x3d, 0x38, 0x32, 0x3c, 0x2e, 0x33, 0x34, 0x32, 0xff, 0xdb, 0x00, 0x43, 0x01, 0x09, 0x09,
    0x09, 0x0c, 0x0b, 0x0c, 0x18, 0x0d, 0x0d, 0x18, 0x32, 0x21, 0x1c, 0x21, 0x32, 0x32, 0x32, 0x32,
    0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32,
    0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32,
    0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0xff, 0xc0,
    0x00, 0x11, 0x08, 0x00, 0x08, 0x00, 0x08, 0x03, 0x01, 0x22, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11,
    0x01, 0xff, 0xc4, 0x00, 0x1f, 0x00, 0x00, 0x01, 0x05, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09,
    0x0a, 0x0b, 0xff, 0xc4, 0x00, 0xb5, 0x10, 0x00, 0x02, 0x01, 0x03, 0x03, 0x02, 0x04, 0x03, 0x05,
    0x05, 0x04, 0x04, 0x00, 0x00, 0x01, 0x7d, 0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21,
    0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08, 0x23,
    0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17,
    0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a,
    0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a,
    0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a,
    0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99,
    0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7,
    0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5,
    0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1,
    0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xff, 0xc4, 0x00, 0x1f, 0x01, 0x00, 0x03,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0xff, 0xc4, 0x00, 0xb5, 0x11, 0x00,
    0x02, 0x01, 0x02, 0x04, 0x04, 0x03, 0x04, 0x07, 0x05, 0x04, 0x04, 0x00, 0x01, 0x02, 0x77, 0x00,
    0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13,
    0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0, 0x15,
    0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26, 0x27,
    0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
    0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88,
    0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6,
    0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4,
    0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe2,
    0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9,
    0xfa, 0xff, 0xda, 0x00, 0x0c, 0x03, 0x01, 0x00, 0x02, 0x11, 0x03, 0x11, 0x00, 0x3f, 0x00, 0xe4,
    0xb5, 0x2d, 0x10, 0xb1, 0x60, 0x14, 0x00, 0x06, 0x49, 0x3d, 0xa8, 0xa2, 0x8a, 0xfb, 0x1a, 0x19,
    0x2e, 0x0f, 0x97, 0xe1, 0x38, 0xb8, 0x9f, 0x15, 0x57, 0xfb, 0x42, 0x5a, 0x9f, 0xff, 0xd9
};

/* ------------------------------ combined memory pressure (M3, D-136 c) */

/* Feeds sb in fixed pieces of 4096 bytes, as the client's input buffer
   does, so that frames crossing a piece end go through the decoder's frame
   buffer (IMAGE_DATA is streamed to the sink and never buffered). */
static int feed_pieces(sw_session *s, unsigned long *nomem, unsigned long *overflow, unsigned long *other)
{
    unsigned long pos = 0;
    int ev = SW_EV_NEED_INPUT, k;
    while (pos < sn) {
        unsigned long end = (pos / 4096UL + 1) * 4096UL, n = (end < sn ? end : sn) - pos;
        sw_size used = 0;
        ev = sw_session_feed(s, sb + pos, (sw_size)n, &used);
        pos += (unsigned long)used;
        for (k = 0; k < s->nresp; k++) {
            if (s->resp[k].code == SW_ERR_OUT_OF_MEMORY)
                (*nomem)++;
            else if (s->resp[k].code == SW_ERR_CACHE_OVERFLOW)
                (*overflow)++;
            else
                (*other)++;
        }
        if (ev == SW_EV_FATAL || (used == 0 && ev == SW_EV_NEED_INPUT))
            break;
    }
    sn = 0;
    return ev;
}

#define PW_SMALL 128U           /* PAL8 128 x 128: 16 KiB decoded */
#define PW_BIG_W 256U           /* PAL8 256 x 255: 65280 decoded, one frame of 65299 */
#define PW_BIG_H 255U

/* One PAL8 image, its data in one IMAGE_DATA frame. Width is a multiple of 4. */
static void pr_compressed(sw_u32 id, sw_u32 w, sw_u32 h, sw_u8 codec,
                          const sw_u8 *data, sw_u32 esize)
{
    hdr(SW_OP_REGISTER_IMAGE, 20);
    le(id, 4);
    le(w, 2);
    le(h, 2);
    le(SW_PF_PAL8, 1);
    le(codec, 1);
    le(0, 2);
    le(w * h, 4);
    le(esize, 4);
    hdr(SW_OP_IMAGE_DATA, 8 + esize);
    le(id, 4);
    le(0, 4);
    memcpy(sb + sn, data, (size_t)esize);
    sn += esize;
}

static void pr_image(sw_u32 id, sw_u32 w, sw_u32 h)
{
    sw_u32 n = w * h, i, esize;
    for (i = 0; i < n; i++)
        raw[i] = (sw_u8)(id * 29UL + i);
    esize = zl_stored(enc, raw, n);
    pr_compressed(id, w, h, SW_CODEC_DEFLATE, enc, esize);
}

/* n DRAW_IMAGE records (cost 32 each) of the small images 2..nimg, fed as
   built. */
static int pr_records(sw_session *s, unsigned long n, sw_u32 nimg, unsigned long *nomem, unsigned long *overflow,
                      unsigned long *other)
{
    unsigned long k;
    int ev = SW_EV_NEED_INPUT;
    for (k = 1; k <= n && ev != SW_EV_FATAL; k++) {
        hdr(SW_OP_DRAW_IMAGE, 33);
        le(k, 4);
        le(0, 4);
        le(k, 4);
        le(0, 1);
        le(2 + (sw_u32)(k % (nimg - 1)), 4);   /* small images only (no stretch) */
        le((k % 4) * 150UL * 64, 4);
        le((k / 4 % 100) * 32UL * 64, 4);
        le(PW_SMALL * 64UL, 4);
        le(PW_SMALL * 64UL, 4);
        if (sn > 60000UL)
            ev = feed_pieces(s, nomem, overflow, other);
    }
    if (ev != SW_EV_FATAL)
        ev = feed_pieces(s, nomem, overflow, other);
    return ev;
}

/* BEGIN_DOCUMENT; title_len bytes of title (bstr16) make it a long frame. */
static void pr_begin(sw_u32 rev, unsigned long records, sw_u32 title_len)
{
    hdr(SW_OP_BEGIN_DOCUMENT, 26 + title_len);
    le(rev, 4);
    le(640UL * 64, 4);
    le(4000UL * 64, 4);
    le(0xFFFFFFUL, 4);
    le(0, 2);
    le(32UL * records, 4);
    le(0, 2);
    le(title_len, 2);
    memset(sb + sn, 'a', (size_t)title_len);
    sn += title_len;
}

static void pr_end(sw_u32 rev, unsigned long records)
{
    hdr(SW_OP_END_DOCUMENT, 12);
    le(rev, 4);
    le(records, 4);
    le(0, 4);
}

/* Every category of the library's allocator at once, with the client's
 * parameters (profile 4, P 15.6 MiB, V 6 MiB, DEFLATE with or without JPEG)
 * and mem_limit WITHOUT the 16 KiB slack:
 * - metadata: image table, palette copy and (with JPEG) the persistent PAL8 map;
 * - the frame buffer: input in fixed 4 KiB pieces; the third document's
 *   BEGIN carries a title of 65000 bytes, a frame of 65032 bytes
 *   (max_message 65536), held by the frame buffer from then on;
 * - two documents (keep_previous): the shown one and one being received,
 *   the one being received filled to about 85 % of doc_bytes_max with its
 *   object-id maps; the shown one has the same records but its maps were
 *   freed at END, so it holds less (the count is fixed by BEGIN's cost, so
 *   a first document measures the bytes per record);
 * - U: images registered up to A - R (registration stops there);
 * - L: one paint wants every image; copies are made until L reaches A - U
 *   (the rest are pin-blocked, not memory failures);
 * - W: each copy is decoded in its capped workspace (48 or 384 KiB).
 * The theoretical maxima cannot all coexist: U + L <= A and U <= A - R
 * (store), W exists only during one decode, the frame buffer holds the
 * largest frame so far, and the two documents are bounded by
 * doc_bytes_max and the document budget in cost units. The test takes the
 * highest practical value of each at once and checks that mem_limit
 * without the slack never refuses, that every charged byte belongs to a
 * category, and that everything is freed. */
static void test_pressure(int jpeg)
{
    const caps_profile *pf = caps_profile_for(0, mib(15.6));
    caps_over o;
    caps_budget b;
    sw_limits l;
    sw_session_params p;
    sw_session *s = (sw_session *)malloc(sizeof(sw_session));
    im_env env;
    static sw_u8 rgb[768];
    unsigned long nomem = 0, overflow = 0, other = 0, k1 = 2000, k, k3, per_rec, nsmall, i;
    sw_u32 limit0, meta, small_cost, big_cost, room, frame, d_shown, d_building, u_ch = 0, l_ch = 0,
           u_cost = 0, l_cost = 0, cats, copies = 0, wanted = 0, drawn = 0, blocked = 0, j, map_res, map;
    int ev;
    if (!s)
        exit(3);
    for (i = 0; i < 768; i++)
        rgb[i] = (sw_u8)(i * 7);
    caps_over_none(&o);
    o.codecs = jpeg ? CAPS_DEFLATE | CAPS_JPEG : CAPS_DEFLATE;
    caps_budget_compute(&b, mib(15.6), mib(6), caps_other(pf, pf->draw_cap), &o);
    CHECK(pf->mib == 4 && b.tier == (jpeg ? 1 : 2)
          && b.ws_max == (jpeg ? CAPS_WS_JPEG : CAPS_WS_DEFLATE), "pressure: profile 4, workspace cap");
    caps_limits(&l, pf, &b);
    caps_session_params(&p, pf, &b, &l, (sw_u16)(SW_FEATURE_BIT(SW_FEAT_STICKY_LAYERS) | caps_codec_features(&b)),
                        SW_PF_PAL8, SW_FORMAT_BIT(SW_PF_PAL8), rgb);
    p.dec.preamble = 0;
    p.dec.features = p.dec.offered;
    limit0 = p.mem_limit - CAPS_SLACK;   /* this test only: the categories alone */
    p.mem_limit = limit0;
    memset(&env, 0, sizeof(env));
    env.granule = p.mem_granule;
    env.overhead = p.mem_overhead;
    im_sink(&env, &p.sink);
    im_copy_ops(&env, &p.copy);
    live = fails = 0;
    fail_at = 0;
    CHECK(sw_session_init(s, &A, &p) == SW_OK, "pressure: session");
    meta = s->mem.live;
    map_res = jpeg ? sw_mem_charge(&s->mem, SW_PAL8_MAP_BYTES_LAZY) : 0;
    CHECK(meta + map_res == caps_meta_bytes(pf->max_images, pf->max_message, (sw_u32)sizeof(sw_image), jpeg) - CAPS_SLACK
                      - sw_mem_charge(&s->mem, pf->max_message),
          "pressure: metadata = table + palette and reserve for PAL8 map");
    /* document 1: the images, up to A - R, and k1 records */
    big_cost = (jpeg ? (sw_u32)sizeof(jpg8x8) : PW_BIG_W * PW_BIG_H + 11UL) + 64;
    small_cost = PW_SMALL * PW_SMALL + 11 + 64;
    room = b.budget - b.reserve;
    nsmall = (room - big_cost) / small_cost;
    sn = 0;
    pr_begin(1, k1, 0);
    ev = feed_pieces(s, &nomem, &overflow, &other);
    if (jpeg)
        pr_compressed(1, 8, 8, SW_CODEC_JPEG, jpg8x8, (sw_u32)sizeof(jpg8x8));
    else
        pr_image(1, PW_BIG_W, PW_BIG_H);
    ev = feed_pieces(s, &nomem, &overflow, &other);
    for (i = 0; i < nsmall && ev != SW_EV_FATAL; i++) {
        pr_image((sw_u32)(2 + i), PW_SMALL, PW_SMALL);
        ev = feed_pieces(s, &nomem, &overflow, &other);
    }
    if (ev != SW_EV_FATAL)
        ev = pr_records(s, k1, (sw_u32)(1 + nsmall), &nomem, &overflow, &other);
    pr_end(1, k1);
    ev = feed_pieces(s, &nomem, &overflow, &other);
    CHECK(ev != SW_EV_FATAL && s->shown && s->live == 1 + nsmall && nomem == 0 && overflow == 0 && other == 0,
          "pressure: images registered, document 1 shown");
    CHECK(sw_wide_cmp(s->image_used, sw_wide_from(room)) <= 0
              && sw_wide_cmp(sw_wide_add(s->image_used, small_cost), sw_wide_from(room)) > 0,
          "pressure: U at A - R (one more small image would not fit)");
    /* bytes per record, from document 1 (an upper estimate: whole blocks) */
    per_rec = (s->shown->charged + k1 - 1) / k1;
    k = (unsigned long)pf->doc_kib * 1024UL / 100UL * 85UL / (per_rec + 12);
    if (k > l.document_budget / 32UL - 1)
        k = l.document_budget / 32UL - 1;
    /* document 2: shown; document 3: being received */
    pr_begin(2, k, 0);
    ev = pr_records(s, k, (sw_u32)(1 + nsmall), &nomem, &overflow, &other);
    pr_end(2, k);
    ev = feed_pieces(s, &nomem, &overflow, &other);
    k3 = k - (65000UL + 1024UL) / (per_rec + 12);   /* its header holds the title */
    pr_begin(3, k3, 65000UL);
    ev = feed_pieces(s, &nomem, &overflow, &other);
    if (ev != SW_EV_FATAL)
        ev = pr_records(s, k3, (sw_u32)(1 + nsmall), &nomem, &overflow, &other);
    CHECK(ev != SW_EV_FATAL && s->shown && s->building && s->shown->complete && !s->building->incomplete
              && nomem == 0 && other == 0,
          "pressure: two documents held, the second being received");
    d_shown = s->shown->charged;
    d_building = s->building->charged;
    CHECK(d_shown <= p.doc_bytes_max && d_building <= p.doc_bytes_max && d_shown > p.doc_bytes_max / 2
              && d_building > p.doc_bytes_max / 10 * 7,
          "pressure: documents within doc_bytes_max: received > 70 %, shown (maps freed) > 50 %");
    frame = sw_mem_charge(&s->mem, s->dec.buf_cap);
    CHECK(s->dec.buf_cap >= 26 + 65000UL && s->dec.buf_cap <= pf->max_message,
          "pressure: frame buffer holds the largest frame");
    /* one paint of the shown document: every image wanted */
    CHECK(sw_paint_begin(s) == SW_OK, "pressure: paint");
    for (j = jpeg ? 2 : 1; j <= 1 + nsmall; j++) {
        sw_paint_want(s, j);
        wanted++;
    }
    if (jpeg) {
        /* Decode JPEG after the DEFLATE copies fill L, so the PAL8 map,
           both documents, U, L and JPEG workspace are live together. */
        sw_paint_want(s, 1);
        wanted++;
    }
    sw_paint_prepare(s);
    if (jpeg) {
        sw_draw dr;
        sw_paint_get(s, 1, &dr);
        CHECK(dr.kind == SW_DRAW_PIXELS && s->pal8_map.kind == SW_PAL8_KIND_COMPLETE
              && s->pal8_map.owned_bytes == SW_PAL8_MAP_BYTES_COMPLETE,
              "pressure: JPEG decoded with a live charged 32 KiB COMPLETE PAL8 map");
    }
    for (j = 1; j <= 1 + nsmall; j++) {
        sw_draw dr;
        sw_paint_get(s, j, &dr);
        if (dr.kind == SW_DRAW_PIXELS)
            drawn++;
        else if (dr.placeholder == SW_PH_CACHE_FULL)
            blocked++;
    }
    /* every charged byte belongs to a category */
    for (j = 0; j < s->nslots; j++) {
        const sw_image *im = &s->images[j];
        if (im->state != SW_IMG_LIVE)
            continue;
        u_ch += sw_mem_charge(&s->mem, im->encoded_size);
        u_cost += im->encoded_size + 64;
        if (im->copy) {
            copies++;
            l_ch += sw_mem_charge(&s->mem, im->decoded_size);
            l_cost += im->decoded_size + 64;
        }
    }
    map = (jpeg && s->pal8_map.owned_bytes) ? sw_mem_charge(&s->mem, s->pal8_map.owned_bytes) : 0;
    cats = meta + map + frame + d_shown + d_building + u_ch + l_ch;
    CHECK(s->mem.live == cats, "pressure: live = metadata + map + frame + documents + U + L");
    CHECK(drawn == copies && drawn >= 1 && drawn + blocked == wanted && s->stats.memfail == 0,
          "pressure: copies until A, the rest pin-blocked, no memory failure");
    CHECK(u_cost + l_cost <= b.budget && u_cost + l_cost + PW_SMALL * PW_SMALL + 64 > b.budget,
          "pressure: U + L at A (one more copy would not fit)");
    CHECK(s->stats.ws_peak > 32UL * 1024 && s->stats.ws_peak <= b.ws_max, "pressure: workspace used, within W_max");
    CHECK(cats + b.ws_max <= limit0, "pressure: simultaneous categories leave room for full W_max");
    CHECK(s->mem.peak <= cats + s->stats.ws_peak && s->mem.peak <= limit0 && s->mem.failures == 0 && fails == 0,
          "pressure: peak within mem_limit without the slack, no refusal");
    printf("pressure: limit without slack %lu (slack %lu): metadata %lu, frame %lu, documents %lu + %lu "
           "(doc_bytes_max %lu each), U %lu (%lu images, cost %lu of A - R %lu), L %lu (%lu copies, U + L cost %lu "
           "of A %lu), W peak %lu (W_max %lu); live %lu, peak %lu, headroom %lu (+ slack %lu)\n",
           (unsigned long)limit0, (unsigned long)CAPS_SLACK, (unsigned long)(meta + map), (unsigned long)frame,
           (unsigned long)d_shown, (unsigned long)d_building, (unsigned long)p.doc_bytes_max, (unsigned long)u_ch,
           (unsigned long)s->live, (unsigned long)u_cost, (unsigned long)room, (unsigned long)l_ch,
           (unsigned long)copies, (unsigned long)(u_cost + l_cost), (unsigned long)b.budget,
           (unsigned long)s->stats.ws_peak, (unsigned long)b.ws_max, (unsigned long)s->mem.live,
           (unsigned long)s->mem.peak, (unsigned long)(limit0 - s->mem.peak),
           (unsigned long)(limit0 - s->mem.peak + CAPS_SLACK));
    sw_paint_end(s);
    {
        sw_response r;
        unsigned long reps = 0;
        while (sw_paint_report(s, &r))
            reps++;
        CHECK(reps == 0, "pressure: no reports");
    }
    CHECK(sw_store_check(s) == 0 && s->misuse == 0, "pressure: store consistent");
    sw_session_release(s);
    free(s);
    CHECK(live == 0 && env.blocks == 0 && env.copies == 0 && env.charged == 0, "pressure: everything freed");
}

static void test_sessions(void)
{
    session_case(0, mib(15.6), mib(6), "session, 16 MiB");
    session_case(0, mib(31.6), mib(14), "session, 32 MiB");
    session_case(0, mib(63.5), 21768UL * KIB, "session, 64 MiB");
    session_case(2, mib(7.6), mib(1.5), "session, 8 MiB: A = 0");
    session_case(8, mib(127.5), mib(75), "session, 128 MiB");
}

static void test_d2_pal8_accounting(void)
{
    static const struct { unsigned mib; double phys; double avail; int expect_tier; } profs[5] = {
        { 2, 10.0, 4.0, 1 },     /* low-memory 2 MiB profile, tier 1 (PAL8 + JPEG) */
        { 2,  7.6, 1.5, 0 },     /* low-memory 8 MiB machine, tier 0 (A = 0) */
        { 4, 15.6, 6.0, 1 },     /* 16 MiB machine (4 MiB profile), tier 1 */
        { 8, 31.6, 14.0, 1 },    /* 32 MiB machine (8 MiB profile), tier 1 */
        { 8, 63.5, 21.2, 1 }     /* 64 MiB machine (8 MiB profile), tier 1 */
    };
    pc_rgb pc[PC_N], st[PC_STATIC];
    sw_u8 standin[768], mod_pal[768];
    unsigned i;

    /* Exact identity agreement between palcore.c pc_standin and libsplitweb */
    pc_standin(pc, 0);
    for (i = 0; i < PC_N; i++) {
        standin[3 * i] = pc[i].r;
        standin[3 * i + 1] = pc[i].g;
        standin[3 * i + 2] = pc[i].b;
    }
    CHECK(sw_pal8_is_standin(standin, 256) == 1,
          "D2: pc_standin(NULL) matches libsplitweb stand-in palette byte-for-byte");
    for (i = 0; i < PC_STATIC; i++) {
        st[i] = i < 10 ? pc[i] : pc[246 + (i - 10)];
    }
    st[8].r ^= 1;   /* machine-specific static entry */
    pc_standin(pc, st);
    for (i = 0; i < PC_N; i++) {
        mod_pal[3 * i] = pc[i].r;
        mod_pal[3 * i + 1] = pc[i].g;
        mod_pal[3 * i + 2] = pc[i].b;
    }
    CHECK(sw_pal8_is_standin(mod_pal, 256) == 0,
          "D2: pc_standin with machine-specific static entry does NOT select static LUT");

    /* Accounting across low-memory (2 MiB), 16 MiB, 32 MiB and 64 MiB profiles */
    for (i = 0; i < 5; i++) {
        const caps_profile *pf = caps_profile_for(profs[i].mib, mib(profs[i].phys));
        caps_over o;
        caps_budget b;
        sw_u32 m0, m1, l_rgb, l_pal;
        caps_over_none(&o);
        caps_budget_compute(&b, mib(profs[i].phys), mib(profs[i].avail),
                            caps_other(pf, pf->draw_cap), &o);
        CHECK(b.tier == profs[i].expect_tier, "D2 profile: expected tier");
        m0 = caps_meta_bytes(pf->max_images, pf->max_message, (sw_u32)sizeof(sw_image), 0);
        m1 = caps_meta_bytes(pf->max_images, pf->max_message, (sw_u32)sizeof(sw_image), 1);
        CHECK(m1 - m0 == SW_PAL8_MAP_BYTES_LAZY + 8UL,
              "D2 profile: caps_meta_bytes adds charged 36 KiB for PAL8+JPEG");
        l_rgb = caps_mem_limit(pf, pf->max_message, &b, (sw_u32)sizeof(sw_image), 0);
        l_pal = caps_mem_limit(pf, pf->max_message, &b, (sw_u32)sizeof(sw_image), 1);
        if (b.codecs & CAPS_JPEG)
            CHECK(l_pal - l_rgb == SW_PAL8_MAP_BYTES_LAZY + 8UL && b.ws_max == CAPS_WS_JPEG,
                  "D2 profile: PAL8+JPEG limit includes persistent map, W_max unchanged");
        else
            CHECK(l_pal == l_rgb && b.ws_max == CAPS_WS_DEFLATE,
                  "D2 profile: tier without JPEG adds 0 B for PAL8 map");
        /* DEFLATE-only override adds 0 B */
        o.codecs = CAPS_DEFLATE;
        caps_budget_compute(&b, mib(profs[i].phys), mib(profs[i].avail),
                            caps_other(pf, pf->draw_cap), &o);
        l_rgb = caps_mem_limit(pf, pf->max_message, &b, (sw_u32)sizeof(sw_image), 0);
        l_pal = caps_mem_limit(pf, pf->max_message, &b, (sw_u32)sizeof(sw_image), 1);
        CHECK(l_pal == l_rgb, "D2 profile: DEFLATE-only PAL8 adds 0 B");
    }

    /* Low-memory 2 MiB profile live PAL8+JPEG session: stand-in static, modified lazy,
       and allocation-failure + retry behaviour under caps_mem_limit */
    {
        const caps_profile *pf = caps_profile_for(2, mib(10.0));
        caps_over o;
        caps_budget b;
        sw_limits lim;
        int mode;
        caps_over_none(&o);
        caps_budget_compute(&b, mib(10.0), mib(4.0), caps_other(pf, pf->draw_cap), &o);
        caps_limits(&lim, pf, &b);
        for (mode = 0; mode < 3; mode++) {
            sw_session *s = (sw_session *)malloc(sizeof(*s));
            sw_session_params p;
            im_env env;
            sw_draw dr;
            sw_response rep;
            unsigned long nomem = 0, overflow = 0, other = 0;
            int ev;
            const sw_u8 *pal = (mode == 0) ? standin : mod_pal;
            caps_session_params(&p, pf, &b, &lim,
                                (sw_u16)(SW_FEATURE_BIT(SW_FEAT_IMAGE_DEFLATE)
                                         | SW_FEATURE_BIT(SW_FEAT_IMAGE_JPEG)),
                                SW_PF_PAL8, SW_FORMAT_BIT(SW_PF_PAL8), pal);
            p.dec.preamble = 0;
            p.dec.features = (sw_u16)(SW_FEATURE_BIT(SW_FEAT_IMAGE_DEFLATE)
                                      | SW_FEATURE_BIT(SW_FEAT_IMAGE_JPEG));
            memset(&env, 0, sizeof(env));
            env.granule = p.mem_granule;
            env.overhead = p.mem_overhead;
            im_sink(&env, &p.sink);
            im_copy_ops(&env, &p.copy);
            live = fails = nalloc = injected = fail_at = 0;
            CHECK(sw_session_init(s, &A, &p) == SW_OK, "D2 2 MiB session init");
            /* BEGIN_DOCUMENT, REGISTER_IMAGE (20 B), IMAGE_DATA, END_DOCUMENT */
            sn = 0;
            hdr(SW_OP_BEGIN_DOCUMENT, 26);
            le(1, 4); le(640UL * 64, 4); le(400UL * 64, 4); le(0xFFFFFFUL, 4);
            le(0, 2); le(0, 4); le(0, 2); le(0, 2);
            hdr(SW_OP_REGISTER_IMAGE, 20);
            le(1, 4); le(8, 2); le(8, 2);
            le(SW_PF_PAL8, 1); le(SW_CODEC_JPEG, 1); le(0, 2);
            le(64, 4); le((sw_u32)sizeof(jpg8x8), 4);
            hdr(SW_OP_IMAGE_DATA, 8 + (sw_u32)sizeof(jpg8x8));
            le(1, 4); le(0, 4);
            memcpy(sb + sn, jpg8x8, sizeof(jpg8x8));
            sn += sizeof(jpg8x8);
            hdr(SW_OP_END_DOCUMENT, 12);
            le(1, 4); le(0, 4); le(0, 4);
            ev = feed_pieces(s, &nomem, &overflow, &other);
            CHECK(ev != SW_EV_FATAL && !nomem && !overflow && !other, "D2 2 MiB feed");
            if (mode == 2) {
                /* Fail the allocation right after copy_create (which is 1 allocation) */
                fail_at = nalloc + 2;
            }
            CHECK(sw_paint_begin(s) == SW_OK, "D2 2 MiB paint begin");
            sw_paint_want(s, 1);
            sw_paint_prepare(s);
            sw_paint_get(s, 1, &dr);
            if (mode == 0) {
                CHECK(dr.kind == SW_DRAW_PIXELS && s->pal8_map.kind == SW_PAL8_KIND_STATIC
                      && s->pal8_map.owned == 0 && s->mem.live <= s->mem.limit,
                      "D2 2 MiB stand-in: static LUT, 0 B heap");
            } else if (mode == 1) {
                CHECK(dr.kind == SW_DRAW_PIXELS && s->pal8_map.kind == SW_PAL8_KIND_COMPLETE
                      && s->pal8_map.owned_bytes == SW_PAL8_MAP_BYTES_COMPLETE
                      && s->mem.live <= s->mem.limit && s->stats.ws_peak < 45000UL,
                      "D2 2 MiB dynamic: persistent complete within limit, no duplicate W table");
            } else {
                int reps = 0;
                CHECK(dr.kind == SW_DRAW_PLACEHOLDER && dr.placeholder == SW_PH_CACHE_FULL
                      && s->pal8_map.kind == SW_PAL8_KIND_NONE && s->pal8_map.owned == 0,
                      "D2 2 MiB map alloc failure: placeholder, map uninit, no leak");
                sw_paint_end(s);
                while (sw_paint_report(s, &rep))
                    reps += (rep.code == SW_ERR_DECODE_NO_MEMORY && rep.subject == 1);
                CHECK(reps == 1, "D2 2 MiB map alloc failure emits DECODE_NO_MEMORY");
                /* Retry in a new document once memory is available */
                fail_at = 0;
                sn = 0;
                hdr(SW_OP_BEGIN_DOCUMENT, 26);
                le(2, 4); le(640UL * 64, 4); le(400UL * 64, 4); le(0xFFFFFFUL, 4);
                le(0, 2); le(0, 4); le(0, 2); le(0, 2);
                hdr(SW_OP_END_DOCUMENT, 12);
                le(2, 4); le(0, 4); le(0, 4);
                feed_pieces(s, &nomem, &overflow, &other);
                CHECK(sw_paint_begin(s) == SW_OK, "D2 2 MiB retry paint begin");
                sw_paint_want(s, 1);
                sw_paint_prepare(s);
                sw_paint_get(s, 1, &dr);
                CHECK(dr.kind == SW_DRAW_PIXELS && s->pal8_map.kind == SW_PAL8_KIND_COMPLETE,
                      "D2 2 MiB retry succeeds after map alloc failure");
            }
            sw_paint_end(s);
            CHECK(sw_store_check(s) == 0 && s->misuse == 0, "D2 2 MiB store consistent");
            sw_session_release(s);
            free(s);
            CHECK(live == 0 && env.blocks == 0 && env.copies == 0 && env.charged == 0,
                  "D2 2 MiB session freed cleanly");
        }
    }
}

static void test_jpeg_settings(void)
{
    int ok = 0;
    const caps_profile *pf = caps_profile_for(8, 0);
    caps_over o;
    caps_budget b;
    sw_limits l;
    sw_session_params p;
    sw_u8 idct, up;

    /* JpegIdct: default accurate (0), optional fast (SW_JPEG_FAST_IDCT), invalid -> accurate */
    CHECK(caps_parse_jpeg_idct(NULL, &ok) == 0 && ok == 1, "JpegIdct NULL -> accurate");
    CHECK(caps_parse_jpeg_idct("", &ok) == 0 && ok == 1, "JpegIdct empty -> accurate");
    CHECK(caps_parse_jpeg_idct("  \t ", &ok) == 0 && ok == 1, "JpegIdct blank -> accurate");
    CHECK(caps_parse_jpeg_idct("accurate", &ok) == 0 && ok == 1, "JpegIdct accurate");
    CHECK(caps_parse_jpeg_idct("ISLOW", &ok) == 0 && ok == 1, "JpegIdct ISLOW");
    CHECK(caps_parse_jpeg_idct(" slow ", &ok) == 0 && ok == 1, "JpegIdct slow");
    CHECK(caps_parse_jpeg_idct("default", &ok) == 0 && ok == 1, "JpegIdct default");
    CHECK(caps_parse_jpeg_idct("fast", &ok) == SW_JPEG_FAST_IDCT && ok == 1, "JpegIdct fast");
    CHECK(caps_parse_jpeg_idct(" IFAST\t", &ok) == SW_JPEG_FAST_IDCT && ok == 1, "JpegIdct IFAST");
    CHECK(caps_parse_jpeg_idct("float", &ok) == 0 && ok == 0, "JpegIdct float invalid -> fallback accurate");
    CHECK(caps_parse_jpeg_idct("xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx", &ok) == 0 && ok == 0,
          "JpegIdct overlong invalid -> fallback accurate");

    /* JpegUpsampling: default merged (SW_JPEG_NO_FANCY), optional fancy (0), invalid -> merged */
    CHECK(caps_parse_jpeg_upsampling(NULL, &ok) == SW_JPEG_NO_FANCY && ok == 1, "JpegUpsampling NULL -> merged");
    CHECK(caps_parse_jpeg_upsampling("", &ok) == SW_JPEG_NO_FANCY && ok == 1, "JpegUpsampling empty -> merged");
    CHECK(caps_parse_jpeg_upsampling("  ", &ok) == SW_JPEG_NO_FANCY && ok == 1, "JpegUpsampling blank -> merged");
    CHECK(caps_parse_jpeg_upsampling("merged", &ok) == SW_JPEG_NO_FANCY && ok == 1, "JpegUpsampling merged");
    CHECK(caps_parse_jpeg_upsampling("NO-FANCY", &ok) == SW_JPEG_NO_FANCY && ok == 1, "JpegUpsampling NO-FANCY");
    CHECK(caps_parse_jpeg_upsampling("nofancy", &ok) == SW_JPEG_NO_FANCY && ok == 1, "JpegUpsampling nofancy");
    CHECK(caps_parse_jpeg_upsampling("fast", &ok) == SW_JPEG_NO_FANCY && ok == 1, "JpegUpsampling fast");
    CHECK(caps_parse_jpeg_upsampling("0", &ok) == SW_JPEG_NO_FANCY && ok == 1, "JpegUpsampling 0");
    CHECK(caps_parse_jpeg_upsampling("default", &ok) == SW_JPEG_NO_FANCY && ok == 1, "JpegUpsampling default");
    CHECK(caps_parse_jpeg_upsampling("fancy", &ok) == 0 && ok == 1, "JpegUpsampling fancy");
    CHECK(caps_parse_jpeg_upsampling(" 1 ", &ok) == 0 && ok == 1, "JpegUpsampling 1");
    CHECK(caps_parse_jpeg_upsampling("bilinear", &ok) == SW_JPEG_NO_FANCY && ok == 0,
          "JpegUpsampling invalid -> fallback merged");
    CHECK(caps_parse_jpeg_upsampling("2", &ok) == SW_JPEG_NO_FANCY && ok == 0,
          "JpegUpsampling 2 invalid -> fallback merged");

    /* JpegMmx: default auto (SW_SIMD_AUTO), off/0/scalar -> SW_SIMD_OFF, invalid -> auto */
    CHECK(caps_parse_jpeg_mmx(NULL, &ok) == SW_SIMD_AUTO && ok == 1, "JpegMmx NULL -> auto");
    CHECK(caps_parse_jpeg_mmx("", &ok) == SW_SIMD_AUTO && ok == 1, "JpegMmx empty -> auto");
    CHECK(caps_parse_jpeg_mmx("auto", &ok) == SW_SIMD_AUTO && ok == 1, "JpegMmx auto");
    CHECK(caps_parse_jpeg_mmx("1", &ok) == SW_SIMD_AUTO && ok == 1, "JpegMmx 1");
    CHECK(caps_parse_jpeg_mmx("YES", &ok) == SW_SIMD_AUTO && ok == 1, "JpegMmx YES");
    CHECK(caps_parse_jpeg_mmx("on", &ok) == SW_SIMD_AUTO && ok == 1, "JpegMmx on");
    CHECK(caps_parse_jpeg_mmx("0", &ok) == SW_SIMD_OFF && ok == 1, "JpegMmx 0 -> scalar");
    CHECK(caps_parse_jpeg_mmx("OFF", &ok) == SW_SIMD_OFF && ok == 1, "JpegMmx OFF -> scalar");
    CHECK(caps_parse_jpeg_mmx("no", &ok) == SW_SIMD_OFF && ok == 1, "JpegMmx no -> scalar");
    CHECK(caps_parse_jpeg_mmx(" scalar ", &ok) == SW_SIMD_OFF && ok == 1, "JpegMmx scalar");
    CHECK(caps_parse_jpeg_mmx("sse", &ok) == SW_SIMD_AUTO && ok == 0,
          "JpegMmx invalid -> fallback auto");

    /* Pal8Map: default auto, lazy -> SW_PAL8_MAP_LAZY, complete -> SW_PAL8_MAP_COMPLETE, invalid -> auto */
    CHECK(caps_parse_pal8_map(NULL, &ok) == SW_PAL8_MAP_AUTO && ok == 1, "Pal8Map NULL -> auto");
    CHECK(caps_parse_pal8_map("", &ok) == SW_PAL8_MAP_AUTO && ok == 1, "Pal8Map empty -> auto");
    CHECK(caps_parse_pal8_map("auto", &ok) == SW_PAL8_MAP_AUTO && ok == 1, "Pal8Map auto");
    CHECK(caps_parse_pal8_map(" DEFAULT ", &ok) == SW_PAL8_MAP_AUTO && ok == 1, "Pal8Map default");
    CHECK(caps_parse_pal8_map("LAZY", &ok) == SW_PAL8_MAP_LAZY && ok == 1, "Pal8Map LAZY -> lazy");
    CHECK(caps_parse_pal8_map("complete", &ok) == SW_PAL8_MAP_COMPLETE && ok == 1, "Pal8Map complete");
    CHECK(caps_parse_pal8_map("approx", &ok) == SW_PAL8_MAP_AUTO && ok == 0,
          "Pal8Map invalid -> fallback auto");

    /* PixelFormat (D6.1): default auto, rgb555 forces the canonical format, invalid -> auto */
    CHECK(caps_parse_pixel_format(NULL, &ok) == CAPS_PIXFMT_AUTO && ok == 1, "PixelFormat NULL -> auto");
    CHECK(caps_parse_pixel_format("", &ok) == CAPS_PIXFMT_AUTO && ok == 1, "PixelFormat empty -> auto");
    CHECK(caps_parse_pixel_format(" Auto ", &ok) == CAPS_PIXFMT_AUTO && ok == 1, "PixelFormat Auto");
    CHECK(caps_parse_pixel_format("default", &ok) == CAPS_PIXFMT_AUTO && ok == 1, "PixelFormat default");
    CHECK(caps_parse_pixel_format("RGB555", &ok) == CAPS_PIXFMT_RGB555 && ok == 1, "PixelFormat RGB555");
    CHECK(caps_parse_pixel_format("555", &ok) == CAPS_PIXFMT_RGB555 && ok == 1, "PixelFormat 555");
    CHECK(caps_parse_pixel_format("rgb565", &ok) == CAPS_PIXFMT_AUTO && ok == 0,
          "PixelFormat rgb565 is not a setting (it is chosen from the display)");
    CHECK(caps_parse_pixel_format("0123456789012345678901234", &ok) == CAPS_PIXFMT_AUTO && ok == 0,
          "PixelFormat over-long token rejected");
    /* the session format: palette first, then the verified native layout, else the canonical one */
    CHECK(caps_choose_format(1, 1, CAPS_PIXFMT_AUTO) == SW_PF_PAL8 && caps_choose_format(1, 0, CAPS_PIXFMT_AUTO) == SW_PF_PAL8,
          "format: palette display or 2 MiB profile stays PAL8");
    CHECK(caps_choose_format(0, 1, CAPS_PIXFMT_AUTO) == SW_PF_RGB565, "format: verified 5-6-5 display, auto -> RGB565");
    CHECK(caps_choose_format(0, 1, CAPS_PIXFMT_RGB555) == SW_PF_RGB555, "format: rgb555 setting overrides");
    CHECK(caps_choose_format(0, 0, CAPS_PIXFMT_AUTO) == SW_PF_RGB555, "format: unverified or other display -> RGB555");
    CHECK(caps_choose_format(0, 0, CAPS_PIXFMT_RGB555) == SW_PF_RGB555, "format: unverified, rgb555 -> RGB555");

    /* Combined default matches D5 recommendation s2 */
    idct = caps_parse_jpeg_idct("", NULL);
    up = caps_parse_jpeg_upsampling("", NULL);
    CHECK((idct | up) == SW_JPEG_NO_FANCY, "default INI -> s2 (SW_JPEG_NO_FANCY)");
    CHECK((caps_parse_jpeg_idct("fast", NULL) | caps_parse_jpeg_upsampling("merged", NULL))
          == SW_JPEG_OPTS_ALL, "fast + merged -> s3");
    CHECK((caps_parse_jpeg_idct("accurate", NULL) | caps_parse_jpeg_upsampling("fancy", NULL))
          == 0, "accurate + fancy -> s0");
    CHECK((caps_parse_jpeg_idct("fast", NULL) | caps_parse_jpeg_upsampling("fancy", NULL))
          == SW_JPEG_FAST_IDCT, "fast + fancy -> s1");

    /* caps_session_params defaults to s2 and SW_SIMD_AUTO */
    caps_over_none(&o);
    caps_budget_compute(&b, mib(63.5), mib(40), caps_other(pf, MIB), &o);
    caps_limits(&l, pf, &b);
    caps_session_params(&p, pf, &b, &l, caps_codec_features(&b), SW_PF_RGB555,
                        SW_FORMAT_BIT(SW_PF_RGB555), NULL);
    CHECK(p.jpeg_opts == SW_JPEG_NO_FANCY && p.simd == SW_SIMD_AUTO,
          "caps_session_params default: s2 + SW_SIMD_AUTO");
}

/* D-174: the band at every depth a driver may report, unsupported ones
   included; the old inline computation divided by zero at 0 bits */
static void test_band_size(void)
{
    static const int bits[] = { -1, 0, 1, 2, 4, 7, 8, 15, 16, 24, 32, 48, 5000 };
    static const int scr[][2] = { { 1024, 768 }, { 800, 600 }, { 640, 480 }, { 320, 200 }, { 0, 0 }, { -5, 10 },
                                  { 1, 1 }, { 40000, 40000 } };
    static const unsigned long cap[] = { 0UL, 1UL, 1000UL, 16384UL, 65536UL, 262144UL, 1048576UL, 4194304UL };
    unsigned i, j, k;
    int bad = 0;
    CHECK(caps_band_bytes(0) == 1 && caps_band_bytes(1) == 1 && caps_band_bytes(4) == 1 && caps_band_bytes(8) == 1,
          "below 8 bits, and 0, one byte per pixel");
    CHECK(caps_band_bytes(15) == 2 && caps_band_bytes(16) == 2 && caps_band_bytes(24) == 3 && caps_band_bytes(32) == 4,
          "direct colour: whole bytes per pixel");
    for (i = 0; i < sizeof(bits) / sizeof(bits[0]); i++)
        for (j = 0; j < sizeof(scr) / sizeof(scr[0]); j++)
            for (k = 0; k < sizeof(cap) / sizeof(cap[0]); k++) {
                int w = -7, h = -7, sw = scr[j][0] < 1 ? 1 : scr[j][0] > 32767 ? 32767 : scr[j][0];
                int sh = scr[j][1] < 1 ? 1 : scr[j][1] > 32767 ? 32767 : scr[j][1];
                unsigned long b = (unsigned long)caps_band_bytes(bits[i]), size;
                caps_band_size(cap[k], scr[j][0], scr[j][1], bits[i], &w, &h);
                size = (unsigned long)w * (unsigned long)h * b;
                /* positive and bounded; within the cap unless the 64x16 floor applies; full rows when
                   at least 16 fit; never taller than the screen unless the 16-row floor applies */
                if (w < 1 || h < 1 || w > 32767 || h > 32767
                    || (size > cap[k] && size > 64UL * 16UL * b)
                    || (h >= 16 && w != sw && h != 16) || (h > sh && h != 16)
                    || (h == 16 && w != sw && (w % 8 || w < 64))) {
                    if (bad++ < 5)
                        printf("  band %d bits, screen %dx%d, cap %lu: %dx%d\n", bits[i], scr[j][0], scr[j][1], cap[k],
                               w, h);
                }
            }
    CHECK(!bad, "band sizes bounded at every depth, screen and cap");
    {
        int w, h;
        caps_band_size(65536UL, 640, 480, 4, &w, &h);       /* a 16-colour 640x480 display, 64 KiB cap */
        CHECK(w == 640 && h == 102, "16 colours at 640x480: 102 rows of 640 at one byte per pixel");
        caps_band_size(65536UL, 640, 480, 0, &w, &h);
        CHECK(w == 640 && h == 102, "0 bits reported: as one byte per pixel");
        caps_band_size(65536UL, 1024, 768, 24, &w, &h);
        CHECK(w == 1024 && h == 21, "24 bits at 1024x768: 21 rows");
        caps_band_size(16384UL, 1024, 768, 32, &w, &h);
        CHECK(w == 256 && h == 16, "a small cap: 16 rows of 256 at 32 bits");
    }
}

int main(void)
{
    test_band_size();
    test_profiles();
    test_worked();
    test_tiers_and_settings();
    test_codecs_setting();
    test_jpeg_settings();
    test_sweep();
    test_sessions();
    test_deflate();
    test_deflate_mask();
    test_pressure(0);
    test_pressure(1);
    test_d2_pal8_accounting();
    printf("caps: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
