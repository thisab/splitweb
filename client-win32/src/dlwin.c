/* Splitweb Win32 client: the download progress window (checkpoints C1, C2).
 *
 * A modeless dialog, owned by the browser window, built in memory like the
 * Settings dialog (no resource compiler). It only shows what dl.c knows: the
 * file name, the source URL, the destination, the bytes written, the size
 * when the server announced one, and the state; from these it derives the
 * transfer rate and, when the size is known, the time left. dl.c decides
 * everything; the window's Cancel button calls dl_cancel_user().
 *
 * The URL and the destination are read-only edit controls. A destination
 * too wide for its field is shown shortened in the middle, measured with
 * the dialog's font ("C:\...\folder\file.bin"); while the field has the
 * focus (click or Tab) it holds the whole path, which can be scrolled,
 * selected and copied. The URL field always holds the whole URL.
 *
 * The progress bar is COMCTL32's "msctls_progress32" (Windows 95: COMCTL32
 * 4.00, PBM_SETRANGE and PBM_SETPOS). COMCTL32.DLL is loaded at run time,
 * like COMDLG32 and WSOCK32, so the import table keeps the three system
 * DLLs; without it the window has no bar and shows the numbers only.
 *
 * Closing the window (Esc, the close box) while the transfer runs never
 * cancels or abandons it silently: the user is asked, and No keeps both the
 * transfer and the window. Once the download has ended, the final state
 * stays shown until the user closes the window, unless "Close this window
 * when the download completes" is checked and the download succeeded.
 *
 * Arithmetic is unsigned 32-bit and bounded: sizes are below 4 GiB (dl.c),
 * and rates and times are computed so that no product can overflow. */
#include <string.h>
#include "sw_win.h"
#include "dlname.h"

#ifndef PBM_SETRANGE
#define PBM_SETRANGE (WM_USER + 1)
#define PBM_SETPOS   (WM_USER + 2)
#endif
#ifndef SPI_GETWORKAREA
#define SPI_GETWORKAREA 48
#endif

#define IDC_NAME   301
#define IDC_DEST   302
#define IDC_BAR    303
#define IDC_BYTES  304
#define IDC_STATE  305
#define IDC_BUTTON 306
#define IDC_URL    307
#define IDC_RATE   308
#define IDC_AUTO   309

#define BAR_MAX    1000     /* per mille: within the 16-bit range of Windows 95 */
#define RING       17       /* samples for the rate: 16 intervals, about 4 s at 250 ms */
#define RATE_MIN_MS 1000UL  /* the rate is shown once it covers this much time */
#define LEFT_MIN_MS 2000UL  /* the time left, once the transfer has run this long */

static HWND win;
static int running;         /* the transfer has not ended: closing asks first */
static int bar_ok = -1;     /* COMCTL32 loaded (1), missing (0), not tried (-1) */
static HINSTANCE cc_dll;
static char name[DL_NAME_MAX + 1];
static char dest_full[MAX_PATH + 1];

static void show_dest(int whole);
static DWORD t_open;        /* when the transfer started */
static struct {
    DWORD t;
    unsigned long got;
} ring[RING];
static int ring_n, ring_head;
static unsigned long last_got, last_size;
static int last_known;

/* ----------------------------------------------------- bounded numbers */

