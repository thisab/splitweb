/* Splitweb Win32 client: the browser window (D-078).
 *
 * The main window holds a toolbar (Back, Forward, Reload, Stop, the address
 * bar and Go), the viewport (a child window, view.c) and a status strip with
 * a download area. Every document coordinate belongs to the viewport.
 *
 * Two modes. Local fixture mode navigates among local stream fixtures: an
 * INI section maps URLs to stream files, and the window always says that a
 * fixture is shown. Network mode ([network] transport=plaintext, D-086)
 * sends every address to a Splitweb server, which owns the history; the
 * window always says that the channel is not encrypted.
 *
 * Usage: SPLITWEB [-i INI] [-m 2|4|8] [-b BYTES] [-t SCRIPT] [-l] [URL]
 *   -i INI     configuration (default SPLITWEB.INI next to the program)
 *   -m MIB     memory profile (default 8)
 *   -b BYTES   drawing-buffer cap instead of the profile's
 *   -t SCRIPT  test mode: run the script, write SPLITWEB.LOG, exit
 *   -l         write SPLITWEB.LOG
 *   URL        an address to open at start */
#include <string.h>
#include <stdarg.h>
#include "sw_win.h"
#include "pal.h"
#include "uitext.h"
#include "addrsel.h"

sww_app G;

static char section[8192];      /* the [fixtures] section */

/* ------------------------------------------------------------- status */

void sww_status(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(G.status_text, fmt, ap);
    va_end(ap);
    if (G.status && !G.hover)
        SetWindowTextA(G.status, G.status_text);
    log_line("status: %s", G.status_text);
}

/* Start-up detection of display modes outside the intended scope (D-168,
 * D-174): reported, never refused, and still unsupported while the client
 * runs. At start-up a message box outside test mode; after a display change,
 * the status strip (no modal box inside WM_DISPLAYCHANGE). The indicator
 * beside the status strip shows "Unsupported display" for as long as the mode
 * is outside the scope and clears when it returns. Every check is logged.
 * Test mode may pretend another depth or size (display pretend). */
void sww_display_check(int startup)
{
    char msg[UI_DISP_MSG_MAX];
    int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN), bits = G.bpp, prev = G.disp_flags;
    if (G.test && G.disp_pretend) {
        bits = G.disp_pretend_bits;
        w = G.disp_pretend_w;
        h = G.disp_pretend_h;
        log_line("display: test mode pretends %dx%d at %d %s per pixel", w, h, bits, ui_bits_unit(bits));
    }
    G.disp_flags = ui_display_class(bits, w, h);
    sww_indicator();
    if (!G.disp_flags) {
        log_line("display: %dx%d at %d %s per pixel, within the intended display scope", w, h, bits, ui_bits_unit(bits));
        if (prev) {
            log_line("display: back within the intended display scope; the warning is cleared");
            sww_status("The display mode meets Splitweb's requirements again.");
        }
        return;
    }
    ui_display_message(msg, sizeof(msg), G.disp_flags, bits, w, h);
    log_line("display: %dx%d at %d %s per pixel, outside the intended display scope (flags %d)", w, h, bits,
             ui_bits_unit(bits), G.disp_flags);
    log_line("display: %s", msg);
    if (!startup)
        sww_status("%s", msg);
    else if (!G.test)
        MessageBoxA(G.frame, msg, SWW_NAME, MB_OK | MB_ICONWARNING);
}

/* The initial frame inside the desktop's work area (D8.3): the default size
 * where it fits, else the work area (the taskbar on any edge), at Windows'
 * position moved only as far as needed. Resizing and maximizing are
 * unchanged. Test mode calls it with a pretended work area (window fit). */
void sww_fit_frame(const RECT *wa, int initial)
{
    RECT wr;
    long a[4], o[4];
    GetWindowRect(G.frame, &wr);
    a[0] = wa->left;
    a[1] = wa->top;
    a[2] = wa->right;
    a[3] = wa->bottom;
    ui_fit_window(a, wr.left, wr.top, initial ? SWW_FRAME_W : wr.right - wr.left,
                  initial ? SWW_FRAME_H : wr.bottom - wr.top, SWW_MIN_W, SWW_MIN_H, o);
    if (o[0] != wr.left || o[1] != wr.top || o[2] != wr.right - wr.left || o[3] != wr.bottom - wr.top)
        SetWindowPos(G.frame, NULL, (int)o[0], (int)o[1], (int)o[2], (int)o[3], SWP_NOZORDER | SWP_NOACTIVATE);
    log_line("window: frame %ldx%ld at (%ld,%ld) in the work area (%ld,%ld)-(%ld,%ld); Windows chose %ldx%ld at (%ld,%ld)",
             o[2], o[3], o[0], o[1], a[0], a[1], a[2], a[3], (long)(wr.right - wr.left), (long)(wr.bottom - wr.top),
             (long)wr.left, (long)wr.top);
}

