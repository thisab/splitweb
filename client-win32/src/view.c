/* Splitweb Win32 client: the viewport window.
 *
 * Every document coordinate is relative to this window's client area
 * (D-078): its size is the VIEWPORT, its scroll position is the protocol's
 * sy (whole pixels, §2.3), and a horizontal pan sx shifts the whole drawing,
 * layers included, when the viewport is narrower than the document (D-079).
 * Hit testing adds sx to the pointer column; layer mapping is the library's.
 *
 * Phase A repaints the whole viewport on every scroll: the correctness
 * baseline that ScrollWindowEx will be checked against. */
#include <string.h>
#include "sw_win.h"

#ifndef WM_MOUSEWHEEL
#define WM_MOUSEWHEEL 0x020A
#endif

#define LINE 40

static sw_u32 shown_revision;
static int shown_valid;
static int press_c = -1, press_r = -1;

static sw_i32 max_y(void)
{
    return G.doc_h > G.vh ? G.doc_h - G.vh : 0;
}

static sw_i32 max_x(void)
{
    return G.doc_w > G.vw ? G.doc_w - G.vw : 0;
}

/* Scrollbars count in units of scale pixels, so that positions stay within
 * 16 bits whatever the document height (Windows 9x scrollbars). */
static void bars(void)
{
    SCROLLINFO si;
    G.vscale = 1 + (int)(G.doc_h / 30000L);
    G.hscale = 1 + (int)(G.doc_w / 30000L);
    memset(&si, 0, sizeof(si));
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL;
    si.nMin = 0;
    si.nMax = G.doc_h > 0 ? (int)((G.doc_h - 1) / G.vscale) : 0;
    si.nPage = (UINT)(G.vh / G.vscale);
    si.nPos = (int)(G.sy / G.vscale);
    SetScrollInfo(G.view, SB_VERT, &si, TRUE);
    si.nMax = G.doc_w > 0 ? (int)((G.doc_w - 1) / G.hscale) : 0;
    si.nPage = (UINT)(G.vw / G.hscale);
    si.nPos = (int)(G.sx / G.hscale);
    SetScrollInfo(G.view, SB_HORZ, &si, TRUE);
}

void view_document_changed(void)
{
    const sw_doc *d = G.s ? sw_session_document(G.s) : 0;
    if (!d) {
        G.doc_w = G.doc_h = 0;
        shown_valid = 0;
    } else {
        G.doc_w = sw_fx_round(d->width);
        G.doc_h = sw_fx_round(d->height);
        if (G.doc_w < 0)
            G.doc_w = 0;
        if (G.doc_h < 0)
            G.doc_h = 0;
        if (!shown_valid || d->revision != shown_revision) {
            G.sx = G.sy = 0;
            shown_revision = d->revision;
            shown_valid = 1;
        }
    }
    if (G.sy > max_y())
        G.sy = max_y();
    if (G.sx > max_x())
        G.sx = max_x();
    G.hover = 0;
    if (G.view) {
        bars();
        InvalidateRect(G.view, NULL, FALSE);
    }
}

void view_scroll_to(sw_i32 y, int update)
{
    if (y > max_y())
        y = max_y();
    if (y < 0)
        y = 0;
    if (y != G.sy) {
        G.sy = y;
        bars();
        InvalidateRect(G.view, NULL, FALSE);
    }
    if (update)
        UpdateWindow(G.view);
}

void view_pan_to(sw_i32 x, int update)
{
    if (x > max_x())
        x = max_x();
    if (x < 0)
        x = 0;
    if (x != G.sx) {
        G.sx = x;
        bars();
        InvalidateRect(G.view, NULL, FALSE);
    }
    if (update)
        UpdateWindow(G.view);
}

int view_hit(int c, int r, sw_hit *hit)
{
    const sw_doc *d = G.s ? sw_session_document(G.s) : 0;
    if (!d || c < 0 || r < 0 || c >= G.vw || r >= G.vh)
        return 0;
    return sw_hit_test(d, G.sy, sw_sat_add((sw_i32)c, G.sx), (sw_i32)r, hit);
}

static void href_text(const sw_hit *hit, char *out, int cap)
{
    const sw_rec_region *g = (const sw_rec_region *)sw_rec_body(hit->region);
    int n = g->href_len < cap - 1 ? g->href_len : cap - 1;
    memcpy(out, sw_rec_bytes(hit->region), (size_t)n);
    out[n] = 0;
}

