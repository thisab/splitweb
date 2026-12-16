/* Splitweb Win32 client: the viewport window.
 *
 * Every document coordinate is relative to this window's client area
 * (D-078): its size is the VIEWPORT, its scroll position is the protocol's
 * sy (whole pixels, §2.3), and a horizontal pan sx shifts the whole drawing,
 * layers included, when the viewport is narrower than the document (D-079).
 * Hit testing adds sx to the pointer column; layer mapping is the library's.
 *
 * A scroll moves what the window shows by ScrollWindowEx (D-083) and repaints only what the copy
 * cannot make right: the strip uncovered, and the rows of records whose layer does not move with
 * the document (scrspan.c plans them as a few disjoint spans, so a fixed header and a fixed
 * banner do not repaint the rows between them). A jump of a whole viewport or more, and
 * scrollmode full, repaint everything. */
#include <string.h>
#include "sw_win.h"
#include "pal.h"
#include "ia.h"
#include "scrspan.h"

#ifndef WM_MOUSEWHEEL
#define WM_MOUSEWHEEL 0x020A
#endif

#define LINE 40

static sw_u32 shown_revision;
static int shown_valid;
static int same_page;           /* a SAME_PAGE document is received: no jump to the top */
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

/* The link cursor (D-095). Windows 98 and later have a system hand (IDC_HAND,
 * resource 32649); Windows 95 does not, and LoadCursor then returns NULL. The
 * fallback is this program's own 32x32 monochrome hand, made with CreateCursor
 * (Windows 95). Hotspot: the fingertip (5, 0). The masks are not const: the
 * compiler would put them in the code segment.
 * .....##..........
 * ....#oo#.........
 * ....#oo#.........
 * ....#oo#.........
 * ....#oo#.........
 * ....#oo###.......
 * ....#oo#oo##.....
 * ....#oo#oo#o##...
 * ....#oo#oo#oo#o#.
 * .##.#oo#oo#oo#oo#
 * #oo##oo#oo#oo#oo#
 * #ooo#ooooooooooo#
 * .#oo#ooooooooooo#
 * .#oooooooooooooo#
 * ..#ooooooooooooo#
 * ..#oooooooooooo#.
 * ...#ooooooooooo#.
 * ...#oooooooooo#..
 * ....#ooooooooo#..
 * ....#ooooooooo#..
 * ....###########..
 */
#define SYS_HAND_ID 32649
static BYTE hand_and[128] = {
    0xF9, 0xFF, 0xFF, 0xFF, 0xF0, 0xFF, 0xFF, 0xFF, 0xF0, 0xFF, 0xFF, 0xFF, 0xF0, 0xFF, 0xFF, 0xFF,
    0xF0, 0xFF, 0xFF, 0xFF, 0xF0, 0x3F, 0xFF, 0xFF, 0xF0, 0x0F, 0xFF, 0xFF, 0xF0, 0x03, 0xFF, 0xFF,
    0xF0, 0x00, 0xFF, 0xFF, 0x90, 0x00, 0x7F, 0xFF, 0x00, 0x00, 0x7F, 0xFF, 0x00, 0x00, 0x7F, 0xFF,
    0x80, 0x00, 0x7F, 0xFF, 0x80, 0x00, 0x7F, 0xFF, 0xC0, 0x00, 0x7F, 0xFF, 0xC0, 0x00, 0xFF, 0xFF,
    0xE0, 0x00, 0xFF, 0xFF, 0xE0, 0x01, 0xFF, 0xFF, 0xF0, 0x01, 0xFF, 0xFF, 0xF0, 0x01, 0xFF, 0xFF,
    0xF0, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF
};
static BYTE hand_xor[128] = {
    0x00, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00,
    0x06, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x06, 0xC0, 0x00, 0x00, 0x06, 0xD0, 0x00, 0x00,
    0x06, 0xDA, 0x00, 0x00, 0x06, 0xDB, 0x00, 0x00, 0x66, 0xDB, 0x00, 0x00, 0x77, 0xFF, 0x00, 0x00,
    0x37, 0xFF, 0x00, 0x00, 0x3F, 0xFF, 0x00, 0x00, 0x1F, 0xFF, 0x00, 0x00, 0x1F, 0xFE, 0x00, 0x00,
    0x0F, 0xFE, 0x00, 0x00, 0x0F, 0xFC, 0x00, 0x00, 0x07, 0xFC, 0x00, 0x00, 0x07, 0xFC, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};
