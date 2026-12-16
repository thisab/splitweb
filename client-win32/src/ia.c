/* Splitweb Win32 client: the interaction state of one session (ia.h),
 * portable C89 without Win32 calls (tests/test_ia.c). */
#include <string.h>
#include "ia.h"

unsigned long ia_fixed_bytes(void)
{
    return (unsigned long)sizeof(ia_buffers) + IA_DIALOG_ALLOWANCE;
}

void ia_start(ia_state *s, int on, ia_entry *e)
{
    memset(s, 0, sizeof(*s));
    s->on = on;
    s->next_seq = 1;
    s->e = on ? e : 0;
    if (s->e)
        s->e->state = IA_ENTRY_NONE;
}

int ia_begin(ia_state *s, int kind, int submit, sw_u32 *seq)
{
    if (!s->on)
        return IA_OFF;
    if (s->busy)
        return IA_BUSY;
    if (s->exhausted)
        return IA_EXHAUSTED;
    s->busy = 1;
    s->out_seq = s->next_seq;
    s->out_kind = (sw_u8)kind;
    s->out_submit = (sw_u8)(kind == IA_TEXT && submit);
    if (s->next_seq == 0xFFFFFFFFUL)
        s->exhausted = 1;
    else
        s->next_seq++;
    *seq = s->out_seq;
    return IA_OK;
}

void ia_unsend(ia_state *s)
{
    /* the seq stays used: a later one is still greater */
    s->busy = 0;
}

int ia_result(ia_state *s, const sw_msg_result *r)
{
    if (!s->busy)
        return IA_R_NONE_OUTSTANDING;
    if (r->seq != s->out_seq)
        return IA_R_SEQ;
    if ((r->flags & SW_RESULT_NOT_SUBMITTED) && !(s->out_kind == IA_TEXT && s->out_submit))
        return IA_R_NOT_SUBMITTED;
    s->busy = 0;
    return 0;
}

int ia_open(ia_state *s, const sw_rec_region *g, const sw_u8 *text, sw_u32 revision)
{
    ia_entry *e = s->e;
    if (!s->on)
        return IA_OFF;
    if (g->kind != SW_RK_TEXT_INPUT || g->action != SW_RA_TEXT_ENTRY)
        return IA_NOT_TEXT;
    if (g->flags & SW_RF_PASSWORD)
        return IA_PASSWORD;
    if (!e)
        return IA_NO_MEMORY;
    if (e->state != IA_ENTRY_NONE)
        return IA_ENTRY_BUSY;
    /* the decoder bounds region texts at 1024 bytes (9.5); never more here */
    e->value_len = (sw_u16)(g->text_len <= SW_INPUT_TEXT_MAX ? g->text_len : SW_INPUT_TEXT_MAX);
    memcpy(e->value, text, e->value_len);
    e->flags = g->flags;
    e->revision = revision;
    e->target = g->target_node;
    e->changed = 0;
    e->submit = 0;
    e->text_len = 0;
    e->state = IA_ENTRY_OPEN;
    return IA_OK;
}

int ia_has_line_break(const sw_u8 *p, sw_u32 n)
{
    sw_u32 i;
    for (i = 0; i < n; i++)
        if (p[i] == 13 || p[i] == 10)
            return 1;
    return 0;
}

int ia_confirm(ia_state *s, const sw_u8 *text, sw_u32 n, int submit)
{
    ia_entry *e = s->e;
    if (!e || e->state != IA_ENTRY_OPEN)
        return IA_NO_ENTRY;
    if (ia_text_problem(text, n, (e->flags & SW_RF_MULTILINE) != 0))
        return IA_BAD_TEXT;
    if (submit && (e->flags & SW_RF_MULTILINE) && ia_has_line_break(text, n))
        return IA_BAD_TEXT;     /* SUBMIT with a line break is refused (10.12, D-200) */
    memcpy(e->text, text, (size_t)n);
    e->text_len = (sw_u16)n;
    e->submit = (sw_u8)(submit != 0);
    e->changed = 0;             /* confirmed with the change shown */
    e->state = IA_ENTRY_WAITING;
    return s->busy ? IA_WAIT : IA_OK;
}

void ia_cancel(ia_state *s)
{
    if (s->e && s->e->state == IA_ENTRY_OPEN)
        s->e->state = IA_ENTRY_NONE;
}

int ia_take(ia_state *s, sw_u32 *seq, sw_u32 *revision, sw_u32 *target, sw_u8 *flags)
{
    ia_entry *e = s->e;
    if (!e || e->state != IA_ENTRY_WAITING || s->busy)
        return 0;
    if (ia_begin(s, IA_TEXT, e->submit, seq) != IA_OK) {
        e->state = IA_ENTRY_NONE;   /* seq exhausted: never sent */
        return 0;
    }
    *revision = e->revision;
    *target = e->target;
    *flags = (sw_u8)(e->submit ? SW_INPUT_SUBMIT : 0);
    e->state = IA_ENTRY_NONE;
    return 1;
}

static int drop(ia_state *s, int why)
{
    s->e->state = IA_ENTRY_NONE;
    s->e->changed = 0;
    s->dropped_why = (sw_u8)why;
    return IA_E_DROPPED;
}