void sww_title(void)
{
    char t[UI_TITLE_MAX], name[UI_NAME_MAX + 1];
    const sw_doc *d = G.s ? sw_session_document(G.s) : 0;
    int mode;
    /* the shown document's own title or URL: never the previous page's
       address, whatever the order of the updates of G.url */
    ui_page_name(name, d ? (const char *)d->title : 0, d ? (unsigned)d->title_len : 0,
                 d ? (const char *)d->url : 0, d ? (unsigned)d->url_len : 0, G.url);
    if (G.net)
        mode = d ? UI_NET_PAGE : UI_NET_IDLE;
    else if (G.net_refused)
        mode = UI_REFUSED;
    else
        mode = G.file_name[0] ? UI_FIXTURE_PAGE : UI_FIXTURE_IDLE;
    ui_title(t, mode, name, SWW_NAME, SWW_VERSION);
    SetWindowTextA(G.frame, t);
    sww_indicator();
}

/* The permanent indicator, beside the status strip: the Splitweb transport's,
   not the website's, and an unsupported display mode (D-174); messages and
   link texts never replace it. */
void sww_indicator(void)
{
    char s[UI_IND_MAX], now[UI_IND_MAX];
    const sw_doc *d;
    if (!G.conn)
        return;
    d = G.s ? sw_session_document(G.s) : 0;
    ui_indicator_text(s, sizeof(s), G.net && !G.net_refused, G.disp_flags,
                      d && (d->incomplete || (d->flags & 2)));      /* TRUNCATED or incomplete (D-191 C4) */
    GetWindowTextA(G.conn, now, sizeof(now));
    if (lstrcmpA(now, s)) {
        SetWindowTextA(G.conn, s);
        sww_layout();
        log_line("indicator: %s", s[0] ? s : "(none)");
    }
}

void sww_set_address(const char *url)
{
    /* the address shown follows the document, unless the user is editing */
    if (G.addr_focus && G.addr_dirty)
        return;
    SetWindowTextA(G.addr, url);
    G.addr_dirty = 0;
}

void sww_nav_buttons(void)
{
    if (G.net) {
        /* the server owns the history (10.7): this client cannot know whether
           there is a next entry, and FORWARD without one is ignored. The
           navigation controls are part of every session. */
        int nav = G.net_state == NET_READY;
        EnableWindow(G.back, G.net_state == NET_READY && G.docs > 0);
        EnableWindow(G.fwd, nav && G.docs > 0);
        EnableWindow(G.reload, nav && G.docs > 0);
        EnableWindow(G.stop, nav && (G.loading || (G.s && G.s->in_doc)));
        return;
    }
    /* local fixture mode: no server history (D-078) */
    EnableWindow(G.back, FALSE);
    EnableWindow(G.fwd, FALSE);
    EnableWindow(G.reload, G.file_name[0] != 0);
    EnableWindow(G.stop, G.feeding);
}

/* ------------------------------------------------------------ addresses */

/* The address bar's text as windows-1252 bytes for NAVIGATE (D-078):
 * converted from the ANSI code page, trimmed, and rejected, never truncated
 * or replaced, when it cannot be sent. Returns the length, 0 for an empty
 * address, or -1 with a message in why. */
