/* Splitweb Win32 client: the download progress window (checkpoint C1).
 *
 * A modeless dialog, owned by the browser window, built in memory like the
 * Settings dialog (no resource compiler). It only shows what dl.c knows: the
 * file name, the destination, the bytes received, the size when the server
 * announced one, and the state. dl.c decides everything; the window's Cancel
 * button calls dl_cancel_user().
 *
 * The progress bar is COMCTL32's "msctls_progress32" (Windows 95: COMCTL32
 * 4.00, PBM_SETRANGE and PBM_SETPOS). COMCTL32.DLL is loaded at run time,
 * like COMDLG32 and WSOCK32, so the import table keeps the three system
 * DLLs; without it the window has no bar and shows the numbers only.
 *
 * Closing the window (Esc, the close box) while the transfer runs never
 * cancels or abandons it silently: the user is asked, and No keeps both the
 * transfer and the window. Once the download has ended, the final state
 * stays shown until the user closes the window. */
#include <string.h>
#include "sw_win.h"

#ifndef PBM_SETRANGE
#define PBM_SETRANGE (WM_USER + 1)
#define PBM_SETPOS   (WM_USER + 2)
#endif

#define IDC_NAME   301
#define IDC_DEST   302
#define IDC_BAR    303
#define IDC_BYTES  304
#define IDC_STATE  305
#define IDC_BUTTON 306

#define BAR_MAX    1000     /* per mille: within the 16-bit range of Windows 95 */

static HWND win;
static int running;         /* the transfer has not ended: closing asks first */
static int bar_ok = -1;     /* COMCTL32 loaded (1), missing (0), not tried (-1) */
static HINSTANCE cc_dll;

/* ----------------------------------------------- an in-memory template */

static DWORD tpl[512];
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

/* a control of a predefined class (atom) or of a named class (cls) */
static void item(DWORD style, int x, int y, int cx, int cy, unsigned id, unsigned atom, const char *cls,
                 const char *text)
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
    if (cls) {
        wstr(cls);
    } else {
        w16(0xFFFF);
        w16(atom);
    }
    wstr(text);
    w16(0);
}

static LPCDLGTEMPLATEA build(int bar)
{
    WORD *count;
    wp = (WORD *)tpl;
    w32(DS_MODALFRAME | DS_SETFONT | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    w32(0);
    count = wp;
    w16(0);
    w16(0);
    w16(0);
    w16(260);
    w16(102);
    w16(0);
    w16(0);
    wstr("Download");
    w16(8);
    wstr("MS Sans Serif");
    item(SS_LEFT, 7, 7, 36, 8, 0xFFFF, 0x82, 0, "File:");
    item(SS_LEFTNOWORDWRAP | SS_NOPREFIX, 44, 7, 209, 8, IDC_NAME, 0x82, 0, "");
    item(SS_LEFT, 7, 19, 36, 8, 0xFFFF, 0x82, 0, "Saving to:");
    item(SS_LEFTNOWORDWRAP | SS_NOPREFIX, 44, 19, 209, 8, IDC_DEST, 0x82, 0, "");
    item(SS_LEFTNOWORDWRAP | SS_NOPREFIX, 7, 47, 246, 8, IDC_BYTES, 0x82, 0, "");
    item(SS_LEFT | SS_NOPREFIX, 7, 59, 246, 18, IDC_STATE, 0x82, 0, "");
    item(BS_PUSHBUTTON | WS_TABSTOP, 203, 82, 50, 14, IDC_BUTTON, 0x80, 0, "Cancel");
    if (bar)
        item(WS_BORDER, 7, 32, 246, 10, IDC_BAR, 0, "msctls_progress32", "");
    *count = (WORD)(bar ? 8 : 7);
    return (LPCDLGTEMPLATEA)tpl;
}

/* ------------------------------------------------------------- window */

static void ask_close(void)
{
    if (!running) {
        dlw_destroy();
        return;
    }
    if (G.test) {
        log_line("download window: close asked while running (test: kept open)");
        return;
    }
    if (MessageBoxA(win, "The download is still in progress.\n\nCancel the download? Its partial file is "
                    "deleted.\n(No: the download continues.)", "Download",
                    MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES)
        dl_cancel_user();
}

static BOOL CALLBACK dlw_proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    switch (m) {
    case WM_INITDIALOG:
        SendDlgItemMessageA(d, IDC_BAR, PBM_SETRANGE, 0, MAKELPARAM(0, BAR_MAX));
        return FALSE;               /* the focus stays where it was */
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDC_BUTTON:
            if (running)
                dl_cancel_user();   /* the existing cancellation (dl.c) */
            else
                dlw_destroy();
            return TRUE;
        case IDCANCEL:              /* Esc, or the close box */
            ask_close();
            return TRUE;
        }
        break;
    case WM_CLOSE:
        ask_close();
        return TRUE;
    case WM_DESTROY:
        if (win == d)
            win = 0;
        return FALSE;
    }
    return FALSE;
}

static int load_bar(void)
{
    typedef void (WINAPI *init_fn)(void);
    init_fn init;
    if (bar_ok >= 0)
        return bar_ok;
    bar_ok = 0;
    cc_dll = LoadLibraryA("COMCTL32.DLL");
    if (cc_dll && (init = (init_fn)GetProcAddress(cc_dll, "InitCommonControls")) != 0) {
        init();
        bar_ok = 1;
    }
    log_line("download window: COMCTL32.DLL %s", bar_ok ? "loaded" : "not available; no progress bar");
    return bar_ok;
}