void view_click(int c, int r)
{
    static char href[SWW_URL_MAX + 1];
    sw_hit hit;
    sw_u8 b[64];
    sw_writer w;
    const sw_doc *d = G.s ? sw_session_document(G.s) : 0;
    if (!view_hit(c, r, &hit)) {
        log_line("click %d,%d: no region", c, r);
        return;
    }
    href_text(&hit, href, sizeof(href));
    sw_w_init(&w, b, sizeof(b), 65536UL);
    sw_enc_click(&w, d->revision, &hit);
    log_line("click %d,%d: layer %lu, point %ld,%ld fx, href \"%s\"; CLICK %lu bytes (not sent, local fixture)",
             c, r, (unsigned long)hit.layer_id, (long)hit.x, (long)hit.y, href,
             (unsigned long)w.len);
    if (href[0])
        sww_navigate(href);
}

static void hover(int c, int r)
{
    sw_hit hit;
    if (view_hit(c, r, &hit)) {
        char t[300];
        lstrcpyA(t, "Link: ");
        href_text(&hit, t + 6, (int)sizeof(t) - 6);
        SetWindowTextA(G.status, t);
        G.hover = 1;
    } else if (G.hover) {
        G.hover = 0;
        SetWindowTextA(G.status, G.status_text);
    }
}

static sw_i32 bar_pos(int bar, int code, sw_i32 now, sw_i32 page, int scale)
{
    SCROLLINFO si;
    switch (code) {
    case SB_LINEUP: return now - LINE;
    case SB_LINEDOWN: return now + LINE;
    case SB_PAGEUP: return now - page;
    case SB_PAGEDOWN: return now + page;
    case SB_TOP: return 0;
    case SB_BOTTOM: return 0x7FFFFFFFL;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION:
        memset(&si, 0, sizeof(si));
        si.cbSize = sizeof(si);
        si.fMask = SIF_TRACKPOS;
        GetScrollInfo(G.view, bar, &si);
        return (sw_i32)si.nTrackPos * scale;
    }
    return now;
}

LRESULT CALLBACK view_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    PAINTSTRUCT ps;
    switch (m) {
    case WM_CREATE:
        G.view = h;
        return 0;
    case WM_SIZE:
        G.vw = LOWORD(l);
        G.vh = HIWORD(l);
        if (G.sy > max_y())
            G.sy = max_y();
        if (G.sx > max_x())
            G.sx = max_x();
        bars();
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        BeginPaint(h, &ps);
        G.paints++;
        if (ps.rcPaint.right > ps.rcPaint.left && ps.rcPaint.bottom > ps.rcPaint.top)
            draw_paint(ps.hdc, &ps.rcPaint);
        EndPaint(h, &ps);
        return 0;
    case WM_VSCROLL:
        view_scroll_to(bar_pos(SB_VERT, LOWORD(w), G.sy, G.vh > LINE ? G.vh - LINE : 1, G.vscale), 0);
        return 0;
    case WM_HSCROLL:
        view_pan_to(bar_pos(SB_HORZ, LOWORD(w), G.sx, G.vw > LINE ? G.vw - LINE : 1, G.hscale), 0);
        return 0;
    case WM_MOUSEWHEEL:
        view_scroll_to(G.sy - (sw_i32)(short)HIWORD(w) * LINE / 40, 0);
        return 0;
    case WM_KEYDOWN:
        switch (w) {
        case VK_UP: view_scroll_to(G.sy - LINE, 0); return 0;
        case VK_DOWN: view_scroll_to(G.sy + LINE, 0); return 0;
        case VK_PRIOR: view_scroll_to(G.sy - (G.vh - LINE), 0); return 0;
        case VK_NEXT:
        case VK_SPACE: view_scroll_to(G.sy + (G.vh - LINE), 0); return 0;
        case VK_HOME: view_scroll_to(0, 0); return 0;
        case VK_END: view_scroll_to(0x7FFFFFFFL, 0); return 0;
        case VK_LEFT: view_pan_to(G.sx - LINE, 0); return 0;
        case VK_RIGHT: view_pan_to(G.sx + LINE, 0); return 0;
        }
        break;
    case WM_MOUSEMOVE:
        hover((short)LOWORD(l), (short)HIWORD(l));
        return 0;
    case WM_LBUTTONDOWN:
        SetFocus(h);
        press_c = (short)LOWORD(l);
        press_r = (short)HIWORD(l);
        return 0;
    case WM_LBUTTONUP: {
        int c = (short)LOWORD(l), r = (short)HIWORD(l);
        /* a click: released near where it was pressed */
        if (press_c >= 0 && c - press_c < 4 && press_c - c < 4 && r - press_r < 4 && press_r - r < 4)
            view_click(c, r);
        press_c = press_r = -1;
        return 0;
    }
    }
    return DefWindowProcA(h, m, w, l);
}
