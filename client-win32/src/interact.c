/* Splitweb Win32 client: interaction (PROTOCOL.md 10.3, 10.10, 10.11, 10.14;
 * feature 13, D-196).
 *
 * The state is ia.c's; this file shows it and sends what it says:
 * - a click on a link, button or check box sends CLICK with the next seq and
 *   the region's target_node, one at a time, its result reported in the
 *   status strip;
 * - a click on a text field opens the text entry, a modal dialog built in
 *   memory (DialogBoxIndirectParamA, standard USER32 controls, as the
 *   Connection dialog). Every opening shows that the text is sent unencrypted
 *   over the plaintext transport, and, for a value not shown whole, that
 *   sending replaces all of it. Password fields open nothing. The text is
 *   converted from the ANSI code page to windows-1252 without replacement:
 *   what cannot be converted is refused with a message;
 * - documents and the connection act on the entry as ia.c decides: a dropped
 *   entry closes its dialog and the user is told that nothing was sent; a
 *   changed field reopens it with its new value and a notice.
 *
 * The network keeps being read while the dialog is open: its modal loop
 * dispatches the socket messages. A notice that cannot be shown where it
 * arises (inside the decoder) is posted to the frame (WM_APP_IA).
 *
 * No entered text and no field value is logged; URLs in logs lose their
 * query and fragment in log_line.
 *
 * Memory (10.14): the entry's copy and buffers are one heap block, allocated
 * when a session enables INTERACTION and counted, with an allowance for the
 * dialog, in the overhead before the budgets are chosen (ia_fixed_bytes). */
#include <string.h>
#include "sw_win.h"
#include "ia.h"

#define IDC_KIND    301
#define IDC_PLAIN   302
#define IDC_LOSSY   303
#define IDC_CHANGED 304
#define IDC_EDIT    305
#define IDC_ERROR   306
#define IDC_SUBMIT  307

#define TIMER_TEST  78       /* test mode: the script answers the entry */
#define TIMER_TEST_END 79    /* test mode: checks the outcome of the posted Enter, then cancels */

/* the dialog's results */
#define R_SENT     1         /* confirmed (sent or waiting) */
#define R_CANCEL   2
#define R_DROPPED  3         /* closed by a document or the connection */
#define R_REOPEN   4         /* the field changed: shown again */

/* WM_APP_IA wParam */
#define POST_NOTE   1
#define POST_REOPEN 2

#define EDIT_MAX IA_EDIT_MAX
#define WIDE(b) ((LPWSTR)(b)->wide)

static ia_state S;
static ia_buffers *M;
static HWND dlg;                 /* the open entry's dialog */
static int dlg_lossy;            /* the value shown lost characters in the code page */
static int nav_since;            /* a navigation request since the interaction began */
static char note[300];
static int boxes_shown;          /* test mode: notice boxes shown and dismissed */
static sw_u8 last_outcome = 0xFF, last_flags;
static unsigned long results_n;  /* INTERACTION_RESULTs received in this run (test mode) */

/* test mode (tests: "entry MODE TEXT") */
static int t_mode = -1;          /* -1 none; 0 send; 1 send and submit; 2 cancel; 3 leave open;
                                    4 leave open until shown again after a change, then send;
                                    5 Enter pressed in the edit control */
static char t_text[EDIT_MAX + 1];

int ia_enabled(void)
{
    return S.on;
}

static const char *kind_name(sw_u8 k)
{
    switch (k) {
    case SW_RK_LINK: return "link";
    case SW_RK_BUTTON: return "button";
    case SW_RK_TEXT_INPUT: return "text field";
    case SW_RK_CHECKBOX: return "check box";
    case SW_RK_SELECT: return "drop-down list";
    }
    return "region";
}

static const char *outcome_name(sw_u8 o)
{
    static const char *const n[] = { "NO_CHANGE", "REFRESHED", "NAVIGATED", "STALE", "REFUSED", "SUPERSEDED",
                                     "FAILED" };
    return o < 7 ? n[o] : "?";
}

/* ------------------------------------------------------------- session */