/* A new download: the window is created, or reused if an ended one is shown. */
void dlw_open(const char *name, const char *dest)
{
    if (!win) {
        int bar = load_bar();
        win = CreateDialogIndirectParamA(G.inst, build(bar), G.frame, (DLGPROC)dlw_proc, 0);
        if (!win && bar)
            win = CreateDialogIndirectParamA(G.inst, build(0), G.frame, (DLGPROC)dlw_proc, 0);
        if (!win) {
            log_line("download window: not created; progress in the status strip only");
            return;
        }
        ShowWindow(win, SW_SHOWNOACTIVATE);
    }
    running = 1;
    SetDlgItemTextA(win, IDC_NAME, name);
    SetDlgItemTextA(win, IDC_DEST, dest);
    SetDlgItemTextA(win, IDC_BUTTON, "Cancel");
    EnableWindow(GetDlgItem(win, IDC_BUTTON), TRUE);
    SendDlgItemMessageA(win, IDC_BAR, PBM_SETPOS, 0, 0);
}

/* digits with thin grouping: 12 345 678 */
static void grouped(char *out, unsigned long v)
{
    char t[16];
    int n = wsprintfA(t, "%lu", v), i, j = 0;
    for (i = 0; i < n; i++) {
        if (i && (n - i) % 3 == 0)
            out[j++] = ' ';
        out[j++] = t[i];
    }
    out[j] = 0;
}

/* The numbers and the state, as often as dl.c calls (it throttles). */
void dlw_progress(unsigned long got, int known, unsigned long size, const char *state)
{
    char a[20], b[20], t[80];
    unsigned long pm = 0;
    HWND bar;
    if (!win)
        return;
    grouped(a, got);
    bar = GetDlgItem(win, IDC_BAR);
    if (known) {
        if (size == 0 || got >= size)
            pm = BAR_MAX;
        else if (size >= BAR_MAX)
            pm = got / (size / BAR_MAX);
        else
            pm = got * BAR_MAX / size;
        if (pm > BAR_MAX)
            pm = BAR_MAX;
        grouped(b, size);
        wsprintfA(t, "%s of %s bytes (%lu%%)", a, b, pm / 10);
        if (bar) {
            ShowWindow(bar, SW_SHOWNA);
            SendMessageA(bar, PBM_SETPOS, (WPARAM)pm, 0);
        }
    } else {
        /* no size announced: no percentage, no bar position to invent */
        wsprintfA(t, "%s bytes received (size not announced)", a);
        if (bar)
            ShowWindow(bar, SW_HIDE);
    }
    SetDlgItemTextA(win, IDC_BYTES, t);
    SetDlgItemTextA(win, IDC_STATE, state);
}

/* The download has ended (complete, cancelled, failed): the final text
   stays shown, and the button closes the window. */
void dlw_final(const char *text)
{
    if (!win)
        return;
    running = 0;
    SetDlgItemTextA(win, IDC_STATE, text);
    SetDlgItemTextA(win, IDC_BUTTON, "Close");
    EnableWindow(GetDlgItem(win, IDC_BUTTON), TRUE);
}

/* While cancelling: the button has nothing more to do. */
void dlw_cancelling(void)
{
    if (win)
        EnableWindow(GetDlgItem(win, IDC_BUTTON), FALSE);
}

int dlw_message(MSG *msg)
{
    return win && IsDialogMessageA(win, msg);
}

void dlw_destroy(void)
{
    HWND w = win;
    win = 0;
    running = 0;
    if (w)
        DestroyWindow(w);
}

void dlw_shutdown(void)
{
    dlw_destroy();
    if (cc_dll)
        FreeLibrary(cc_dll);
    cc_dll = 0;
    bar_ok = -1;
}

/* ---------------------------------------------------------- test mode */

/* the window's texts, one line: "" if there is no window */
void dlw_text(char *out, int cap)
{
    static const int ids[] = { IDC_NAME, IDC_DEST, IDC_BYTES, IDC_STATE, IDC_BUTTON };
    int i, n = 0;
    out[0] = 0;
    if (!win)
        return;
    for (i = 0; i < 5 && n < cap - 2; i++) {
        n += GetDlgItemTextA(win, ids[i], out + n, cap - n - 1);
        out[n++] = '|';
        out[n] = 0;
    }
}

/* test: the close box pressed (answer: the question's answer, if asked) */
void dlw_test_close(int answer_yes)
{
    if (!win)
        return;
    if (running && answer_yes) {
        log_line("download window: close asked while running (test: Yes)");
        dl_cancel_user();
        return;
    }
    SendMessageA(win, WM_CLOSE, 0, 0);
}

/* test: the button pressed (Cancel while running, Close after) */
void dlw_test_press(void)
{
    if (win)
        SendMessageA(win, WM_COMMAND, MAKEWPARAM(IDC_BUTTON, BN_CLICKED), (LPARAM)GetDlgItem(win, IDC_BUTTON));
}

int dlw_test_running(void)
{
    return win && running;
}