static HCURSOR link_cur, arrow_cur;
static int link_cur_own;
static const char *link_cur_src = "not loaded";
static int link_cur_builtin;   /* test mode: the fallback even where a system hand exists */

void view_cursor_builtin(void)
{
    view_cursor_release();
    link_cur_builtin = 1;
}

HCURSOR view_link_cursor(void)
{
    if (!link_cur) {
        if (!link_cur_builtin)
            link_cur = LoadCursorA(NULL, MAKEINTRESOURCEA(SYS_HAND_ID));
        link_cur_src = "the system hand";
        if (!link_cur) {
            link_cur = CreateCursor(G.inst, 5, 0, 32, 32, hand_and, hand_xor);
            link_cur_own = link_cur != NULL;
            link_cur_src = link_cur_builtin ? "the built-in hand (asked for)"
                                            : "the built-in hand (no system hand)";
        }
        if (!link_cur) {
            link_cur = LoadCursorA(NULL, IDC_ARROW);
            link_cur_src = "the arrow (no hand could be made)";
        }
        log_line("cursor: links use %s", link_cur_src);
    }
    return link_cur;
}

HCURSOR view_arrow_cursor(void)
{
    if (!arrow_cur)
        arrow_cur = LoadCursorA(NULL, IDC_ARROW);
    return arrow_cur;
}

void view_cursor_release(void)
{
    if (link_cur_own && link_cur)
        DestroyCursor(link_cur);
    link_cur = NULL;
    link_cur_own = 0;
}

/* The pointer is over the viewport: the cursor follows the hover state. */
static int hover_act;            /* the hovered region can be acted on */

static void apply_cursor(void)
{
    SetCursor(G.hover && hover_act ? view_link_cursor() : view_arrow_cursor());
}

static void hover(int c, int r);

/* The hover state. Windows 95 has no TrackMouseEvent, so the viewport is not told
 * when the pointer leaves it; while a link is hovered a timer checks where the
 * pointer is (view_refresh_hover), and stops with the hover. */
static void hover_off(void)
{
    if (G.hover) {
        G.hover = 0;
        KillTimer(G.view, TIMER_HOVER);
        SetWindowTextA(G.status, G.status_text);
    }
}

static char hover_text[300];

static void hover_on(const char *text)
{
    if (!G.hover || lstrcmpA(hover_text, text)) {
        lstrcpynA(hover_text, text, (int)sizeof(hover_text));
        SetWindowTextA(G.status, text);
    }
    if (!G.hover) {
        G.hover = 1;
        SetTimer(G.view, TIMER_HOVER, 200, NULL);
    }
}

/* The document under a still pointer changed (scrolling, panning, a new document):
 * hover state, status strip and cursor are brought up to date without a mouse move. */
void view_refresh_hover(void)
{
    POINT pt;
    if (!G.view || !GetCursorPos(&pt))
        return;
    if (WindowFromPoint(pt) != G.view) {
        hover_off();
        return;
    }
    ScreenToClient(G.view, &pt);
    hover(pt.x, pt.y);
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
            if (!same_page)
                G.sx = G.sy = 0;
            shown_revision = d->revision;
            shown_valid = 1;
        }
    }
    if (G.sy > max_y())
        G.sy = max_y();
    if (G.sx > max_x())
        G.sx = max_x();
    if (G.view) {
        bars();
        InvalidateRect(G.view, NULL, FALSE);
    }
    view_refresh_hover();       /* the regions under the pointer were replaced */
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
 * now belongs (the spans of scrspan.c, each its own rectangle).
 * old_sy is the scroll position the window was painted at. */
