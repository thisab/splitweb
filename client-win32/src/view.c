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

/* Rows [*lo, *hi) of the viewport extended by [a, b), clipped. */
static void span_add(sw_i32 a, sw_i32 b, sw_i32 *lo, sw_i32 *hi)
{
    if (a < 0)
        a = 0;
    if (b > G.vh)
        b = G.vh;
    if (a >= b)
        return;
    if (a < *lo)
        *lo = a;
    if (b > *hi)
        *hi = b;
}

static void invalidate_rows(sw_i32 lo, sw_i32 hi)
{
    RECT r;
    if (lo >= hi)
        return;
    r.left = 0;
    r.top = (int)lo;
    r.right = G.vw;
    r.bottom = (int)hi;
    InvalidateRect(G.view, &r, FALSE);
}

/* Moves what the window shows by dx, dy pixels (ScrollWindowEx, D-083) and
 * invalidates what the copy cannot make right: the strip uncovered, and
 * every record whose layer does not move with the document (FIXED, or
 * STICKY while it sticks), where its displaced copy landed and where it
 * now belongs. old_sy is the scroll position the window was painted at. */
static void move_window(int dx, int dy, sw_i32 old_sy)
{
    const sw_doc *d = G.s ? sw_session_document(G.s) : 0;
    sw_i32 lo1 = G.vh, hi1 = 0, lo2 = G.vh, hi2 = 0, top, bottom;
    const sw_rec *rec;
    sw_iter it;
    G.scroll_copies++;
    if (d && dy) {
        for (rec = sw_doc_first(d, &it); rec; rec = sw_doc_next(&it)) {
            sw_i32 oo, on;
            if (rec->layer == 0)
                continue; /* the root layer moves with the document */
            oo = sw_layer_offset(d, rec->layer, old_sy);
            on = sw_layer_offset(d, rec->layer, G.sy);
            if (sw_sat_sub(on, oo) == dy || !draw_rec_rows(rec, &top, &bottom))
                continue;
            /* the copy of the old pixels, and the record's new place */
            span_add(sw_sat_add(sw_sat_add(top, oo), dy), sw_sat_add(sw_sat_add(bottom, oo), dy), &lo1, &hi1);
            span_add(sw_sat_add(top, on), sw_sat_add(bottom, on), &lo2, &hi2);
        }
    }
    ScrollWindowEx(G.view, dx, dy, NULL, NULL, NULL, NULL, SW_INVALIDATE);
    if (G.shadow_dc)
        test_mirror_scroll(dx, dy);
    invalidate_rows(lo1, hi1);
    invalidate_rows(lo2, hi2);
}

/* Paints what is pending at the position it was invalidated for: a copy by
 * ScrollWindowEx does not move the update region. */
static void settle(sw_i32 old_sx, sw_i32 old_sy)
{
    sw_i32 nx = G.sx, ny = G.sy;
    if (!GetUpdateRect(G.view, NULL, FALSE))
        return;
    G.sx = old_sx;
    G.sy = old_sy;
    UpdateWindow(G.view);
    G.sx = nx;
    G.sy = ny;
}

static void moved(sw_i32 old_sx, sw_i32 old_sy)
{
    sw_i32 dx = sw_sat_sub(old_sx, G.sx), dy = sw_sat_sub(old_sy, G.sy);
    if (G.scroll_full || dx <= -G.vw || dx >= G.vw || dy <= -G.vh || dy >= G.vh) {
        G.scroll_full_paints++;
        InvalidateRect(G.view, NULL, FALSE);
        return;
    }
    settle(old_sx, old_sy);
    move_window((int)dx, (int)dy, old_sy);
}

void view_scroll_to(sw_i32 y, int update)
{
    if (y > max_y())
        y = max_y();
    if (y < 0)
        y = 0;
    if (y != G.sy) {
        sw_i32 old = G.sy;
        G.sy = y;
        bars();
        moved(G.sx, old);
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
        sw_i32 old = G.sx;
        G.sx = x;
        bars();
        moved(old, G.sy);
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
    if (G.net) {
        /* the server follows the link (CLICK, 10.3): its href is shown only */
        log_line("click %d,%d: layer %lu, point %ld,%ld fx, href \"%s\"", c, r,
                 (unsigned long)hit.layer_id, (long)hit.x, (long)hit.y, href);
        if (G.net_state == NET_READY) {
            net_click(&hit, d->revision);
            sww_status("Following %s ...", href[0] ? href : "the link");
        }
        return;
    }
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

/* The update region rectangle by rectangle: after a scroll by copy it is
 * often a strip at one edge and a fixed header at the other, whose bounding
 * box (rcPaint) would be the whole viewport. More than PAINT_RECTS
 * rectangles: the bounding box. */
#define PAINT_RECTS 8
static void paint(HWND h)
{
    PAINTSTRUCT ps;
    struct {
        RGNDATAHEADER rdh;
        RECT r[PAINT_RECTS];
    } rd;
    DWORD n = 0;
    if (GetUpdateRgn(h, G.rgn, FALSE) == COMPLEXREGION)
        n = GetRegionData(G.rgn, sizeof(rd), (RGNDATA *)&rd);
    BeginPaint(h, &ps);
    G.paints++;
    G.drawn_records = G.culled_records = G.text_pieces = G.bands = 0;
    if (n && rd.rdh.iType == RDH_RECTANGLES && rd.rdh.nCount > 1 && rd.rdh.nCount <= PAINT_RECTS) {
        DWORD i;
        for (i = 0; i < rd.rdh.nCount; i++) {
            RECT a;
            /* within what BeginPaint allows */
            if (IntersectRect(&a, &rd.r[i], &ps.rcPaint))
                draw_paint(ps.hdc, &a);
        }
    } else if (ps.rcPaint.right > ps.rcPaint.left && ps.rcPaint.bottom > ps.rcPaint.top) {
        draw_paint(ps.hdc, &ps.rcPaint);
    }
    EndPaint(h, &ps);
}

LRESULT CALLBACK view_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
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
        if (G.net)
            net_resized();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paint(h);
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
        if (G.test)
            test_input_seen();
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