/* bytes per second for bytes in ms milliseconds, without overflow */
static unsigned long per_sec(unsigned long bytes, unsigned long ms)
{
    unsigned long q;
    if (ms == 0)
        return 0;
    if (ms > 4000000UL)                     /* over an hour: whole seconds */
        return bytes / (ms / 1000UL);
    q = bytes / ms;
    if (q > 4294966UL)
        return 0xFFFFFFFFUL;
    return q * 1000UL + (bytes % ms) * 1000UL / ms;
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

static void fmt_rate(char *out, unsigned long r)
{
    if (r < 1024UL)
        wsprintfA(out, "%lu bytes/s", r);
    else if (r < 10UL * 1024UL * 1024UL)
        wsprintfA(out, "%lu.%lu KB/s", r / 1024UL, (r % 1024UL) * 10UL / 1024UL);
    else
        wsprintfA(out, "%lu KB/s", r / 1024UL);
}

/* a duration: "0.4 s", "12 s", "2 min 5 s", "1 h 20 min"; whole: no tenths */
static void fmt_time(char *out, unsigned long ms, int whole)
{
    unsigned long s = ms / 1000UL;
    if (ms < 100UL && !whole)
        lstrcpyA(out, "less than 0.1 s");
    else if (whole && s < 60UL)
        wsprintfA(out, "%lu s", s ? s : 1UL);
    else if (s < 10UL)
        wsprintfA(out, "%lu.%lu s", s, (ms % 1000UL) / 100UL);
    else if (s < 60UL)
        wsprintfA(out, "%lu s", s);
    else if (s < 3600UL)
        wsprintfA(out, "%lu min %lu s", s / 60UL, s % 60UL);
    else
        wsprintfA(out, "%lu h %lu min", s / 3600UL, s % 3600UL / 60UL);
}

/* "1 421 294 of 30 000 000 bytes (4%)" or "1 387 900 bytes (size not announced)" */
static void fmt_bytes(char *out, unsigned long got, int known, unsigned long size, unsigned long *permille)
{
    char a[20], b[20];
    unsigned long pm = 0;
    grouped(a, got);
    if (!known) {
        wsprintfA(out, "%s bytes (size not announced)", a);
        *permille = 0;
        return;
    }
    if (size == 0 || got >= size)
        pm = BAR_MAX;
    else if (size >= BAR_MAX)
        pm = got / (size / BAR_MAX);
    else
        pm = got * BAR_MAX / size;          /* got < size < 1000 */
    if (pm > BAR_MAX)
        pm = BAR_MAX;
    grouped(b, size);
    wsprintfA(out, "%s of %s bytes (%lu%%)", a, b, pm / 10UL);
    *permille = pm;
}

/* ----------------------------------------------- an in-memory template */

static DWORD tpl[768];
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

/* 260 x 150 dialog units: about 396 x 270 pixels with small fonts, so it
   fits a 640 x 480 screen with the taskbar (checked by "dlwin fits"). */
static LPCDLGTEMPLATEA build(int bar)
{
    WORD *count;
    wp = (WORD *)tpl;
    w32(DS_MODALFRAME | DS_SETFONT | WS_POPUP | WS_CAPTION | WS_SYSMENU);   /* shown when placed */
    w32(0);
    count = wp;
    w16(0);
    w16(0);
    w16(0);
    w16(260);
    w16(150);
    w16(0);
    w16(0);
    wstr("Download");
    w16(8);
    wstr("MS Sans Serif");
    item(SS_LEFT, 7, 7, 40, 8, 0xFFFF, 0x82, 0, "File:");
    item(SS_LEFTNOWORDWRAP | SS_NOPREFIX, 50, 7, 203, 8, IDC_NAME, 0x82, 0, "");
    item(SS_LEFT, 7, 19, 40, 8, 0xFFFF, 0x82, 0, "From:");
    item(ES_READONLY | ES_AUTOHSCROLL | WS_TABSTOP, 50, 19, 203, 9, IDC_URL, 0x81, 0, "");
    item(SS_LEFT, 7, 31, 40, 8, 0xFFFF, 0x82, 0, "Saving to:");
    item(ES_READONLY | ES_AUTOHSCROLL | WS_TABSTOP, 50, 31, 203, 9, IDC_DEST, 0x81, 0, "");
    item(SS_LEFTNOWORDWRAP | SS_NOPREFIX, 7, 61, 246, 8, IDC_BYTES, 0x82, 0, "");
    item(SS_LEFTNOWORDWRAP | SS_NOPREFIX, 7, 72, 246, 8, IDC_RATE, 0x82, 0, "");
    item(SS_LEFT | SS_NOPREFIX, 7, 85, 246, 26, IDC_STATE, 0x82, 0, "");
    item(BS_AUTOCHECKBOX | WS_TABSTOP, 7, 115, 220, 10, IDC_AUTO, 0x80, 0,
         "&Close this window when the download completes");
    item(BS_PUSHBUTTON | WS_TABSTOP, 203, 130, 50, 14, IDC_BUTTON, 0x80, 0, "Cancel");
    if (bar)
        item(WS_BORDER, 7, 45, 246, 10, IDC_BAR, 0, "msctls_progress32", "");
    *count = (WORD)(bar ? 12 : 11);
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

static int autoclose(void)
{
    return win && SendDlgItemMessageA(win, IDC_AUTO, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

/* the checkbox is a preference, kept in [downloads] of the INI file */
static void save_autoclose(void)
{
    int on = autoclose();
    WritePrivateProfileStringA("downloads", "autoclose", on ? "1" : "0", G.ini);
    WritePrivateProfileStringA(NULL, NULL, NULL, G.ini);
    log_line("download window: close when complete %s", on ? "on" : "off");
}

static BOOL CALLBACK dlw_proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    switch (m) {
    case WM_INITDIALOG:
        SendDlgItemMessageA(d, IDC_BAR, PBM_SETRANGE, 0, MAKELPARAM(0, BAR_MAX));
        SendDlgItemMessageA(d, IDC_AUTO, BM_SETCHECK,
                            GetPrivateProfileIntA("downloads", "autoclose", 0, G.ini) ? BST_CHECKED : BST_UNCHECKED, 0);
        return FALSE;               /* the focus stays where it was */
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDC_BUTTON:
            if (running)
                dl_cancel_user();   /* the existing cancellation (dl.c) */
            else
                dlw_destroy();
            return TRUE;
        case IDC_DEST:
            /* focused: the whole path, to scroll, select and copy */
            if (HIWORD(w) == EN_SETFOCUS || HIWORD(w) == EN_KILLFOCUS)
                show_dest(HIWORD(w) == EN_SETFOCUS);
            return TRUE;
        case IDC_AUTO:
            if (HIWORD(w) == BN_CLICKED)
                save_autoclose();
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

/* centred on the browser window, inside the work area (the screen without
   the taskbar): visible at 640 x 480 whatever the browser window's place */
static void place(void)
{
    RECT r, f, a;
    int w, h, x, y;
    GetWindowRect(win, &r);
    w = r.right - r.left;
    h = r.bottom - r.top;
    if (!SystemParametersInfoA(SPI_GETWORKAREA, 0, &a, 0)) {
        a.left = a.top = 0;
        a.right = GetSystemMetrics(SM_CXSCREEN);
        a.bottom = GetSystemMetrics(SM_CYSCREEN);
    }
    if (G.frame && !IsIconic(G.frame) && GetWindowRect(G.frame, &f)) {
        x = f.left + (f.right - f.left - w) / 2;
        y = f.top + (f.bottom - f.top - h) / 2;
    } else {
        x = a.left + (a.right - a.left - w) / 2;
        y = a.top + (a.bottom - a.top - h) / 2;
    }
    if (x + w > a.right)
        x = a.right - w;
    if (y + h > a.bottom)
        y = a.bottom - h;
    if (x < a.left)
        x = a.left;
    if (y < a.top)
        y = a.top;
    SetWindowPos(win, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

/* A path shortened in the middle to fit the field: the root, "...", and as
   many of the last parts as fit ("C:\\...\\folder\\file.bin"); if the file
   name alone does not fit, its end after "...". */
static void compact(HWND field, const char *full, char *out, int cap)
{
    HDC dc;
    HFONT f, old;
    RECT rc;
    SIZE sz;
    int n = lstrlenA(full), root = 0, k, maxw;
    lstrcpynA(out, full, cap);
    if (!field || n + 8 > cap)
        return;
    GetClientRect(field, &rc);
    maxw = rc.right - rc.left - 4;
    dc = GetDC(field);
    f = (HFONT)SendMessageA(field, WM_GETFONT, 0, 0);
    old = f ? (HFONT)SelectObject(dc, f) : 0;
    if (!GetTextExtentPoint32A(dc, full, n, &sz) || sz.cx > maxw) {
        /* the root: "C:\\", or "\\\\server\\share\\" */
        int need = (full[0] == '\\' && full[1] == '\\') ? 4 : 1, seen = 0;
        for (k = 0; k < n && seen < need; k++)
            if (full[k] == '\\' && ++seen == need)
                root = k + 1;
        out[0] = 0;
        for (k = root; k < n; k++) {
            if (full[k] != '\\' || k + 1 >= n)
                continue;
            lstrcpynA(out, full, root + 1);
            lstrcatA(out, "...");
            lstrcatA(out, full + k);
            if (GetTextExtentPoint32A(dc, out, lstrlenA(out), &sz) && sz.cx <= maxw)
                break;
            out[0] = 0;
        }
        if (!out[0]) {
            /* the name alone is too wide: its end */
            for (k = 0; k < n; k++) {
                lstrcpyA(out, "...");
                lstrcatA(out, full + k);
                if (GetTextExtentPoint32A(dc, out, lstrlenA(out), &sz) && sz.cx <= maxw)
                    break;
            }
        }
    }
    if (old)
        SelectObject(dc, old);
    ReleaseDC(field, dc);
}

static void show_dest(int whole)
{
    char t[MAX_PATH + 8];
    if (whole)
        lstrcpynA(t, dest_full, sizeof(t));
    else
        compact(GetDlgItem(win, IDC_DEST), dest_full, t, sizeof(t));
    SetDlgItemTextA(win, IDC_DEST, t);
}

/* A new download: the window is created, or reused if an ended one is shown. */
void dlw_open(const char *file, const char *dest, const char *url)
{
    int created = 0;
    if (!win) {
        int bar = load_bar();
        win = CreateDialogIndirectParamA(G.inst, build(bar), G.frame, (DLGPROC)dlw_proc, 0);
        if (!win && bar)
            win = CreateDialogIndirectParamA(G.inst, build(0), G.frame, (DLGPROC)dlw_proc, 0);
        if (!win) {
            log_line("download window: not created; progress in the status strip only");
            return;
        }
        created = 1;
    }
    running = 1;
    lstrcpynA(name, file, sizeof(name));
    t_open = GetTickCount();
    ring_n = ring_head = 0;
    last_got = last_size = 0;
    last_known = 0;
    SetDlgItemTextA(win, IDC_NAME, file);
    SetDlgItemTextA(win, IDC_URL, url);
    lstrcpynA(dest_full, dest, sizeof(dest_full));
    show_dest(GetFocus() == GetDlgItem(win, IDC_DEST));
    SetDlgItemTextA(win, IDC_RATE, "");
    SetDlgItemTextA(win, IDC_STATE, "");
    SetDlgItemTextA(win, IDC_BUTTON, "Cancel");
    EnableWindow(GetDlgItem(win, IDC_BUTTON), TRUE);
    SendDlgItemMessageA(win, IDC_BAR, PBM_SETPOS, 0, 0);
    if (created) {
        place();
        ShowWindow(win, SW_SHOWNOACTIVATE);
    }
}

/* The numbers and the state, as often as dl.c calls (it throttles to 250 ms). */
void dlw_progress(unsigned long got, int known, unsigned long size, const char *state)
{
    char t[120], r[40], l[40];
    unsigned long pm, now = GetTickCount(), span = 0, rate = 0, elapsed = now - t_open;
    int old;
    HWND bar;
    if (!win)
        return;
    last_got = got;
    last_known = known;
    last_size = size;
    /* the rate over the last few seconds: a sliding window of samples */
    ring[ring_head].t = now;
    ring[ring_head].got = got;
    ring_head = (ring_head + 1) % RING;
    if (ring_n < RING)
        ring_n++;
    old = (ring_head + RING - ring_n) % RING;
    span = now - ring[old].t;
    if (span >= RATE_MIN_MS && got >= ring[old].got)
        rate = per_sec(got - ring[old].got, span);
    fmt_bytes(t, got, known, size, &pm);
    SetDlgItemTextA(win, IDC_BYTES, t);
    bar = GetDlgItem(win, IDC_BAR);
    if (bar) {
        /* no size announced: no bar position to invent */
        ShowWindow(bar, known ? SW_SHOWNA : SW_HIDE);
        if (known)
            SendMessageA(bar, PBM_SETPOS, (WPARAM)pm, 0);
    }
    t[0] = 0;
    if (span >= RATE_MIN_MS) {
        fmt_rate(r, rate);
        wsprintfA(t, "Transfer rate: %s", r);
        if (known && got < size && elapsed >= LEFT_MIN_MS) {
            if (rate == 0) {
                lstrcatA(t, "     Time left: unknown (nothing received lately)");
            } else {
                unsigned long s = (size - got) / rate;
                if (s > 99UL * 3600UL)
                    lstrcpyA(l, "more than 99 h");
                else
                    fmt_time(l, (s < 4000000UL ? s * 1000UL : 4000000000UL), 1);
                wsprintfA(t + lstrlenA(t), "     Time left: about %s", l);
            }
        }
    }
    SetDlgItemTextA(win, IDC_RATE, t);
    SetDlgItemTextA(win, IDC_STATE, state);
    if (known)
        wsprintfA(t, "%lu%% of %s", pm / 10UL, name);
    else
        wsprintfA(t, "%s: %s bytes", name, (grouped(r, got), r));
    SetWindowTextA(win, t);
}

/* The download has ended. The final state stays shown, and the button
   closes the window; a success closes it if the box is checked. */
void dlw_final(int outcome, const char *detail)
{
    static const char *const head[] = {
        "Download complete.", "Download cancelled.", "Download failed.",
        "Download received, but not saved under the chosen name."
    };
    static const char *const title[] = {
        "Download complete", "Download cancelled", "Download failed", "Download not in place"
    };
    char t[SWW_URL_MAX + 400], d[24], r[40];
    unsigned long pm, elapsed = GetTickCount() - t_open;
    if (!win)
        return;
    if (outcome < 0 || outcome > DLW_NOT_IN_PLACE)
        outcome = DLW_FAILED;
    running = 0;
    fmt_bytes(t, last_got, last_known, last_size, &pm);
    fmt_time(d, elapsed, 0);
    fmt_rate(r, per_sec(last_got, elapsed));
    wsprintfA(t + lstrlenA(t), " in %s", d);
    SetDlgItemTextA(win, IDC_BYTES, t);
    wsprintfA(t, "Average transfer rate: %s", r);
    SetDlgItemTextA(win, IDC_RATE, last_got ? t : "");
    wsprintfA(t, "%s%s%s", head[outcome], detail[0] ? " " : "", detail);
    SetDlgItemTextA(win, IDC_STATE, t);
    wsprintfA(t, "%s: %s", title[outcome], name);
    SetWindowTextA(win, t);
    SetDlgItemTextA(win, IDC_BUTTON, "Close");
    EnableWindow(GetDlgItem(win, IDC_BUTTON), TRUE);
    log_line("download window: %s", head[outcome]);
    if (outcome == DLW_COMPLETE && autoclose()) {
        log_line("download window: closed when complete (the box is checked)");
        dlw_destroy();
    }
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

/* the window's title and texts, one line: "" if there is no window */
void dlw_text(char *out, int cap)
{
    static const int ids[] = { IDC_NAME, IDC_URL, IDC_DEST, IDC_BYTES, IDC_RATE, IDC_STATE, IDC_BUTTON };
    int i, n;
    out[0] = 0;
    if (!win)
        return;
    n = GetWindowTextA(win, out, cap - 2);
    out[n++] = '|';
    out[n] = 0;
    for (i = 0; i < 7 && n < cap - 2; i++) {
        n += GetDlgItemTextA(win, ids[i], out + n, cap - n - 1);
        out[n++] = '|';
        out[n] = 0;
    }
    {
        char shown[MAX_PATH + 8];
        GetDlgItemTextA(win, IDC_DEST, shown, sizeof(shown));
        if (!lstrcmpA(shown, dest_full))
            lstrcpynA(out + n, "full=shown|", cap - n);
        else if (n + lstrlenA(dest_full) + 8 < cap)
            wsprintfA(out + n, "full:%s|", dest_full);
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

/* test: the destination field focused (1) or left (0), as by a click or Tab */
void dlw_test_focus_dest(int on)
{
    if (win)
        SetFocus(on ? GetDlgItem(win, IDC_DEST) : GetDlgItem(win, IDC_BUTTON));
}

/* test: the checkbox clicked to the given state */
void dlw_test_autoclose(int on)
{
    if (!win)
        return;
    SendDlgItemMessageA(win, IDC_AUTO, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
    save_autoclose();
}

int dlw_test_running(void)
{
    return win && running;
}

/* test: the window's size and place, and whether it would fit a 640 x 480
   screen with a taskbar (the dialog's size in pixels follows the system
   font, not the screen resolution); the destination's shown length. 0 if
   it fails. */
int dlw_test_layout(void)
{
    RECT r, a;
    int w, h, first, ok = 1;
    if (!win)
        return 0;
    GetWindowRect(win, &r);
    w = r.right - r.left;
    h = r.bottom - r.top;
    if (!SystemParametersInfoA(SPI_GETWORKAREA, 0, &a, 0))
        SetRect(&a, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    first = GetWindowTextLengthA(GetDlgItem(win, IDC_DEST));
    log_line("dlwin layout: %dx%d at %d,%d; work area %d,%d-%d,%d; screen %dx%d; dest %d chars shown of %d",
             w, h, (int)r.left, (int)r.top, (int)a.left, (int)a.top, (int)a.right, (int)a.bottom,
             GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), first, lstrlenA(dest_full));
    if (r.left < a.left || r.top < a.top || r.right > a.right || r.bottom > a.bottom) {
        log_line("dlwin layout: outside the work area");
        ok = 0;
    }
    if (w > 632 || h > 448) {
        log_line("dlwin layout: larger than a 640 x 480 screen with a taskbar allows");
        ok = 0;
    }
    return ok;
}

HWND dlw_window(void)
{
    return win;
}