static int address_bytes(char *out, char *why)
{
    static char text[SWW_EDIT_MAX + 1];
    static WCHAR wide[SWW_EDIT_MAX + 1];
    static char conv[2 * SWW_EDIT_MAX + 1];
    int n, i, a, b;
    const char *p;
    n = GetWindowTextA(G.addr, text, sizeof(text));
    if (n >= SWW_EDIT_MAX - 1) {
        lstrcpyA(why, "The address is too long (the limit is 2048 bytes).");
        return -1;
    }
    p = text;
    if (GetACP() != 1252) {
        BOOL lost = FALSE;
        int k = MultiByteToWideChar(CP_ACP, 0, text, n, wide, SWW_EDIT_MAX);
        if (n && k <= 0) {
            lstrcpyA(why, "The address cannot be read in the system code page.");
            return -1;
        }
        n = WideCharToMultiByte(1252, 0, wide, k, conv, sizeof(conv), NULL, &lost);
        if ((k && n <= 0) || lost) {
            lstrcpyA(why, "The address has characters that windows-1252 cannot represent.");
            return -1;
        }
        p = conv;
    }
    a = 0;
    b = n;
    while (a < b && p[a] == ' ')
        a++;
    while (b > a && p[b - 1] == ' ')
        b--;
    for (i = a; i < b; i++) {
        unsigned char c = (unsigned char)p[i];
        if (c < 0x20 || c == 0x7F) {
            lstrcpyA(why, "The address contains a control character.");
            return -1;
        }
        if (c == 0x81 || c == 0x8D || c == 0x8F || c == 0x90 || c == 0x9D) {
            lstrcpyA(why, "The address contains a byte that windows-1252 does not define.");
            return -1;
        }
    }
    if (b - a > SWW_URL_MAX) {
        wsprintfA(why, "The address is too long: %d bytes (the limit is 2048).", b - a);
        return -1;
    }
    memcpy(out, p + a, (size_t)(b - a));
    out[b - a] = 0;
    return b - a;
}

/* Looks up a fixture: lines "name=URL FILE" of the [fixtures] section. The
 * file is relative to the INI file's directory. */
static int find_fixture(const char *url, char *file)
{
    const char *line = section;
    DWORD n = GetPrivateProfileSectionA("fixtures", section, sizeof(section), G.ini);
    int index = 0;
    if (n == 0)
        return -1;
    while (*line) {
        const char *eq = strchr(line, '='), *v, *sp;
        size_t len = strlen(line);
        index++;
        if (eq) {
            v = eq + 1;
            while (*v == ' ')
                v++;
            sp = strrchr(v, ' ');
            if (sp && (size_t)(sp - v) == strlen(url) && memcmp(v, url, (size_t)(sp - v)) == 0) {
                const char *slash = strrchr(G.ini, '\\');
                size_t dir = slash ? (size_t)(slash - G.ini) + 1 : 0;
                const char *f = sp + 1;
                if (dir + strlen(f) >= MAX_PATH)
                    return -1;
                memcpy(file, G.ini, dir);
                lstrcpyA(file + dir, f);
                return index;
            }
        }
        line += len + 1;
    }
    return -1;
}

/* Whether an address starts with a scheme and "//" (RFC 3986 scheme
 * characters), as in http://, https:// or ftp://. */
static int has_scheme(const char *u)
{
    int i = 0;
    if (!((u[0] >= 'a' && u[0] <= 'z') || (u[0] >= 'A' && u[0] <= 'Z')))
        return 0;
    while ((u[i] >= 'a' && u[i] <= 'z') || (u[i] >= 'A' && u[i] <= 'Z') || (u[i] >= '0' && u[i] <= '9')
           || u[i] == '+' || u[i] == '-' || u[i] == '.')
        i++;
    return u[i] == ':' && u[i + 1] == '/' && u[i + 2] == '/';
}

/* Opens the fixture of an address (D-085). An address with a scheme must
 * match a fixture exactly. One without is looked up as https:// and then
 * http://, the order a server would try; path, query and fragment are kept
 * as typed. In network mode the address will be sent as typed, and the
 * server adds the scheme (PROTOCOL.md §10.2). */
int sww_navigate(const char *url)
{
    static char full[SWW_URL_MAX + 9];
    char file[MAX_PATH];
    const char *found = 0;
    if (G.net_refused) {
        sww_status("No connection: %s. Correct it in Settings, Connection.", G.cfg_error);
        return 0;
    }
    if (G.net) {
        /* sent as typed: the server resolves it (D-085, D-086) */
        net_navigate(url);
        sww_set_address(url);
        return 1;
    }
    if (find_fixture(url, file) >= 0) {
        found = url;
    } else if (!has_scheme(url) && lstrlenA(url) <= SWW_URL_MAX) {
        lstrcpyA(full, "https://");
        lstrcpyA(full + 8, url);
        if (find_fixture(full, file) >= 0 && lstrlenA(full) <= SWW_URL_MAX) {
            found = full;
        } else {
            lstrcpyA(full, "http://");
            lstrcpyA(full + 7, url);
            if (find_fixture(full, file) >= 0 && lstrlenA(full) <= SWW_URL_MAX)
                found = full;
        }
    }
    if (!found) {
        sww_status("No local fixture for %s (local fixture mode).", url);
        return 0;
    }
    url = found;
    lstrcpyA(G.url, url);
    if (!doc_open(file, url))
        return 0;
    sww_set_address(url);
    return 1;
}

