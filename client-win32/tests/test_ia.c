/* Host test of ia.c, the client's interaction state (PROTOCOL.md 10.11,
 * 10.14): make hosttest. Argument: the stream of tests/gen_ia.py, fed through
 * the library as the client feeds it; the entry is checked at each document. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ia.h"

static int fails, runs;

static void check(int ok, const char *what)
{
    runs++;
    if (!ok) {
        fails++;
        printf("FAIL: %s\n", what);
    }
}

static void *m_alloc(void *u, sw_size n)
{
    (void)u;
    return malloc(n ? n : 1);
}

static void m_free(void *u, void *p, sw_size n)
{
    (void)u;
    (void)n;
    free(p);
}

static const sw_allocator A = { m_alloc, m_free, 0 };

/* the region of target T in document D, and its text */
static const sw_rec_region *find(const sw_doc *d, sw_u32 t, const sw_u8 **text)
{
    sw_iter it;
    const sw_rec *r;
    for (r = sw_doc_first(d, &it); r; r = sw_doc_next(&it)) {
        const sw_rec_region *g;
        if (r->type != SW_REC_REGION)
            continue;
        g = (const sw_rec_region *)sw_rec_body(r);
        if (g->target_node == t) {
            *text = sw_rec_bytes(r);
            return g;
        }
    }
    return 0;
}

static int text_is(const ia_entry *e, const char *v)
{
    return e->value_len == strlen(v) && !memcmp(e->value, v, e->value_len);
}

static void results(void)
{
    ia_state s;
    ia_entry e;
    sw_msg_result r;
    sw_u32 seq = 0, rev, tg;
    sw_u8 fl;
    memset(&r, 0, sizeof(r));

    ia_start(&s, 0, &e);
    check(ia_begin(&s, IA_CLICK, 0, &seq) == IA_OFF, "no interaction without the feature");
    check(s.e == 0, "no entry buffers without the feature");

    ia_start(&s, 1, &e);
    r.seq = 1;
    check(ia_result(&s, &r) == IA_R_NONE_OUTSTANDING, "a result while none is outstanding");
    check(ia_begin(&s, IA_CLICK, 0, &seq) == IA_OK && seq == 1, "seq starts at 1");
    check(ia_begin(&s, IA_CLICK, 0, &seq) == IA_BUSY, "one interaction at a time");
    r.seq = 2;
    check(ia_result(&s, &r) == IA_R_SEQ, "a result of another seq");
    r.seq = 1;
    r.flags = SW_RESULT_NOT_SUBMITTED;
    check(ia_result(&s, &r) == IA_R_NOT_SUBMITTED, "NOT_SUBMITTED on a CLICK's result");
    r.flags = 0;
    r.outcome = SW_OUT_NAVIGATED;
    check(ia_result(&s, &r) == 0 && !s.busy, "the result ends the interaction");
    check(ia_result(&s, &r) == IA_R_NONE_OUTSTANDING, "exactly once");
    check(ia_begin(&s, IA_CLICK, 0, &seq) == IA_OK && seq == 2, "seq increases");
    r.seq = 2;
    check(ia_result(&s, &r) == 0, "second result");

    /* INPUT_TEXT without SUBMIT: NOT_SUBMITTED is a violation too */
    check(ia_begin(&s, IA_TEXT, 0, &seq) == IA_OK && seq == 3, "text interaction");
    r.seq = 3;
    r.flags = SW_RESULT_NOT_SUBMITTED;
    check(ia_result(&s, &r) == IA_R_NOT_SUBMITTED, "NOT_SUBMITTED without SUBMIT");
    check(ia_begin(&s, IA_TEXT, 1, &seq) == IA_BUSY, "still outstanding after a violation");
    s.busy = 0;
    check(ia_begin(&s, IA_TEXT, 1, &seq) == IA_OK && seq == 4, "text with SUBMIT");
    r.seq = 4;
    check(ia_result(&s, &r) == 0, "NOT_SUBMITTED with SUBMIT");

    /* the end of seq */
    s.next_seq = 0xFFFFFFFFUL;
    check(ia_begin(&s, IA_CLICK, 0, &seq) == IA_OK && seq == 0xFFFFFFFFUL, "the last seq");
    r.seq = 0xFFFFFFFFUL;
    r.flags = 0;
    check(ia_result(&s, &r) == 0, "its result");
    check(ia_begin(&s, IA_CLICK, 0, &seq) == IA_EXHAUSTED, "none after 0xFFFFFFFF");

    /* an encoding failure leaves nothing outstanding; the seq stays used */
    ia_start(&s, 1, &e);
    ia_begin(&s, IA_CLICK, 0, &seq);
    ia_unsend(&s);
    check(!s.busy && ia_begin(&s, IA_CLICK, 0, &seq) == IA_OK && seq == 2, "unsent: next seq");

    /* a disconnect: nothing outstanding, nothing resent */
    ia_closed(&s);
    check(!s.busy && !ia_take(&s, &seq, &rev, &tg, &fl), "closed: nothing outstanding or waiting");
}