void ia_session(int on)
{
    if (on && !M) {
        M = (ia_buffers *)mem_alloc(0, sizeof(ia_buffers));
        if (!M)
            log_line("interaction: no memory for the text entry (%lu bytes): text fields cannot be filled in",
                     (unsigned long)sizeof(ia_buffers));
    } else if (!on && M) {
        mem_free(0, M, sizeof(ia_buffers));
        M = 0;
    }
    ia_start(&S, on, M ? &M->e : 0);
    nav_since = 0;
    last_outcome = 0xFF;
    if (on)
        log_line("interaction: enabled; state %lu bytes (entry, conversion buffers), %lu with the dialog allowance",
                 (unsigned long)sizeof(ia_buffers), ia_fixed_bytes());
}

void ia_shutdown(void)
{
    if (M && !dlg) {
        mem_free(0, M, sizeof(ia_buffers));
        M = 0;
    }
    S.e = 0;
    S.on = 0;
}

static void notify(const char *text)
{
    lstrcpynA(note, text, (int)sizeof(note));
    log_line("interaction: %s", note);
    PostMessageA(G.frame, WM_APP_IA, POST_NOTE, 0);
}

static const char *why_text(int why)
{
    switch (why) {
    case IA_WHY_LOAD: return "The text was discarded and not sent: another page was loaded.";
    case IA_WHY_GONE: return "The text was discarded and not sent: the field is no longer on the page.";
    case IA_WHY_PASS: return "The text was discarded and not sent: the field became a password field, and "
                             "password fields are not supported.";
    case IA_WHY_CLOSED: return "The text was discarded and not sent: the connection to the Splitweb server closed.";
    case IA_WHY_NAV: return "The text was discarded and not sent: another page or Stop was requested while it "
                            "waited.";
    }
    return "The text was discarded and not sent.";
}

/* the entry was dropped: its dialog closes, the user is told */
static void dropped(void)
{
    if (dlg)
        EndDialog(dlg, R_DROPPED);
    notify(why_text(S.dropped_why));
}

void ia_net_closed(void)
{
    if (!S.on)
        return;
    if (S.busy)
        log_line("interaction: seq %lu was outstanding when the connection closed; it is not sent again",
                 (unsigned long)S.out_seq);
    if (ia_closed(&S) == IA_E_DROPPED)
        dropped();
    S.on = 0;
}

/* NAVIGATE, BACK, FORWARD, RELOAD or STOP was sent: the outstanding
   interaction will be superseded, and a confirmed text that waits for it is
   not typed into the page the user leaves. */
void ia_nav_sent(void)
{
    if (S.busy)
        nav_since = 1;
    if (S.on && ia_drop_waiting(&S, IA_WHY_NAV) == IA_E_DROPPED)
        dropped();
}

/* ------------------------------------------------------------- sending */

static void send_waiting(void)
{
    sw_u32 seq, rev, target;
    sw_u8 flags;
    if (!ia_take(&S, &seq, &rev, &target, &flags))
        return;
    if (!net_input_text(rev, seq, target, flags, M->e.text, M->e.text_len)) {
        ia_unsend(&S);
        notify("The text could not be sent.");
        return;
    }
    nav_since = 0;
    G.loading = 1;
    log_line("interaction: INPUT_TEXT seq %lu, target %lu, revision %lu%s", (unsigned long)seq,
             (unsigned long)target, (unsigned long)rev, (flags & SW_INPUT_SUBMIT) ? ", submit" : "");
    sww_status((flags & SW_INPUT_SUBMIT) ? "Entering the text and submitting ..." : "Entering the text ...");
    sww_nav_buttons();
}

/* --------------------------------------------- the dialog, in memory */

static DWORD tpl[512];       /* DWORD-aligned, as DLGTEMPLATE must be */
static WORD *wp;

static void w16(unsigned v)
{
    *wp++ = (WORD)v;
}

static void w32(DWORD v)
{
    w16((unsigned)(v & 0xFFFF));
    w16((unsigned)(v >> 16));
}

static void wstr(const char *s)
{
    do
        w16((unsigned char)*s);
    while (*s++);
}

/* one control: class atom 0x80 button, 0x81 edit, 0x82 static */
static void item(DWORD style, int x, int y, int cx, int cy, unsigned id, unsigned atom, const char *text)
{
    if ((unsigned long)wp & 2)
        w16(0);
    w32(style | WS_CHILD | WS_VISIBLE);
    w32(0);
    w16((unsigned)x);
    w16((unsigned)y);
    w16((unsigned)cx);
    w16((unsigned)cy);
    w16(id);
    w16(0xFFFF);
    w16(atom);
    wstr(text);
    w16(0);
}