/* Help, About (D-018, OWPL 1.0 section 2.2(d)): the version, Splitweb's MIT licence,
 * the notice for the Open Watcom C runtime linked into this program, and those of the
 * image codecs (C2f): the IJG acknowledgement and the zlib notice. Each notice is one
 * string so that it stays readable in the executable itself (tests/check_exe.py). */
static const char about_notice[] =
    "This program contains portions of the Open Watcom C runtime library, linked "
    "unmodified. Those portions are not covered by the MIT License: they remain under "
    "the Sybase Open Watcom Public License version 1.0 (OWPL.TXT), and any terms that "
    "differ from it are offered by the Splitweb author alone. The source code of these "
    "portions is available under that license from "
    "https://github.com/open-watcom/open-watcom-v2/tree/"
    "863c45c6e5a507a5466c38fbbb7cf1171b23c5f8 (bld/clib).\n\n"
    "Open Watcom C/C++32 Run-Time system. Copyright (c) Open Watcom Contributors "
    "2002-2026. Portions Copyright (C) Sybase, Inc. 1988-2002.";

static const char codec_notice[] =
    "This software is based in part on the work of the Independent JPEG Group.\n\n"
#if defined(SW_JPEG_MMX)
    "JPEG backend: libjpeg-turbo 3.2.1 with run-time MMX (scalar fallback).\n\n"
#elif defined(SW_JPEG_TURBO)
    "Scalar JPEG backend: libjpeg-turbo 3.2.1.\n\n"
#endif
    "zlib 1.3.2 (inflate): Copyright (C) 1995-2026 Jean-loup Gailly and Mark Adler, "
    "under the zlib License.";

static void about(void)
{
    static char t[1400];
    wsprintfA(t, "%s %s for Windows 95 and later\nProtocol %u.%u\n\n", SWW_NAME, SWW_VERSION,
              (unsigned)SW_VERSION_MAJOR, (unsigned)SW_VERSION_MINOR);
    lstrcatA(t, "Splitweb's own code: Copyright (c) 2026 Thiago Silva, released under the "
                "MIT License (LICENSE.TXT).\n\n");
    lstrcatA(t, about_notice);
    lstrcatA(t, "\n\n");
    lstrcatA(t, codec_notice);
    MessageBoxA(G.frame, t, "About Splitweb", MB_OK | MB_ICONINFORMATION);
}

static void go(void)
{
    static char url[SWW_URL_MAX + 1];
    char why[128];
    int n = address_bytes(url, why);
    if (n < 0) {
        sww_status("%s", why);
        return;
    }
    if (n == 0)
        return;
    G.addr_dirty = 0;
    if (sww_navigate(url))
        SetFocus(G.view);
}

/* --------------------------------------------------------------- window */

static addrsel addr_sel;    /* when the address bar selects all its text (addrsel.h, D-191 C4) */

static LRESULT CALLBACK addr_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    LRESULT r;
    DWORD a = 0, b = 0;
    switch (m) {
    case WM_LBUTTONDOWN:
        addrsel_down(&addr_sel, GetFocus() == h);
        break;
    case WM_SETFOCUS:
        r = CallWindowProcA(G.addr_proc, h, m, w, l);
        if (addrsel_setfocus(&addr_sel) == ADDRSEL_ALL)
            SendMessageA(h, EM_SETSEL, 0, -1);
        return r;
    case WM_LBUTTONUP:
        r = CallWindowProcA(G.addr_proc, h, m, w, l);
        SendMessageA(h, EM_GETSEL, (WPARAM)&a, (LPARAM)&b);
        if (addrsel_up(&addr_sel, a == b) == ADDRSEL_ALL)
            SendMessageA(h, EM_SETSEL, 0, -1);
        return r;
    case WM_KILLFOCUS:
        addrsel_killfocus(&addr_sel);
        break;
    }
    if (m == WM_KEYDOWN && w == VK_RETURN) {
        go();
        return 0;
    }
    if (m == WM_KEYDOWN && w == VK_ESCAPE) {
        G.addr_dirty = 0;
        SetWindowTextA(G.addr, G.url);
        SetFocus(G.view);
        return 0;
    }
    if (m == WM_CHAR && (w == '\r' || w == '\n' || w == 27))
        return 0;
    return CallWindowProcA(G.addr_proc, h, m, w, l);
}