static void texts(void)
{
    static const struct { const char *t; int multi; int ok; } c[] = {
        { "plain words", 0, 1 },
        { "", 0, 1 },
        { "caf\xe9 \x80 \xff", 0, 1 },
        { "two\r\nlines", 1, 1 },
        { "two\r\nlines", 0, 0 },
        { "bare\nLF", 1, 0 },
        { "bare\rCR", 1, 0 },
        { "end CR\r", 1, 0 },
        { "tab\there", 0, 0 },
        { "tab\there", 1, 0 },
        { "del\x7f", 0, 0 },
        { "undefined \x81", 0, 0 },
        { "undefined \x9d", 0, 0 },
    };
    static sw_u8 big[1025];
    unsigned i;
    for (i = 0; i < sizeof(c) / sizeof(c[0]); i++) {
        const char *p = ia_text_problem((const sw_u8 *)c[i].t, (sw_u32)strlen(c[i].t), c[i].multi);
        if ((p == 0) != c[i].ok)
            printf("  case %u: %s\n", i, p ? p : "accepted");
        check((p == 0) == c[i].ok, "text rule");
    }
    memset(big, 'a', sizeof(big));
    check(ia_text_problem(big, 1024, 0) == 0, "1024 bytes");
    check(ia_text_problem(big, 1025, 0) != 0, "1025 bytes");
}