static void move_window(int dx, int dy, sw_i32 old_sy)
{
    const sw_doc *d = G.s ? sw_session_document(G.s) : 0;
    scrspan sp;
    sw_i32 top, bottom;
    int i;
    const sw_rec *rec;
    sw_iter it;
    G.scroll_copies++;
    scrspan_init(&sp, G.vh);
    if (d && dy) {
        for (rec = sw_doc_first(d, &it); rec; rec = sw_doc_next(&it)) {
            sw_i32 oo, on;
            if (rec->layer == 0)
                continue; /* the root layer moves with the document */
            oo = sw_layer_offset(d, rec->layer, old_sy);
            on = sw_layer_offset(d, rec->layer, G.sy);
            if (scrspan_follows(oo, on, dy) || !draw_rec_rows(rec, &top, &bottom))
                continue;
            scrspan_record(&sp, top, bottom, oo, on, dy);
        }
    }
    {
        LONGLONG t = perf_on() ? clock_now() : 0;
        ScrollWindowEx(G.view, dx, dy, NULL, NULL, NULL, NULL, SW_INVALIDATE);
        if (t)
            perf_scroll_swex(clock_us(t));
    }
    if (G.shadow_dc)
        test_mirror_scroll(dx, dy);
    for (i = 0; i < sp.n; i++)
        invalidate_rows(sp.lo[i], sp.hi[i]);
    G.spans_invalidated += (unsigned long)sp.n;
    if (sp.fallback)
        G.span_fallbacks++;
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
    LONGLONG t = perf_on() ? clock_now() : 0;
    int did = 0;
    if (y > max_y())
        y = max_y();
    if (y < 0)
        y = 0;
    if (y != G.sy) {
        sw_i32 old = G.sy;
        G.sy = y;
        bars();
        moved(G.sx, old);
        view_refresh_hover();
        did = 1;
    }
    if (update)
        UpdateWindow(G.view);
    if (t && (did || update))
        perf_scroll_op(clock_us(t));
}

/* Places the document shown at (x, y) device pixels, clamped to it (an INITIAL
 * position, PROTOCOL.md 10.9): a new document is repainted whole anyway, so
 * nothing is copied. */
/* While a document of the same page load is received (SAME_PAGE, 9.1), its
 * new revision keeps the scroll position, clamped; doc.c places it at the end. */
void view_same_page(int on)
{
    same_page = on;
}

void view_place(sw_i32 x, sw_i32 y)
{
    G.sx = x < 0 ? 0 : x > max_x() ? max_x() : x;
    G.sy = y < 0 ? 0 : y > max_y() ? max_y() : y;
    if (G.view) {
        bars();
        InvalidateRect(G.view, NULL, FALSE);
    }
    view_refresh_hover();
}

void view_pan_to(sw_i32 x, int update)
{
    LONGLONG t = perf_on() ? clock_now() : 0;
    int did = 0;
    if (x > max_x())
        x = max_x();
    if (x < 0)
        x = 0;
    if (x != G.sx) {
        sw_i32 old = G.sx;
        G.sx = x;
        bars();
        moved(old, G.sy);
        view_refresh_hover();
        did = 1;
    }
    if (update)
        UpdateWindow(G.view);
    if (t && (did || update))
        perf_scroll_op(clock_us(t));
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
    int n = g->text_len < cap - 1 ? (int)g->text_len : cap - 1;
    memcpy(out, sw_rec_bytes(hit->region), (size_t)n);
    out[n] = 0;
}

/* a view scroll offset (pixels, >= 0) in fx for CLICK (10.3) */
static sw_i32 scroll_fx(sw_i32 v)
{
    if (v <= 0)
        return 0;
    return v > 0x1FFFFFFL ? 0x7FFFFFC0L : v * 64;
}