static HWND control(const char *cls, const char *text, DWORD style, int id)
{
    HWND h = CreateWindowExA(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10,
                             G.frame, (HMENU)id, G.inst, NULL);
    if (h)
        SendMessageA(h, WM_SETFONT, (WPARAM)G.ui_font, 0);
    return h;
}

static int text_width(const char *s)
{
    HDC dc = GetDC(G.frame);
    HGDIOBJ old = SelectObject(dc, G.ui_font);
    SIZE sz;
    GetTextExtentPoint32A(dc, s, lstrlenA(s), &sz);
    SelectObject(dc, old);
    ReleaseDC(G.frame, dc);
    return sz.cx;
}

void sww_layout(void)
{
    RECT rc;
    int x = 4, y = 3, h, wgo, cw, ch, i;
    HWND btn[4];
    static const char *const lbl[4] = { "Back", "Forward", "Reload", "Stop" };
    GetClientRect(G.frame, &rc);
    cw = rc.right;
    ch = rc.bottom;
    h = G.bar_h - 6;
    btn[0] = G.back;
    btn[1] = G.fwd;
    btn[2] = G.reload;
    btn[3] = G.stop;
    for (i = 0; i < 4; i++) {
        int w = text_width(lbl[i]) + 16;
        MoveWindow(btn[i], x, y, w, h, TRUE);
        x += w + 2;
    }
    wgo = text_width("Go") + 20;
    MoveWindow(G.addr, x + 4, y, cw - x - wgo - 12 > 40 ? cw - x - wgo - 12 : 40, h, TRUE);
    MoveWindow(G.go, cw - wgo - 4, y, wgo, h, TRUE);
    MoveWindow(G.view, 0, G.bar_h, cw, ch - G.bar_h - G.status_h > 1 ? ch - G.bar_h - G.status_h : 1,
               TRUE);
    {
        char ind[64];
        int iw = 0;
        if (G.conn)
            GetWindowTextA(G.conn, ind, sizeof(ind));
        else
            ind[0] = 0;
        if (ind[0])
            iw = text_width(ind) + 12;
        if (iw > cw / 2)
            iw = cw / 2;
        MoveWindow(G.status, 4, ch - G.status_h + 2, cw - 8 - (iw ? iw + 4 : 0), G.status_h - 4, TRUE);
        if (G.conn) {
            MoveWindow(G.conn, cw - 4 - iw, ch - G.status_h + 1, iw, G.status_h - 2, TRUE);
            ShowWindow(G.conn, iw ? SW_SHOWNA : SW_HIDE);
        }
    }
}