int ia_doc_begin(ia_state *s, int same_page)
{
    if (!s->e || s->e->state == IA_ENTRY_NONE || same_page)
        return IA_E_UNTOUCHED;
    return drop(s, IA_WHY_LOAD);
}

int ia_doc_end(ia_state *s, const sw_doc *d, int same_page)
{
    ia_entry *e = s->e;
    const sw_rec *r;
    const sw_rec_region *g = 0;
    const sw_u8 *text = 0;
    sw_iter it;
    if (!e || e->state == IA_ENTRY_NONE || !same_page || !d)
        return IA_E_UNTOUCHED;
    /* every region of one element has the same target_node and value (9.5) */
    for (r = sw_doc_first(d, &it); r; r = sw_doc_next(&it)) {
        const sw_rec_region *q;
        if (r->type != SW_REC_REGION)
            continue;
        q = (const sw_rec_region *)sw_rec_body(r);
        if (q->target_node == e->target && q->kind == SW_RK_TEXT_INPUT) {
            g = q;
            text = sw_rec_bytes(r);
            break;
        }
    }
    if (!g)
        return drop(s, IA_WHY_GONE);
    if (g->flags & SW_RF_PASSWORD)
        return drop(s, IA_WHY_PASS);
    if (g->action == SW_RA_TEXT_ENTRY && g->flags == e->flags && g->text_len == e->value_len
        && !memcmp(text, e->value, e->value_len)) {
        e->revision = d->revision;
        return IA_E_KEPT;
    }
    if (g->action != SW_RA_TEXT_ENTRY)
        return drop(s, IA_WHY_GONE);
    e->value_len = (sw_u16)(g->text_len <= SW_INPUT_TEXT_MAX ? g->text_len : SW_INPUT_TEXT_MAX);
    memcpy(e->value, text, e->value_len);
    e->flags = g->flags;
    e->revision = d->revision;
    e->changed = 1;
    e->state = IA_ENTRY_OPEN;   /* a waiting entry returns to the user */
    return IA_E_CHANGED;
}

int ia_drop_waiting(ia_state *s, int why)
{
    if (!s->e || s->e->state != IA_ENTRY_WAITING)
        return IA_E_UNTOUCHED;
    return drop(s, why);
}

int ia_closed(ia_state *s)
{
    s->busy = 0;
    if (!s->e || s->e->state == IA_ENTRY_NONE)
        return IA_E_UNTOUCHED;
    return drop(s, IA_WHY_CLOSED);
}

const char *ia_text_problem(const sw_u8 *p, sw_u32 n, int multiline)
{
    sw_u32 i;
    if (n > SW_INPUT_TEXT_MAX)
        return "The text is too long: the limit is 1024 bytes.";
    for (i = 0; i < n; i++) {
        sw_u8 c = p[i];
        if (c == 0x0D || c == 0x0A) {
            if (!multiline)
                return "This is a single-line field: the text cannot contain a line break.";
            if (c == 0x0A || i + 1 >= n || p[i + 1] != 0x0A)
                return "The text contains a line break other than CR LF.";
            i++;
            continue;
        }
        if (c < 0x20 || c == 0x7F)
            return "The text contains a control character, such as a tab, that cannot be sent.";
        if (c == 0x81 || c == 0x8D || c == 0x8F || c == 0x90 || c == 0x9D)
            return "The text contains a character that windows-1252 does not define.";
    }
    /* the library's own check, the encoder's rule */
    if (!sw_input_text_valid(SW_CS_WINDOWS_1252, p, n, multiline))
        return "The text cannot be sent in this field.";
    return 0;
}

static void put(char *out, unsigned cap, const char *a, const sw_u8 *b, unsigned bn)
{
    unsigned at = 0;
    if (!cap)
        return;
    while (*a && at + 1 < cap)
        out[at++] = *a++;
    while (bn-- && at + 1 < cap)
        out[at++] = (char)*b++;
    out[at] = 0;
}

int ia_describe(const sw_rec_region *g, const sw_u8 *text, char *out, unsigned cap)
{
    const char *t = 0;
    int r = IA_D_ACT;
    switch (g->kind) {
    case SW_RK_LINK:
        put(out, cap, "Link: ", text, g->text_len);
        return IA_D_ACT;
    case SW_RK_BUTTON:
        t = (g->flags & SW_RF_SUBMIT) ? "Button (submits a form)" : "Button";
        break;
    case SW_RK_CHECKBOX:
        if (g->flags & SW_RF_RADIO)
            t = (g->flags & SW_RF_CHECKED) ? "Option button, selected" : "Option button";
        else
            t = (g->flags & SW_RF_CHECKED) ? "Check box, checked" : "Check box";
        break;
    case SW_RK_TEXT_INPUT:
        if (g->flags & SW_RF_PASSWORD) {
            t = "Password field: not supported";
            r = IA_D_INFO;
        } else {
            t = (g->flags & SW_RF_MULTILINE) ? "Multi-line text field: click to enter text"
                                             : "Text field: click to enter text";
        }
        break;
    case SW_RK_SELECT:
        t = "Drop-down list: not supported";
        r = IA_D_INFO;
        break;
    default:
        out[0] = 0;
        return IA_D_NONE;
    }
    put(out, cap, t, 0, 0);
    return r;
}
