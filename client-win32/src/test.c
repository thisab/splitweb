/* Splitweb Win32 client: log, test scripts, screenshots and measurements.
 *
 * Test mode (-t SCRIPT) runs one command per posted message, so the window
 * paints and handles input between commands, then exits with 0 if nothing
 * failed. Everything is written to the working directory only: SPLITWEB.LOG
 * and the screenshots, collected by the test runner.
 *
 * Commands (one per line, # for comments):
 *   size W H          resize the window so that the viewport is W x H
 *   go URL            open a fixture and read its first document
 *   next              read the next document of the fixture
 *   scroll Y | scrollby DY | pan X
 *   shot NAME         the viewport rendered offscreen, as NAME (24-bit BMP)
 *   wshot NAME        the viewport as the window shows it, as NAME: from the
 *                     screen, or from the shadow where the screen cannot be
 *                     read back
 *   type TEXT         the address bar, then Enter (\xHH: a byte)
 *   typelen N         an address of N bytes in the address bar, then Enter
 *   status TEXT       the status strip must contain TEXT
 *   address TEXT      the address bar must show exactly TEXT
 *   shadow            keep a shadow of the window: every copy to it, and
 *                     every scroll, mirrored in a bitmap (D-083)
 *   scrollmode full|copy  scroll by full repaint, or by ScrollWindowEx
 *   dibcheck          the image blit as 5-5-5 BI_RGB and as 5-6-5 BI_BITFIELDS (D6.1):
 *                     both read back over a window, equal, clipped, exact at integer ratios
 *   compare           the window (screen or shadow) against an offscreen
 *                     rendering, pixel by pixel; a difference is a failure
 *   paint N           time N full repaints of the viewport
 *   scrolltime N DY   time N scrolls of DY rows, each repainted; logs per step the rows the update
 *                     region held, and what paint() drew (rectangles, their rows, records drawn and
 *                     culled summed over the rectangles)
 *   click X Y         hit test and click at a viewport pixel
 *   clickr KIND N     click the centre of the Nth element (by target_node) of
 *                     KIND (link, button, checkbox, text, password, select)
 *                     in the shown document; it must be inside the viewport
 *   fieldis N TEXT    the Nth text field's value must be TEXT (\xHH, \n: CR LF);
 *                     only "matches" or "differs" is logged, never the value
 *   dialogs BOXES     no text entry dialog and no notice box may be open, and
 *                     BOXES notice boxes (test mode: shown, logged, closed with
 *                     OK) must have been shown so far (-1: not checked)
 *   expect ok|fatal   the fixture's stream state; a mismatch is a failure
 *   cycle N URL       open and release a fixture N times (resource leaks)
 *   mem LABEL         memory and GDI counters
 *   info              display, fonts, timer, memory
 *   timeout S         the watchdog (default 300 s)
 *   quit
 *
 * Network mode (D-086): go, type, click, back and size only send (size: a
 * RESIZE after 300 ms, if the size changed); the
 * script then waits for what the server's answer causes:
 *   wait S [N]        until N (default 1) network events (a document ended,
 *                     a server ERROR, a connection closed or not opened)
 *                     since the last request; more than S seconds: failure
 *   sleep MS          let the message loop run MS milliseconds
 *   waitr S TOTAL     until TOTAL INTERACTION_RESULTs have been received in
 *                     this run (all sessions); more than S seconds: failure
 *   back              the Back button
 *   disconnect        close the connection from this side
 *   netstate idle|ready  the connection state; a mismatch is a failure
 *   netstats          bytes, input calls, yields, longest input call, the
 *                     longest message-loop gap seen during waits and the
 *                     input latency measured with "inputprobe on"
 *   inputprobe on|off during waits, move the pointer by one pixel inside the
 *                     viewport every 50 ms (SetCursorPos) and time how long
 *                     the WM_MOUSEMOVE it causes takes to reach the viewport
 *   rxstats LABEL     the receive counters since "perf reset": busy time,
 *                     recv calls (empty ones and their time), read sizes,
 *                     slices by what started them and by how they ended
 *   netid gen|legacy  socket messages of the connection: gen (the default and
 *                     the production rule: the attempt's message number and
 *                     the handle) or legacy (the handle alone, the rule before
 *                     D-171: negative control of the D8.2 test only)
 *   netreuse MS URL   with a connection ready: wait at most MS ms, without
 *                     dispatching, for an FD_CLOSE of its socket to be queued;
 *                     close the connection; open the next one for URL in the
 *                     same command; log both socket handles (D8.2)
 *   netrx confirm|short  the receive slice's read rule: confirm (the
 *                     default and the production rule) reads until a read
 *                     finds nothing; short also ends the slice after a read
 *                     shorter than the buffer (D7 E1 experiment, D-165)
 *   pointer X Y      put the pointer at viewport point (X, Y) (SetCursorPos;
 *                     follow it with "sleep" so the moves are handled)
 *   cursor hand|arrow the cursor shown must be the link cursor or the arrow
 *   hovertext TEXT    the status strip window must show TEXT (the link under
 *                     the pointer, or the status text when there is none)
 *   linkcursor builtin  use the built-in hand (the Windows 95 fallback) even
 *                     where the system has one
 *
 * 8-bit palette (D-108); on other displays every check is skipped:
 *   palette           the palette state: source, generation, verification,
 *                     table in use, PAL8 draws by table, lookup cache, GDI
 *   palette session identity|standin  the palette the session's PAL8 images
 *                     use (local fixtures: standin; network: as declared)
 *   palette expect index|colours|off  the table PAL8 images use now
 *   palette expect display  by the display class (D-168): off on a direct-
 *                     colour display, an active palette (index or colours)
 *                     on a palette display; checked on both
 *   palette check [auto|index|colours] MAX  indices 0-255 drawn with that
 *                     table and read back raw: the largest channel error of
 *                     the system colour shown against the session's colour
 *                     must be at most MAX (-1: report only)
 *   palette other on|same|off  another window realizes a palette in the
 *                     foreground: on, other colours; same, the same colours
 *                     in another order; off: it goes and this window takes
 *                     the foreground back (follow with sleep)
 *   palette fallback|halftone  create the identity palette again, from the
 *                     stand-in layout or from the halftone palette
 *   palette lookups N  64 solid colours into an empty cache (cold: one search
 *                     each), then N rounds of them cached: time per lookup;
 *                     more than 64 misses is a failure
 *   palette bench N   N draws of a 640x16 PAL8 image with each table
 *   palette time N    N realizations (with their 256-index verification) and
 *                     N verifications alone: mean and largest time
 *   palette activate  the test window goes and this one takes the foreground:
 *                     time of the activation (WM_QUERYNEWPALETTE handled) and of
 *                     the repaint that follows
 *   palette nearest [auto|index|colours]  indices 0-255 drawn and read back:
 *                     how many show the system colour nearest to the session's
 *                     colour; any index left on its own entry although a
 *                     closer colour exists (stale) is a failure
 *   palette rgbdiag   report only, any depth: an RGB555 gradient drawn in one
 *                     call against 16-row slices, two parts split at a row,
 *                     and the whole image moved; at 8 bits also whether each
 *                     pixel is its source's nearest system colour
 *   palette seams     report only: the document's rows drawn as one area and
 *                     as two (as a scroll draws an exposed strip)
 *   palette mark      remember the palette message, realization and paint
 *                     counters
 *   palette events MAXR MAXP  realizations and viewport paints since the mark
 *                     (and the messages behind them); more than MAXR or MAXP
 *                     is a failure (-1: report only)
 *
 * Display modes outside the intended scope (D-174):
 *   display expect none|colours|small|both  the start-up (or latest display
 *                     change) classification: within the scope, fewer than 256
 *                     colours, smaller than 640x480, or both; a mismatch is a
 *                     failure
 *   display simulate BITS W H  the classification and message for that mode,
 *                     logged only (no message box, no change to the client)
 *   layout LABEL [report]  the frame, the work area, the menu bar's lines, every
 *                     control, the viewport and its scroll bars, logged; a
 *                     control outside the frame's client area or overlapping
 *                     another is a failure (report: logged only)
 *   window maximize|restore | window size W H  the frame maximized, restored,
 *                     or W x H outside (the minimum tracking size applies)
 *   window fit L T R B  the initial placement (sww_fit_frame) for that work
 *                     area: the default size where it fits, inside it
 *   settings measure  the real Connection dialog opened, measured (its frame
 *                     against the work area, each control inside the dialog),
 *                     then cancelled
 *   display pretend BITS W H | off  classify as if the display were that
 *                     mode (or the real one again), through the display-change
 *                     path: status strip and indicator; drawing is unchanged
 *
 * Memory figures are kept apart (D-068, D-081): library charges (a model of
 * the heap), bytes this program requested from its heap, GDI objects it
 * holds and the computed size of its band bitmap, committed pages of the
 * process's private arena (VirtualQuery: neither the working set nor the
 * system's memory) and the system-wide GlobalMemoryStatus. */
#include <string.h>
#include <stdarg.h>
#include "sw_win.h"
#include "pal.h"
#include "rxloop.h"
#include "uitext.h"
#include "mpguard.h"

static int screen_readable(void);
static void palette_state(void);

/* The test-mode workspace (D-164): the script text and the larger buffers of the script commands.
 * script_start commits it and test_release releases it at exit; a session without -t never has it,
 * in its image or its commit charge. It is outside the program heap and the memory controller's
 * account, as the static storage it replaces was. VirtualAlloc returns zeroed pages, as static
 * storage started, and the block lives as long as the script, so values kept between commands
 * (the CRC table) behave as before. Only the script engine reaches it: run() through script_step
 * (which needs line_at, set by script_start after the allocation) and the download and settings
 * hooks, which check for it. */
#define DG_W 192
#define DG_H 96
#define SOLID_W 64
#define SOLID_H 32
struct ib256 {
    BITMAPINFOHEADER h;
    WORD idx[256];
};
struct cb256 {
    BITMAPINFOHEADER h;
    RGBQUAD c[256];
};
struct tws {
    char script[16384];
    char type_text[SWW_EDIT_MAX + 1], address_shown[SWW_EDIT_MAX + 1];  /* run: type, address */
    char hover_shown[300], title_shown[300], dlwin_text[SWW_URL_MAX + 600];
    char dl_name[MAX_PATH];
    char set_server[256], set_port[16], set_home[SWW_URL_MAX + 1], set_err[256];
    unsigned long crc_table[256];
    unsigned char crc_buf[4096];
    struct ib256 bench_ib;                  /* palette bench */
    struct cb256 bench_cb;
    sw_u8 bench_img[640 * 16];
    PALETTEENTRY solid_pe[256];             /* palette solid */
    sw_u8 solid_raw[SOLID_W * SOLID_H];
    PALETTEENTRY near_pe[256];              /* palette rgbnear */
    sw_u8 dg_img[DG_W * DG_H * 2];          /* palette rgbnear, rgbdiag */
    PALETTEENTRY diag_pe[256];              /* palette rgbdiag */
    sw_u8 diag_seen[256];
    struct ib256 rm_ib;                     /* palette remap */
    struct cb256 rm_cb;
    sw_u8 rm_row[256], rm_raw[256], rm_map[256];
    PALETTEENTRY rm_sys[256];
    struct {
        WORD ver, n;
        PALETTEENTRY e[256];
    } rm_lp;
    PALETTEENTRY remap_pe[256];
};
static struct tws *tw;

static HANDLE logf, out;
static char *line_at;
static LARGE_INTEGER freq;
static int have_qpc = -1;
static int waiting;             /* 1 events, 2 sleep, 3 interaction results */
static unsigned long wait_target;
static unsigned long mark;      /* net_events at the last request */
static LONGLONG probe_last;
static LONGLONG wait_t0;            /* the current "wait" began */
static unsigned long gap_max, probes;
static int input_probe, input_flip;
static LONGLONG input_t;            /* pointer moved, its message not seen yet */
static unsigned long input_max, input_sum, input_n;

/* ------------------------------------------------------------------ log */

/* The log is kept in memory and written when the buffer is nearly full, on a
 * failure, and at exit: few, larger writes (the flash-storage test machine,
 * D-108). A program killed by the runner loses what was not written yet. The
 * buffer is committed by log_open (-l, -t) and released by log_close, so a
 * session without a log has none (D-164); without it every line is written at
 * once. */
#define LOG_BUF 32768
static char *logbuf;
static DWORD log_n;