static LPCDLGTEMPLATEA build(int multi)
{
    WORD *count;
    int eh = multi ? 64 : 12, y = 74 + eh + 4;
    wp = (WORD *)tpl;
    w32(DS_MODALFRAME | DS_SETFONT | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    w32(0);
    count = wp;
    w16(0);
    w16(0);
    w16(0);
    w16(280);
    w16((unsigned)(y + 40));
    w16(0);
    w16(0);
    wstr("Enter text");
    w16(8);
    wstr("MS Sans Serif");
    item(SS_LEFT | SS_NOPREFIX, 7, 7, 266, 8, IDC_KIND, 0x82, "");
    item(SS_LEFT | SS_NOPREFIX, 7, 18, 266, 16, IDC_PLAIN, 0x82, "");
    item(SS_LEFT | SS_NOPREFIX, 7, 36, 266, 16, IDC_LOSSY, 0x82, "");
    item(SS_LEFT | SS_NOPREFIX, 7, 54, 266, 16, IDC_CHANGED, 0x82, "");
    item(multi ? (ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_BORDER | WS_TABSTOP)
               : (ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP), 7, 74, 266, eh, IDC_EDIT, 0x81, "");
    item(SS_LEFT | SS_NOPREFIX, 7, y, 266, 16, IDC_ERROR, 0x82, "");
    item((multi ? BS_PUSHBUTTON : BS_DEFPUSHBUTTON) | WS_TABSTOP, 7, y + 20, 86, 14,
         IDC_SUBMIT, 0x80, "Send and &submit");
    item((multi ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON) | WS_TABSTOP, 167, y + 20, 50, 14, IDOK, 0x80,
         multi ? "&Send" : "Send &only");
    item(BS_PUSHBUTTON | WS_TABSTOP, 223, y + 20, 50, 14, IDCANCEL, 0x80, "Cancel");
    *count = 9;
    return (LPCDLGTEMPLATEA)tpl;
}

/* The value (windows-1252) for the EDIT control (ANSI code page). Characters
   the code page lacks are shown as '?' and set dlg_lossy. */
static void value_to_edit(char *out)
{
    const sw_u8 *v = M->e.value;
    int n = M->e.value_len, i, k, m;
    BOOL lost = FALSE;
    dlg_lossy = 0;
    if (GetACP() == 1252) {
        memcpy(out, v, (size_t)n);
        out[n] = 0;
        return;
    }
    k = n ? MultiByteToWideChar(1252, 0, (const char *)v, n, WIDE(M), EDIT_MAX) : 0;
    m = k > 0 ? WideCharToMultiByte(CP_ACP, 0, WIDE(M), k, out, EDIT_MAX, NULL, &lost) : 0;
    if (n && m <= 0) {
        /* no conversion: ascii only, the rest shown as '?' */
        for (i = 0; i < n; i++) {
            out[i] = (char)(v[i] < 0x80 ? v[i] : '?');
            if (v[i] >= 0x80)
                dlg_lossy = 1;
        }
        m = n;
    }
    out[m] = 0;
    if (lost)
        dlg_lossy = 1;
}

static const char *edit_why;     /* which check of edit_text refused (log only; a fixed string) */

/* The dialog's text as windows-1252 in M->conv: its length, or -1 with the
   reason shown in the dialog. */
static int edit_text(HWND d, const char **out)
{
    int n = GetDlgItemTextA(d, IDC_EDIT, M->edit, EDIT_MAX + 1), k;
    const char *why;
    BOOL lost = FALSE;
    *out = M->edit;
    edit_why = "";
    if (n >= EDIT_MAX) {
        edit_why = "too long";
        SetDlgItemTextA(d, IDC_ERROR, "The text is too long: the limit is 1024 bytes.");
        return -1;
    }
    if (GetACP() != 1252 && n) {
        k = MultiByteToWideChar(CP_ACP, 0, M->edit, n, WIDE(M), EDIT_MAX);
        n = k > 0 ? WideCharToMultiByte(1252, 0, WIDE(M), k, M->conv, EDIT_MAX, NULL, &lost) : 0;
        if (n <= 0 || lost) {
            edit_why = "not windows-1252";
            SetDlgItemTextA(d, IDC_ERROR, "The text has characters that windows-1252 cannot represent: change "
                            "them. Nothing is sent until then.");
            return -1;
        }
        *out = M->conv;
    }
    why = ia_text_problem((const sw_u8 *)*out, (sw_u32)n, (M->e.flags & SW_RF_MULTILINE) != 0);
    if (why) {
        edit_why = "ia_text_problem";
        SetDlgItemTextA(d, IDC_ERROR, why);
        return -1;
    }
    return n;
}

/* A multi-line field: "Send and submit" is available while the text has no
   line break (D-200). Reads the control's text, never logs it. */
static void submit_state(HWND d)
{
    int n, i, brk = 0;
    if (!(M->e.flags & SW_RF_MULTILINE))
        return;
    n = GetDlgItemTextA(d, IDC_EDIT, M->edit, EDIT_MAX + 1);
    for (i = 0; i < n; i++)
        if (M->edit[i] == '\r' || M->edit[i] == '\n') {
            brk = 1;
            break;
        }
    EnableWindow(GetDlgItem(d, IDC_SUBMIT), !brk);
}

/* After a refusal: the message shown and repainted, the beep, the focus back in the
   edit, and fixed facts about the message control (its text is a fixed client string). */
static void refused(HWND d, const char *path)
{
    HWND e = GetDlgItem(d, IDC_ERROR);
    char b[160];
    RECT rc;
    int len;
    log_line("interaction: entry refused (%s)", path);
    if (!IsWindowVisible(e))
        ShowWindow(e, SW_SHOW);
    InvalidateRect(e, NULL, TRUE);
    UpdateWindow(e);
    MessageBeep(MB_ICONEXCLAMATION);
    SetFocus(GetDlgItem(d, IDC_EDIT));
    b[0] = 0;
    GetDlgItemTextA(d, IDC_ERROR, b, sizeof(b));
    len = GetWindowTextLengthA(e);
    GetClientRect(e, &rc);
    log_line("interaction: refusal message: %s, %d characters, %s, client height %ld",
             b[0] ? "set" : "empty", len, IsWindowVisible(e) ? "visible" : "not visible",
             (long)(rc.bottom - rc.top));
    if (G.test) {
        log_line("entry: refused: \"%s\"", b);
        PostMessageA(d, WM_COMMAND, IDCANCEL, 0);   /* the script continues */
    }
}

static void confirm(HWND d, int submit)
{
    const char *t;
    int n, r;
    if (!M || M->e.state != IA_ENTRY_OPEN) {
        log_line("interaction: entry confirm with no open entry");
        EndDialog(d, R_DROPPED);
        return;
    }
    log_line("interaction: confirm requested (%s), %d bytes", submit ? "send and submit" : "send",
             GetWindowTextLengthA(GetDlgItem(d, IDC_EDIT)));
    n = edit_text(d, &t);
    if (n < 0) {
        char w[40];
        wsprintfA(w, "edit_text: %s", edit_why);
        refused(d, w);
        return;
    }
    r = ia_confirm(&S, (const sw_u8 *)t, (sw_u32)n, submit);
    if (r == IA_BAD_TEXT) {
        int ml = (M->e.flags & SW_RF_MULTILINE) != 0;
        SetDlgItemTextA(d, IDC_ERROR, submit && ml
                        ? "A text with a line break cannot be submitted with Enter: use Send."
                        : "This field accepts no line break.");
        refused(d, submit && ml ? "ia_confirm: submit with a line break, multi-line"
                : "ia_confirm: line break in a single-line field");
        return;
    }
    EndDialog(d, r == IA_NO_ENTRY ? R_DROPPED : R_SENT);
}

/* test mode: the state of "Send and submit" after the text was set from the script */
static void test_submit_state(HWND d)
{
    submit_state(d);
    log_line("entry: send and submit %s", IsWindowEnabled(GetDlgItem(d, IDC_SUBMIT)) ? "enabled" : "disabled");
}

/* test mode: after the posted Enter; the dialog is still open only if the Enter did not confirm it */
static void test_enter_end(HWND d)
{
    int n = GetDlgItemTextA(d, IDC_EDIT, M->edit, EDIT_MAX + 1), i, brk = 0;
    KillTimer(d, TIMER_TEST_END);
    for (i = 0; i < n; i++)
        if (M->edit[i] == '\r' || M->edit[i] == '\n')
            brk = 1;
    log_line("entry: after Enter: the text %s a line break, send and submit %s; dialog still open",
             brk ? "has" : "has no", IsWindowEnabled(GetDlgItem(d, IDC_SUBMIT)) ? "enabled" : "disabled");
    PostMessageA(d, WM_COMMAND, IDCANCEL, 0);
}

/* test mode: what the dialog shows (never the value), then the script's answer */
static void test_answer(HWND d)
{
    char a[8], b[8], c[8];
    KillTimer(d, TIMER_TEST);
    GetDlgItemTextA(d, IDC_PLAIN, a, sizeof(a));
    GetDlgItemTextA(d, IDC_LOSSY, b, sizeof(b));
    GetDlgItemTextA(d, IDC_CHANGED, c, sizeof(c));
    log_line("entry: dialog open: %s; notices: unencrypted %s, partial value %s, changed %s; ANSI code page %u; "
             "default button %s", (M->e.flags & SW_RF_MULTILINE) ? "multi-line" : "single-line",
             a[0] ? "shown" : "none", b[0] ? "shown" : "none", c[0] ? "shown" : "none", GetACP(),
             LOWORD(SendMessageA(d, DM_GETDEFID, 0, 0)) == IDC_SUBMIT ? "send and submit" : "send");
    test_mem("entry open");
    if (t_mode < 0 || t_mode == 3 || (t_mode == 4 && !M->e.changed))
        return;                 /* left open (reopen: until shown again after a change) */
    if (t_mode == 4)
        t_mode = 0;
    if (t_mode == 2) {
        PostMessageA(d, WM_COMMAND, IDCANCEL, 0);
    } else if (t_mode == 5) {
        /* Enter in the edit control, through the dialog manager (IsDialogMessage):
           the default button acts, as for the user's key */
        HWND e = GetDlgItem(d, IDC_EDIT);
        SetDlgItemTextA(d, IDC_EDIT, t_text);
        test_submit_state(d);
        SetFocus(e);
        PostMessageA(e, WM_KEYDOWN, VK_RETURN, 0x001C0001L);
        PostMessageA(e, WM_KEYUP, VK_RETURN, 0xC01C0001L);
        SetTimer(d, TIMER_TEST_END, 600, NULL);
    } else {
        SetDlgItemTextA(d, IDC_EDIT, t_text);
        test_submit_state(d);
        PostMessageA(d, WM_COMMAND, t_mode == 1 ? IDC_SUBMIT : IDOK, 0);
    }
    t_mode = -1;
}

static BOOL CALLBACK entry_proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    switch (m) {
    case WM_INITDIALOG: {
        int multi = (M->e.flags & SW_RF_MULTILINE) != 0;
        dlg = d;
        value_to_edit(M->conv);
        SendDlgItemMessageA(d, IDC_EDIT, EM_LIMITTEXT, GetACP() == 1252 ? SW_INPUT_TEXT_MAX : EDIT_MAX, 0);
        SetDlgItemTextA(d, IDC_EDIT, M->conv);
        submit_state(d);
        SetDlgItemTextA(d, IDC_KIND, multi ? "Multi-line text field. The text replaces the field's value."
                        : "Text field. The text replaces the field's value.");
        /* 10.14 (MUST): at every opening over the plaintext transport */
        if (G.net)
            SetDlgItemTextA(d, IDC_PLAIN, "NOT ENCRYPTED: the text is sent unencrypted over the network to the "
                            "Splitweb server, which types it into the page.");
        if ((M->e.flags & (SW_RF_TRUNCATED | SW_RF_LOSSY)) || dlg_lossy)
            SetDlgItemTextA(d, IDC_LOSSY, "The field's value is not shown completely here. Sending replaces "
                            "the whole value, including what could not be shown.");
        if (M->e.changed) {
            MSG k;
            int n = 0;
            /* What the user typed is not carried over (D-196), and a key pressed
               for the closed dialog must not act on the new value: an Enter
               would otherwise send and submit a value the user has not seen. */
            while (PeekMessageA(&k, NULL, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE))
                n++;
            if (n)
                log_line("interaction: %d key messages typed for the previous entry discarded", n);
            SetDlgItemTextA(d, IDC_CHANGED, "The field changed on the page: what you had typed was discarded and "
                            "NOT sent. Its new value is shown; review it, then send again.");
        }
        /* Enter: send and submit in a single-line field; a line break in a multi-line one
           (its "Send and submit" button, available while the text has no line break) */
        SendMessageA(d, DM_SETDEFID, multi ? IDOK : IDC_SUBMIT, 0);
        SendDlgItemMessageA(d, IDC_EDIT, EM_SETSEL, 0, -1);
        SetFocus(GetDlgItem(d, IDC_EDIT));
        if (G.test)
            SetTimer(d, TIMER_TEST, 300, NULL);
        return FALSE;               /* the focus is set */
    }
    case WM_TIMER:
        if (w == TIMER_TEST)
            test_answer(d);
        else if (w == TIMER_TEST_END)
            test_enter_end(d);
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDOK:
            confirm(d, 0);
            return TRUE;
        case IDC_SUBMIT:
            confirm(d, 1);
            return TRUE;
        case IDC_EDIT:
            if (HIWORD(w) == EN_CHANGE)
                submit_state(d);
            return TRUE;
        case IDCANCEL:
            EndDialog(d, R_CANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* Shows the open entry until it is confirmed, cancelled or dropped. Called
   from the message loop only, never inside the decoder. */
static void entry_loop(void)
{
    int r;
    for (;;) {
        if (!M || M->e.state != IA_ENTRY_OPEN)
            return;
        r = DialogBoxIndirectParamA(G.inst, build((M->e.flags & SW_RF_MULTILINE) != 0), G.frame,
                                    (DLGPROC)entry_proc, 0);
        dlg = 0;
        if (r != R_REOPEN)
            break;
        log_line("interaction: the field changed on the page; the entry is shown again");
    }
    if (r == R_SENT) {
        log_line("interaction: text confirmed for target %lu%s", (unsigned long)M->e.target,
                 M->e.submit ? ", with submit" : "");
        if (S.busy)
            sww_status("The text waits for the page's answer to the previous action.");
        else
            send_waiting();
    } else if (r == R_CANCEL) {
        ia_cancel(&S);
        log_line("interaction: text entry cancelled");
        sww_status("Text entry cancelled: nothing was sent.");
    } else if (r != R_DROPPED) {
        ia_cancel(&S);
        log_line("interaction: the text entry could not be shown (%d)", r);
        sww_status("The text entry could not be shown.");
    }
}

/* Test mode: the notice box (the frame's last active popup, by its caption)
   has its text logged and is closed as the user's OK would close it. A
   posted WM_COMMAND IDOK alone did not close it on Windows 98 (D9 physical
   run), so the ways of closing are tried in turn, one per tick, until the
   box is no longer visible, and the one that worked is logged. */
#define BOX_MAX 8
static HWND boxes[BOX_MAX];
static HWND box_cur;
static int box_try;

static void CALLBACK box_timer(HWND h, UINT m, UINT id, DWORD t)
{
    HWND box, ok;
    char cap[64], text[300];
    (void)h;
    (void)m;
    (void)t;
    if (box_cur) {
        if (!IsWindowVisible(box_cur)) {
            log_line("entry: notice box %d closed (way %d)", boxes_shown, box_try);
            box_cur = 0;
            KillTimer(NULL, id);
            return;
        }
        ok = GetDlgItem(box_cur, IDOK);
        switch (++box_try) {
        case 2:     /* the OK button's click, as the dialog manager sends it */
            if (ok)
                PostMessageA(box_cur, WM_COMMAND, MAKELONG(IDOK, BN_CLICKED), (LPARAM)ok);
            break;
        case 3:
            if (ok)
                PostMessageA(ok, BM_CLICK, 0, 0);
            break;
        case 4:
            PostMessageA(box_cur, WM_SYSCOMMAND, SC_CLOSE, 0);
            break;
        case 5:
            EndDialog(box_cur, IDOK);
            break;
        default:
            log_line("entry: notice box %d not closed by the test; left open", boxes_shown);
            box_cur = 0;
            KillTimer(NULL, id);
        }
        return;
    }
    box = GetLastActivePopup(G.frame);
    if (!box || box == G.frame || !IsWindowVisible(box) || !GetWindowTextA(box, cap, sizeof(cap))
        || lstrcmpA(cap, SWW_NAME ": text entry"))
        return;                 /* not shown yet */
    text[0] = 0;
    if (GetDlgItem(box, 0xFFFF))    /* the message's static control */
        GetDlgItemTextA(box, 0xFFFF, text, sizeof(text));
    if (boxes_shown < BOX_MAX)
        boxes[boxes_shown] = box;
    boxes_shown++;
    log_line("entry: notice box %d shown: \"%s\"; OK button %s", boxes_shown, text[0] ? text : "(text not read)",
             GetDlgItem(box, IDOK) ? "IDOK" : "not found as IDOK");
    box_cur = box;
    box_try = 1;                /* way 1: WM_COMMAND IDOK, as before */
    PostMessageA(box, WM_COMMAND, IDOK, 0);
}

/* test mode: notice boxes shown and still visible */
int ia_test_boxes_open(void)
{
    int i, n = 0;
    for (i = 0; i < boxes_shown && i < BOX_MAX; i++)
        if (boxes[i] && IsWindowVisible(boxes[i]))
            n++;
    return n;
}

int ia_test_boxes(void)
{
    return boxes_shown;
}

unsigned long ia_test_results(void)
{
    return results_n;
}

int ia_test_entry_open(void)
{
    return dlg != 0;
}

/* WM_APP_IA */
void ia_app(WPARAM w)
{
    if (w == POST_NOTE) {
        char shown[300];
        sww_status("%s", note);
        lstrcpynA(shown, note, (int)sizeof(shown));
        if (G.test)
            SetTimer(NULL, 0, 400, (TIMERPROC)box_timer);
        MessageBoxA(G.frame, shown, SWW_NAME ": text entry", MB_OK | MB_ICONINFORMATION);
    } else if (w == POST_REOPEN && !dlg) {
        entry_loop();
    }
}

/* ------------------------------------------------------------- clicks */

void ia_click(const sw_hit *hit, sw_u32 revision, sw_i32 scroll_x, sw_i32 scroll_y)
{
    const sw_rec_region *g = (const sw_rec_region *)sw_rec_body(hit->region);
    sw_u32 seq;
    int k;
    if (G.net_state != NET_READY || !S.on)
        return;
    if (g->kind == SW_RK_TEXT_INPUT && g->action == SW_RA_TEXT_ENTRY) {
        if (!G.charset_ok) {
            sww_status("Text entry needs the windows-1252 charset, which this session does not use.");
            return;
        }
        if (M && M->e.state == IA_ENTRY_WAITING) {
            sww_status("The text entered before still waits for the page's answer: one text entry at a time.");
            return;
        }
        k = ia_open(&S, g, sw_rec_bytes(hit->region), revision);
        if (k == IA_PASSWORD) {
            log_line("interaction: password field (target %lu): not supported", (unsigned long)g->target_node);
            MessageBeep(MB_ICONEXCLAMATION);
            sww_status("Password fields are not supported: nothing is entered or sent.");
        } else if (k == IA_NO_MEMORY) {
            sww_status("Text entry is not available: there was not enough memory for it.");
        } else if (k == IA_OK) {
            log_line("interaction: text entry for target %lu, revision %lu, flags 0x%x", (unsigned long)g->target_node,
                     (unsigned long)revision, (unsigned)g->flags);
            entry_loop();
        }
        return;
    }
    if (g->action != SW_RA_REMOTE_CLICK
        || (g->kind != SW_RK_LINK && g->kind != SW_RK_BUTTON && g->kind != SW_RK_CHECKBOX)) {
        if (g->kind == SW_RK_SELECT)
            sww_status("Drop-down lists are not supported.");
        log_line("interaction: %s (kind %u, action %u) not acted on", kind_name(g->kind), (unsigned)g->kind,
                 (unsigned)g->action);
        return;
    }
    k = ia_begin(&S, IA_CLICK, 0, &seq);
    if (k == IA_BUSY) {
        sww_status("Waiting for the page's answer to the previous action: this click was not sent.");
        return;
    }
    if (k == IA_EXHAUSTED) {
        sww_status("No more actions can be sent in this session: reconnect to continue.");
        return;
    }
    if (k != IA_OK)
        return;
    if (!net_click(hit, revision, seq, scroll_x, scroll_y)) {
        ia_unsend(&S);
        sww_status("The click could not be sent.");
        return;
    }
    nav_since = 0;
    G.loading = 1;
    log_line("interaction: CLICK seq %lu on a %s, target %lu, revision %lu", (unsigned long)seq, kind_name(g->kind),
             (unsigned long)g->target_node, (unsigned long)revision);
    if (g->kind == SW_RK_LINK) {
        char u[300];
        int n = (int)g->text_len < (int)sizeof(u) - 1 ? (int)g->text_len : (int)sizeof(u) - 1;
        memcpy(u, sw_rec_bytes(hit->region), (size_t)n);
        u[n] = 0;
        sww_status("Following %s ...", u[0] ? u : "the link");
    } else {
        sww_status("Clicking the %s ...", kind_name(g->kind));
    }
    sww_nav_buttons();
}

/* ----------------------------------------------------------- documents */

void ia_doc_began(int same_page)
{
    if (S.on && ia_doc_begin(&S, same_page) == IA_E_DROPPED)
        dropped();
}

void ia_doc_ended(int same_page)
{
    int k;
    if (!S.on)
        return;
    k = ia_doc_end(&S, sw_session_document(G.s), same_page);
    if (k == IA_E_DROPPED) {
        dropped();
    } else if (k == IA_E_CHANGED) {
        log_line("interaction: the field of the entry changed on the page (target %lu); confirmation needed",
                 (unsigned long)M->e.target);
        if (dlg)
            EndDialog(dlg, R_REOPEN);
        else
            PostMessageA(G.frame, WM_APP_IA, POST_REOPEN, 0);
    }
}

/* INTERACTION_RESULT. 0 when it is a PROTOCOL_VIOLATION the client detects
   (10.11): the caller closes the session. */
int ia_result_msg(const sw_msg_result *r)
{
    int kind = S.out_kind, k = ia_result(&S, r);
    const char *t = 0;
    if (k) {
        log_line("interaction: INTERACTION_RESULT seq %lu breaks the protocol: %s", (unsigned long)r->seq,
                 k == IA_R_NONE_OUTSTANDING ? "no interaction is outstanding"
                 : k == IA_R_SEQ ? "not the seq of the outstanding interaction"
                 : "NOT_SUBMITTED on a result other than that of a submitted text");
        return 0;
    }
    last_outcome = r->outcome;
    last_flags = r->flags;
    results_n++;
    log_line("interaction: result seq %lu: %s%s, revision %lu", (unsigned long)r->seq, outcome_name(r->outcome),
             (r->flags & SW_RESULT_NOT_SUBMITTED) ? ", NOT_SUBMITTED" : "", (unsigned long)r->revision);
    if (!nav_since)
        G.loading = 0;
    switch (r->outcome) {
    case SW_OUT_NO_CHANGE:
        t = kind == IA_TEXT ? "The text was entered." : "Done: nothing visible changed on the page.";
        break;
    case SW_OUT_REFRESHED:
        t = kind == IA_TEXT ? "The text was entered; the page was updated." : "Done: the page was updated.";
        break;
    case SW_OUT_STALE:
        t = kind == IA_TEXT ? "Not done: the field had changed before the text reached it. Nothing was entered; "
                              "try again."
            : "Not done: the page had changed before the click reached it. Nothing was clicked; try again.";
        break;
    case SW_OUT_REFUSED:
        t = "Not done: the page does not accept this action (for example, a disabled or read-only control).";
        break;
    case SW_OUT_FAILED:
        t = "The page did not finish responding in time; it may still change.";
        break;
    }
    if (r->flags & SW_RESULT_NOT_SUBMITTED)
        t = "The text was entered, but the form was not submitted: the field changed before Enter.";
    if (t)
        sww_status("%s", t);
    G.net_events++;
    sww_nav_buttons();
    send_waiting();             /* a confirmed entry waited for this result */
    script_kick();
    return 1;
}

/* ----------------------------------------------------------- test mode */

void ia_test_arm(int mode, const char *text)
{
    t_mode = mode;
    lstrcpynA(t_text, text ? text : "", (int)sizeof(t_text));
    if (dlg)                    /* an entry shown again before the script armed its answer */
        SetTimer(dlg, TIMER_TEST, 300, NULL);
}

int ia_test_last(sw_u8 *outcome, sw_u8 *flags)
{
    *outcome = last_outcome;
    *flags = last_flags;
    return last_outcome != 0xFF;
}

const char *ia_test_outcome_name(sw_u8 o)
{
    return outcome_name(o);
}