/* The stream of gen_ia.py, document by document. */
static int stream(const char *path)
{
    static unsigned char buf[16384];
    static ia_entry e;
    ia_state s;
    sw_session_params sp;
    sw_session *ss = (sw_session *)malloc(sizeof(sw_session));
    FILE *f = fopen(path, "rb");
    unsigned long n, pos = 0;
    int docs = 0, same = 0, k;
    sw_u32 seq, rev, tg;
    sw_u8 fl;
    if (!f || !ss) {
        printf("FAIL: cannot read %s\n", path);
        return 1;
    }
    n = (unsigned long)fread(buf, 1, sizeof(buf), f);
    fclose(f);
    sw_session_params_default(&sp);
    sp.dec.preamble = 1;
    sp.dec.strict = 1;
    sp.dec.max_message = 65536UL;
    sp.dec.offered = (sw_u16)(SW_FEATURE_BIT(SW_FEAT_SCROLL_POSITION) | SW_FEATURE_BIT(SW_FEAT_INTERACTION));
    sp.dec.offered_formats = SW_FORMAT_BIT(SW_PF_RGB555);
    sp.dec.pixel_format = SW_PF_RGB555;
    sp.image_budget = 0;
    sp.budget_check = 0;
    sw_sink_default(&sp.sink);
    if (sw_session_init(ss, &A, &sp) != SW_OK) {
        printf("FAIL: session init\n");
        return 1;
    }
    ia_start(&s, 1, &e);
    while (pos < n) {
        sw_size used = 0;
        int ev = sw_session_feed(ss, buf + pos, (sw_size)(n - pos), &used);
        const sw_message *m = &ss->dec.msg;
        pos += (unsigned long)used;
        if (ev == SW_EV_FATAL) {
            printf("FAIL: stream stopped, problem %u\n", (unsigned)ss->fatal.problem);
            return 1;
        }
        if (ev == SW_EV_NEED_INPUT)
            break;
        if (ev != SW_EV_MESSAGE)
            continue;
        if (m->op == SW_OP_SCROLL_TO)
            check(m->u.scroll_to.disposition == SW_SCROLL_KEEP, "RESTORE keeps the position");
        if (m->op == SW_OP_BEGIN_DOCUMENT) {
            same = (m->u.begin.flags & SW_DOC_SAME_PAGE) != 0;
            k = ia_doc_begin(&s, same);
            if (docs + 1 == 6)
                check(k == IA_E_DROPPED && s.dropped_why == IA_WHY_LOAD && e.state == IA_ENTRY_NONE,
                      "another page load drops the entry");
            else
                check(k == IA_E_UNTOUCHED, "SAME_PAGE keeps the entry at its beginning");
        }
        if (m->op != SW_OP_END_DOCUMENT)
            continue;
        docs++;
        k = ia_doc_end(&s, sw_session_document(ss), same);
        if (docs == 1) {
            const sw_doc *d = sw_session_document(ss);
            const sw_u8 *t;
            const sw_rec_region *g;
            check(k == IA_E_UNTOUCHED, "no entry yet");
            g = find(d, 6, &t);
            check(g && ia_open(&s, g, t, d->revision) == IA_PASSWORD, "no entry for a password field");
            g = find(d, 7, &t);
            check(g && ia_open(&s, g, t, d->revision) == IA_NOT_TEXT, "no entry for a check box");
            g = find(d, 5, &t);
            check(g && ia_open(&s, g, t, d->revision) == IA_OK, "entry opened");
            check(text_is(&e, "abc") && e.target == 5 && e.revision == 1 && e.flags == 0, "its own copy");
            check(ia_open(&s, g, t, d->revision) == IA_ENTRY_BUSY, "one entry at a time");
        } else if (docs == 2) {
            check(k == IA_E_KEPT && e.revision == 2 && e.state == IA_ENTRY_OPEN && !e.changed,
                  "unchanged field: the entry takes the new revision");
            /* the user confirms while a click is outstanding: it waits */
            check(ia_begin(&s, IA_CLICK, 0, &seq) == IA_OK && seq == 1, "a click outstanding");
            check(ia_confirm(&s, (const sw_u8 *)"x\r\ny", 4, 0) == IA_BAD_TEXT && e.state == IA_ENTRY_OPEN,
                  "a line break in a single-line field is refused");
            check(ia_confirm(&s, (const sw_u8 *)"xyz", 3, 1) == IA_WAIT && e.state == IA_ENTRY_WAITING,
                  "confirmed: waits for the result");
            check(!ia_take(&s, &seq, &rev, &tg, &fl), "nothing is sent while the click is outstanding");
        } else if (docs == 3) {
            check(k == IA_E_CHANGED && e.state == IA_ENTRY_OPEN && e.changed && text_is(&e, "abcd")
                  && e.revision == 3, "changed field: the waiting entry returns to the user with the new value");
            check(!ia_take(&s, &seq, &rev, &tg, &fl), "a returned entry is not sent");
            {
                sw_msg_result r;
                memset(&r, 0, sizeof(r));
                r.seq = 1;
                r.outcome = SW_OUT_REFRESHED;
                r.revision = 3;
                check(ia_result(&s, &r) == 0, "the click's result");
            }
            check(!ia_take(&s, &seq, &rev, &tg, &fl), "still not sent without a new confirmation");
            check(ia_confirm(&s, (const sw_u8 *)"xyz", 3, 1) == IA_OK && !e.changed, "confirmed again");
            check(ia_take(&s, &seq, &rev, &tg, &fl) && seq == 2 && rev == 3 && tg == 5 && fl == SW_INPUT_SUBMIT
                  && e.text_len == 3 && !memcmp(e.text, "xyz", 3), "sent with the new revision");
            check(s.busy && s.out_kind == IA_TEXT && s.out_submit, "the text is outstanding");
            s.busy = 0;
            /* a new entry on the same field, for the next document */
            {
                const sw_u8 *t;
                const sw_rec_region *g = find(sw_session_document(ss), 5, &t);
                check(g && ia_open(&s, g, t, 3) == IA_OK, "entry opened again");
            }
        } else if (docs == 4) {
            check(k == IA_E_DROPPED && s.dropped_why == IA_WHY_PASS && e.state == IA_ENTRY_NONE,
                  "a field that became a password field drops the entry");
            /* the multi-line field */
            {
                const sw_u8 *t;
                const sw_rec_region *g = find(sw_session_document(ss), 9, &t);
                check(g && ia_open(&s, g, t, 4) == IA_OK && (e.flags & SW_RF_MULTILINE), "multi-line entry");
                check(text_is(&e, "line one\r\nline two"), "a multi-line value keeps CR LF");
                check(ia_has_line_break((const sw_u8 *)"a\r\nb", 4) && ia_has_line_break((const sw_u8 *)"a\nb", 3)
                      && !ia_has_line_break((const sw_u8 *)"ab", 2) && !ia_has_line_break((const sw_u8 *)"", 0),
                      "line break detection");
                check(ia_confirm(&s, (const sw_u8 *)"a\r\nb", 4, 1) == IA_BAD_TEXT && e.state == IA_ENTRY_OPEN,
                      "no SUBMIT with a line break in a multi-line field");
                check(ia_confirm(&s, (const sw_u8 *)"a\r\nb", 4, 0) == IA_OK && e.state == IA_ENTRY_WAITING
                      && !e.submit, "a line break without SUBMIT");
                e.state = IA_ENTRY_OPEN;
                check(ia_confirm(&s, (const sw_u8 *)"a\nb", 3, 0) == IA_BAD_TEXT && e.state == IA_ENTRY_OPEN,
                      "a bare LF in a multi-line field is refused");
                check(ia_confirm(&s, (const sw_u8 *)"a", 1, 1) == IA_OK && e.state == IA_ENTRY_WAITING && e.submit,
                      "SUBMIT of a multi-line field without a line break (D-200)");
                e.state = IA_ENTRY_OPEN;
            }
        } else if (docs == 5) {
            check(k == IA_E_CHANGED && e.changed && e.flags == (SW_RF_MULTILINE | SW_RF_TRUNCATED)
                  && text_is(&e, "line one\r\nline two"), "flags alone changed: confirmation again");
            ia_cancel(&s);
            check(e.state == IA_ENTRY_NONE, "cancelled");
            check(ia_confirm(&s, (const sw_u8 *)"x", 1, 0) == IA_NO_ENTRY, "no open entry: nothing to confirm");
            /* field 5 is gone: an entry on it would drop at the next SAME_PAGE document;
               open one on the stale copy to test the new page load */
            e.state = IA_ENTRY_OPEN;
            e.target = 5;
        } else if (docs == 6) {
            check(k == IA_E_UNTOUCHED, "a dropped entry stays dropped");
        }
    }
    check(docs == 6, "six documents");
    /* field 5 vanished: tested on document 5 with an entry on it */
    {
        static ia_entry e2;
        ia_state s2;
        ia_start(&s2, 1, &e2);
        e2.state = IA_ENTRY_WAITING;
        e2.target = 5;
        /* document 6 has field 5; a target the document lacks: */
        e2.target = 99;
        check(ia_doc_end(&s2, sw_session_document(ss), 1) == IA_E_DROPPED && s2.dropped_why == IA_WHY_GONE,
              "a vanished field drops a waiting entry");
        e2.state = IA_ENTRY_WAITING;
        check(ia_closed(&s2) == IA_E_DROPPED && s2.dropped_why == IA_WHY_CLOSED, "a disconnect drops it");
        e2.state = IA_ENTRY_OPEN;
        check(ia_drop_waiting(&s2, IA_WHY_NAV) == IA_E_UNTOUCHED && e2.state == IA_ENTRY_OPEN,
              "a navigation request leaves an open entry to its dialog");
        e2.state = IA_ENTRY_WAITING;
        check(ia_drop_waiting(&s2, IA_WHY_NAV) == IA_E_DROPPED && s2.dropped_why == IA_WHY_NAV
              && e2.state == IA_ENTRY_NONE, "a navigation request drops a waiting entry");
    }
    sw_session_release(ss);
    free(ss);
    return 0;
}