static LRESULT CALLBACK frame_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m >= WM_APP_SOCKET0 && m < WM_APP_NET_END) {
        /* in every mode: a retirement marker must come back even after a switch
           to local fixture mode (D-171); nothing else is accepted without an attempt */
        net_event(m, w, l);
        return 0;
    }
    switch (m) {
    case WM_CREATE:
        G.frame = h;
        G.back = control("BUTTON", "Back", BS_PUSHBUTTON, ID_BACK);
        G.fwd = control("BUTTON", "Forward", BS_PUSHBUTTON, ID_FWD);
        G.reload = control("BUTTON", "Reload", BS_PUSHBUTTON, ID_RELOAD);
        G.stop = control("BUTTON", "Stop", BS_PUSHBUTTON, ID_STOP);
        G.addr = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 10, 10,
                                 h, (HMENU)ID_ADDR, G.inst, NULL);
        SendMessageA(G.addr, WM_SETFONT, (WPARAM)G.ui_font, 0);
        SendMessageA(G.addr, EM_LIMITTEXT, SWW_EDIT_MAX - 1, 0);
        G.addr_proc = (WNDPROC)SetWindowLongA(G.addr, GWL_WNDPROC, (LONG)addr_proc);
        G.go = control("BUTTON", "Go", BS_PUSHBUTTON, ID_GO);
        G.view = CreateWindowExA(WS_EX_CLIENTEDGE, "SwView", "",
                                 WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | WS_CLIPSIBLINGS,
                                 0, 0, 10, 10, h, NULL, G.inst, NULL);
        G.status = control("STATIC", "", SS_LEFTNOWORDWRAP | SS_NOPREFIX, ID_STATUS);
        G.conn = CreateWindowExA(WS_EX_STATICEDGE, "STATIC", "", WS_CHILD | SS_CENTER | SS_NOPREFIX,
                                 0, 0, 10, 10, h, (HMENU)ID_CONN, G.inst, NULL);
        if (G.conn)
            SendMessageA(G.conn, WM_SETFONT, (WPARAM)G.ui_font, 0);
        if (!G.back || !G.addr || !G.view || !G.status || !G.conn)
            return -1;
        return 0;
    case WM_SIZE:
        sww_layout();
        return 0;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)l)->ptMinTrackSize.x = SWW_MIN_W;
        ((MINMAXINFO *)l)->ptMinTrackSize.y = SWW_MIN_H;
        return 0;
    case WM_SETFOCUS:
        SetFocus(G.view);
        return 0;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case ID_ADDR:
            if (HIWORD(w) == EN_SETFOCUS)
                G.addr_focus = 1;
            else if (HIWORD(w) == EN_KILLFOCUS)
                G.addr_focus = 0;
            else if (HIWORD(w) == EN_CHANGE && G.addr_focus)
                G.addr_dirty = 1;
            return 0;
        case ID_GO:
            go();
            return 0;
        case ID_RELOAD:
            if (G.net) {
                net_reload();
                SetFocus(G.view);
                return 0;
            }
            if (G.file_name[0])
                doc_open(G.file_name, G.url);
            SetFocus(G.view);
            return 0;
        case ID_STOP:
            if (G.net)
                net_stop();
            else
                doc_stop();
            SetFocus(G.view);
            return 0;
        case ID_BACK:
            if (G.net) {
                net_back();
                SetFocus(G.view);
                return 0;
            }
            sww_status("Back and Forward need the server (local fixture mode).");
            return 0;
        case ID_FWD:
            if (G.net) {
                net_forward();
                SetFocus(G.view);
                return 0;
            }
            sww_status("Back and Forward need the server (local fixture mode).");
            return 0;
        case ID_NEXTDOC:
            doc_next();
            return 0;
        case ID_SETTINGS:
            settings_open();
            SetFocus(G.view);
            return 0;
        case ID_ABOUT:
            about();
            SetFocus(G.view);
            return 0;
        case ID_FOCUS:
            SetFocus(G.addr);
            SendMessageA(G.addr, EM_SETSEL, 0, -1);
            return 0;
        }
        break;
    case WM_APP_FEED:
        doc_feed(0);
        return 0;
    case WM_APP_SCRIPT:
        script_step();
        return 0;
    case WM_APP_DLOFFER:
        dl_choose();
        return 0;
    case WM_APP_REPORTS:
        doc_reports_flush();    /* what does not fit waits for FD_WRITE */
        return 0;
    case WM_APP_IA:
        ia_app(w);
        return 0;
    case WM_TIMER:
        if (w == TIMER_NET) {
            net_tick();
        } else if (w == TIMER_INPUT) {
            KillTimer(h, TIMER_INPUT);
            perf_rx_source(PERF_RX_TIMER);
            doc_net_input();
        } else if (w == TIMER_DIALOG) {
            test_dialog_timer();
        } else if (w == TIMER_WAIT || w == TIMER_PROBE) {
            script_timer((UINT)w);
        } else if (w == TIMER_WATCHDOG) {
            KillTimer(h, TIMER_WATCHDOG);
            log_line("FAIL: watchdog: the script did not finish in time");
            G.errors++;
            DestroyWindow(h);
        }
        return 0;
    case WM_QUERYNEWPALETTE:
        /* activated: the identity palette in the foreground, verified, and
           the viewport repainted with the table it allows (D-108) */
        G.pal_query_msgs++;
        if (!pal_active())
            break;
        pal_realize(G.view ? G.view : h, 1);
        if (G.view)
            InvalidateRect(G.view, NULL, FALSE);
        return TRUE;
    case WM_PALETTECHANGED:
        /* another window changed the system palette: realize in the
           background with a palette of the system colours (D-110) */
        G.pal_changed_msgs++;
        if ((HWND)w == h || (HWND)w == G.view)
            G.pal_changed_own++;
        if (!pal_active() || (HWND)w == h || (HWND)w == G.view)
            break;
        {
            /* the system-colour palette (D-110); a repaint only if the
               drawing palette changed (same system colours: nothing to do) */
            unsigned long s0 = pal_serial();
            pal_realize(G.view ? G.view : h, 0);
            if (G.view && pal_serial() != s0)
                InvalidateRect(G.view, NULL, FALSE);
        }
        return 0;
    case WM_DISPLAYCHANGE:
        /* the band, palette and mask format follow the display; the session
           is renegotiated if its mask features no longer fit (6.5, D-117) */
        draw_display_changed("WM_DISPLAYCHANGE");
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

