/* Splitweb Win32 client (milestone 2.5c): shared declarations.
 *
 * The client is the platform backend of docs/ARCHITECTURE.md. Protocol
 * decoding, the display tree and resource accounting are in libsplitweb;
 * this program owns the window, the drawing and the input (D-078, D-079). */
#ifndef SW_WIN_H
#define SW_WIN_H

#include <windows.h>
#include "splitweb.h"

#define SWW_NAME    "Splitweb"
#define SWW_VERSION "0.1-2.5cA"

#define WM_APP_FEED   (WM_APP + 1)   /* read and decode the next piece of input */
#define WM_APP_SCRIPT (WM_APP + 2)   /* run the next test-script command */

#define ID_BACK     101
#define ID_FWD      102
#define ID_RELOAD   103
#define ID_STOP     104
#define ID_ADDR     105
#define ID_GO       106
#define ID_STATUS   107
#define ID_DLTEXT   108
#define ID_DLCANCEL 109
#define ID_NEXTDOC  120   /* local fixtures: next document of the stream */
#define ID_FOCUS    121   /* focus the address bar */

#define SWW_URL_MAX   2048   /* bytes after conversion (D-078) */
#define SWW_EDIT_MAX  4096   /* the EDIT control's limit: reaching it = too long */
#define SWW_TEXT_PIECE 256   /* characters per ExtTextOutA call (D-079) */

/* Memory profiles: the library allotments of docs/BENCHMARKS.md (2.5b) and the
 * provisional drawing-buffer caps of D-079. */
typedef struct sww_profile {
    unsigned mib;
    unsigned long max_message, doc_kib, cache_kib, allot_kib;
    unsigned max_images;
    unsigned char keep_previous;
    unsigned long draw_cap;
} sww_profile;

typedef struct sww_font {
    HFONT h;
    int above, below;    /* rows glyphs can reach around the baseline */
    int margin;          /* columns they can reach beyond their advances */
    int stock;           /* CreateFont failed: a stock font, not deleted */
} sww_font;

typedef struct sww_app {
    HINSTANCE inst;
    HWND frame, view, addr, status, back, fwd, reload, stop, go, dltext, dlcancel;
    HFONT ui_font;
    int ui_h, bar_h, status_h;
    HACCEL acc;
    WNDPROC addr_proc;
    int addr_focus, addr_dirty;
    char status_text[1100];   /* wvsprintfA writes at most 1024 */

    /* configuration */
    const sww_profile *prof;
    unsigned long draw_cap;
    char ini[MAX_PATH];
    char script[MAX_PATH];
    int test;

    /* heap: every allocation, the library's included */
    HANDLE heap;
    unsigned long heap_live, heap_peak, heap_count, heap_fail;
    sw_allocator alloc;

    /* the session of the current fixture */
    sw_session *s;
    sw_u8 hello[2048];          /* FONT TLVs this client declares */
    sw_u32 hello_len;
    int faces;                  /* faces declared */
    HANDLE file;
    int feeding, paused, step, eof, fatal, charset_ok;
    unsigned long docs, fed;
    char url[SWW_URL_MAX + 1];  /* the fixture URL shown */
    char file_name[MAX_PATH];
    int fixture_index;

    /* viewport */
    int vw, vh;
    sw_i32 sx, sy, doc_w, doc_h;
    int vscale, hscale;         /* scrollbar units per pixel divisor */
    HDC memdc;
    HBITMAP band, band_old;
    int band_w, band_h, bpp;
    HRGN rgn;
    HGDIOBJ font_old;
    unsigned long fonts_created;
    sww_font fonts[SW_MAX_FONT_IDS];
    int hover;                  /* a region is under the pointer */
    int scroll_full;            /* scroll by full repaint, not ScrollWindowEx */
    unsigned long scroll_copies, scroll_full_paints; /* scrolls of each kind */

    /* test mode: a copy of what the window was given (D-083), for displays
     * that cannot be read back */
    HDC shadow_dc;
    HBITMAP shadow, shadow_old;
    int shadow_w, shadow_h;

    /* GDI objects this program created and has not deleted */
    long gdi_live, gdi_peak, gdi_created;

    /* counters of the last paint */
    unsigned long drawn_records, culled_records, text_pieces, bands;
    unsigned long paints; /* WM_PAINT messages of the viewport since the start */
    int errors;                 /* test failures */
    int skipped;                /* checks not possible on this machine */
} sww_app;

extern sww_app G;

/* main.c */
void sww_status(const char *fmt, ...);
void sww_title(void);
void sww_set_address(const char *url);
int sww_navigate(const char *url);
void sww_nav_buttons(void);
void sww_layout(void);

/* doc.c */
int doc_init(void);
void doc_release(void);
int doc_open(const char *file, const char *url);
void doc_feed(int whole_document);
void doc_next(void);
void doc_stop(void);
const char *doc_face_family(sw_u16 face_id, sw_u8 *style);
void *mem_alloc(void *user, sw_size n);
void mem_free(void *user, void *p, sw_size n);

/* view.c */
LRESULT CALLBACK view_proc(HWND h, UINT m, WPARAM w, LPARAM l);
void view_document_changed(void);
void view_scroll_to(sw_i32 y, int update);
void view_pan_to(sw_i32 x, int update);
int view_hit(int c, int r, sw_hit *hit);
void view_click(int c, int r);

/* draw.c */
int draw_init(void);
void draw_free(void);
void draw_fonts_release(void);
void draw_area(const RECT *r);
void draw_paint(HDC hdc, const RECT *r);
int draw_rec_rows(const sw_rec *rec, sw_i32 *top, sw_i32 *bottom);
HGDIOBJ gdi_new(HGDIOBJ o);
void gdi_delete(HGDIOBJ o);

/* test.c */
void log_open(void);
void log_close(void);
void log_line(const char *fmt, ...);
int script_start(const char *path);
void script_step(void);
void test_info(void);
void test_mem(const char *label);
void test_mirror_scroll(int dx, int dy);
void test_release(void);
LONGLONG clock_now(void);
unsigned long clock_us(LONGLONG since);   /* microseconds since a clock_now() */

#endif