static void describe(void)
{
    sw_rec_region g;
    char out[64];
    memset(&g, 0, sizeof(g));
    g.kind = SW_RK_LINK;
    g.text_len = 18;
    check(ia_describe(&g, (const sw_u8 *)"http://a.invalid/x", out, sizeof(out)) == IA_D_ACT
          && !strcmp(out, "Link: http://a.invalid/x"), "link: its URL");
    g.kind = SW_RK_TEXT_INPUT;
    g.text_len = 6;
    check(ia_describe(&g, (const sw_u8 *)"secret", out, sizeof(out)) == IA_D_ACT && !strstr(out, "secret"),
          "a text field's value is never shown");
    g.flags = SW_RF_PASSWORD;
    check(ia_describe(&g, (const sw_u8 *)"", out, sizeof(out)) == IA_D_INFO, "password: not acted on");
    g.kind = SW_RK_CHECKBOX;
    g.flags = SW_RF_RADIO | SW_RF_CHECKED;
    check(ia_describe(&g, 0, out, sizeof(out)) == IA_D_ACT && !strcmp(out, "Option button, selected"), "radio");
    g.kind = SW_RK_SELECT;
    check(ia_describe(&g, 0, out, sizeof(out)) == IA_D_INFO, "select: not acted on");
    g.kind = 0x80;
    check(ia_describe(&g, 0, out, sizeof(out)) == IA_D_NONE && !out[0], "experimental kind: nothing");
    g.kind = SW_RK_LINK;
    g.text_len = 18;
    ia_describe(&g, (const sw_u8 *)"http://a.invalid/x", out, 8);
    check(!strcmp(out, "Link: h"), "cut to the buffer");
}

int main(int argc, char **argv)
{
    results();
    describe();
    texts();
    if (argc < 2 || stream(argv[1]))
        fails++;
    printf("ia: %d checks, %d failures\n", runs, fails);
    return fails != 0;
}