void view_click(int c, int r)
{
    static char href[SWW_URL_MAX + 1];
    sw_hit hit;
    sw_u8 b[64];
    sw_writer w;
    const sw_doc *d = G.s ? sw_session_document(G.s) : 0;
    const sw_rec_region *g;
    if (!view_hit(c, r, &hit)) {
        log_line("click %d,%d: no region", c, r);
        return;
    }
    g = (const sw_rec_region *)sw_rec_body(hit.region);
    /* only a link's text is a URL; a text field's is its value, never logged */
    if (g->kind == SW_RK_LINK)
        href_text(&hit, href, sizeof(href));
    else
        href[0] = 0;
    if (G.net) {
        /* the server acts on the page (CLICK, 10.3): a link's href is shown only */
        log_line("click %d,%d: layer %lu, point %ld,%ld fx, kind %u, target %lu, href \"%s\"", c, r,
                 (unsigned long)hit.layer_id, (long)hit.x, (long)hit.y, (unsigned)g->kind,
                 (unsigned long)g->target_node, href);
        if (G.net_state != NET_READY)
            return;
        if (ia_enabled()) {
            ia_click(&hit, d->revision, scroll_fx(G.sx), scroll_fx(G.sy));
        } else if (g->kind == SW_RK_LINK) {
            if (net_click(&hit, d->revision, 0, scroll_fx(G.sx), scroll_fx(G.sy)))
                sww_status("Following %s ...", href[0] ? href : "the link");
        }
        return;
    }
    if (g->kind != SW_RK_LINK) {
        log_line("click %d,%d: kind %u: no action in a local fixture", c, r, (unsigned)g->kind);
        return;
    }
    sw_w_init(&w, b, sizeof(b), 65536UL);
    sw_enc_click(&w, d->revision, &hit, 0, scroll_fx(G.sx), scroll_fx(G.sy));
    log_line("click %d,%d: layer %lu, point %ld,%ld fx, href \"%s\"; CLICK %lu bytes (not sent, local fixture)",
             c, r, (unsigned long)hit.layer_id, (long)hit.x, (long)hit.y, href,
             (unsigned long)w.len);
    if (href[0])
        sww_navigate(href);
}

static void hover(int c, int r)
{
    sw_hit hit;
    int k = IA_D_NONE;
    char t[300];
    if (view_hit(c, r, &hit))
        k = ia_describe((const sw_rec_region *)sw_rec_body(hit.region), sw_rec_bytes(hit.region), t, sizeof(t));
    if (k != IA_D_NONE)
        hover_on(t);
    else
        hover_off();
    hover_act = k == IA_D_ACT;
    apply_cursor();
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
    HPALETTE old_pal;
    if (GetUpdateRgn(h, G.rgn, FALSE) == COMPLEXREGION)
        n = GetRegionData(G.rgn, sizeof(rd), (RGNDATA *)&rd);
    BeginPaint(h, &ps);
    old_pal = pal_paint_begin(ps.hdc);
    perf_paint_begin();
    G.paints++;
    G.drawn_records = G.culled_records = G.text_pieces = G.bands = 0;
    if (n && rd.rdh.iType == RDH_RECTANGLES && rd.rdh.nCount > 1 && rd.rdh.nCount <= PAINT_RECTS) {
        DWORD i;
        for (i = 0; i < rd.rdh.nCount; i++) {
            RECT a;
            /* within what BeginPaint allows */
            if (IntersectRect(&a, &rd.r[i], &ps.rcPaint)) {
                draw_paint(ps.hdc, &a);
                G.paint_rects++;
                G.paint_rows += (unsigned long)(a.bottom - a.top);
            }
        }
    } else if (ps.rcPaint.right > ps.rcPaint.left && ps.rcPaint.bottom > ps.rcPaint.top) {
        draw_paint(ps.hdc, &ps.rcPaint);
        G.paint_rects++;
        G.paint_rows += (unsigned long)(ps.rcPaint.bottom - ps.rcPaint.top);
    }
    perf_paint_end();
    pal_paint_end(ps.hdc, old_pal);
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
    case WM_TIMER:
        if (w == TIMER_HOVER) {
            view_refresh_hover();
            return 0;
        }
        break;
    case WM_SETCURSOR:
        /* Over the document the cursor is chosen here, from the region under the
         * pointer; elsewhere (borders) the default applies. */
        if (LOWORD(l) == HTCLIENT && (HWND)w == h) {
            POINT pt;
            if (GetCursorPos(&pt)) {
                ScreenToClient(h, &pt);
                hover(pt.x, pt.y);
                return TRUE;
            }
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