void log_open(void)
{
    logbuf = (char *)VirtualAlloc(NULL, LOG_BUF, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    log_n = 0;
    logf = CreateFileA("SPLITWEB.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL, NULL);
    if (logf == INVALID_HANDLE_VALUE)
        logf = 0;
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out == INVALID_HANDLE_VALUE)
        out = 0;
    if (!logbuf)
        log_line("log: no memory for the %lu-byte buffer; every line is written at once", (unsigned long)LOG_BUF);
}

static void log_flush(void)
{
    DWORD done;
    if (log_n && logf)
        WriteFile(logf, logbuf, log_n, &done, NULL);
    if (log_n && out)
        WriteFile(out, logbuf, log_n, &done, NULL);
    log_n = 0;
}

void log_close(void)
{
    log_flush();
    if (logf)
        CloseHandle(logf);
    logf = 0;
    out = 0;
    if (logbuf)
        VirtualFree(logbuf, 0, MEM_RELEASE);
    logbuf = NULL;
}

void log_line(const char *fmt, ...)
{
    char raw[1100], b[1100];
    va_list ap;
    DWORD n;
    if (!logf && !out)
        return;
    va_start(ap, fmt);
    wvsprintfA(raw, fmt, ap);
    va_end(ap);
    /* no query or fragment of any URL is recorded (10.14, D-194) */
    ui_redact(b, sizeof(b) - 2, raw);
    n = (DWORD)lstrlenA(b);
    b[n++] = '\r';
    b[n++] = '\n';
    if (!logbuf) {          /* no buffer: written at once */
        DWORD done;
        if (logf)
            WriteFile(logf, b, n, &done, NULL);
        if (out)
            WriteFile(out, b, n, &done, NULL);
        return;
    }
    if (log_n + n > LOG_BUF)
        log_flush();
    memcpy(logbuf + log_n, b, n);
    log_n += n;
    if (b[0] == 'F' && b[1] == 'A' && b[2] == 'I' && b[3] == 'L')
        log_flush();    /* a failure is on disk even if the run then hangs */
}

/* ---------------------------------------------------------------- timing */

LONGLONG clock_now(void)
{
    LARGE_INTEGER c;
    if (have_qpc < 0)
        have_qpc = QueryPerformanceFrequency(&freq) && freq.QuadPart > 0;
    if (have_qpc && QueryPerformanceCounter(&c))
        return c.QuadPart;
    return (LONGLONG)GetTickCount();
}

unsigned long clock_us(LONGLONG since)
{
    LONGLONG d = clock_now() - since;
    if (have_qpc)
        return (unsigned long)(d * 1000000 / freq.QuadPart);
    return (unsigned long)(d * 1000);
}

sw_u32 clock_ticks(void)
{
    return (sw_u32)clock_now();
}

unsigned long clock_ticks_to_us(sw_u32 ticks)
{
    if (have_qpc < 0)
        clock_now();
    if (have_qpc)
        return (unsigned long)((LONGLONG)ticks * 1000000 / freq.QuadPart);
    return (unsigned long)ticks * 1000UL;
}

/* ---------------------------------------------------------- measurements */

void test_info(void)
{
    HDC dc = GetDC(NULL);
    OSVERSIONINFOA v;
    MEMORYSTATUS ms;
    memset(&v, 0, sizeof(v));
    v.dwOSVersionInfoSize = sizeof(v);
    GetVersionExA(&v);
    log_line("info: windows %lu.%lu build %lu platform %lu \"%s\"", (unsigned long)v.dwMajorVersion,
             (unsigned long)v.dwMinorVersion, (unsigned long)(v.dwBuildNumber & 0xFFFF),
             (unsigned long)v.dwPlatformId, v.szCSDVersion);
    log_line("info: screen %dx%d, %d bits per pixel x %d planes, palette device %s (%d entries), %d dpi",
             GetDeviceCaps(dc, HORZRES), GetDeviceCaps(dc, VERTRES), GetDeviceCaps(dc, BITSPIXEL),
             GetDeviceCaps(dc, PLANES), (GetDeviceCaps(dc, RASTERCAPS) & RC_PALETTE) ? "yes" : "no",
             GetDeviceCaps(dc, SIZEPALETTE), GetDeviceCaps(dc, LOGPIXELSY));
    ReleaseDC(NULL, dc);
    clock_now();
    log_line("info: performance counter %s, %lu Hz; ANSI code page %u", have_qpc ? "yes" : "no",
             have_qpc ? (unsigned long)freq.QuadPart : 0UL, GetACP());
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatus(&ms);
    log_line("info: physical memory %lu KiB, available %lu KiB (system-wide)",
             (unsigned long)(ms.dwTotalPhys / 1024), (unsigned long)(ms.dwAvailPhys / 1024));
    log_line("info: faces declared %d; band %dx%d at %d bits", G.faces, G.band_w, G.band_h, G.bpp);
    log_line("info: screen read-back %s", screen_readable() ? "yes" : "no (wshot and compare use the shadow, if any)");
    palette_state();
}

/* Committed pages below 2 GiB (the private arena on Windows 9x), from
 * VirtualQuery: private pages, and all of them, image pages included. */
static void committed(unsigned long *priv, unsigned long *all)
{
    MEMORY_BASIC_INFORMATION mb;
    const char *p = (const char *)0x10000;
    *priv = *all = 0;
    while ((unsigned long)p < 0x7FFF0000UL && VirtualQuery(p, &mb, sizeof(mb)) == sizeof(mb)) {
        if (mb.RegionSize == 0)
            break;
        if (mb.State == MEM_COMMIT) {
            *all += (unsigned long)mb.RegionSize;
            if (mb.Type == MEM_PRIVATE)
                *priv += (unsigned long)mb.RegionSize;
        }
        p = (const char *)mb.BaseAddress + mb.RegionSize;
    }
}

/* Committed bytes of the VirtualAlloc block at p (0 for none). */
static unsigned long block_bytes(const void *p)
{
    MEMORY_BASIC_INFORMATION mb;
    if (!p || VirtualQuery(p, &mb, sizeof(mb)) != sizeof(mb) || mb.State != MEM_COMMIT)
        return 0;
    return (unsigned long)mb.RegionSize;
}

/* The library's charged bytes by kind (D-135, C2f): the image blocks of the
 * platform (encoded and RAW blocks, decoded copies), documents, the decoder
 * workspace (only during a paint) and the rest, the library's metadata (image
 * table, frame buffer, palette, fonts). Each block is counted once. */
static void lib_breakdown(const char *label)
{
    const sw_session *s = G.s;
    sw_u32 docs = 0, img = G.img.charged, rest;
    if (!s)
        return;
    if (s->shown)
        docs += s->shown->charged;
    if (s->building && s->building != s->shown)
        docs += s->building->charged;
    rest = s->mem.live >= img + docs ? s->mem.live - img - docs : 0;
    log_line("mem %s: library charged %lu = images %lu (encoded and RAW blocks %lu requested, %lu blocks; "
             "decoded copies %lu requested, %lu copies) + documents %lu + metadata and workspace %lu; "
             "limit %lu", label, (unsigned long)s->mem.live, (unsigned long)img,
             (unsigned long)G.img.block_bytes, G.img.blocks, (unsigned long)G.img.copy_bytes, G.img.copies,
             (unsigned long)docs, (unsigned long)rest, (unsigned long)s->mem.limit);
}

/* imgstat (C2F 5.6): the image budget and the store's counters. */
static void test_imgstat(const char *label)
{
    const sw_session *s = G.s;
    const sw_store_stats *t;
    if (!s) {
        log_line("imgstat %s: no session", label);
        return;
    }
    t = &s->stats;
    log_line("imgstat %s: A %lu R %lu U %lu L %lu, W_max %lu W peak %lu, images %u (refused %u), "
             "copies %lu (made %lu)", label, (unsigned long)G.caps.b.budget, (unsigned long)G.caps.b.reserve,
             (unsigned long)s->image_used.lo, (unsigned long)s->l1_used, (unsigned long)G.caps.ws_max,
             (unsigned long)t->ws_peak, (unsigned)s->live, (unsigned)s->refused, G.img.copies,
             G.img.copies_made);
    log_line("imgstat %s: paints %lu hits %lu misses %lu decodes %lu evictions %lu memory failures %lu "
             "pin-blocked %lu FAILED %lu not retried %lu; guard refusals %lu, heap refusals %lu, "
             "forced %lu; reports queued %lu sent %lu lost %lu", label, (unsigned long)t->paints,
             (unsigned long)t->hits, (unsigned long)t->misses, (unsigned long)t->decodes,
             (unsigned long)t->evictions, (unsigned long)t->memfail, (unsigned long)t->pressure,
             (unsigned long)t->failed, (unsigned long)t->skipped, G.img.guard_refusals, G.img.copy_refusals,
             G.img.forced, G.rq.queued, G.rq.sent, G.rq.full);
    lib_breakdown(label);
}

void test_mem(const char *label)
{
    MEMORYSTATUS ms;
    unsigned long priv, all;
    unsigned long band = (unsigned long)G.band_w * (unsigned long)G.band_h
                         * (unsigned long)((G.bpp + 7) / 8);
    if (G.s)
        log_line("mem %s: library charged live %lu peak %lu bytes (model: 8-byte granule + 8 per block), %lu allocations",
                 label, (unsigned long)G.s->mem.live, (unsigned long)G.s->mem.peak,
                 (unsigned long)G.s->mem.allocations);
    lib_breakdown(label);
    log_line("mem %s: program heap requested live %lu peak %lu bytes, %lu allocations, %lu failures",
             label, G.heap_live, G.heap_peak, G.heap_count, G.heap_fail);
    if (G.net)
        log_line("mem %s: network buffers %lu bytes, static (input 4096 shared with fixture input, output, name lookup, queued address); the system's socket buffers not included",
                 label, 4096UL + net_static_bytes());
    log_line("mem %s: GDI objects live %ld peak %ld created %ld; fonts created %lu; band bitmap %lu bytes (computed); "
             "software stretch workspace %lu bytes (in the program heap)",
             label, G.gdi_live, G.gdi_peak, G.gdi_created, G.fonts_created, band, draw_stretch_bytes());
    committed(&priv, &all);
    log_line("mem %s: committed below 2 GiB (VirtualQuery): private %lu KiB, all %lu KiB", label,
             priv / 1024, all / 1024);
    log_line("mem %s: of which test-mode blocks (D-164): script workspace %lu KiB, log buffer %lu KiB; "
             "a session without -t has neither, with -l only the log buffer", label,
             block_bytes(tw) / 1024, block_bytes(logbuf) / 1024);
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatus(&ms);
    log_line("mem %s: system available physical %lu KiB, load %lu%% (system-wide)", label,
             (unsigned long)(ms.dwAvailPhys / 1024), (unsigned long)ms.dwMemoryLoad);
}

/* ----------------------------------------------------------- screenshots */

#define CHUNK 16

static void put32(sw_u8 *b, unsigned long v)
{
    b[0] = (sw_u8)v;
    b[1] = (sw_u8)(v >> 8);
    b[2] = (sw_u8)(v >> 16);
    b[3] = (sw_u8)(v >> 24);
}

static unsigned long stride24(int w)
{
    return ((unsigned long)w * 3 + 3) & ~3UL;
}

/* Rows [0, n) of the band bitmap as 24-bit rows, top first, into buf. */
static int band_rows(sw_u8 *buf, int n)
{
    struct {
        BITMAPINFOHEADER h;
        RGBQUAD pad[4];
    } bi;
    HDC screen = GetDC(NULL);
    int k, ok = 1;
    unsigned long st = stride24(G.band_w);
    SelectObject(G.memdc, G.band_old);
    for (k = 0; k < n && ok; k += CHUNK) {
        int m = n - k < CHUNK ? n - k : CHUNK;
        memset(&bi, 0, sizeof(bi));
        bi.h.biSize = sizeof(BITMAPINFOHEADER);
        bi.h.biWidth = G.band_w;
        bi.h.biHeight = G.band_h;
        bi.h.biPlanes = 1;
        bi.h.biBitCount = 24;
        bi.h.biCompression = BI_RGB;
        /* scan lines count from the bottom: rows k .. k+m-1 from the top */
        if (GetDIBits(screen, G.band, (UINT)(G.band_h - k - m), (UINT)m, buf + (unsigned long)k * st,
                      (BITMAPINFO *)&bi, DIB_RGB_COLORS) != m)
            ok = 0;
        else {
            /* the m rows arrived bottom first: reverse them */
            int i;
            for (i = 0; i < m / 2; i++) {
                sw_u8 *a = buf + (unsigned long)(k + i) * st, *b = buf + (unsigned long)(k + m - 1 - i) * st;
                unsigned long j;
                for (j = 0; j < st; j++) {
                    sw_u8 t = a[j];
                    a[j] = b[j];
                    b[j] = t;
                }
            }
        }
    }
    SelectObject(G.memdc, G.band);
    ReleaseDC(NULL, screen);
    return ok;
}

/* Where a window shot comes from. */
#define SRC_RENDER 0  /* the drawing code, offscreen */
#define SRC_SCREEN 1  /* the screen */
#define SRC_SHADOW 2  /* the shadow: what the window was given (D-083) */

/* The area x, y, w x n of the viewport (w <= band width) into the band. */
static void fill_band(int x, int y, int w, int n, int src)
{
    RECT a;
    a.left = x;
    a.top = y;
    a.right = x + w;
    a.bottom = y + n;
    if (src == SRC_SCREEN) {
        HDC dc = GetDC(G.view);
        SetViewportOrgEx(G.memdc, -a.left, -a.top, NULL);
        BitBlt(G.memdc, a.left, a.top, w, n, dc, a.left, a.top, SRCCOPY);
        ReleaseDC(G.view, dc);
    } else if (src == SRC_SHADOW) {
        SetViewportOrgEx(G.memdc, -a.left, -a.top, NULL);
        BitBlt(G.memdc, a.left, a.top, w, n, G.shadow_dc, a.left, a.top, SRCCOPY);
    } else {
        draw_begin(&a);
        draw_area(&a);
        draw_end();
    }
}

/* ---------------------------------------------------------------- shadow */

static void shadow_free(void)
{
    if (!G.shadow_dc)
        return;
    pal_forget_memory(G.shadow_dc);
    SelectObject(G.shadow_dc, G.shadow_old);
    gdi_delete(G.shadow);
    DeleteDC(G.shadow_dc);
    G.gdi_live--;
    G.shadow_dc = 0;
    G.shadow = 0;
}

/* A bitmap of the viewport's size that receives every copy draw_paint makes
 * to the window, and is moved like the window when it scrolls. It starts
 * magenta: what no paint reached stays visible. */
static int shadow_make(void)
{
    HDC screen = GetDC(NULL);
    RECT r;
    shadow_free();
    G.shadow_dc = CreateCompatibleDC(screen);
    if (G.shadow_dc) {
        G.gdi_live++;
        G.gdi_created++;
        if (G.gdi_live > G.gdi_peak)
            G.gdi_peak = G.gdi_live;
        G.shadow = (HBITMAP)gdi_new(CreateCompatibleBitmap(screen, G.vw, G.vh));
    }
    ReleaseDC(NULL, screen);
    if (!G.shadow_dc || !G.shadow) {
        if (G.shadow_dc) {
            DeleteDC(G.shadow_dc);
            G.gdi_live--;
            G.shadow_dc = 0;
        }
        return 0;
    }
    G.shadow_old = (HBITMAP)SelectObject(G.shadow_dc, G.shadow);
    pal_select_memory(G.shadow_dc);     /* its pixels must match the band's */
    G.shadow_w = G.vw;
    G.shadow_h = G.vh;
    r.left = r.top = 0;
    r.right = G.vw;
    r.bottom = G.vh;
    SetBkColor(G.shadow_dc, RGB(255, 0, 255));
    ExtTextOutA(G.shadow_dc, 0, 0, ETO_OPAQUE, &r, NULL, 0, NULL);
    InvalidateRect(G.view, NULL, FALSE);
    UpdateWindow(G.view);
    return 1;
}

void test_mirror_scroll(int dx, int dy)
{
    ScrollDC(G.shadow_dc, dx, dy, NULL, NULL, NULL, NULL);
}

/* Bounded test-mode memory-pressure helper (D5.2 hardware validation only):
 * allocates 512 KiB VirtualAlloc chunks up to at most 32 MiB (the D8 G2
 * authorization) with strict stop conditions (paging, 250 ms step latency,
 * 20 s wall limit, alloc failure), always released by test_release() on exit.
 * Scripts cannot branch, so a held allocation halts further growth itself: after
 * a paging, allocation-failure or time stop, or a second latency stop, later
 * grows are skipped until the next release. */
#define MP_CHUNK_BYTES (512UL * 1024UL)
#define MP_MAX_CHUNKS  64
static void *mp_chunks[MP_MAX_CHUNKS];
static int mp_nchunks;
static const char *mp_halted;   /* the stop that halted growth, until release */
static int mp_latency_stops;
/* "mempress grow N job" (D8.4 R7): the paging baseline is taken once, at the first such command of the process, and
 * the swap and page-out limits (mpguard.c) are measured from it over the whole job: at the start of every such
 * command (before any chunk is allocated) and after every chunk. They are trip-wires on sampled counters, not bounds:
 * paging by the system between two samples is seen only at the next one. The first latency stop halts growth, and
 * any stop other than the target releases everything held at once and keeps growth halted for the rest of the job.
 * Without the keyword the behaviour above is unchanged. */
static mc_snapshot mp_job0;
static int mp_job_set, mp_job_aborted;     /* an abort keeps growth halted until the job ends */
static unsigned long mp_job_max_step_us, mp_job_alloc_us;

static void mempress_release_n(int count)
{
    while (count > 0 && mp_nchunks > 0) {
        mp_nchunks--;
        if (mp_chunks[mp_nchunks]) {
            VirtualFree(mp_chunks[mp_nchunks], 0, MEM_RELEASE);
            mp_chunks[mp_nchunks] = 0;
        }
        count--;
    }
    if (mp_nchunks == 0 && !mp_job_aborted) {
        mp_halted = 0;
        mp_latency_stops = 0;
    }
}

void test_release(void)
{
    mempress_release_n(mp_nchunks);
    mp_job_set = mp_job_aborted = 0;
    mp_job_max_step_us = mp_job_alloc_us = 0;
    mp_halted = 0;
    mp_latency_stops = 0;
    shadow_free();
    line_at = 0;            /* it points into the workspace */
    waiting = 0;
    if (tw)
        VirtualFree(tw, 0, MEM_RELEASE);
    tw = NULL;
}

/* A display change makes the drawing resources again (draw.c): the shadow,
 * which holds the old drawing palette and format, is made again with them. */
void test_display_changing(int done)
{
    static int had;
    if (!done) {
        had = G.shadow_dc != 0;
        shadow_free();
    } else if (had && !shadow_make()) {
        log_line("shadow: not made again after the display change");
    }
}

/* The source of window checks: the screen where it can be read back,
 * else the shadow if there is one of the viewport's size, else none (-1). */
static int window_source(void)
{
    if (screen_readable())
        return SRC_SCREEN;
    if (G.shadow_dc && G.shadow_w == G.vw && G.shadow_h == G.vh)
        return SRC_SHADOW;
    return -1;
}

/* Width of the tile that starts at x: the band is narrower than the viewport
 * when the drawing-buffer cap is small (D-079). */
static int tile_w(int x)
{
    return G.vw - x < G.band_w ? G.vw - x : G.band_w;
}

/* A window as on the screen (the download window), as a 24-bit BMP: 1
   written, 0 failed, -1 the display cannot be read back. */
static int window_shot(HWND w, const char *name)
{
    RECT r;
    HDC sdc, mdc;
    HBITMAP bm, oldbm;
    BITMAPINFOHEADER bi;
    sw_u8 hdr[54], *buf;
    unsigned long st, size;
    int cw, ch, ok = 0;
    HANDLE f;
    DWORD done;
    if (!w || !screen_readable())
        return w ? -1 : 0;
    UpdateWindow(w);
    GetWindowRect(w, &r);
    cw = r.right - r.left;
    ch = r.bottom - r.top;
    st = stride24(cw);
    size = st * (unsigned long)ch;
    buf = (sw_u8 *)mem_alloc(0, size);
    if (!buf)
        return 0;
    sdc = GetDC(NULL);
    mdc = CreateCompatibleDC(sdc);
    bm = CreateCompatibleBitmap(sdc, cw, ch);
    if (mdc && bm) {
        oldbm = (HBITMAP)SelectObject(mdc, bm);
        BitBlt(mdc, 0, 0, cw, ch, sdc, r.left, r.top, SRCCOPY);
        SelectObject(mdc, oldbm);
        memset(&bi, 0, sizeof(bi));
        bi.biSize = sizeof(bi);
        bi.biWidth = cw;
        bi.biHeight = ch;                   /* bottom-up, as the file */
        bi.biPlanes = 1;
        bi.biBitCount = 24;
        bi.biCompression = BI_RGB;
        ok = GetDIBits(mdc, bm, 0, (UINT)ch, buf, (BITMAPINFO *)&bi, DIB_RGB_COLORS) == ch;
    }
    if (bm)
        DeleteObject(bm);
    if (mdc)
        DeleteDC(mdc);
    ReleaseDC(NULL, sdc);
    if (ok) {
        f = CreateFileA(name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        ok = f != INVALID_HANDLE_VALUE;
        if (ok) {
            memset(hdr, 0, sizeof(hdr));
            hdr[0] = 'B';
            hdr[1] = 'M';
            put32(hdr + 2, 54 + size);
            put32(hdr + 10, 54);
            put32(hdr + 14, 40);
            put32(hdr + 18, (unsigned long)cw);
            put32(hdr + 22, (unsigned long)ch);
            hdr[26] = 1;
            hdr[28] = 24;
            put32(hdr + 34, size);
            ok = WriteFile(f, hdr, 54, &done, NULL) && WriteFile(f, buf, size, &done, NULL) && done == size;
            CloseHandle(f);
        }
    }
    mem_free(0, buf, size);
    if (ok)
        log_line("dlwin shot: %s, %dx%d", name, cw, ch);
    return ok;
}

static int shot(const char *name, int src)
{
    sw_u8 hdr[54];
    unsigned long st = stride24(G.vw), bst = stride24(G.band_w), size;
    sw_u8 *buf, *rowbuf;
    HANDLE f;
    DWORD done;
    int y, ok = 1, rows = G.band_h < 64 ? G.band_h : 64;
    if (G.vw <= 0 || G.vh <= 0)
        return 0;
    if (src != SRC_RENDER)
        UpdateWindow(G.view);
    buf = (sw_u8 *)mem_alloc(0, bst * (unsigned long)rows);
    rowbuf = (sw_u8 *)mem_alloc(0, st * (unsigned long)rows);
    if (!buf || !rowbuf) {
        mem_free(0, buf, bst * (unsigned long)rows);
        mem_free(0, rowbuf, st * (unsigned long)rows);
        return 0;
    }
    f = CreateFileA(name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        mem_free(0, buf, bst * (unsigned long)rows);
        mem_free(0, rowbuf, st * (unsigned long)rows);
        return 0;
    }
    size = st * (unsigned long)G.vh;
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'B';
    hdr[1] = 'M';
    put32(hdr + 2, 54 + size);
    put32(hdr + 10, 54);
    put32(hdr + 14, 40);
    put32(hdr + 18, (unsigned long)G.vw);
    put32(hdr + 22, (unsigned long)G.vh);
    hdr[26] = 1;
    hdr[28] = 24;
    put32(hdr + 34, size);
    WriteFile(f, hdr, 54, &done, NULL);
    memset(rowbuf, 0, st * (unsigned long)rows);
    for (y = 0; y < G.vh && ok; y += rows) {
        int n = G.vh - y < rows ? G.vh - y : rows, j, x;
        for (x = 0; x < G.vw && ok; x += G.band_w) {
            int w = tile_w(x);
            fill_band(x, y, w, n, src);
            ok = band_rows(buf, n);
            for (j = 0; j < n && ok; j++)
                memcpy(rowbuf + (unsigned long)j * st + 3UL * x, buf + (unsigned long)j * bst, 3UL * w);
        }
        for (j = 0; j < n && ok; j++) {
            /* bottom-up file: image row y + j */
            SetFilePointer(f, (LONG)(54 + (unsigned long)(G.vh - 1 - (y + j)) * st), NULL, FILE_BEGIN);
            if (!WriteFile(f, rowbuf + (unsigned long)j * st, st, &done, NULL) || done != st)
                ok = 0;
        }
    }
    CloseHandle(f);
    mem_free(0, buf, bst * (unsigned long)rows);
    mem_free(0, rowbuf, st * (unsigned long)rows);
    return ok;
}

/* Whether the screen can be read back: a pixel of the viewport written, read
 * and restored. Some display drivers return black (GetPixel) or nothing
 * useful (BitBlt) from the screen; capture is then not available. */
static int screen_readable(void)
{
    HDC dc = GetDC(G.view);
    COLORREF old = GetPixel(dc, 0, 0), a, b;
    SetPixel(dc, 0, 0, RGB(0x12, 0x34, 0x56));
    a = GetPixel(dc, 0, 0);
    SetPixel(dc, 0, 0, RGB(0x65, 0x43, 0x21));
    b = GetPixel(dc, 0, 0);
    SetPixel(dc, 0, 0, old);
    ReleaseDC(G.view, dc);
    InvalidateRect(G.view, NULL, FALSE);
    UpdateWindow(G.view);
    /* within the display's color depth: 5-bit channels lose the low bits */
    return a != b && (a & 0xF8F8F8UL) == (RGB(0x12, 0x34, 0x56) & 0xF8F8F8UL);
}

/* The window (screen or shadow) against an offscreen rendering; returns
 * the number of different pixels, or -1 if it could not compare. */
static long compare(int src, int *fx, int *fy)
{
    unsigned long bst = G.bpp == 8 ? ((unsigned long)G.band_w + 1) & ~1UL : stride24(G.band_w);
    sw_u8 *a, *b;
    long diff = 0;
    int y, rows = CHUNK;
    if (G.band_h < rows)
        return -1;
    UpdateWindow(G.view);
    a = (sw_u8 *)mem_alloc(0, bst * rows);
    b = (sw_u8 *)mem_alloc(0, bst * rows);
    if (!a || !b) {
        mem_free(0, a, bst * rows);
        mem_free(0, b, bst * rows);
        return -1;
    }
    *fx = *fy = -1;
    for (y = 0; y < G.vh; y += rows) {
        int n = G.vh - y < rows ? G.vh - y : rows, j, x, x0;
        for (x0 = 0; x0 < G.vw; x0 += G.band_w) {
            int w = tile_w(x0);
            /* at 8 bits the raw device indices, both drawn through the same
               drawing palette (D-110): a 24-bit read-back through GetDIBits
               converts the same indices differently between reads */
            fill_band(x0, y, w, n, src);
            if (G.bpp == 8)
                GetBitmapBits(G.band, (LONG)(bst * (unsigned long)n), a);
            else
                band_rows(a, n);
            fill_band(x0, y, w, n, SRC_RENDER);
            if (G.bpp == 8)
                GetBitmapBits(G.band, (LONG)(bst * (unsigned long)n), b);
            else
                band_rows(b, n);
            for (j = 0; j < n; j++)
                for (x = 0; x < w; x++) {
                    unsigned long o = (unsigned long)j * bst + (G.bpp == 8 ? (unsigned long)x : 3UL * x);
                    const sw_u8 *p = a + o, *q = b + o;
                    if (G.bpp == 8 ? *p != *q : (p[0] != q[0] || p[1] != q[1] || p[2] != q[2])) {
                        if (diff == 0) {
                            *fx = x0 + x;
                            *fy = y + j;
                        }
                        diff++;
                    }
                }
        }
    }
    mem_free(0, a, bst * rows);
    mem_free(0, b, bst * rows);
    return diff;
}

/* ---------------------------------------------------------------- script */

/* 1 started, 0 the script cannot be read, -1 no memory for the test-mode workspace */
int script_start(const char *path)
{
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD n = 0;
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    tw = (struct tws *)VirtualAlloc(NULL, sizeof(struct tws), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!tw) {
        CloseHandle(f);
        log_line("error: no memory for the %lu-byte test-mode workspace", (unsigned long)sizeof(struct tws));
        return -1;
    }
    ReadFile(f, tw->script, sizeof(tw->script) - 1, &n, NULL);
    CloseHandle(f);
    tw->script[n] = 0;
    line_at = tw->script;
    SetTimer(G.frame, 1, 300000UL, NULL);
    PostMessageA(G.frame, WM_APP_SCRIPT, 0, 0);
    return 1;
}

static char *word(char **p)
{
    char *s = *p, *a;
    while (*s == ' ' || *s == '\t')
        s++;
    if (!*s)
        return 0;
    a = s;
    while (*s && *s != ' ' && *s != '\t')
        s++;
    if (*s)
        *s++ = 0;
    *p = s;
    return a;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static long num(char **p)
{
    char *w = word(p);
    long v = 0, sign = 1;
    if (!w)
        return 0;
    if (*w == '-') {
        sign = -1;
        w++;
    }
    while (*w >= '0' && *w <= '9')
        v = v * 10 + (*w++ - '0');
    return sign * v;
}

static void fail(const char *what)
{
    G.errors++;
    log_line("FAIL: %s", what);
}

void test_fail(const char *what)
{
    fail(what);
}

/* ------------------------------------------------------- downloads
 * "dl save NAME [cancelat N] [failat N]" answers the next offers with NAME
 * in the working directory (the Save dialog is not shown in test mode),
 * "dl dialog NAME" opens the real Save dialog and types NAME into it,
 * "dl decline" declines them, "dl none" leaves them unanswered. cancelat:
 * the user's Cancel once N bytes are written; failat: a simulated write
 * failure at byte N. */
static int dl_mode;                 /* 0 none, 1 save, 2 decline, 3 dialog */
static int dialog_tries;
static unsigned long dl_cancel_at, dl_fail_at;

int test_dl_choice(char *path)
{
    char *f;
    if (!tw)
        return -1;          /* no script running: no answer */
    if (dl_mode == 2)
        return 0;
    if (dl_mode == 3) {
        dialog_tries = 0;
        SetTimer(G.frame, TIMER_DIALOG, 300, NULL);
        return 2;
    }
    if (dl_mode != 1)
        return -1;
    if (!GetFullPathNameA(tw->dl_name, MAX_PATH, path, &f))
        return 0;
    log_line("download: the script saves to %s", tw->dl_name);
    return 1;
}

/* The Save dialog is open (its own message loop dispatches this timer):
   the name goes into its file-name field (edt1 in the Windows 95 and 98
   Explorer-style dialog, cmb13 in later ones), then OK. */
void test_dialog_timer(void)
{
    char full[MAX_PATH], *f;
    HWND d = GetLastActivePopup(G.frame), e;
    KillTimer(G.frame, TIMER_DIALOG);
    if (!tw)
        return;
    if (d == G.frame || !d) {
        if (++dialog_tries < 40)
            SetTimer(G.frame, TIMER_DIALOG, 300, NULL);
        else
            fail("dialog: the Save dialog did not open");
        return;
    }
    e = GetDlgItem(d, 0x47C);
    if (!e)
        e = GetDlgItem(d, 0x480);
    if (!e || !GetFullPathNameA(tw->dl_name, MAX_PATH, full, &f)) {
        fail("dialog: no file-name field");
        PostMessageA(d, WM_COMMAND, IDCANCEL, 0);
        return;
    }
    SetWindowTextA(e, full);
    log_line("dialog: the Save dialog is open; typing the name and pressing OK");
    PostMessageA(d, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), (LPARAM)GetDlgItem(d, IDOK));
}

/* "settings EXPECT TRANSPORT SERVER PORT HOME" ("-" = empty): the real
   Connection dialog, filled by a timer as the user would, then OK. EXPECT
   ok: it closes and the settings apply; bad: it stays open showing an
   error, and the script presses Cancel. */
static int set_step, set_plain;
static void settings_measure(HWND d);

void test_settings_tick(HWND d)
{
    if (!tw)
        return;
    if (set_step == 10) {
        settings_measure(d);
        set_step = 2;
        PostMessageA(d, WM_COMMAND, IDCANCEL, 0);
        return;
    }
    if (set_step == 0) {
        settings_fill(d, set_plain, tw->set_server, tw->set_port, tw->set_home);
        set_step = 1;
        PostMessageA(d, WM_COMMAND, IDOK, 0);
    } else if (set_step == 1) {
        settings_error(d, tw->set_err, sizeof(tw->set_err));
        log_line("settings: the dialog stays open: %s", tw->set_err);
        set_step = 2;
        PostMessageA(d, WM_COMMAND, IDCANCEL, 0);
    }
}

int test_settings_confirm(void)
{
    log_line("settings: a download is open; the script confirms the change");
    return 1;
}

static void dash_copy(char *out, const char *w, int cap)
{
    out[0] = 0;
    if (w && lstrcmpA(w, "-") && lstrlenA(w) < cap)
        lstrcpyA(out, w);
}

int test_dl_fail_due(unsigned long written, unsigned long n)
{
    return dl_fail_at && written + n > dl_fail_at - 1;
}

int test_dl_cancel_due(unsigned long written)
{
    return dl_cancel_at && written >= dl_cancel_at;
}


/* CRC-32 (the zlib polynomial) and length of a file, read 4 KiB at a time:
   0 if it cannot be opened */
static int file_crc(const char *name, unsigned long *len, unsigned long *crc)
{
    unsigned char *b = tw->crc_buf;
    HANDLE h;
    DWORD got;
    unsigned long c = 0xFFFFFFFFUL, i;
    if (!tw->crc_table[1]) {
        for (i = 0; i < 256; i++) {
            unsigned long v = i;
            int k;
            for (k = 0; k < 8; k++)
                v = v & 1 ? 0xEDB88320UL ^ (v >> 1) : v >> 1;
            tw->crc_table[i] = v;
        }
    }
    h = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    *len = 0;
    while (ReadFile(h, b, sizeof(tw->crc_buf), &got, NULL) && got) {
        for (i = 0; i < got; i++)
            c = tw->crc_table[(c ^ b[i]) & 0xFF] ^ (c >> 8);
        *len += got;
    }
    CloseHandle(h);
    *crc = c ^ 0xFFFFFFFFUL;
    return 1;
}

static unsigned long hexnum(char **p)
{
    char *w = word(p);
    unsigned long v = 0;
    while (w && *w) {
        int c = *w++;
        v = v * 16 + (unsigned long)(c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10);
    }
    return v;
}

static void open_fixture(const char *url)
{
    if (G.net) {
        mark = G.net_events;
        sww_navigate(url);
        return;
    }
    if (!sww_navigate(url)) {
        fail("fixture could not be opened");
        return;
    }
    doc_feed(1);
    UpdateWindow(G.view);
}

static void size_viewport(int w, int h)
{
    RECT fr, vr;
    GetWindowRect(G.frame, &fr);
    GetClientRect(G.view, &vr);
    SetWindowPos(G.frame, NULL, 0, 0, (fr.right - fr.left) + (w - vr.right),
                 (fr.bottom - fr.top) + (h - vr.bottom), SWP_NOZORDER);
    UpdateWindow(G.frame);
    log_line("size: viewport %dx%d (asked %dx%d)", G.vw, G.vh, w, h);
    if (G.vw != w || G.vh != h)
        log_line("note: the screen cannot hold the requested viewport");
    if (G.shadow_dc && !shadow_make())
        fail("shadow: not recreated");
}

/* ---------------------------------------------------------------- palette */

static const char *table_name(int t)
{
    return t == PC_TABLE_INDEX ? "index" : "colours";
}

static void palette_state(void)
{
    const pal_stats *s = pal_get_stats();
    const pc_cache *c = pal_get_cache();
    if (!pal_active()) {
        log_line("palette: inactive (%d bits): solid colours RGB, PAL8 with colour tables", G.bpp);
        return;
    }
    log_line("palette: identity from %s, generation %lu, %s; realized %lu foreground, %lu background; "
             "%lu verifications, %lu verified; last: %d system entries equal, %d indices show their colour, "
             "%d on their own entry",
             pal_from_halftone() ? "halftone" : "stand-in layout", pal_generation(),
             pal_verified() ? "verified" : "not verified", s->realized_fg, s->realized_bg, s->verifications,
             s->verified_ok, s->same, s->ok, s->strict);
    log_line("palette: PAL8 table now %s; PAL8 draws %lu index, %lu colours; lookups cached %u, "
             "%lu hits, %lu misses, %lu clears, %lu resets; GDI objects live %ld",
             table_name(draw_pal8_table()), G.pal8_index_draws, G.pal8_colour_draws, c->n, c->hits, c->misses,
             c->clears, c->resets, G.gdi_live);
    log_line("palette: drawing palette %s (serial %lu); system-colour palettes built %lu, kept %lu",
             pal_background() ? "system colours" : "identity", pal_serial(), s->bg_built, s->bg_kept);
}

static void palette_reinit(int fallback)
{
    HDC screen = GetDC(NULL);
    pal_init(screen, G.memdc, fallback);
    ReleaseDC(NULL, screen);
    if (G.shadow_dc)
        pal_select_memory(G.shadow_dc);
    pal_realize(G.view, GetForegroundWindow() == G.frame);
    InvalidateRect(G.view, NULL, FALSE);
    UpdateWindow(G.view);
}

static void palette_bench(long n)
{
    struct ib256 *ib = &tw->bench_ib;
    struct cb256 *cb = &tw->bench_cb;
    sw_u8 *img = tw->bench_img;
    pc_rgb col[256];
    unsigned long us[2];
    LONGLONG t;
    long i;
    int k, x, y;
    for (y = 0; y < 16; y++)
        for (x = 0; x < 640; x++)
            img[y * 640 + x] = (sw_u8)((x / 3 + y * 7) & 255);
    draw_session_colours(col);
    memset(ib, 0, sizeof(*ib));
    ib->h.biSize = sizeof(BITMAPINFOHEADER);
    ib->h.biWidth = 640;
    ib->h.biHeight = 16;
    ib->h.biPlanes = 1;
    ib->h.biBitCount = 8;
    ib->h.biCompression = BI_RGB;
    ib->h.biClrUsed = 256;
    cb->h = ib->h;
    for (k = 0; k < 256; k++) {
        ib->idx[k] = (WORD)k;
        cb->c[k].rgbRed = col[k].r;
        cb->c[k].rgbGreen = col[k].g;
        cb->c[k].rgbBlue = col[k].b;
        cb->c[k].rgbReserved = 0;
    }
    SetViewportOrgEx(G.memdc, 0, 0, NULL);
    for (k = 0; k < 2; k++) {
        t = clock_now();
        for (i = 0; i < n; i++)
            SetDIBitsToDevice(G.memdc, 0, 0, 640, 16, 0, 0, 0, 16, img,
                              k ? (BITMAPINFO *)cb : (BITMAPINFO *)ib, k ? DIB_RGB_COLORS : DIB_PAL_COLORS);
        us[k] = clock_us(t);
    }
    log_line("palette bench: %ld draws of 640x16 PAL8: index table %lu us each, colour table %lu us each",
             n, us[0] / (unsigned long)n, us[1] / (unsigned long)n);
    InvalidateRect(G.view, NULL, FALSE);
    UpdateWindow(G.view);
}

/* RGB555 images on a palette display: does GDI's conversion depend on how an
 * image is sliced into calls, or on where it lands? Report only (2.5e
 * diagnosis): every count compares raw device pixels of the same image drawn
 * in two ways. */
#define DG_BW 224              /* scratch bitmap: room for shifts */
#define DG_BH 128
static struct {
    BITMAPINFOHEADER h;
    DWORD pad[4];
} dgh;

static void dg_draw(int x, int y, int r0, int r1)
{
    /* rows r0..r1-1 of the top-down image, as draw_image slices them */
    dgh.h.biHeight = r1 - r0;
    SetDIBitsToDevice(G.memdc, x, y + r0, DG_W, (DWORD)(r1 - r0), 0, 0, 0, (UINT)(r1 - r0),
                      tw->dg_img + (unsigned long)(DG_H - r1) * DG_W * 2, (BITMAPINFO *)&dgh, DIB_RGB_COLORS);
}

static void dg_clear(void)
{
    RECT r;
    r.left = r.top = 0;
    r.right = DG_BW;
    r.bottom = DG_BH;
    SetBkColor(G.memdc, pal_color(0, 0, 0));
    ExtTextOutA(G.memdc, 0, 0, ETO_OPAQUE, &r, "", 0, NULL);
}

/* differing pixels of the image area between a (at ax, ay) and b (at bx, by) */
static long dg_diff(const sw_u8 *a, int ax, int ay, const sw_u8 *b, int bx, int by, int bpp)
{
    long d = 0;
    int x, y, k;
    for (y = 0; y < DG_H; y++)
        for (x = 0; x < DG_W; x++)
            for (k = 0; k < bpp; k++)
                if (a[((long)(ay + y) * DG_BW + ax + x) * bpp + k] != b[((long)(by + y) * DG_BW + bx + x) * bpp + k]) {
                    d++;
                    break;
                }
    return d;
}

/* The RGB555 gradient of palette rgbdiag, bottom-up, and its header. */
static void dg_init(void)
{
    int x, y;
    for (y = 0; y < DG_H; y++)
        for (x = 0; x < DG_W; x++) {
            unsigned r = (unsigned)(x * 31 / (DG_W - 1)), g = (unsigned)(y * 31 / (DG_H - 1)),
                     b = (unsigned)((x + y) * 31 / (DG_W + DG_H - 2));
            unsigned v = (r << 10) | (g << 5) | b;
            sw_u8 *p = tw->dg_img + ((unsigned long)(DG_H - 1 - y) * DG_W + x) * 2;   /* bottom-up */
            p[0] = (sw_u8)(v & 255);
            p[1] = (sw_u8)(v >> 8);
        }
    memset(&dgh, 0, sizeof(dgh));
    dgh.h.biSize = sizeof(BITMAPINFOHEADER);
    dgh.h.biWidth = DG_W;
    dgh.h.biPlanes = 1;
    dgh.h.biBitCount = 16;
    dgh.h.biCompression = BI_RGB;
}

static int chan_err(const PALETTEENTRY *s, int r, int g, int b)
{
    int e = s->peRed > r ? s->peRed - r : r - s->peRed, k;
    k = s->peGreen > g ? s->peGreen - g : g - s->peGreen;
    if (k > e)
        e = k;
    k = s->peBlue > b ? s->peBlue - b : b - s->peBlue;
    return k > e ? k : e;
}

static void sys_entries(PALETTEENTRY *pe, pc_rgb *sys)
{
    HDC s = GetDC(NULL);
    int i;
    GetSystemPaletteEntries(s, 0, 256, pe);
    ReleaseDC(NULL, s);
    for (i = 0; i < 256; i++) {
        sys[i].r = pe[i].peRed;
        sys[i].g = pe[i].peGreen;
        sys[i].b = pe[i].peBlue;
    }
}

/* Solid colours (fills and text) through the drawing palette now in use:
 * every pixel must show the nearest system colour of its fill or text colour,
 * in the foreground and in the background (D-110), and the glyphs must
 * actually be in the bitmap: at least SOLID_MIN_GLYPH pixels of the text
 * colour per pair. The band's DC draws text at its baseline (TA_BASELINE,
 * draw.c), so the text is placed at the font's ascent below the top. */
#define SOLID_MIN_GLYPH 20

static void palette_solid(void)
{
    static const sw_u8 pairs[][6] = {
        { 0, 0, 0, 255, 255, 255 }, { 31, 58, 95, 238, 240, 244 }, { 0, 51, 153, 255, 255, 255 },
        { 200, 40, 40, 250, 240, 200 }, { 90, 90, 90, 220, 230, 210 }, { 10, 120, 60, 255, 250, 240 },
        { 128, 0, 128, 192, 192, 192 }, { 240, 200, 30, 20, 20, 90 } };
    PALETTEENTRY *pe = tw->solid_pe;
    sw_u8 *raw = tw->solid_raw;
    pc_rgb sys[256];
    TEXTMETRICA tm;
    HDC screen;
    HBITMAP bm, old;
    HFONT oldf;
    POINT org;
    RECT r;
    int k, bad = 0, thin = 0, alike = 0, i, base, fewest = SOLID_W * SOLID_H;
    if (G.bpp != 8 || !pal_active()) {
        log_line("palette solid: skipped (not a palette display)");
        return;
    }
    sys_entries(pe, sys);
    screen = GetDC(NULL);
    bm = (HBITMAP)gdi_new(CreateCompatibleBitmap(screen, SOLID_W, SOLID_H));
    ReleaseDC(NULL, screen);
    if (!bm) {
        fail("palette solid: no bitmap");
        return;
    }
    old = (HBITMAP)SelectObject(G.memdc, bm);
    oldf = (HFONT)SelectObject(G.memdc, GetStockObject(ANSI_VAR_FONT));
    GetTextMetricsA(G.memdc, &tm);
    SetViewportOrgEx(G.memdc, 0, 0, &org);
    base = 2 + (int)tm.tmAscent;   /* the baseline: glyphs from row 2 down */
    r.left = r.top = 0;
    r.right = SOLID_W;
    r.bottom = SOLID_H;
    for (k = 0; k < (int)(sizeof(pairs) / sizeof(pairs[0])); k++) {
        const sw_u8 *c = pairs[k];
        int t = pc_nearest(sys, c[0], c[1], c[2]), b = pc_nearest(sys, c[3], c[4], c[5]), nt = 0;
        int same = sys[t].r == sys[b].r && sys[t].g == sys[b].g && sys[t].b == sys[b].b;
        SetTextColor(G.memdc, pal_color(c[0], c[1], c[2]));
        SetBkColor(G.memdc, pal_color(c[3], c[4], c[5]));
        ExtTextOutA(G.memdc, 2, base, ETO_OPAQUE, &r, "MWMW", 4, NULL);
        SelectObject(G.memdc, old);
        GetBitmapBits(bm, sizeof(tw->solid_raw), raw);
        SelectObject(G.memdc, bm);
        for (i = 0; i < SOLID_W * SOLID_H; i++) {
            const pc_rgb *s = &sys[raw[i]];
            int is_t = s->r == sys[t].r && s->g == sys[t].g && s->b == sys[t].b;
            int is_b = s->r == sys[b].r && s->g == sys[b].g && s->b == sys[b].b;
            if (is_t && !is_b)
                nt++;
            if (!is_t && !is_b)
                bad++;
        }
        if (same)
            alike++;    /* both nearest colours equal: glyphs cannot be told apart */
        else {
            if (nt < fewest)
                fewest = nt;
            if (nt < SOLID_MIN_GLYPH)
                thin++;
        }
    }
    SetViewportOrgEx(G.memdc, org.x, org.y, NULL);
    SelectObject(G.memdc, oldf);
    SelectObject(G.memdc, old);
    gdi_delete(bm);
    log_line("palette solid: %s drawing palette, %d fill and text colour pairs (font height %ld, baseline row %d): "
             "%d pixels not the nearest system colour of their fill or text colour; glyph pixels in the text "
             "colour at least %d per pair, %d pairs below %d, %d pairs with equal nearest colours",
             pal_background() ? "system-colour" : "identity", k, (long)tm.tmHeight, base, bad,
             fewest == SOLID_W * SOLID_H ? 0 : fewest, thin, SOLID_MIN_GLYPH, alike);
    if (bad)
        fail("palette solid: fills or text not drawn in the nearest available colour");
    else if (thin || alike == k || tm.tmHeight + 2 > SOLID_H)
        fail("palette solid: the glyphs were not sampled");
}

/* RGB555 images through the drawing palette now in use: the largest channel
 * error of the shown colour against the source. GDI's own conversion is not a
 * pure nearest-colour search (BENCHMARKS, 2.5e), so the bound is the largest
 * error of the nearest system colours plus the excess GDI showed through the
 * identity palette in the foreground ("ref"). A stale mapping exceeds it. */
static int rgb_excess = -1;

static void palette_rgbnear(const char *mode)
{
    PALETTEENTRY *pe = tw->near_pe;
    pc_rgb sys[256];
    unsigned long size = (unsigned long)DG_W * DG_H;
    sw_u8 *raw;
    HDC screen;
    HBITMAP bm, old;
    POINT org;
    int x, y, max_shown = 0, max_near = 0, excess = 0, notnear = 0;
    if (G.bpp != 8 || !pal_active()) {
        log_line("palette rgbnear: skipped (not a palette display)");
        return;
    }
    dg_init();
    sys_entries(pe, sys);
    raw = (sw_u8 *)mem_alloc(0, size);
    screen = GetDC(NULL);
    bm = (HBITMAP)gdi_new(CreateCompatibleBitmap(screen, DG_W, DG_H));
    ReleaseDC(NULL, screen);
    if (!raw || !bm) {
        mem_free(0, raw, size);
        gdi_delete(bm);
        fail("palette rgbnear: no memory");
        return;
    }
    old = (HBITMAP)SelectObject(G.memdc, bm);
    SetViewportOrgEx(G.memdc, 0, 0, &org);
    dgh.h.biHeight = DG_H;
    SetDIBitsToDevice(G.memdc, 0, 0, DG_W, DG_H, 0, 0, 0, DG_H, tw->dg_img, (BITMAPINFO *)&dgh, DIB_RGB_COLORS);
    SetViewportOrgEx(G.memdc, org.x, org.y, NULL);
    SelectObject(G.memdc, old);
    GetBitmapBits(bm, (LONG)size, raw);
    gdi_delete(bm);
    for (y = 0; y < DG_H; y++)
        for (x = 0; x < DG_W; x++) {
            const sw_u8 *p = tw->dg_img + ((unsigned long)(DG_H - 1 - y) * DG_W + x) * 2;
            unsigned v = p[0] | (p[1] << 8);
            int r = (int)((v >> 10) & 31), g = (int)((v >> 5) & 31), b = (int)(v & 31), es, en, k;
            r = (r << 3) | (r >> 2);
            g = (g << 3) | (g >> 2);
            b = (b << 3) | (b >> 2);
            k = pc_nearest(sys, r, g, b);
            es = chan_err(&pe[raw[(unsigned long)y * DG_W + x]], r, g, b);
            en = chan_err(&pe[k], r, g, b);
            if (es > max_shown)
                max_shown = es;
            if (en > max_near)
                max_near = en;
            if (es - en > excess)
                excess = es - en;
            notnear += es != en;
        }
    mem_free(0, raw, size);
    log_line("palette rgbnear: %s drawing palette, %dx%d RGB555 gradient: largest channel error %d (nearest system "
             "colours %d), %d pixels not the nearest, largest excess %d",
             pal_background() ? "system-colour" : "identity", DG_W, DG_H, max_shown, max_near, notnear, excess);
    if (mode && !lstrcmpA(mode, "ref")) {
        rgb_excess = excess;
        log_line("palette rgbnear: reference excess %d", rgb_excess);
    } else if (mode && !lstrcmpA(mode, "check")) {
        if (rgb_excess < 0)
            fail("palette rgbnear: no reference");
        else if (max_shown > max_near + rgb_excess)
            fail("palette rgbnear: RGB image colours farther than the available colours allow");
    }
}

static void palette_rgbdiag(void)
{
    int bpp = (G.bpp + 7) / 8, x, y, i, sh;
    unsigned long size = (unsigned long)DG_BW * DG_BH * (unsigned long)bpp;
    sw_u8 *ref, *cur;
    HDC screen;
    HBITMAP bm, old;
    POINT org;
    static const int splits[] = { 1, 7, 16, 37, 64 };
    static const int shifts[] = { 1, 2, 3, 4, 8, 16 };
    char line[700];
    if (G.bpp != 8 && G.bpp != 16 && G.bpp != 24 && G.bpp != 32) {
        log_line("palette rgbdiag: skipped at %d bits", G.bpp);
        return;
    }
    dg_init();
    ref = (sw_u8 *)mem_alloc(0, size);
    cur = (sw_u8 *)mem_alloc(0, size);
    screen = GetDC(NULL);
    bm = (HBITMAP)gdi_new(CreateCompatibleBitmap(screen, DG_BW, DG_BH));
    ReleaseDC(NULL, screen);
    if (!ref || !cur || !bm) {
        fail("palette rgbdiag: no memory");
        mem_free(0, ref, size);
        mem_free(0, cur, size);
        gdi_delete(bm);
        return;
    }
    old = (HBITMAP)SelectObject(G.memdc, bm);
    SetViewportOrgEx(G.memdc, 0, 0, &org);
    /* reference: the whole image in one call at (0, 0) */
    dg_clear();
    dg_draw(0, 0, 0, DG_H);
    GetBitmapBits(bm, (LONG)size, ref);
    /* slicing: 16-row slices, and two parts split at row k, same place */
    dg_clear();
    for (y = 0; y < DG_H; y += 16)
        dg_draw(0, 0, y, y + 16 < DG_H ? y + 16 : DG_H);
    GetBitmapBits(bm, (LONG)size, cur);
    wsprintfA(line, "palette rgbdiag: %dx%d RGB555 gradient at %d bits; slicing: 16-row slices %ld pixels differ from one call;",
              DG_W, DG_H, G.bpp, dg_diff(ref, 0, 0, cur, 0, 0, bpp));
    for (i = 0; i < (int)(sizeof(splits) / sizeof(splits[0])); i++) {
        dg_clear();
        dg_draw(0, 0, 0, splits[i]);
        dg_draw(0, 0, splits[i], DG_H);
        GetBitmapBits(bm, (LONG)size, cur);
        wsprintfA(line + lstrlenA(line), " split at %d: %ld;", splits[i], dg_diff(ref, 0, 0, cur, 0, 0, bpp));
    }
    log_line("%s", line);
    /* position: the whole image one call, shifted down and right */
    lstrcpyA(line, "palette rgbdiag: position: whole image moved by");
    for (i = 0; i < (int)(sizeof(shifts) / sizeof(shifts[0])); i++) {
        long dy, dx;
        sh = shifts[i];
        dg_clear();
        dg_draw(0, sh, 0, DG_H);
        GetBitmapBits(bm, (LONG)size, cur);
        dy = dg_diff(ref, 0, 0, cur, 0, sh, bpp);
        dg_clear();
        dg_draw(sh, 0, 0, DG_H);
        GetBitmapBits(bm, (LONG)size, cur);
        dx = dg_diff(ref, 0, 0, cur, sh, 0, bpp);
        wsprintfA(line + lstrlenA(line), " %d rows %ld, %d columns %ld;", sh, dy, sh, dx);
    }
    log_line("%s", line);
    /* the mapping: is each pixel the nearest system colour of its source? */
    if (G.bpp == 8 && pal_active()) {
        PALETTEENTRY *pe = tw->diag_pe;
        pc_rgb sys[256];
        long notnear = 0, distinct = 0;
        sw_u8 *seen = tw->diag_seen;
        HDC s2 = GetDC(NULL);
        GetSystemPaletteEntries(s2, 0, 256, pe);
        ReleaseDC(NULL, s2);
        for (i = 0; i < 256; i++) {
            sys[i].r = pe[i].peRed;
            sys[i].g = pe[i].peGreen;
            sys[i].b = pe[i].peBlue;
            seen[i] = 0;
        }
        for (y = 0; y < DG_H; y++)
            for (x = 0; x < DG_W; x++) {
                const sw_u8 *p = tw->dg_img + ((unsigned long)(DG_H - 1 - y) * DG_W + x) * 2;
                unsigned v = p[0] | (p[1] << 8);
                int r = (int)((v >> 10) & 31), g = (int)((v >> 5) & 31), b = (int)(v & 31), k, got;
                r = (r << 3) | (r >> 2);
                g = (g << 3) | (g >> 2);
                b = (b << 3) | (b >> 2);
                got = ref[(long)y * DG_BW + x];
                k = pc_nearest(sys, r, g, b);
                if (sys[got].r != sys[k].r || sys[got].g != sys[k].g || sys[got].b != sys[k].b)
                    notnear++;
                if (!seen[got]) {
                    seen[got] = 1;
                    distinct++;
                }
            }
        log_line("palette rgbdiag: mapping: %ld of %d pixels not the nearest system colour of their source, %ld distinct indices",
                 notnear, DG_W * DG_H, distinct);
    }
    SetViewportOrgEx(G.memdc, org.x, org.y, NULL);
    SelectObject(G.memdc, old);
    gdi_delete(bm);
    mem_free(0, ref, size);
    mem_free(0, cur, size);
}

/* The client's own path on the document shown: viewport rows y0..y0+n drawn
 * as one area, and as two areas split at row k (as when a scroll exposes a
 * strip and the rest was drawn before): differing pixels. Report only. */
/* The band's top rows, n of them, row bytes each, top first: the compatible
 * bitmap through GetBitmapBits, a DIB section band (masks, D-117) from its
 * bottom-up pixels, whose layout GetBitmapBits does not promise. */
static void band_top_rows(sw_u8 *dst, int n, unsigned long row)
{
    int j;
    if (!G.band_bits) {
        GetBitmapBits(G.band, (LONG)(row * (unsigned long)n), dst);
        return;
    }
    mask_flush();
    for (j = 0; j < n; j++)
        memcpy(dst + row * (unsigned long)j, G.band_bits + (long)(G.band_h - 1 - j) * G.band_stride, row);
}

static void palette_seams(void)
{
    int bpp = (G.bpp + 7) / 8, w = G.vw < G.band_w ? G.vw : G.band_w, n = 96, j, i, y0;
    unsigned long row = (unsigned long)G.band_w * (unsigned long)bpp, size = row * (unsigned long)n;
    sw_u8 *a, *b;
    static const int ks[] = { 1, 16, 37 };
    char line[700];
    RECT r;
    if (!G.s || !sw_session_document(G.s) || G.band_h < n || (G.band_w * bpp) % 2) {
        log_line("palette seams: skipped (no document, or the band is too small)");
        return;
    }
    a = (sw_u8 *)mem_alloc(0, size);
    b = (sw_u8 *)mem_alloc(0, size);
    if (!a || !b) {
        mem_free(0, a, size);
        mem_free(0, b, size);
        fail("palette seams: no memory");
        return;
    }
    lstrcpyA(line, "palette seams: the document's rows drawn as one area and as two:");
    for (y0 = 0; y0 + n <= G.vh; y0 += 128) {
        r.left = 0;
        r.right = w;
        r.top = y0;
        r.bottom = y0 + n;
        draw_begin(&r);         /* the images of the whole area, for every part below */
        draw_area(&r);
        band_top_rows(a, n, row);
        for (i = 0; i < (int)(sizeof(ks) / sizeof(ks[0])); i++) {
            long d = 0;
            int x;
            /* the top part, then the rest drawn at the band's top and placed below */
            r.top = y0;
            r.bottom = y0 + ks[i];
            draw_area(&r);
            band_top_rows(b, ks[i], row);
            r.top = y0 + ks[i];
            r.bottom = y0 + n;
            draw_area(&r);
            band_top_rows(b + row * (unsigned long)ks[i], n - ks[i], row);
            for (j = 0; j < n; j++)
                for (x = 0; x < w * bpp; x++)
                    if (a[row * (unsigned long)j + (unsigned long)x] != b[row * (unsigned long)j + (unsigned long)x]) {
                        d++;
                        x += bpp - 1 - (x % bpp);
                    }
            wsprintfA(line + lstrlenA(line), " rows %d-%d split at +%d: %ld;", y0, y0 + n - 1, ks[i], d);
        }
        draw_end();
    }
    log_line("%s", line);
    mem_free(0, a, size);
    mem_free(0, b, size);
    InvalidateRect(G.view, NULL, FALSE);
    UpdateWindow(G.view);
}

/* ------------------------------------- 2.5e diagnosis: background remap */

/* Report only. Every variant draws indices 0-255 into a 256x1 bitmap of the
 * screen's format, reads the device indices back and grades them against the
 * declared colours and the current system palette: exact colour, own entry,
 * nearest available colour, stale (own entry although a closer colour
 * exists), largest channel error. */
static HBITMAP rm_bm;

static void rm_system(void)
{
    HDC s = GetDC(NULL);
    GetSystemPaletteEntries(s, 0, 256, tw->rm_sys);
    ReleaseDC(NULL, s);
}

static void rm_tables(const pc_rgb *decl, const sw_u8 *map)
{
    int i;
    memset(&tw->rm_ib, 0, sizeof(tw->rm_ib));
    tw->rm_ib.h.biSize = sizeof(BITMAPINFOHEADER);
    tw->rm_ib.h.biWidth = 256;
    tw->rm_ib.h.biHeight = 1;
    tw->rm_ib.h.biPlanes = 1;
    tw->rm_ib.h.biBitCount = 8;
    tw->rm_ib.h.biCompression = BI_RGB;
    tw->rm_ib.h.biClrUsed = 256;
    tw->rm_cb.h = tw->rm_ib.h;
    for (i = 0; i < 256; i++) {
        tw->rm_row[i] = (sw_u8)i;
        tw->rm_ib.idx[i] = (WORD)(map ? map[i] : i);
        tw->rm_cb.c[i].rgbRed = decl[i].r;
        tw->rm_cb.c[i].rgbGreen = decl[i].g;
        tw->rm_cb.c[i].rgbBlue = decl[i].b;
        tw->rm_cb.c[i].rgbReserved = 0;
    }
}

static long rm_sqd(const PALETTEENTRY *s, const pc_rgb *c)
{
    long dr = (long)s->peRed - c->r, dg = (long)s->peGreen - c->g, db = (long)s->peBlue - c->b;
    return dr * dr + dg * dg + db * db;
}

static int rm_chan(int a, int b)
{
    return a > b ? a - b : b - a;
}

/* grades rm_raw into text */
static void rm_grade(const pc_rgb *decl, char *out)
{
    int i, k, exact = 0, own = 0, nbest = 0, stale = 0, err = 0;
    for (i = 0; i < 256; i++) {
        const PALETTEENTRY *s = &tw->rm_sys[tw->rm_raw[i]];
        long d = rm_sqd(s, &decl[i]), best = d;
        int e = rm_chan(s->peRed, decl[i].r);
        if (rm_chan(s->peGreen, decl[i].g) > e)
            e = rm_chan(s->peGreen, decl[i].g);
        if (rm_chan(s->peBlue, decl[i].b) > e)
            e = rm_chan(s->peBlue, decl[i].b);
        for (k = 0; k < 256; k++)
            if (rm_sqd(&tw->rm_sys[k], &decl[i]) < best)
                best = rm_sqd(&tw->rm_sys[k], &decl[i]);
        exact += d == 0;
        own += tw->rm_raw[i] == i;
        nbest += d == best;
        stale += tw->rm_raw[i] == i && d > best;
        if (e > err)
            err = e;
    }
    wsprintfA(out, "exact %d, own entry %d, nearest %d, stale %d, error %d", exact, own, nbest, stale, err);
}

/* table 0: index table (rm_ib, DIB_PAL_COLORS), 1: colour table (rm_cb) */
static void rm_draw(HDC dc, int x, int y, int table)
{
    SetDIBitsToDevice(dc, x, y, 256, 1, 0, 0, 0, 1, tw->rm_row,
                      table ? (BITMAPINFO *)&tw->rm_cb : (BITMAPINFO *)&tw->rm_ib, table ? DIB_RGB_COLORS : DIB_PAL_COLORS);
}

/* through a memory DC (its palette as it is) */
static void rm_memory(HDC dc, int table)
{
    POINT org;
    HBITMAP old = (HBITMAP)SelectObject(dc, rm_bm);
    SetViewportOrgEx(dc, 0, 0, &org);
    rm_draw(dc, 0, 0, table);
    SetViewportOrgEx(dc, org.x, org.y, NULL);
    SelectObject(dc, old);
    if (GetBitmapBits(rm_bm, 256, tw->rm_raw) != 256)
        memset(tw->rm_raw, 0, sizeof(tw->rm_raw));
}

/* through the window's DC with palette pal realized (background unless fg),
 * then the window's device indices copied back: what the screen shows */
static void rm_window(HPALETTE pal, int fg, int table)
{
    HDC w = GetDC(G.view), m = CreateCompatibleDC(w);
    HPALETTE op = SelectPalette(w, pal, fg ? FALSE : TRUE);
    HBITMAP ob;
    RealizePalette(w);
    rm_draw(w, 0, 0, table);
    ob = (HBITMAP)SelectObject(m, rm_bm);
    BitBlt(m, 0, 0, 256, 1, w, 0, 0, SRCCOPY);
    SelectObject(m, ob);
    DeleteDC(m);
    SelectPalette(w, op, TRUE);
    ReleaseDC(G.view, w);
    if (GetBitmapBits(rm_bm, 256, tw->rm_raw) != 256)
        memset(tw->rm_raw, 0, sizeof(tw->rm_raw));
}

static void rm_line(const char *what, unsigned long us, HDC mem, HPALETTE wpal, int fg, const pc_rgb *decl,
                    int tables)
{
    char a[96], b[96];
    a[0] = b[0] = 0;
    if (tables & 1) {
        if (mem)
            rm_memory(mem, 0);
        else
            rm_window(wpal, fg, 0);
        rm_grade(decl, a);
    }
    if (tables & 2) {
        if (mem)
            rm_memory(mem, 1);
        else
            rm_window(wpal, fg, 1);
        rm_grade(decl, b);
    }
    log_line("palette remap: %s (%lu us): index table %s; colour table %s", what, us, a[0] ? a : "-", b[0] ? b : "-");
}

static HPALETTE rm_palette(const PALETTEENTRY *pe, int keep_flags)
{
    int i;
    tw->rm_lp.ver = 0x300;
    tw->rm_lp.n = 256;
    for (i = 0; i < 256; i++) {
        tw->rm_lp.e[i] = pe[i];
        if (!keep_flags)
            tw->rm_lp.e[i].peFlags = 0;
    }
    return (HPALETTE)gdi_new(CreatePalette((LOGPALETTE *)&tw->rm_lp));
}

static void palette_remap(void)
{
    PALETTEENTRY *pe = tw->remap_pe;
    const pc_rgb *decl = pal_entries();
    pc_rgb sys[256];
    HPALETTE h = pal_test_handle(), cp, mp, op;
    HDC screen, f;
    int fg = GetForegroundWindow() == G.frame, i, same = 0;
    unsigned long u1, u2, u3;
    LONGLONG t;
    if (G.bpp != 8 || !h) {
        log_line("palette remap: skipped (not a palette display)");
        return;
    }
    screen = GetDC(NULL);
    rm_bm = (HBITMAP)gdi_new(CreateCompatibleBitmap(screen, 256, 1));
    rm_system();
    for (i = 0; i < 256; i++)
        same += tw->rm_sys[i].peRed == decl[i].r && tw->rm_sys[i].peGreen == decl[i].g && tw->rm_sys[i].peBlue == decl[i].b;
    log_line("palette remap: %s; %d of 256 system entries equal to the identity palette", fg ? "foreground" : "background",
             same);
    rm_tables(decl, NULL);
    rm_line("band DC as is", 0, G.memdc, 0, 0, decl, 3);
    rm_line("window DC (shown)", 0, 0, h, fg, decl, 3);
    t = clock_now();
    RealizePalette(G.memdc);
    rm_line("band DC realized again", clock_us(t), G.memdc, 0, 0, decl, 3);
    t = clock_now();
    UnrealizeObject(h);
    u1 = clock_us(t);
    t = clock_now();
    RealizePalette(G.memdc);
    u2 = clock_us(t);
    log_line("palette remap: UnrealizeObject %lu us, then band DC realization %lu us", u1, u2);
    rm_line("band DC unrealized, realized", u1 + u2, G.memdc, 0, 0, decl, 3);
    t = clock_now();
    SelectPalette(G.memdc, (HPALETTE)GetStockObject(DEFAULT_PALETTE), TRUE);
    SelectPalette(G.memdc, h, TRUE);
    RealizePalette(G.memdc);
    rm_line("band DC palette reselected", clock_us(t), G.memdc, 0, 0, decl, 3);
    f = CreateCompatibleDC(screen);
    t = clock_now();
    op = SelectPalette(f, h, TRUE);
    RealizePalette(f);
    rm_line("fresh DC", clock_us(t), f, 0, 0, decl, 3);
    SelectPalette(f, op, TRUE);
    /* a new palette object with the same entries and flags */
    GetPaletteEntries(h, 0, 256, pe);
    t = clock_now();
    cp = rm_palette(pe, 1);
    op = SelectPalette(f, cp, TRUE);
    RealizePalette(f);
    u1 = clock_us(t);
    rm_line("fresh palette, fresh DC", u1, f, 0, 0, decl, 3);
    SelectPalette(f, op, TRUE);
    rm_line("fresh palette, window DC (shown)", 0, 0, cp, 0, decl, 3);
    t = clock_now();
    op = SelectPalette(G.memdc, cp, TRUE);
    RealizePalette(G.memdc);
    rm_line("fresh palette, band DC", clock_us(t), G.memdc, 0, 0, decl, 3);
    SelectPalette(G.memdc, h, TRUE);
    RealizePalette(G.memdc);
    /* explicit mapping: each declared colour to the nearest system entry,
       drawn as an index table through the palette as it is */
    t = clock_now();
    rm_system();
    for (i = 0; i < 256; i++) {
        sys[i].r = tw->rm_sys[i].peRed;
        sys[i].g = tw->rm_sys[i].peGreen;
        sys[i].b = tw->rm_sys[i].peBlue;
    }
    for (i = 0; i < 256; i++)
        tw->rm_map[i] = (sw_u8)pc_nearest(sys, decl[i].r, decl[i].g, decl[i].b);
    u3 = clock_us(t);
    rm_tables(decl, tw->rm_map);
    log_line("palette remap: explicit map built in %lu us (system palette read, 256 nearest searches)", u3);
    rm_line("explicit map, band DC", u3, G.memdc, 0, 0, decl, 1);
    {
        int follows = 0;
        for (i = 0; i < 256; i++)
            follows += tw->rm_raw[i] == tw->rm_map[i];
        log_line("palette remap: explicit map, band DC: %d of 256 indices landed on the chosen entry", follows);
    }
    rm_line("explicit map, window DC (shown)", u3, 0, h, fg, decl, 1);
    rm_tables(decl, NULL);
    /* a palette of the current system colours (flags 0): the colour table
       resolves to the nearest system colour, also for RGB images */
    t = clock_now();
    mp = rm_palette(tw->rm_sys, 0);
    op = SelectPalette(f, mp, TRUE);
    RealizePalette(f);
    u1 = clock_us(t);
    rm_line("system-colour palette, fresh DC", u1, f, 0, 0, decl, 2);
    SelectPalette(f, op, TRUE);
    rm_line("system-colour palette, window DC (shown)", 0, 0, mp, 0, decl, 2);
    DeleteDC(f);
    ReleaseDC(NULL, screen);
    gdi_delete(cp);
    gdi_delete(mp);
    gdi_delete(rm_bm);
    rm_bm = 0;
    /* the module's own state again, and the window's pixels */
    pal_realize(G.view, fg);
    log_line("palette remap: after: %s, %d of 256 indices show their colour", pal_verified() ? "verified" : "not verified",
             pal_get_stats()->ok);
    InvalidateRect(G.view, NULL, FALSE);
    UpdateWindow(G.view);
}

/* ------------------------------------ 2.5e diagnosis: RGB555 page compare */

#define RC_PAIRS 12
static struct {
    sw_u8 a, b;
    long n;
} rc_pair[RC_PAIRS];
static int rc_npairs;
static long rc_other;

/* raw device indices of the window (shadow) against a fresh rendering:
 * differing pixels, how many of them the same colour, bounding box, pairs */
static long rc_raw(const char *what)
{
    unsigned long row = (unsigned long)G.band_w;
    sw_u8 *a = (sw_u8 *)mem_alloc(0, row * CHUNK), *b = (sw_u8 *)mem_alloc(0, row * CHUNK);
    long d = 0, same = 0;
    int x0, y, j, x, k, bx0 = 32767, by0 = 32767, bx1 = -1, by1 = -1;
    char line[1024];
    if (!a || !b) {
        mem_free(0, a, row * CHUNK);
        mem_free(0, b, row * CHUNK);
        fail("palette rgbcmp: no memory");
        return -1;
    }
    rm_system();
    rc_npairs = 0;
    rc_other = 0;
    UpdateWindow(G.view);
    for (y = 0; y < G.vh; y += CHUNK) {
        int n = G.vh - y < CHUNK ? G.vh - y : CHUNK;
        for (x0 = 0; x0 < G.vw; x0 += G.band_w) {
            int w = tile_w(x0);
            fill_band(x0, y, w, n, SRC_SHADOW);
            GetBitmapBits(G.band, (LONG)(row * (unsigned long)n), a);
            fill_band(x0, y, w, n, SRC_RENDER);
            GetBitmapBits(G.band, (LONG)(row * (unsigned long)n), b);
            for (j = 0; j < n; j++)
                for (x = 0; x < w; x++) {
                    sw_u8 p = a[row * (unsigned long)j + (unsigned long)x], q = b[row * (unsigned long)j + (unsigned long)x];
                    if (p == q)
                        continue;
                    d++;
                    if (tw->rm_sys[p].peRed == tw->rm_sys[q].peRed && tw->rm_sys[p].peGreen == tw->rm_sys[q].peGreen
                        && tw->rm_sys[p].peBlue == tw->rm_sys[q].peBlue)
                        same++;
                    if (x0 + x < bx0)
                        bx0 = x0 + x;
                    if (x0 + x > bx1)
                        bx1 = x0 + x;
                    if (y + j < by0)
                        by0 = y + j;
                    if (y + j > by1)
                        by1 = y + j;
                    for (k = 0; k < rc_npairs; k++)
                        if (rc_pair[k].a == p && rc_pair[k].b == q)
                            break;
                    if (k < rc_npairs)
                        rc_pair[k].n++;
                    else if (rc_npairs < RC_PAIRS) {
                        rc_pair[k].a = p;
                        rc_pair[k].b = q;
                        rc_pair[k].n = 1;
                        rc_npairs++;
                    } else
                        rc_other++;
                }
        }
    }
    mem_free(0, a, row * CHUNK);
    mem_free(0, b, row * CHUNK);
    wsprintfA(line, "palette rgbcmp: %s: %ld pixels differ in raw indices (%ld of them the same colour)", what, d, same);
    if (d)
        wsprintfA(line + lstrlenA(line), ", box %d,%d-%d,%d; pairs window->rendering:", bx0, by0, bx1, by1);
    for (k = 0; k < rc_npairs; k++)
        wsprintfA(line + lstrlenA(line), " %u(%u,%u,%u)->%u(%u,%u,%u) %ld;", rc_pair[k].a, tw->rm_sys[rc_pair[k].a].peRed,
                  tw->rm_sys[rc_pair[k].a].peGreen, tw->rm_sys[rc_pair[k].a].peBlue, rc_pair[k].b, tw->rm_sys[rc_pair[k].b].peRed,
                  tw->rm_sys[rc_pair[k].b].peGreen, tw->rm_sys[rc_pair[k].b].peBlue, rc_pair[k].n);
    if (rc_other)
        wsprintfA(line + lstrlenA(line), " other pairs %ld", rc_other);
    log_line("%s", line);
    return d;
}

/* rendering of the viewport twice under two conditions: differing pixels */
static long rc_twice(int round_trip)
{
    unsigned long row = (unsigned long)G.band_w;
    sw_u8 *a = (sw_u8 *)mem_alloc(0, row * CHUNK), *b = (sw_u8 *)mem_alloc(0, row * CHUNK);
    long d = 0;
    int x0, y, j, x;
    if (!a || !b) {
        mem_free(0, a, row * CHUNK);
        mem_free(0, b, row * CHUNK);
        return -1;
    }
    for (y = 0; y < G.vh; y += CHUNK) {
        int n = G.vh - y < CHUNK ? G.vh - y : CHUNK;
        for (x0 = 0; x0 < G.vw; x0 += G.band_w) {
            int w = tile_w(x0);
            if (round_trip) {
                /* band -> shadow -> band */
                fill_band(x0, y, w, n, SRC_RENDER);
                GetBitmapBits(G.band, (LONG)(row * (unsigned long)n), a);
                BitBlt(G.shadow_dc, x0, y, w, n, G.memdc, x0, y, SRCCOPY);
                fill_band(x0, y, w, n, SRC_SHADOW);
            } else {
                /* inside a paint's palette selection on the window DC, as
                   view.c paints, then plain */
                HDC wdc = GetDC(G.view);
                HPALETTE op = pal_paint_begin(wdc);
                fill_band(x0, y, w, n, SRC_RENDER);
                GetBitmapBits(G.band, (LONG)(row * (unsigned long)n), a);
                pal_paint_end(wdc, op);
                ReleaseDC(G.view, wdc);
                fill_band(x0, y, w, n, SRC_RENDER);
            }
            GetBitmapBits(G.band, (LONG)(row * (unsigned long)n), b);
            for (j = 0; j < n; j++)
                for (x = 0; x < w; x++)
                    d += a[row * (unsigned long)j + (unsigned long)x] != b[row * (unsigned long)j + (unsigned long)x];
        }
    }
    mem_free(0, a, row * CHUNK);
    mem_free(0, b, row * CHUNK);
    return d;
}

static void palette_rgbcmp(void)
{
    int fx, fy;
    long d24;
    if (G.bpp != 8 || !G.shadow_dc || !G.s || !sw_session_document(G.s) || G.band_w % 2) {
        log_line("palette rgbcmp: skipped (needs 8 bits, the shadow and a document)");
        return;
    }
    d24 = compare(SRC_SHADOW, &fx, &fy);
    log_line("palette rgbcmp: as shown: 24-bit compare %ld pixels differ, first at %d,%d", d24, fx, fy);
    rc_raw("as shown");
    log_line("palette rgbcmp: rendering inside a paint's palette selection against plain: %ld pixels differ",
             rc_twice(0));
    log_line("palette rgbcmp: round trip band -> shadow -> band: %ld pixels differ", rc_twice(1));
    InvalidateRect(G.view, NULL, FALSE);
    UpdateWindow(G.view);
    d24 = compare(SRC_SHADOW, &fx, &fy);
    log_line("palette rgbcmp: after a forced repaint: 24-bit compare %ld pixels differ, first at %d,%d", d24, fx, fy);
    rc_raw("after a forced repaint");
}

static unsigned long ev_q, ev_c, ev_o, ev_r, ev_m, ev_p;

/* ---------------------------------------------------------------- layout */

static void work_area(RECT *wa)
{
    if (!SystemParametersInfoA(SPI_GETWORKAREA, 0, wa, 0))
        SetRect(wa, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
}

/* a child's rectangle in its parent's client coordinates */
static void child_rect(HWND parent, HWND c, RECT *r)
{
    POINT a, b;
    GetWindowRect(c, r);
    a.x = r->left;
    a.y = r->top;
    b.x = r->right;
    b.y = r->bottom;
    ScreenToClient(parent, &a);
    ScreenToClient(parent, &b);
    SetRect(r, a.x, a.y, b.x, b.y);
}

static int rect_empty(const RECT *r)
{
    return r->right <= r->left || r->bottom <= r->top;
}

/* scroll bars from the view's frame: its outer size less its client and edges */
static void view_bars(int *vbar, int *hbar)
{
    RECT w, c;
    GetWindowRect(G.view, &w);
    GetClientRect(G.view, &c);
    *vbar = (int)(w.right - w.left) - (int)c.right - 2 * GetSystemMetrics(SM_CXEDGE) >= GetSystemMetrics(SM_CXVSCROLL);
    *hbar = (int)(w.bottom - w.top) - (int)c.bottom - 2 * GetSystemMetrics(SM_CYEDGE) >= GetSystemMetrics(SM_CYHSCROLL);
}

static void layout_cmd(char *p)
{
    static const char *const nm[9] = { "back", "forward", "reload", "stop", "address", "go", "view", "status",
                                       "indicator" };
    HWND c[9];
    RECT wr, cr, wa, r[9], t;
    SCROLLINFO si;
    char *label = word(&p), *mode = word(&p);
    int report = mode && !lstrcmpA(mode, "report"), i, j, nc, menu_h = GetSystemMetrics(SM_CYMENU), bad = 0, vb, hb;
    if (!label)
        label = "";
    c[0] = G.back; c[1] = G.fwd; c[2] = G.reload; c[3] = G.stop; c[4] = G.addr; c[5] = G.go; c[6] = G.view;
    c[7] = G.status; c[8] = G.conn;
    GetWindowRect(G.frame, &wr);
    GetClientRect(G.frame, &cr);
    work_area(&wa);
    log_line("layout %s: screen %dx%d, work area (%ld,%ld)-(%ld,%ld); frame (%ld,%ld)-(%ld,%ld) %ldx%ld, client %ldx%ld",
             label, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), (long)wa.left, (long)wa.top,
             (long)wa.right, (long)wa.bottom, (long)wr.left, (long)wr.top, (long)wr.right, (long)wr.bottom,
             (long)(wr.right - wr.left), (long)(wr.bottom - wr.top), (long)cr.right, (long)cr.bottom);
    if (wr.left < wa.left || wr.top < wa.top || wr.right > wa.right || wr.bottom > wa.bottom)
        log_line("layout %s: note: the frame extends %ld, %ld, %ld, %ld pixels past the work area (left, top, right, bottom)",
                 label, (long)(wa.left - wr.left), (long)(wa.top - wr.top), (long)(wr.right - wa.right),
                 (long)(wr.bottom - wa.bottom));
    /* the menu bar: the non-client height less the caption and the sizing frame (WS_OVERLAPPEDWINDOW) */
    nc = (int)((wr.bottom - wr.top) - cr.bottom) - GetSystemMetrics(SM_CYCAPTION) - 2 * GetSystemMetrics(SM_CYFRAME);
    log_line("layout %s: menu bar %d pixels (one line: %d)", label, nc, menu_h);
    if (nc > menu_h + menu_h / 2) {
        log_line("layout %s: the menu bar wraps", label);
        bad = 1;
    }
    for (i = 0; i < 9; i++) {
        int vis = c[i] && IsWindowVisible(c[i]);
        SetRect(&r[i], 0, 0, 0, 0);
        if (!c[i])
            continue;
        child_rect(G.frame, c[i], &r[i]);
        log_line("layout %s: %s (%ld,%ld) %ldx%ld%s", label, nm[i], (long)r[i].left, (long)r[i].top,
                 (long)(r[i].right - r[i].left), (long)(r[i].bottom - r[i].top), vis ? "" : " hidden");
        if (!vis) {
            SetRect(&r[i], 0, 0, 0, 0);
            continue;
        }
        if (r[i].left < 0 || r[i].top < 0 || r[i].right > cr.right || r[i].bottom > cr.bottom
            || r[i].right - r[i].left < 8 || r[i].bottom - r[i].top < 8) {
            log_line("layout %s: %s is outside the client area or too small", label, nm[i]);
            bad = 1;
        }
    }
    for (i = 0; i < 9; i++)
        for (j = i + 1; j < 9; j++)
            if (!rect_empty(&r[i]) && !rect_empty(&r[j]) && IntersectRect(&t, &r[i], &r[j])) {
                log_line("layout %s: %s overlaps %s", label, nm[i], nm[j]);
                bad = 1;
            }
    view_bars(&vb, &hb);
    memset(&si, 0, sizeof(si));
    si.cbSize = sizeof(si);
    si.fMask = SIF_ALL;
    GetScrollInfo(G.view, SB_VERT, &si);
    log_line("layout %s: viewport %dx%d, document %ldx%ld at (%ld,%ld); vertical bar %s, range 0-%d, page %u, pos %d",
             label, G.vw, G.vh, (long)G.doc_w, (long)G.doc_h, (long)G.sx, (long)G.sy, vb ? "shown" : "hidden",
             si.nMax, si.nPage, si.nPos);
    GetScrollInfo(G.view, SB_HORZ, &si);
    log_line("layout %s: horizontal bar %s, range 0-%d, page %u, pos %d", label, hb ? "shown" : "hidden", si.nMax,
             si.nPage, si.nPos);
    if (bad && !report)
        fail("layout: a control is outside the window, overlaps another, or the menu bar wraps");
}

static void window_cmd(char *p)
{
    char *w = word(&p);
    if (w && !lstrcmpA(w, "maximize"))
        ShowWindow(G.frame, SW_MAXIMIZE);
    else if (w && !lstrcmpA(w, "restore"))
        ShowWindow(G.frame, SW_RESTORE);
    else if (w && !lstrcmpA(w, "size")) {
        int cx = (int)num(&p), cy = (int)num(&p);
        SetWindowPos(G.frame, NULL, 0, 0, cx, cy, SWP_NOZORDER);
    } else if (w && !lstrcmpA(w, "fit")) {
        RECT wa, fr;
        wa.left = (int)num(&p);
        wa.top = (int)num(&p);
        wa.right = (int)num(&p);
        wa.bottom = (int)num(&p);
        sww_fit_frame(&wa, 1);
        GetWindowRect(G.frame, &fr);
        /* below the minimum tracking size nothing fits: the minimum at the work area's corner (by design) */
        if (wa.right - wa.left < SWW_MIN_W || wa.bottom - wa.top < SWW_MIN_H)
            log_line("window fit: the work area is below the minimum %dx%d; the frame need not fit", SWW_MIN_W,
                     SWW_MIN_H);
        else if (fr.left < wa.left || fr.top < wa.top || fr.right > wa.right || fr.bottom > wa.bottom)
            fail("window fit: the frame is not inside the work area");
    } else {
        fail("window: maximize, restore, size W H or fit L T R B");
        return;
    }
    UpdateWindow(G.frame);
    log_line("window %s: viewport %dx%d%s", w, G.vw, G.vh, IsIconic(G.frame) ? " (minimized)" : "");
}

/* settings measure: called by the dialog's test timer */
static void settings_measure(HWND d)
{
    RECT dr, dc, wa, r;
    HWND c;
    int n = 0, out = 0;
    const int *id;
    GetWindowRect(d, &dr);
    GetClientRect(d, &dc);
    work_area(&wa);
    log_line("settings measure: dialog (%ld,%ld)-(%ld,%ld) %ldx%ld, client %ldx%ld; work area %ldx%ld",
             (long)dr.left, (long)dr.top, (long)dr.right, (long)dr.bottom, (long)(dr.right - dr.left),
             (long)(dr.bottom - dr.top), (long)dc.right, (long)dc.bottom, (long)(wa.right - wa.left),
             (long)(wa.bottom - wa.top));
    for (id = settings_item_ids; *id; id++) {
        c = GetDlgItem(d, *id);
        if (!c) {
            log_line("settings measure: control %d missing", *id);
            out++;
            continue;
        }
        child_rect(d, c, &r);
        n++;
        if (r.left < 0 || r.top < 0 || r.right > dc.right || r.bottom > dc.bottom) {
            log_line("settings measure: control %d (%ld,%ld)-(%ld,%ld) outside the dialog", *id, (long)r.left,
                     (long)r.top, (long)r.right, (long)r.bottom);
            out++;
        }
    }
    log_line("settings measure: %d controls with identifiers, %d problems", n, out);
    if (dr.left < wa.left || dr.top < wa.top || dr.right > wa.right || dr.bottom > wa.bottom) {
        log_line("settings measure: the dialog extends past the work area");
        out++;
    }
    if (out)
        fail("settings measure: the dialog does not fit");
}

static void display_cmd(char *p)
{
    char *w = word(&p), msg[UI_DISP_MSG_MAX];
    if (w && !lstrcmpA(w, "expect")) {
        char *k = word(&p);
        int want = !k ? -1 : !lstrcmpA(k, "none") ? 0 : !lstrcmpA(k, "colours") ? UI_DISP_FEW_COLOURS
                   : !lstrcmpA(k, "small") ? UI_DISP_SMALL : !lstrcmpA(k, "both") ? UI_DISP_FEW_COLOURS | UI_DISP_SMALL
                   : -1;
        log_line("display expect: %s, now flags %d (%d bits per pixel)", k ? k : "?", G.disp_flags, G.bpp);
        if (want != G.disp_flags)
            fail("display: not the expected classification");
    } else if (w && !lstrcmpA(w, "simulate")) {
        int bits = (int)num(&p), sw = (int)num(&p), sh = (int)num(&p), flags = ui_display_class(bits, sw, sh);
        ui_display_message(msg, sizeof(msg), flags, bits, sw, sh);
        log_line("display simulate: %d %s per pixel, %dx%d: flags %d: %s", bits, ui_bits_unit(bits), sw, sh, flags,
                 flags ? msg : "within the intended display scope");
    } else if (w && !lstrcmpA(w, "pretend")) {
        char *k = word(&p);
        if (!k) {
            fail("display pretend: BITS W H or off");
            return;
        }
        if (!lstrcmpA(k, "off")) {
            G.disp_pretend = 0;
        } else {
            char *q = k;
            G.disp_pretend_bits = (int)num(&q);
            G.disp_pretend_w = (int)num(&p);
            G.disp_pretend_h = (int)num(&p);
            G.disp_pretend = 1;
        }
        sww_display_check(0);
    } else
        fail("display: unknown subcommand");
}

static void palette_cmd(char *p)
{
    char *w = word(&p);
    if (!w) {
        palette_state();
        return;
    }
    if (!lstrcmpA(w, "rgbdiag")) {
        palette_rgbdiag();
        return;
    }
    if (!lstrcmpA(w, "seams")) {
        palette_seams();
        return;
    }
    if (!lstrcmpA(w, "rgbcmp")) {
        palette_rgbcmp();
        return;
    }
    if (!lstrcmpA(w, "remap")) {
        palette_remap();
        return;
    }
    if (!lstrcmpA(w, "solid")) {
        palette_solid();
        return;
    }
    if (!lstrcmpA(w, "rgbnear")) {
        palette_rgbnear(word(&p));
        return;
    }
    if (!pal_active() && lstrcmpA(w, "expect")) {
        log_line("palette %s: skipped, no identity palette on this display", w);
        G.skipped++;
        return;
    }
    if (!lstrcmpA(w, "session")) {
        char *k = word(&p);
        draw_session_palette(k && !lstrcmpA(k, "identity"));
        InvalidateRect(G.view, NULL, FALSE);
        UpdateWindow(G.view);
        palette_state();
    } else if (!lstrcmpA(w, "expect")) {
        char *k = word(&p);
        const char *now = !pal_active() ? "off" : table_name(draw_pal8_table());
        log_line("palette expect: %s, now %s", k ? k : "?", now);
        if (k && !lstrcmpA(k, "display")) {
            /* scripts run on either display class: each class has its own expectation, neither is skipped */
            log_line("palette expect: a %s display (%d bits), so %s", G.bpp > 8 ? "direct-colour" : "palette", G.bpp,
                     G.bpp > 8 ? "off" : "an active palette");
            if (G.bpp > 8 ? pal_active() : !pal_active())
                fail("palette: not the expected PAL8 table for this display");
        } else if (!pal_active() && k && lstrcmpA(k, "off")) {
            log_line("palette expect: skipped, no identity palette on this display");
            G.skipped++;
        } else if (!k || lstrcmpA(k, now))
            fail("palette: not the expected PAL8 table");
    } else if (!lstrcmpA(w, "check")) {
        char *k = word(&p);
        long max;
        int table = draw_pal8_table(), strict = 0, err;
        pc_rgb col[256];
        if (k && !lstrcmpA(k, "index"))
            table = PC_TABLE_INDEX;
        else if (k && !lstrcmpA(k, "colours"))
            table = PC_TABLE_COLOURS;
        max = num(&p);
        draw_session_colours(col);
        err = pal_test_draw(table, col, &strict);
        log_line("palette check: %s table, largest channel error %d, %d of 256 indices on their own entry (max %ld)",
                 table_name(table), err, strict, max);
        if (err < 0)
            fail("palette check: not possible");
        else if (max >= 0 && err > max)
            fail("palette check: colours differ from the session's palette");
    } else if (!lstrcmpA(w, "nearest")) {
        /* palette nearest [auto|index|colours]: every index must show the
           nearest available colour or at least not a stale entry */
        char *k = word(&p);
        int table = draw_pal8_table(), stale = 0, nb;
        pc_rgb col[256];
        if (k && !lstrcmpA(k, "index"))
            table = PC_TABLE_INDEX;
        else if (k && !lstrcmpA(k, "colours"))
            table = PC_TABLE_COLOURS;
        draw_session_colours(col);
        nb = pal_test_nearest(table, col, &stale);
        log_line("palette nearest: %s table, %d of 256 indices show the nearest system colour, %d stale",
                 table_name(table), nb, stale);
        if (nb < 0)
            fail("palette nearest: not possible");
        else if (stale)
            fail("palette nearest: indices left on stale entries");
        else if (nb != 256)
            fail("palette nearest: indices not showing the nearest available colour");
    } else if (!lstrcmpA(w, "other")) {
        char *k = word(&p);
        if (!pal_test_other(!k ? 0 : !lstrcmpA(k, "on") ? 1 : !lstrcmpA(k, "same") ? 2 : 0, G.frame))
            fail("palette other: not possible");
        palette_state();
    } else if (!lstrcmpA(w, "fallback") || !lstrcmpA(w, "halftone")) {
        palette_reinit(!lstrcmpA(w, "fallback"));
        palette_state();
    } else if (!lstrcmpA(w, "lookups")) {
        long n = num(&p), i;
        const pc_cache *c = pal_get_cache();
        unsigned long h0, m0, cold, warm, nl;
        LONGLONG t;
        int k;
        if (n < 1)
            n = 1;
        pal_test_cache_reset();
        h0 = c->hits;
        m0 = c->misses;
        t = clock_now();
        for (k = 0; k < 64; k++)
            pal_color((k * 37) & 255, (k * 91) & 255, (k * 13 + 7) & 255);
        cold = clock_us(t);
        t = clock_now();
        for (i = 0; i < n; i++)
            for (k = 0; k < 64; k++)
                pal_color((k * 37) & 255, (k * 91) & 255, (k * 13 + 7) & 255);
        warm = clock_us(t);
        nl = (unsigned long)n * 64UL;
        log_line("palette lookups: cold %lu ns each (64, each a search of the 256 entries), cached %lu ns each (%lu); "
                 "%lu misses, %lu hits",
                 cold * 1000UL / 64UL, warm * 1000UL / nl, nl, c->misses - m0, c->hits - h0);
        if (c->misses - m0 > 64)
            fail("palette lookups: the cache did not keep the colours");
    } else if (!lstrcmpA(w, "time")) {
        long n = num(&p), i;
        char *k = word(&p);
        int rebuild = k && !lstrcmpA(k, "rebuild");
        unsigned long u, sr = 0, mr = 0, sv = 0, mv = 0;
        int fg = GetForegroundWindow() == G.frame;
        LONGLONG t;
        if (n < 1)
            n = 1;
        for (i = 0; i < n; i++) {
            if (rebuild)
                pal_test_rebuild();
            t = clock_now();
            pal_realize(G.view, fg);
            u = clock_us(t);
            sr += u;
            if (u > mr)
                mr = u;
        }
        for (i = 0; i < n; i++) {
            t = clock_now();
            pal_verify();
            u = clock_us(t);
            sv += u;
            if (u > mv)
                mv = u;
        }
        log_line("palette time: %ld %s realizations%s with verification: mean %lu us, largest %lu us; "
                 "verification alone: mean %lu us, largest %lu us; entries mapped by the last %lu",
                 n, fg ? "foreground" : "background", rebuild ? " (system-colour palette rebuilt each time)" : "", sr / (unsigned long)n, mr, sv / (unsigned long)n, mv,
                 pal_get_stats()->mapped_last);
    } else if (!lstrcmpA(w, "activate")) {
        unsigned long a, r, p0 = G.paints, q0 = G.pal_query_msgs;
        LONGLONG t = clock_now();
        pal_test_other(0, G.frame);
        a = clock_us(t);
        t = clock_now();
        UpdateWindow(G.view);
        r = clock_us(t);
        log_line("palette activate: activation %lu us (WM_QUERYNEWPALETTE seen %lu), repaint %lu us (%lu paints), "
                 "%s, entries mapped %lu",
                 a, G.pal_query_msgs - q0, r, G.paints - p0, pal_verified() ? "verified" : "not verified",
                 pal_get_stats()->mapped_last);
    } else if (!lstrcmpA(w, "mark")) {
        const pal_stats *s = pal_get_stats();
        ev_q = G.pal_query_msgs;
        ev_c = G.pal_changed_msgs;
        ev_o = G.pal_changed_own;
        ev_r = s->realized_fg + s->realized_bg;
        ev_m = s->realized_changed;
        ev_p = G.paints;
    } else if (!lstrcmpA(w, "events")) {
        const pal_stats *s = pal_get_stats();
        long maxr = num(&p), maxp = num(&p);
        unsigned long r = s->realized_fg + s->realized_bg - ev_r, pt = G.paints - ev_p;
        log_line("palette events: %lu WM_QUERYNEWPALETTE, %lu WM_PALETTECHANGED (%lu from this program), "
                 "%lu realizations (%lu mapped entries), %lu viewport paints",
                 G.pal_query_msgs - ev_q, G.pal_changed_msgs - ev_c, G.pal_changed_own - ev_o, r,
                 s->realized_changed - ev_m, pt);
        if ((maxr >= 0 && r > (unsigned long)maxr) || (maxp >= 0 && pt > (unsigned long)maxp))
            fail("palette events: more realizations or repaints than expected");
    } else if (!lstrcmpA(w, "bench")) {
        long n = num(&p);
        palette_bench(n < 1 ? 1 : n);
    } else {
        fail("palette: unknown subcommand");
    }
}

static void mempress_cmd(char *p)
{
    char *sub = word(&p);
    mc_snapshot sn0, sn;
    if (!sub || !lstrcmpA(sub, "release")) {
        int had = mp_nchunks;
        mempress_release_n(mp_nchunks);
        memadv_sample(&G.memadv, &sn);
        log_line("mempress release: freed %d chunks (%lu KiB); free=%lu cache=%lu swap=%lu po=%lu",
                 had, (unsigned long)had * 512UL, (unsigned long)sn.phys_free,
                 (unsigned long)sn.cache_current, (unsigned long)sn.swap_in_use,
                 (unsigned long)sn.page_outs);
        return;
    }
    if (!lstrcmpA(sub, "half")) {
        int drop = (mp_nchunks + 1) / 2;
        mempress_release_n(drop);
        memadv_sample(&G.memadv, &sn);
        log_line("mempress half: freed %d chunks, %d left (%lu KiB); free=%lu cache=%lu swap=%lu po=%lu",
                 drop, mp_nchunks, (unsigned long)mp_nchunks * 512UL, (unsigned long)sn.phys_free,
                 (unsigned long)sn.cache_current, (unsigned long)sn.swap_in_use,
                 (unsigned long)sn.page_outs);
        return;
    }
    if (!lstrcmpA(sub, "grow")) {
        long mib = num(&p);
        char *kw = word(&p);
        int job = kw && !lstrcmpA(kw, "job");
        int target, steps = 0;
        const char *stop = "target_reached";
        DWORD wall0 = GetTickCount();
        unsigned long max_step_us = 0;
        if (mp_halted) {
            log_line("mempress grow: skipped, growth halted by an earlier stop=%s (held %d = %lu KiB)",
                     mp_halted, mp_nchunks, (unsigned long)mp_nchunks * 512UL);
            return;
        }
        if (mib <= 0)
            mib = 1;
        if (mib > MP_MAX_CHUNKS / 2)
            mib = MP_MAX_CHUNKS / 2;
        target = (int)(mib * 2);
        if (target > MP_MAX_CHUNKS)
            target = MP_MAX_CHUNKS;
        memadv_sample(&G.memadv, &sn0);
        if (job && !mp_job_set) {
            mp_job0 = sn0;
            mp_job_set = 1;
            if (!mp_job0.paging_reliable)
                log_line("mempress job: the paging counters are not reliable; the job-wide swap and page-out limits are inactive");
        } else if (job) {
            /* growth that happened since the baseline, between commands: seen before another chunk is allocated */
            int w = mpg_exceeded(&mp_job0, &sn0);
            if (w != MPG_NONE)
                stop = w == MPG_SWAP ? "job_swap_growth_at_start" : "job_page_outs_at_start";
        }
        while (lstrcmpA(stop, "target_reached") == 0 && mp_nchunks < target) {
            LONGLONG ts = clock_now();
            unsigned long us;
            sw_u8 *blk;
            unsigned long off;
            if ((DWORD)(GetTickCount() - wall0) >= 20000UL) {
                stop = "time_20s";
                break;
            }
            blk = (sw_u8 *)VirtualAlloc(NULL, MP_CHUNK_BYTES, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            if (!blk) {
                stop = "alloc_failed";
                break;
            }
            for (off = 0; off < MP_CHUNK_BYTES; off += 4096UL)
                blk[off] = (sw_u8)(off >> 12);
            mp_chunks[mp_nchunks++] = blk;
            steps++;
            us = clock_us(ts);
            if (us > max_step_us)
                max_step_us = us;
            if (us > mp_job_max_step_us)
                mp_job_max_step_us = us;
            mp_job_alloc_us += us;
            memadv_sample(&G.memadv, &sn);
            if (us > 250000UL) {
                stop = "step_latency_250ms";
                break;
            }
            if (job) {
                int w = mpg_exceeded(&mp_job0, &sn);
                if (w != MPG_NONE) {
                    stop = w == MPG_SWAP ? "job_swap_growth" : "job_page_outs";
                    break;
                }
            }
            if (sn0.paging_reliable && sn.paging_reliable) {
                if (sn.swap_in_use > sn0.swap_in_use
                    && sn.swap_in_use - sn0.swap_in_use > MC_SWAP_GROWTH_THRESH) {
                    stop = "swap_growth";
                    break;
                }
                if ((sw_u32)(sn.page_outs - sn0.page_outs) > MC_PAGEOUT_GROWTH_THRESH
                    && (sw_u32)(sn.page_outs - sn0.page_outs) < 0x10000000UL) {
                    stop = "page_outs";
                    break;
                }
            }
        }
        if (!lstrcmpA(stop, "step_latency_250ms")) {
            if (job || ++mp_latency_stops >= 2)
                mp_halted = stop;
        } else if (lstrcmpA(stop, "target_reached")) {
            mp_halted = stop;
        }
        memadv_sample(&G.memadv, &sn);
        log_line("mempress grow: +%d chunks (held %d = %lu KiB), stop=%s%s, max_step=%lu us, wall=%lu ms; "
                 "free=%lu cache=%lu swap=%lu po=%lu veff=%lu",
                 steps, mp_nchunks, (unsigned long)mp_nchunks * 512UL, stop, mp_halted ? " (halted)" : "",
                 max_step_us,
                 (unsigned long)(GetTickCount() - wall0), (unsigned long)sn.phys_free,
                 (unsigned long)sn.cache_current, (unsigned long)sn.swap_in_use,
                 (unsigned long)sn.page_outs, (unsigned long)mc_effective_avail(&sn, 0, 0));
        if (job) {
            log_line("mempress job: since the first grow swap %ld B, page-outs %lu, allocation steps max %lu us, total %lu us",
                     mpg_swap_delta(&mp_job0, &sn),
                     (unsigned long)(sw_u32)(sn.page_outs - mp_job0.page_outs), mp_job_max_step_us, mp_job_alloc_us);
            if (mp_halted) {
                int had = mp_nchunks;
                mp_job_aborted = 1;     /* growth stays halted for the rest of the job, also after a release */
                mempress_release_n(mp_nchunks);
                memadv_sample(&G.memadv, &sn);
                log_line("mempress abort: stop=%s, released %d chunks (%lu KiB) at once; free=%lu cache=%lu swap=%lu po=%lu veff=%lu",
                         stop, had, (unsigned long)had * 512UL, (unsigned long)sn.phys_free,
                         (unsigned long)sn.cache_current, (unsigned long)sn.swap_in_use,
                         (unsigned long)sn.page_outs, (unsigned long)mc_effective_avail(&sn, 0, 0));
            }
        }
        return;
    }
    fail("mempress: grow MIB [job] | half | release");
}

/* the Nth element (by target_node) of a region kind in the shown document */
static const sw_rec *nth_region(const char *k, int n)
{
    const sw_doc *d = G.s ? sw_session_document(G.s) : 0;
    const sw_rec *r;
    sw_iter it;
    sw_u32 seen[64];
    int ns = 0, i, pw = !lstrcmpA(k, "password"), kind;
    kind = !lstrcmpA(k, "link") ? SW_RK_LINK : !lstrcmpA(k, "button") ? SW_RK_BUTTON
         : !lstrcmpA(k, "checkbox") ? SW_RK_CHECKBOX : (!lstrcmpA(k, "text") || pw) ? SW_RK_TEXT_INPUT
         : !lstrcmpA(k, "select") ? SW_RK_SELECT : -1;
    if (!d || kind < 0)
        return 0;
    for (r = sw_doc_first(d, &it); r; r = sw_doc_next(&it)) {
        const sw_rec_region *g;
        int dup = 0;
        if (r->type != SW_REC_REGION)
            continue;
        g = (const sw_rec_region *)sw_rec_body(r);
        if (g->kind != kind || (kind == SW_RK_TEXT_INPUT && ((g->flags & SW_RF_PASSWORD) != 0) != pw))
            continue;
        for (i = 0; i < ns; i++)
            dup |= seen[i] == g->target_node;
        if (dup)
            continue;
        if (ns < 64)
            seen[ns++] = g->target_node;
        if (ns == n)
            return r;
    }
    return 0;
}

/* scrolltime: the area the next paint must redraw (the window's update region), in rows of the
   view's width, rounded; a region too complex for the buffer is counted by its bounding box */
static unsigned long upd_boxed;     /* steps counted by the bounding box */

static unsigned long update_rows(void)
{
    static DWORD buf[1024];         /* RGNDATA: a 32-byte header and up to 254 rectangles */
    RGNDATA *rd = (RGNDATA *)buf;
    HRGN h = CreateRectRgn(0, 0, 0, 0);
    unsigned long area = 0, k;
    int kind;
    if (!h)
        return 0;
    kind = GetUpdateRgn(G.view, h, FALSE);
    if (kind == SIMPLEREGION || kind == COMPLEXREGION) {
        if (GetRegionData(h, sizeof(buf), rd) && rd->rdh.iType == RDH_RECTANGLES
            && rd->rdh.nCount <= (sizeof(buf) - sizeof(RGNDATAHEADER)) / sizeof(RECT)) {
            const RECT *r = (const RECT *)rd->Buffer;
            for (k = 0; k < rd->rdh.nCount; k++)
                area += (unsigned long)(r[k].right - r[k].left) * (unsigned long)(r[k].bottom - r[k].top);
        } else {
            RECT b;
            GetUpdateRect(G.view, &b, FALSE);
            area = (unsigned long)(b.right - b.left) * (unsigned long)(b.bottom - b.top);
            upd_boxed++;
        }
    }
    DeleteObject(h);
    return G.vw > 0 ? (area + (unsigned long)G.vw / 2) / (unsigned long)G.vw : 0;
}

/* clickr KIND N: the region's centre, in the scrolled layer or a fixed one */
static void click_region(char *p)
{
    char *k = word(&p);
    const sw_rec *r = k ? nth_region(k, (int)num(&p)) : 0;
    const sw_rec_region *g;
    sw_hit hit;
    long x, y, pass;
    if (!r) {
        fail("clickr: no such region in the shown document");
        return;
    }
    g = (const sw_rec_region *)sw_rec_body(r);
    x = sw_fx_round(g->bounds.x + g->bounds.w / 2) - G.sx;
    for (pass = 0; pass < 2; pass++) {
        y = sw_fx_round(g->bounds.y + g->bounds.h / 2) - (pass ? 0 : G.sy);
        if (view_hit((int)x, (int)y, &hit)
            && ((const sw_rec_region *)sw_rec_body(hit.region))->target_node == g->target_node) {
            mark = G.net_events;
            view_click((int)x, (int)y);
            return;
        }
    }
    log_line("clickr: %s target %lu not hit inside the viewport", k, (unsigned long)g->target_node);
    fail("clickr: the region is not visible");
}

/* fieldis N TEXT: compared, never logged */
static void field_is(char *p)
{
    long n = num(&p);
    const sw_rec *r = nth_region("text", (int)n);
    char *t = tw->type_text;
    int k = 0;
    while (*p && k < SWW_EDIT_MAX - 2) {
        if (p[0] == '\\' && p[1] == 'x' && hexval(p[2]) >= 0 && hexval(p[3]) >= 0) {
            t[k++] = (char)(hexval(p[2]) * 16 + hexval(p[3]));
            p += 4;
        } else if (p[0] == '\\' && p[1] == 'n') {
            t[k++] = '\r';
            t[k++] = '\n';
            p += 2;
        } else {
            t[k++] = *p++;
        }
    }
    if (!r) {
        fail("fieldis: no such text field");
    } else if (((const sw_rec_region *)sw_rec_body(r))->text_len != (sw_u32)k
               || memcmp(sw_rec_bytes(r), t, (size_t)k)) {
        log_line("fieldis %ld: differs (%lu bytes, expected %d)", n,
                 (unsigned long)((const sw_rec_region *)sw_rec_body(r))->text_len, k);
        fail("fieldis: the field's value is not the expected one");
    } else {
        log_line("fieldis %ld: matches (%d bytes)", n, k);
    }
}

static void run(char *line)
{
    char *p = line, *cmd = word(&p);
    LONGLONG t;
    long n, i;
    if (!cmd || cmd[0] == '#')
        return;
    log_line("> %s %s", cmd, p);
    if (!lstrcmpA(cmd, "size")) {
        long w = num(&p);
        mark = G.net_events;
        size_viewport((int)w, (int)num(&p));
    } else if (!lstrcmpA(cmd, "go")) {
        char *u = word(&p);
        open_fixture(u ? u : "");
    } else if (!lstrcmpA(cmd, "next")) {
        doc_next();
        doc_feed(1);
        UpdateWindow(G.view);
    } else if (!lstrcmpA(cmd, "scroll")) {
        view_scroll_to(num(&p), 1);
        log_line("scroll: sy %ld", (long)G.sy);
    } else if (!lstrcmpA(cmd, "scrollby")) {
        view_scroll_to(G.sy + num(&p), 1);
        log_line("scroll: sy %ld", (long)G.sy);
    } else if (!lstrcmpA(cmd, "position")) {
        /* position X Y: the view must be scrolled to exactly (X, Y);
           position mark: remember the position; position marked: it must be the one remembered */
        static long mx = -1, my = -1;
        long x, y;
        if (!lstrcmpA(p, "mark")) {
            mx = (long)G.sx;
            my = (long)G.sy;
            log_line("position: sx %ld, sy %ld marked", mx, my);
            return;
        }
        if (!lstrcmpA(p, "marked")) {
            x = mx;
            y = my;
        } else {
            x = num(&p);
            y = num(&p);
        }
        log_line("position: sx %ld, sy %ld", (long)G.sx, (long)G.sy);
        if (x != (long)G.sx || y != (long)G.sy)
            fail("position: not the expected scroll position");
    } else if (!lstrcmpA(cmd, "docs")) {
        /* docs N: exactly N documents received so far */
        n = num(&p);
        log_line("docs: %lu", G.docs);
        if ((unsigned long)n != G.docs)
            fail("docs: not the expected number of documents");
    } else if (!lstrcmpA(cmd, "pan")) {
        view_pan_to(num(&p), 1);
        log_line("pan: sx %ld", (long)G.sx);
    } else if (!lstrcmpA(cmd, "shot")) {
        char *name = word(&p);
        if (!name || !shot(name, SRC_RENDER))
            fail("screenshot not written");
        else
            log_line("shot: %s, viewport %dx%d, sy %ld, sx %ld", name, G.vw, G.vh, (long)G.sy, (long)G.sx);
    } else if (!lstrcmpA(cmd, "wshot")) {
        char *name = word(&p);
        int src = window_source();
        if (src < 0) {
            log_line("wshot: skipped, the display cannot be read back and there is no shadow");
            G.skipped++;
        } else if (!name || !shot(name, src))
            fail("screenshot not written");
        else
            log_line("wshot: %s from the %s, viewport %dx%d, sy %ld, sx %ld", name,
                     src == SRC_SCREEN ? "screen" : "shadow", G.vw, G.vh, (long)G.sy, (long)G.sx);
    } else if (!lstrcmpA(cmd, "type") || !lstrcmpA(cmd, "typelen")) {
        /* the address bar, then Enter: type TEXT (\xHH escapes) or
         * typelen N (an address of N bytes) */
        char *text = tw->type_text;
        int k = 0;
        if (cmd[4] == 'l') {
            long len = num(&p);
            const char *head = "http://scene.invalid/";
            while (head[k] && k < len && k < SWW_EDIT_MAX - 1) {
                text[k] = head[k];
                k++;
            }
            while (k < len && k < SWW_EDIT_MAX - 1)
                text[k++] = 'a';
        } else {
            while (*p && k < SWW_EDIT_MAX) {
                if (p[0] == '\\' && p[1] == 'x' && hexval(p[2]) >= 0 && hexval(p[3]) >= 0) {
                    text[k++] = (char)(hexval(p[2]) * 16 + hexval(p[3]));
                    p += 4;
                } else {
                    text[k++] = *p++;
                }
            }
        }
        text[k] = 0;
        mark = G.net_events;
        SetWindowTextA(G.addr, text);
        SendMessageA(G.addr, WM_KEYDOWN, VK_RETURN, 0);
        if (!G.net) {
            doc_feed(1);
            UpdateWindow(G.view);
        }
    } else if (!lstrcmpA(cmd, "address")) {
        /* the address bar must show exactly TEXT */
        char *shown = tw->address_shown;
        GetWindowTextA(G.addr, shown, sizeof(tw->address_shown));
        if (lstrcmpA(shown, p)) {
            log_line("address: shows %s", shown);
            fail("address: the address bar does not show the expected address");
        }
    } else if (!lstrcmpA(cmd, "pointer")) {
        POINT pt;
        pt.x = (int)num(&p);
        pt.y = (int)num(&p);
        ClientToScreen(G.view, &pt);
        SetCursorPos(pt.x, pt.y);
    } else if (!lstrcmpA(cmd, "cursor")) {
        HCURSOR want = !lstrcmpA(p, "hand") ? view_link_cursor() : view_arrow_cursor();
        HCURSOR cur = GetCursor();
        log_line("cursor: %s (hover %d)", cur == view_link_cursor() ? "link cursor"
                 : cur == view_arrow_cursor() ? "arrow" : "another cursor", G.hover);
        if (cur != want)
            fail("cursor: not the expected cursor");
    } else if (!lstrcmpA(cmd, "mask")) {
        test_mask_cmd(p);
    } else if (!lstrcmpA(cmd, "palette")) {
        palette_cmd(p);
    } else if (!lstrcmpA(cmd, "display")) {
        display_cmd(p);
    } else if (!lstrcmpA(cmd, "layout")) {
        layout_cmd(p);
    } else if (!lstrcmpA(cmd, "window")) {
        window_cmd(p);
    } else if (!lstrcmpA(cmd, "linkcursor")) {
        if (lstrcmpA(p, "builtin"))
            fail("linkcursor: expected builtin");
        else
            view_cursor_builtin();
    } else if (!lstrcmpA(cmd, "hovertext")) {
        char *shown = tw->hover_shown;
        GetWindowTextA(G.status, shown, sizeof(tw->hover_shown));
        log_line("hovertext: %s", shown);
        if (!strstr(shown, p))
            fail("hovertext: the status strip does not show the expected text");
    } else if (!lstrcmpA(cmd, "title") || !lstrcmpA(cmd, "notitle")) {
        /* the window title must (title) or must not (notitle) contain TEXT */
        char *shown = tw->title_shown;
        int want = !lstrcmpA(cmd, "title");
        GetWindowTextA(G.frame, shown, sizeof(tw->title_shown));
        log_line("%s: %s", cmd, shown);
        if ((strstr(shown, p) != 0) != want)
            fail(want ? "title: the window title does not show the expected text"
                      : "notitle: the window title shows a text it must not");
    } else if (!lstrcmpA(cmd, "indicator")) {
        /* the connection indicator shows TEXT, or nothing for "none" */
        static char shown[64];
        int none = !lstrcmpA(p, "none");
        GetWindowTextA(G.conn, shown, sizeof(shown));
        log_line("indicator: \"%s\", %s", shown, IsWindowVisible(G.conn) ? "visible" : "hidden");
        if (none ? (shown[0] || IsWindowVisible(G.conn))
                 : (lstrcmpA(shown, p) || !IsWindowVisible(G.conn)))
            fail("indicator: not as expected");
    } else if (!lstrcmpA(cmd, "status")) {
        /* the status strip must contain TEXT */
        if (!strstr(G.status_text, p))
            fail("status: the status strip does not show the expected text");
    } else if (!lstrcmpA(cmd, "shadow")) {
        if (!shadow_make())
            fail("shadow: not created");
        else
            log_line("shadow: %dx%d", G.vw, G.vh);
    } else if (!lstrcmpA(cmd, "scrollmode")) {
        char *m = word(&p);
        G.scroll_full = m && !lstrcmpA(m, "full");
        log_line("scrollmode: %s", G.scroll_full ? "full repaint" : "copy (ScrollWindowEx)");
    } else if (!lstrcmpA(cmd, "compare")) {
        int fx, fy, src = window_source();
        long d;
        const char *what = src == SRC_SCREEN ? "screen" : "shadow";
        UpdateWindow(G.view);
        if (src == SRC_SHADOW && G.bpp == 8 && pal_active() && G.shadow_pal != pal_serial()) {
            /* the shadow must hold pixels of the drawing palette now in use:
               after a palette change the client repaints the whole window */
            log_line("compare: the window was not fully repainted after the drawing palette changed (%lu, now %lu)",
                     G.shadow_pal, pal_serial());
            fail("compare: window and rendering under different palettes");
        }
        d = src < 0 ? -2 : compare(src, &fx, &fy);
        if (d == -2) {
            log_line("compare: skipped, the display cannot be read back and there is no shadow");
            G.skipped++;
        } else if (d < 0)
            fail("compare: not possible");
        else if (d > 0) {
            log_line("compare: %s, %ld pixels differ, first at %d,%d (sy %ld, sx %ld)", what, d, fx, fy,
                     (long)G.sy, (long)G.sx);
            if (src == SRC_SCREEN && GetForegroundWindow() != G.frame)
                log_line("compare: the window was not in the foreground: the capture may be covered");
            fail("the window differs from the offscreen rendering");
        } else
            log_line("compare: %s identical%s (sy %ld, sx %ld)", what, G.bpp == 8 ? " (raw indices)" : "",
                     (long)G.sy, (long)G.sx);
    } else if (!lstrcmpA(cmd, "paint")) {
        n = num(&p);
        if (n < 1)
            n = 1;
        t = clock_now();
        for (i = 0; i < n; i++) {
            InvalidateRect(G.view, NULL, FALSE);
            UpdateWindow(G.view);
        }
        log_line("paint: %ld full repaints, %lu us each; last: %lu bands, %lu records drawn, %lu culled, %lu text pieces",
                 n, clock_us(t) / (unsigned long)n, G.bands, G.drawn_records, G.culled_records,
                 G.text_pieces);
    } else if (!lstrcmpA(cmd, "scrolltime")) {
        /* scrolltime N DY: N scrolls of DY rows, each painted at once. Per step: the elapsed
           time of the scroll and its paint (the update region's measurement left out), and the
           rows the paint redrew (the strip uncovered, what fixed layers need, or all of them
           with scrollmode full) */
        long dy;
        unsigned long c0 = G.scroll_copies, f0 = G.scroll_full_paints, b0 = upd_boxed, us, r,
                      tot = 0, mn = 0, mx = 0, rows = 0, rmn = 0, rmx = 0,
                      sp0 = G.spans_invalidated, fb0 = G.span_fallbacks, pr0 = G.paint_rects,
                      pw0 = G.paint_rows, dr = 0, cu = 0, pn0 = G.paints, pn = 0;
        n = num(&p);
        dy = num(&p);
        if (n < 1)
            n = 1;
        UpdateWindow(G.view);           /* nothing pending: no step paints inside view_scroll_to */
        pr0 = G.paint_rects;
        pw0 = G.paint_rows;
        pn0 = G.paints;
        for (i = 0; i < n; i++) {
            t = clock_now();
            view_scroll_to(G.sy + dy, 0);
            us = clock_us(t);
            r = update_rows();
            t = clock_now();
            pn = G.paints;
            UpdateWindow(G.view);
            us += clock_us(t);
            if (G.paints != pn) {       /* paint() resets these per WM_PAINT */
                dr += G.drawn_records;
                cu += G.culled_records;
            }
            tot += us;
            rows += r;
            if (!i || us < mn)
                mn = us;
            if (us > mx)
                mx = us;
            if (!i || r < rmn)
                rmn = r;
            if (r > rmx)
                rmx = r;
        }
        log_line("scrolltime: %ld scrolls of %ld rows, %lu us each (min %lu, max %lu), sy now %ld; %lu copied, "
                 "%lu repainted (%s); rows redrawn per step %lu (min %lu, max %lu) of %d%s; "
                 "paint per step: %lu rects, %lu rect rows, %lu records drawn, %lu culled (summed over rects; %lu paints); "
                 "spans per step %lu, span fallbacks %lu",
                 n, dy, tot / (unsigned long)n, mn, mx, (long)G.sy, G.scroll_copies - c0,
                 G.scroll_full_paints - f0, G.scroll_full ? "full repaint" : "copy",
                 (rows + (unsigned long)n / 2) / (unsigned long)n, rmn, rmx, G.vh,
                 upd_boxed != b0 ? " (some by bounding box)" : "",
                 (G.paint_rects - pr0 + (unsigned long)n / 2) / (unsigned long)n,
                 (G.paint_rows - pw0 + (unsigned long)n / 2) / (unsigned long)n,
                 (dr + (unsigned long)n / 2) / (unsigned long)n, (cu + (unsigned long)n / 2) / (unsigned long)n,
                 G.paints - pn0, (G.spans_invalidated - sp0 + (unsigned long)n / 2) / (unsigned long)n,
                 G.span_fallbacks - fb0);
    } else if (!lstrcmpA(cmd, "entry")) {
        /* entry MODE [TEXT]: the next text entry is answered by the script.
         * MODE send, submit (TEXT, \xHH escapes, \n a line break: CR LF),
         * cancel, open (left open: a document or the connection closes it), or reopen (left
         * open until the field changes and the entry is shown again, then TEXT is sent), or
         * enter (TEXT, then the Enter key in the edit control: the default button acts).
         * In test mode a refused confirmation (e.g. submit with a line break) is logged and the
         * dialog is cancelled, and so is an enter that left the dialog open (a line break in a
         * multi-line field), so the script continues. */
        char *mode = word(&p), *text = tw->type_text;
        int k = 0, m = !mode ? -1 : !lstrcmpA(mode, "send") ? 0 : !lstrcmpA(mode, "submit") ? 1
                : !lstrcmpA(mode, "cancel") ? 2 : !lstrcmpA(mode, "open") ? 3 : !lstrcmpA(mode, "reopen") ? 4
                : !lstrcmpA(mode, "enter") ? 5 : -1;
        while (*p && k < SWW_EDIT_MAX - 2) {
            if (p[0] == '\\' && p[1] == 'x' && hexval(p[2]) >= 0 && hexval(p[3]) >= 0) {
                text[k++] = (char)(hexval(p[2]) * 16 + hexval(p[3]));
                p += 4;
            } else if (p[0] == '\\' && p[1] == 'n') {
                text[k++] = '\r';
                text[k++] = '\n';
                p += 2;
            } else {
                text[k++] = *p++;
            }
        }
        text[k] = 0;
        if (m < 0)
            fail("entry: MODE is send, submit, cancel, open, reopen or enter");
        else
            ia_test_arm(m, text);
    } else if (!lstrcmpA(cmd, "result")) {
        /* result OUTCOME [notsubmitted]: the last INTERACTION_RESULT */
        char *want = word(&p), *ns = word(&p);
        sw_u8 o, f;
        if (!ia_test_last(&o, &f)) {
            fail("result: none received");
        } else if (!want || lstrcmpA(want, ia_test_outcome_name(o))
                   || ((f & SW_RESULT_NOT_SUBMITTED) != 0) != (ns && !lstrcmpA(ns, "notsubmitted"))) {
            log_line("result: %s%s", ia_test_outcome_name(o), (f & SW_RESULT_NOT_SUBMITTED) ? " notsubmitted" : "");
            fail("result: not the expected one");
        } else {
            log_line("result: %s as expected", want);
        }
    } else if (!lstrcmpA(cmd, "click")) {
        long x = num(&p);
        mark = G.net_events;
        view_click((int)x, (int)num(&p));
        if (!G.net) {
            doc_feed(1);
            UpdateWindow(G.view);
        }
    } else if (!lstrcmpA(cmd, "clickr")) {
        click_region(p);
    } else if (!lstrcmpA(cmd, "fieldis")) {
        field_is(p);
    } else if (!lstrcmpA(cmd, "dialogs")) {
        long want = num(&p);
        int open = ia_test_entry_open(), other = ia_test_boxes_open();
        log_line("dialogs: entry dialog %s, notice boxes shown %d, still open %d", open ? "open" : "closed",
                 ia_test_boxes(), other);
        if (open || other || (want >= 0 && want != ia_test_boxes()))
            fail("dialogs: not the expected dialogs");
    } else if (!lstrcmpA(cmd, "expect")) {
        char *w = word(&p);
        int want_fatal = w && !lstrcmpA(w, "fatal");
        if (want_fatal != G.fatal)
            fail(want_fatal ? "expected the stream to stop" : "the stream stopped");
        else
            log_line("expect: %s as expected", G.fatal ? "stopped" : "no stop");
    } else if (!lstrcmpA(cmd, "cycle")) {
        char *u;
        long gdi0;
        n = num(&p);
        u = word(&p);
        doc_release();
        view_document_changed();
        gdi0 = G.gdi_live;
        test_mem("before cycles");
        for (i = 0; i < n && u; i++) {
            open_fixture(u);
            InvalidateRect(G.view, NULL, FALSE);
            UpdateWindow(G.view);
            doc_release();
        }
        view_document_changed();
        UpdateWindow(G.view);
        test_mem("after cycles");
        if (G.heap_live != 0 || G.gdi_live != gdi0)
            fail("cycles left memory or GDI objects behind");
    } else if (!lstrcmpA(cmd, "mem")) {
        char *l = word(&p);
        test_mem(l ? l : "");
    } else if (!lstrcmpA(cmd, "memctrl")) {
        char *w = word(&p);
        mc_snapshot sn;
        if (w && !lstrcmpA(w, "check"))
            doc_mem_check(1);
        memadv_sample(&G.memadv, &sn);
        log_line("memadv %s: cache_rel=%u paging_rel=%u free=%lu cache=%lu cmin=%lu swap=%lu/%lu po=%lu veff=%lu",
                 w ? w : "", (unsigned)sn.cache_reliable, (unsigned)sn.paging_reliable,
                 (unsigned long)sn.phys_free, (unsigned long)sn.cache_current,
                 (unsigned long)sn.cache_min, (unsigned long)sn.swap_in_use,
                 (unsigned long)sn.swap_size, (unsigned long)sn.page_outs,
                 (unsigned long)mc_effective_avail(&sn, 0, 0));
        doc_mem_log_stats(w ? w : "script");
    } else if (!lstrcmpA(cmd, "dibmap")) {
        if (draw_dibmap())                  /* D6.1 diagnosis, report only */
            fail("dibmap: the diagnostic could not run");
    } else if (!lstrcmpA(cmd, "stretch")) {
        /* D-167: stretch [auto|gdi|report] [fail N]; counters logged, then reset */
        char *w = word(&p), *f;
        int gdi = -1;
        unsigned long nfail = 0;
        if (w && !lstrcmpA(w, "gdi"))
            gdi = 1;
        else if (w && !lstrcmpA(w, "auto"))
            gdi = 0;
        else if (w && lstrcmpA(w, "report"))
            fail("stretch: auto, gdi or report");
        f = word(&p);
        if (f && !lstrcmpA(f, "fail"))
            nfail = (unsigned long)num(&p);
        draw_stretch_test(gdi, (unsigned)nfail, w ? w : "report");
    } else if (!lstrcmpA(cmd, "ssdiff")) {
        int cw = (int)num(&p), rh = (int)num(&p);
        draw_ssdiff(cw, rh, (int)num(&p));
    } else if (!lstrcmpA(cmd, "dibcheck")) {
        /* D6.1: the production image blit, 5-5-5 BI_RGB against 5-6-5 BI_BITFIELDS, whole window read back */
        if (draw_dibcheck())
            fail("dibcheck: a pixel check or a control failed");
    } else if (!lstrcmpA(cmd, "memadv")) {
        /* memadv off | on: test scripts only. Off samples as without PerfStats
           (GlobalMemoryStatus alone), to check the controller's telemetry modes
           on hardware that has the counters (D7.1). */
        char *w = word(&p);
        if (!w || (lstrcmpA(w, "off") && lstrcmpA(w, "on"))) {
            fail("memadv: off | on");
        } else {
            G.memadv.forced_off = !lstrcmpA(w, "off");
            log_line("memadv: counters %s by the script", G.memadv.forced_off ? "disabled" : "enabled");
        }
    } else if (!lstrcmpA(cmd, "mempress")) {
        mempress_cmd(p);
    } else if (!lstrcmpA(cmd, "imgstat")) {
        char *l = word(&p);
        test_imgstat(l ? l : "");
    } else if (!lstrcmpA(cmd, "perf")) {
        /* perf [LABEL] | perf reset | perf off | perf crc on|off */
        char *w = word(&p);
        if (w && !lstrcmpA(w, "reset"))
            perf_reset();
        else if (w && !lstrcmpA(w, "off"))
            perf_off();
        else if (w && !lstrcmpA(w, "crc")) {
            char *v = word(&p);
            perf_crc(v && !lstrcmpA(v, "on"));
        } else
            perf_report(w ? w : "");
    } else if (!lstrcmpA(cmd, "imgfail")) {
        /* the next n decoded-copy creations fail (memory failures) */
        long n = num(&p);
        G.img.fail_next = n > 0 ? (unsigned long)n : 0;
        log_line("imgfail: the next %lu copy creations fail", G.img.fail_next);
    } else if (!lstrcmpA(cmd, "info")) {
        test_info();
    } else if (!lstrcmpA(cmd, "timeout")) {
        SetTimer(G.frame, 1, (UINT)num(&p) * 1000U, NULL);
    } else if (!lstrcmpA(cmd, "wait")) {
        long sec = num(&p), k = num(&p);
        wait_target = mark + (unsigned long)(k > 0 ? k : 1);
        mark = wait_target;
        wait_t0 = clock_now();
        if (G.net_events < wait_target) {
            waiting = 1;
            SetTimer(G.frame, TIMER_WAIT, (UINT)(sec > 0 ? sec : 30) * 1000U, NULL);
            SetTimer(G.frame, TIMER_PROBE, 50, NULL);
            probe_last = clock_now();
        }
        UpdateWindow(G.view);
    } else if (!lstrcmpA(cmd, "waitr")) {
        /* waitr S TOTAL: until TOTAL interaction results have been received in this run */
        long sec = num(&p), k = num(&p);
        wait_target = (unsigned long)(k > 0 ? k : 1);
        wait_t0 = clock_now();
        if (ia_test_results() < wait_target) {
            waiting = 3;
            SetTimer(G.frame, TIMER_WAIT, (UINT)(sec > 0 ? sec : 30) * 1000U, NULL);
            SetTimer(G.frame, TIMER_PROBE, 50, NULL);
            probe_last = clock_now();
        }
        UpdateWindow(G.view);
    } else if (!lstrcmpA(cmd, "sleep")) {
        waiting = 2;
        SetTimer(G.frame, TIMER_WAIT, (UINT)num(&p), NULL);
        SetTimer(G.frame, TIMER_PROBE, 50, NULL);
        probe_last = clock_now();
    } else if (!lstrcmpA(cmd, "back")) {
        mark = G.net_events;
        SendMessageA(G.frame, WM_COMMAND, ID_BACK, 0);
    } else if (!lstrcmpA(cmd, "forward") || !lstrcmpA(cmd, "reload") || !lstrcmpA(cmd, "stop")) {
        /* as the buttons do (disabled buttons are not checked here: the
           command still reaches the handler, which checks the feature) */
        mark = G.net_events;
        SendMessageA(G.frame, WM_COMMAND, cmd[0] == 'f' ? ID_FWD : cmd[0] == 'r' ? ID_RELOAD : ID_STOP, 0);
    } else if (!lstrcmpA(cmd, "buttons")) {
        /* buttons B F R S: 1 = enabled, 0 = disabled, for Back, Forward,
           Reload and Stop */
        HWND b[4];
        int k, bad = 0;
        b[0] = G.back;
        b[1] = G.fwd;
        b[2] = G.reload;
        b[3] = G.stop;
        for (k = 0; k < 4; k++) {
            long want = num(&p);
            if ((IsWindowEnabled(b[k]) != 0) != (want != 0))
                bad = 1;
        }
        if (bad) {
            log_line("buttons: %d %d %d %d", IsWindowEnabled(b[0]) != 0, IsWindowEnabled(b[1]) != 0,
                     IsWindowEnabled(b[2]) != 0, IsWindowEnabled(b[3]) != 0);
            fail("buttons: not in the expected state");
        }
    } else if (!lstrcmpA(cmd, "dl")) {
        char *w = word(&p), *k;
        dl_mode = w && !lstrcmpA(w, "save") ? 1 : w && !lstrcmpA(w, "decline") ? 2
                  : w && !lstrcmpA(w, "dialog") ? 3 : 0;
        dl_cancel_at = dl_fail_at = 0;
        if (dl_mode == 1 || dl_mode == 3) {
            w = word(&p);
            lstrcpyA(tw->dl_name, w ? w : "DL.BIN");
            while ((k = word(&p)) != 0) {
                if (!lstrcmpA(k, "cancelat"))
                    dl_cancel_at = (unsigned long)num(&p);
                else if (!lstrcmpA(k, "failat"))
                    dl_fail_at = (unsigned long)num(&p);
            }
        }
        mark = G.net_events;
    } else if (!lstrcmpA(cmd, "fileinfo")) {
        /* fileinfo NAME SIZE CRC32 (hex): the file exists with this content */
        char *f = word(&p);
        unsigned long want = (unsigned long)num(&p), wcrc = hexnum(&p), len = 0, crc = 0;
        if (!f || !file_crc(f, &len, &crc)) {
            fail("fileinfo: the file cannot be opened");
        } else if (len != want || crc != wcrc) {
            log_line("fileinfo: %s is %lu bytes, CRC-32 %08lx", f, len, crc);
            fail("fileinfo: not the expected content");
        } else {
            log_line("fileinfo: %s, %lu bytes, CRC-32 %08lx as expected", f, len, crc);
        }
    } else if (!lstrcmpA(cmd, "exists") || !lstrcmpA(cmd, "nofile")) {
        char *f = word(&p);
        int there = f && GetFileAttributesA(f) != 0xFFFFFFFFUL;
        if (there != (cmd[0] == 'e'))
            fail(there ? "nofile: the file exists" : "exists: the file does not exist");
    } else if (!lstrcmpA(cmd, "delete")) {
        /* a file this script made (a large download, after its check) */
        char *f = word(&p);
        if (!f || !DeleteFileA(f))
            fail("delete: not deleted");
    } else if (!lstrcmpA(cmd, "dlname")) {
        /* the default name the last offer would get in the Save dialog */
        if (lstrcmpA(dl_suggested(), p)) {
            log_line("dlname: %s", dl_suggested());
            fail("dlname: not the expected name");
        }
    } else if (!lstrcmpA(cmd, "settings")) {
        char *e = word(&p), *t = word(&p), *sv = word(&p), *pt = word(&p), *h = word(&p);
        int want, r;
        if (e && !lstrcmpA(e, "measure")) {
            set_step = 10;
            if (settings_open())
                fail("settings measure: the dialog was not cancelled");
        } else if (!e || !t || !sv || !pt || !h) {
            fail("settings: EXPECT TRANSPORT SERVER PORT HOME");
        } else {
            want = !lstrcmpA(e, "ok");
            set_plain = !lstrcmpA(t, "plaintext");
            dash_copy(tw->set_server, sv, sizeof(tw->set_server));
            dash_copy(tw->set_port, pt, sizeof(tw->set_port));
            dash_copy(tw->set_home, h, sizeof(tw->set_home));
            set_step = 0;
            tw->set_err[0] = 0;
            r = settings_open();
            /* the old session's close is not awaited: the new one's answer is */
            mark = G.net_events;
            if (r != want)
                fail(want ? "settings: not accepted" : "settings: accepted");
            else if (!want && !tw->set_err[0])
                fail("settings: rejected without a message");
        }
    } else if (!lstrcmpA(cmd, "inikey")) {
        /* inikey [SECTION:]KEY VALUE: [network] or SECTION, KEY of the INI file ("-" = empty) */
        char *k = word(&p), *v = word(&p), *sec = "network", *c, want[300], got[300];
        dash_copy(want, v, sizeof(want));
        if (k && (c = strchr(k, ':')) != 0) {
            *c = 0;
            sec = k;
            k = c + 1;
        }
        GetPrivateProfileStringA(sec, k ? k : "", "", got, sizeof(got), G.ini);
        if (lstrcmpA(got, want)) {
            log_line("inikey: %s=%s", k ? k : "", got);
            fail("inikey: not the expected value");
        }
    } else if (!lstrcmpA(cmd, "dlwin")) {
        /* dlwin none | running | press (Cancel or Close) | autoclose on|off | focusdest on|off | layout | shot FILE | dlwin close yes|no | dlwin TEXT (in the window's texts) */
        char *t = tw->dlwin_text;
        dlw_text(t, sizeof(tw->dlwin_text));
        log_line("dlwin: %s", t[0] ? t : "(no window)");
        if (!lstrcmpA(p, "none")) {
            if (t[0])
                fail("dlwin: a download window is shown");
        } else if (!lstrcmpA(p, "running")) {
            if (!dlw_test_running())
                fail("dlwin: no running download window");
        } else if (!strncmp(p, "autoclose ", 10)) {
            dlw_test_autoclose(!lstrcmpA(p + 10, "on"));
        } else if (!strncmp(p, "focusdest ", 10)) {
            dlw_test_focus_dest(!lstrcmpA(p + 10, "on"));
        } else if (!lstrcmpA(p, "layout")) {
            if (!dlw_test_layout())
                fail("dlwin: the download window's layout does not fit");
        } else if (!strncmp(p, "shot ", 5)) {
            int r = window_shot(dlw_window(), p + 5);
            if (r < 0)
                log_line("dlwin shot: skipped, the display cannot be read back");
            else if (!r)
                fail("dlwin shot: not written");
        } else if (!lstrcmpA(p, "press")) {
            dlw_test_press();
        } else if (!strncmp(p, "close ", 6)) {
            dlw_test_close(!lstrcmpA(p + 6, "yes"));
        } else if (!t[0] || !strstr(t, p)) {
            fail("dlwin: the download window does not show the expected text");
        }
    } else if (!lstrcmpA(cmd, "endpoint")) {
        char *h = word(&p);
        long port = num(&p);
        if (!h || lstrcmpA(h, G.server) || port != (long)G.port) {
            log_line("endpoint: %s:%u", G.server, (unsigned)G.port);
            fail("endpoint: not the expected server and port");
        }
    } else if (!lstrcmpA(cmd, "disconnect")) {
        mark = G.net_events + 1;   /* its own close is not awaited */
        net_close("closed by the test script");
    } else if (!lstrcmpA(cmd, "netstate")) {
        char *w = word(&p);
        int want = w && !lstrcmpA(w, "ready") ? NET_READY : NET_IDLE;
        if (G.net_state != want) {
            log_line("netstate: %d", G.net_state);
            fail("netstate: not the expected connection state");
        }
    } else if (!lstrcmpA(cmd, "inputprobe")) {
        char *w = word(&p);
        input_probe = w && !lstrcmpA(w, "on");
        input_t = 0;
    } else if (!lstrcmpA(cmd, "rxstats")) {
        /* rxstats LABEL: the D7 E1 receive counters and the busy time so far */
        perf_rx_stats(p);
    } else if (!lstrcmpA(cmd, "netrx")) {
        /* netrx confirm | short: the receive slice's read rule (D7 E1 experiment; confirm is the
           accepted loop and the default) */
        if (!lstrcmpA(p, "confirm"))
            G.rx_mode = RX_CONFIRM;
        else if (!lstrcmpA(p, "short"))
            G.rx_mode = RX_SHORT_STOP;
        else
            fail("netrx: expected confirm or short");
        log_line("netrx: %s", G.rx_mode == RX_SHORT_STOP ? "short (a short read ends the slice)"
                 : "confirm (read until a read finds nothing)");
    } else if (!lstrcmpA(cmd, "netid")) {
        /* netid gen | legacy: which socket messages are the current connection's: gen (the
           production rule, D-171) or legacy, the handle alone (the rule before D-171; negative
           control of the D8.2 test only) */
        if (!lstrcmpA(p, "gen"))
            G.net_legacy_id = 0;
        else if (!lstrcmpA(p, "legacy"))
            G.net_legacy_id = 1;
        else
            fail("netid: expected gen or legacy");
        log_line("netid: %s", G.net_legacy_id ? "legacy (test: socket messages matched by handle alone)"
                 : "gen (message number of the attempt and handle)");
    } else if (!lstrcmpA(cmd, "netreuse")) {
        /* netreuse MS URL: see net_test_reuse; then waits like a request of URL */
        long ms = num(&p);
        char *u = word(&p);
        if (ms <= 0 || ms > 30000 || !u) {
            fail("netreuse: expected a time limit of 1 to 30000 ms and an address");
        } else {
            net_test_reuse(ms, u);
            mark = G.net_events;   /* its own close is not awaited */
        }
    } else if (!lstrcmpA(cmd, "netstats")) {
        log_line("netstats: sent %lu, received %lu bytes; %lu input calls, %lu yields to user input, longest input call %lu us; message-loop gap at most %lu us over %lu probes",
                 G.net_sent, G.net_recv, G.net_calls, G.net_yields, G.net_max_us, gap_max, probes);
        {
            unsigned waiting;
            unsigned long refused;
            net_id_stats(&waiting, &refused);
            log_line("netstats: messages of earlier connection attempts ignored %lu, of them with a reused handle %lu; "
                     "slots waiting for retirement markers %u, attempts refused %lu",
                     G.net_stale, G.net_stale_reused, waiting, refused);
        }
        if (input_n)
            log_line("netstats: pointer input latency: %lu moves, mean %lu us, max %lu us",
                     input_n, input_sum / input_n, input_max);
    } else if (!lstrcmpA(cmd, "quit")) {
        line_at = 0;
        DestroyWindow(G.frame);
    } else {
        fail("unknown command");
    }
}

void script_step(void)
{
    char *line, *end;
    if (!line_at)
        return;
    if (!*line_at) {
        line_at = 0;
        DestroyWindow(G.frame);
        return;
    }
    line = line_at;
    end = line;
    while (*end && *end != '\n' && *end != '\r')
        end++;
    line_at = end;
    while (*line_at == '\n' || *line_at == '\r')
        line_at++;
    *end = 0;
    run(line);
    if (line_at && !waiting)
        PostMessageA(G.frame, WM_APP_SCRIPT, 0, 0);
}

static void wait_done(void)
{
    waiting = 0;
    input_t = 0;    /* a move not yet seen would count the script's own work */
    KillTimer(G.frame, TIMER_WAIT);
    KillTimer(G.frame, TIMER_PROBE);
    if (line_at)
        PostMessageA(G.frame, WM_APP_SCRIPT, 0, 0);
}

/* The viewport received WM_MOUSEMOVE: the latency of a probe's move. */
void test_input_seen(void)
{
    unsigned long us;
    if (!input_t)
        return;
    us = clock_us(input_t);
    input_t = 0;
    input_n++;
    input_sum += us;
    if (us > input_max)
        input_max = us;
}

/* A network event happened: a "wait" may be over. */
void script_kick(void)
{
    if (waiting == 1 && G.net_events >= wait_target) {
        log_line("wait: network events %lu after %lu us", G.net_events, clock_us(wait_t0));
        wait_done();
    } else if (waiting == 3 && ia_test_results() >= wait_target) {
        log_line("waitr: interaction results %lu after %lu us", ia_test_results(), clock_us(wait_t0));
        wait_done();
    }
}

void script_timer(UINT id)
{
    if (id == TIMER_PROBE) {
        /* how late the timer comes: the message loop's longest gap, an
           upper bound on how long user input waits (WM_TIMER has the
           lowest priority) */
        LONGLONG now = clock_now();
        unsigned long us = clock_us(probe_last);
        if (us > 50000UL && us - 50000UL > gap_max)
            gap_max = us - 50000UL;
        if (us > 250000UL)
            log_line("probe: timer %lu us late (received %lu bytes, %lu input calls, %lu paints, state %d)",
                     us - 50000UL, G.net_recv, G.net_calls, G.paints, G.net_state);
        probes++;
        probe_last = now;
        if (input_probe && !input_t) {
            POINT pt;
            pt.x = G.vw / 2 + (input_flip ^= 1);
            pt.y = G.vh / 2;
            ClientToScreen(G.view, &pt);
            input_t = clock_now();
            SetCursorPos(pt.x, pt.y);
        }
        return;
    }
    if (waiting == 3) {
        log_line("waitr: interaction results %lu, awaited %lu", ia_test_results(), wait_target);
        fail("waitr: the interaction result did not come in time");
    } else if (waiting == 1) {
        log_line("wait: network events %lu, awaited %lu", G.net_events, wait_target);
        fail("wait: the server's answer did not come in time");
        mark = G.net_events;
    }
    wait_done();
}