/* ------------------------------------------------------------ start-up */

static char *next_arg(char **p)
{
    char *s = *p, *a;
    while (*s == ' ' || *s == '\t')
        s++;
    if (!*s)
        return 0;
    a = s;
    if (*s == '"') {
        a = ++s;
        while (*s && *s != '"')
            s++;
    } else {
        while (*s && *s != ' ' && *s != '\t')
            s++;
    }
    if (*s)
        *s++ = 0;
    *p = s;
    return a;
}

static void full_path(const char *name, char *out)
{
    char *part;
    if (!GetFullPathNameA(name, MAX_PATH, out, &part))
        lstrcpyA(out, name);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASSA wc;
    MSG msg;
    ACCEL acc[7];
    HMENU menu, sub;
    char *p = cmd, *a, *start_url = 0;
    int log = 0, mib = 0, code;
    MEMORYSTATUS ms;
    unsigned long cap = 0;
    (void)prev;
    memset(&G, 0, sizeof(G));
    G.inst = inst;
    while ((a = next_arg(&p)) != 0) {
        if (a[0] == '-' && a[1] && !a[2]) {
            char *v = (a[1] == 'l') ? 0 : next_arg(&p);
            if (a[1] != 'l' && !v)
                return 2;
            switch (a[1]) {
            case 'i': full_path(v, G.ini); break;
            case 'm': mib = v[0] - '0'; break;
            case 'b': cap = 0; while (*v >= '0' && *v <= '9') cap = cap * 10 + (unsigned long)(*v++ - '0'); break;
            case 't': full_path(v, G.script); G.test = 1; log = 1; break;
            case 'l': log = 1; break;
            default: return 2;
            }
        } else {
            start_url = a;
        }
    }
    /* the profile from the physical memory, unless -m names one (IMAGES.md 4.5) */
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatus(&ms);
    G.phys = ms.dwTotalPhys;
    G.prof_auto = !mib;
    G.prof = caps_profile_for((unsigned)mib, (sw_u32)G.phys);
    if (!G.prof)
        return 2;
    G.draw_cap = cap ? cap : G.prof->draw_cap;
    if (!G.ini[0]) {
        char *slash;
        GetModuleFileNameA(inst, G.ini, MAX_PATH);
        slash = strrchr(G.ini, '\\');
        lstrcpyA(slash ? slash + 1 : G.ini, "SPLITWEB.INI");
    }
    if (log)
        log_open();
    perf_start(log);
    log_line("%s %s, profile %u MiB (%s; physical memory %lu KiB), drawing-buffer cap %lu bytes", SWW_NAME,
             SWW_VERSION, G.prof->mib, G.prof_auto ? "from the physical memory" : "-m", G.phys / 1024UL,
             G.draw_cap);

    G.heap = HeapCreate(0, 64UL * 1024, 0);
    if (!G.heap)
        return 3;
    G.alloc.alloc = mem_alloc;
    G.alloc.free = mem_free;
    G.alloc.user = &G;

    G.ui_font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    if (!G.ui_font)
        G.ui_font = (HFONT)GetStockObject(ANSI_VAR_FONT);
    {
        HDC dc = GetDC(NULL);
        TEXTMETRICA tm;
        HGDIOBJ old = SelectObject(dc, G.ui_font);
        GetTextMetricsA(dc, &tm);
        SelectObject(dc, old);
        ReleaseDC(NULL, dc);
        G.ui_h = tm.tmHeight;
        G.bar_h = G.ui_h + 14;
        G.status_h = G.ui_h + 8;
    }

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = frame_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = "SwFrame";
    if (!RegisterClassA(&wc))
        return 3;
    wc.lpfnWndProc = view_proc;
    wc.hbrBackground = NULL;           /* the viewport erases nothing */
    wc.hIcon = NULL;
    wc.style = CS_DBLCLKS;
    wc.lpszClassName = "SwView";
    if (!RegisterClassA(&wc))
        return 3;

    if (!doc_init() || !draw_init())
        return 3;
    memadv_open(&G.memadv);
    net_init();

    /* Settings, Connection: the Splitweb server endpoint (D-089); Help, About (D-018) */
    menu = CreateMenu();
    sub = CreatePopupMenu();
    if (menu && sub) {
        AppendMenuA(sub, MF_STRING, ID_SETTINGS, "&Connection...");
        AppendMenuA(menu, MF_POPUP, (UINT)sub, "&Settings");
        sub = CreatePopupMenu();
        if (sub) {
            AppendMenuA(sub, MF_STRING, ID_ABOUT, "&About Splitweb...");
            AppendMenuA(menu, MF_POPUP, (UINT)sub, "&Help");
        }
    }
    if (!CreateWindowExA(G.test ? WS_EX_TOPMOST : 0, "SwFrame", SWW_NAME,
                         WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                         SWW_FRAME_W, SWW_FRAME_H, NULL, menu, inst, NULL))
        return 3;
    {
        RECT wa;
        if (!SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0))
            SetRect(&wa, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
        sww_fit_frame(&wa, 1);
    }

    acc[0].fVirt = FVIRTKEY; acc[0].key = VK_F5; acc[0].cmd = ID_RELOAD;
    acc[1].fVirt = FVIRTKEY; acc[1].key = VK_ESCAPE; acc[1].cmd = ID_STOP;
    acc[2].fVirt = FVIRTKEY | FALT; acc[2].key = VK_LEFT; acc[2].cmd = ID_BACK;
    acc[3].fVirt = FVIRTKEY | FALT; acc[3].key = VK_RIGHT; acc[3].cmd = ID_FWD;
    acc[4].fVirt = FVIRTKEY | FALT; acc[4].key = 'D'; acc[4].cmd = ID_FOCUS;
    acc[5].fVirt = FVIRTKEY; acc[5].key = VK_F6; acc[5].cmd = ID_FOCUS;
    acc[6].fVirt = FVIRTKEY; acc[6].key = VK_F8; acc[6].cmd = ID_NEXTDOC;
    G.acc = CreateAcceleratorTableA(acc, 7);

    sww_title();
    sww_nav_buttons();
    if (G.net)
        sww_status("Network mode: Splitweb server %s:%u, %s.", G.server, (unsigned)G.port, G.tr->name);
    else if (G.net_refused)
        sww_status("No connection: %s. Correct it in Settings, Connection.", G.cfg_error);
    else
        sww_status("Local fixture mode: enter an address listed in the fixtures of the INI file "
                   "(Settings, Connection: to use a Splitweb server).");
    ShowWindow(G.frame, G.test ? SW_SHOWNORMAL : show);
    UpdateWindow(G.frame);
    SetFocus(G.view);
    sww_display_check(1);

    if (G.test) {
        int started = script_start(G.script);
        if (started <= 0) {
            if (!started)
                log_line("error: cannot read the script");
            G.errors++;
            DestroyWindow(G.frame);
        }
    } else if (start_url || (G.net && G.home[0])) {
        SetWindowTextA(G.addr, start_url ? start_url : G.home);
        go();
    }

    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        LONGLONG pt = perf_msg_begin();
        /* the download window's keyboard; Esc belongs to the address bar
           while it has the focus */
        if (!dlw_message(&msg)
            && !(G.acc && !(msg.hwnd == G.addr && msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE)
                 && TranslateAcceleratorA(G.frame, G.acc, &msg))) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        perf_msg_end(pt, msg.message);
    }
    perf_report("exit");

    net_shutdown();
    dl_shutdown();
    doc_release();
    doc_mem_log_stats("exit");
    memadv_close(&G.memadv);
    test_release();
    view_cursor_release();
    draw_free();
    if (G.acc)
        DestroyAcceleratorTable(G.acc);
    log_line("exit: heap live %lu bytes in this program's heap, GDI objects live %ld (peak %ld, created %ld)",
             G.heap_live, G.gdi_live, G.gdi_peak, G.gdi_created);
    if (G.gdi_live != 0 || G.heap_live != 0) {
        log_line("error: resources still live at exit");
        G.errors++;
    }
    code = G.errors ? 1 : 0;
    log_line("RESULT: %s (%d errors, %d checks skipped)", code ? "FAILED" : "ok", G.errors, G.skipped);
    log_close();
    HeapDestroy(G.heap);
    return code;
}
