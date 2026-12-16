/* Splitweb Win32 client (milestone 2.5c): shared declarations.
 *
 * The client is the platform backend of docs/ARCHITECTURE.md. Protocol
 * decoding, the display tree and resource accounting are in libsplitweb;
 * this program owns the window, the drawing and the input (D-078, D-079). */
#ifndef SW_WIN_H
#define SW_WIN_H

#include <windows.h>
#include "splitweb.h"
#include "palcore.h"
#include "mask.h"
#include "imgmem.h"
#include "caps.h"
#include "prepass.h"
#include "memadv.h"
#include "netid.h"

#define SWW_NAME    "Splitweb"
#define SWW_VERSION "0.5-A"
#define SWW_FRAME_W 640     /* the initial frame where the work area holds it (D8.3) */
#define SWW_FRAME_H 480
#define SWW_MIN_W   320     /* the minimum tracking size */
#define SWW_MIN_H   200

#define WM_APP_FEED   (WM_APP + 1)   /* read and decode the next piece of input */
#define WM_APP_SCRIPT (WM_APP + 2)   /* run the next test-script command */
/* WM_APP + 3 and + 4: no longer used (the socket and lookup messages below, D-171) */
#define WM_APP_DLOFFER (WM_APP + 5)  /* a download offer waits for the user's choice */
#define WM_APP_REPORTS (WM_APP + 6)  /* image reports of a paint wait to be sent */
#define WM_APP_IA      (WM_APP + 7)  /* interaction: a notice, or an entry shown again (interact.c) */
/* one message number per connection attempt, NETID_SLOTS of each kind used in
   turn, so that a message queued for an earlier socket or lookup is never
   taken for the current one's, even with the same handle (netid.h, D-171) */
#define WM_APP_SOCKET0 (WM_APP + 0x100)  /* WSAAsyncSelect: a socket event */
#define WM_APP_LOOKUP0 (WM_APP_SOCKET0 + NETID_SLOTS)  /* WSAAsyncGetHostByName: the server's address */
#define WM_APP_NET_END (WM_APP_LOOKUP0 + NETID_SLOTS)

/* timers of the frame window */
#define TIMER_WATCHDOG 1   /* test mode: the script's time limit */
#define TIMER_NET      2   /* connection timeouts, keepalive, RESIZE */
#define TIMER_INPUT    3   /* network input resumed after the user's input */
#define TIMER_WAIT     4   /* test mode: limit of a "wait" */
#define TIMER_PROBE    5   /* test mode: the message loop's gaps */
#define TIMER_DIALOG   6   /* test mode: answers the real Save dialog */
#define TIMER_HOVER    7   /* while a link is hovered: has the pointer left the viewport? */

/* connection states (net.c) */
#define NET_IDLE       0   /* no connection */
#define NET_CONNECTING 1   /* name lookup and TCP connection */
#define NET_HANDSHAKE  2   /* preamble and HELLO sent, waiting for HELLO_ACK */
#define NET_READY      3   /* session open */

/* input waits while less than this is free in the output buffer, so that the
 * answers it causes (PONG, CLIENT_ERROR) always fit */
#define NET_OUT_RESERVE 1024UL

#define ID_BACK     101
#define ID_FWD      102
#define ID_RELOAD   103
#define ID_STOP     104
#define ID_ADDR     105
#define ID_GO       106
#define ID_STATUS   107
#define ID_CONN     108   /* the connection indicator */
#define ID_NEXTDOC  120   /* local fixtures: next document of the stream */
#define ID_FOCUS    121   /* focus the address bar */
#define ID_SETTINGS 122   /* Settings, Connection... */
#define ID_ABOUT    123   /* Help, About: version and licence notices (D-018) */

#define SWW_URL_MAX   2048   /* bytes after conversion (D-078) */
#define SWW_EDIT_MAX  4096   /* the EDIT control's limit: reaching it = too long */
#define SWW_TEXT_PIECE 256   /* characters per ExtTextOutA call (D-079) */

/* Memory profiles (caps.c; IMAGES.md 4.5). */
typedef caps_profile sww_profile;

/* What a session offers (C2f, D-135): computed once before the session and
 * used both for its parameters and for HELLO, so the two cannot differ. */
typedef struct sww_caps {
    sw_u16 features;            /* offered, SW_FEATURE_BIT */
    sw_u8 format;               /* the pixel format offered (D-135 F2) ... */
    sw_u16 formats;             /* ... as offered_formats (SW_FORMAT_BIT) */
    int pal8;                   /* PAL8 offered: PALETTE declared ... */
    int ident;                  /* ... and it is the realized identity palette */
    sw_u8 rgb[3 * 256];         /* the declared palette */
    sw_limits lim;              /* LIMITS */
    caps_budget b;              /* how A was found (IMAGES.md 4.1-4.2) */
    caps_over over;             /* the [images] settings */
    sw_u32 ws_max;              /* W_max */
    sw_u32 mem_limit;           /* the library's allocator limit */
} sww_caps;

typedef struct sww_font {
    HFONT h;
    int above, below;    /* rows glyphs can reach around the baseline */
    int margin;          /* columns they can reach beyond their advances */
    int stock;           /* CreateFont failed: a stock font, not deleted */
} sww_font;

/* A transport (D-086): an ordered, reliable byte stream to the server. The
 * development plaintext channel implements it over Winsock 1.1; the secure
 * channel of milestone 2.6 will implement the same functions, giving the
 * layers above only authenticated plaintext. Events reach net.c through
 * net_transport_connected, _readable, _writable and _closed. */
typedef struct sww_transport {
    const char *name;
    int (*open)(const char *host, unsigned short port);  /* starts connecting */
    long (*read)(sw_u8 *p, long cap);          /* > 0 bytes; 0 none now; < 0 closed */
    long (*write)(const sw_u8 *p, long n);     /* bytes taken; 0 would block; < 0 failed */
    void (*close)(void);
    void (*event)(UINT msg, WPARAM w, LPARAM l);   /* its window messages */
} sww_transport;

typedef struct sww_app {
    HINSTANCE inst;
    HWND frame, view, addr, status, conn, back, fwd, reload, stop, go;
    HFONT ui_font;
    int ui_h, bar_h, status_h;
    HACCEL acc;
    WNDPROC addr_proc;
    int addr_focus, addr_dirty;
    char status_text[1100];   /* wvsprintfA writes at most 1024 */

    /* configuration */
    const sww_profile *prof;
    int prof_auto;              /* chosen from P (no -m) */
    unsigned long phys;         /* P, at the start */
    unsigned long draw_cap;
    char ini[MAX_PATH];
    char script[MAX_PATH];
    int test;
    int rx_mode;                /* RX_CONFIRM (0, production) or RX_SHORT_STOP: test scripts only (D-165) */
    int net_legacy_id;          /* test scripts only: socket messages matched by handle alone (the rule before D-171) */

    /* heap: every allocation, the library's included */
    HANDLE heap;
    unsigned long heap_live, heap_peak, heap_count, heap_fail;
    sw_allocator alloc;

    /* the session of the current fixture or connection */
    sw_session *s;
    sww_caps caps;              /* what it offers */
    caps_budget b_orig;         /* counterfactual Policy A budget (D5.2) */
    mem_advisor memadv;         /* Win9x platform memory advisor (D5.2) */
    mc_ctrl mc;                 /* Strategy E pressure controller (D5.2) */
    mc_snapshot mc_init_sn;     /* initial snapshot used for session budget */
    unsigned long mc_idle_samples;  /* paint-independent controller samples (D7.1) */
    unsigned long mc_repaints;      /* repaints after a recovery step (D7.1) */
    im_env img;                 /* its image storage (imgmem.c) */
    pp_queue rq;                /* image reports of the paints (D-135 F5) */
    sw_u8 hello[2048];          /* FONT TLVs this client declares */
    sw_u32 hello_len;
    int faces;                  /* faces declared */
    HANDLE file;
    int feeding, paused, step, eof, fatal, charset_ok;
    unsigned long docs, fed;
    char url[SWW_URL_MAX + 1];  /* the fixture URL shown */
    char file_name[MAX_PATH];
    int fixture_index;

    /* network mode (D-086): [network] of the INI file */
    int net;                    /* transport=plaintext: network mode */
    int net_refused;            /* another transport was named, or invalid
                                   settings: none is used */
    char cfg_error[200];        /* why, for the status strip */
    const sww_transport *tr;
    char server[256];           /* the Splitweb server, not a website */
    unsigned short port;
    char home[SWW_URL_MAX + 1]; /* address requested at start, if any */
    int net_state;              /* NET_* */
    int loading;                /* a navigation request has no answer yet */
    unsigned long session_serial; /* sessions started: a download belongs to one */
    sw_u16 declared_w;          /* widest VIEWPORT width declared (D-086) */
    unsigned long net_events;   /* documents ended, errors, closes: test waits */
    unsigned long net_stale;        /* socket and lookup messages of earlier attempts, ignored */
    unsigned long net_stale_reused; /* of them: with the current socket's handle (reused) */
    unsigned long net_sent, net_recv;
    unsigned long net_calls, net_yields, net_max_us; /* input handling */

    /* viewport */
    int vw, vh;
    sw_i32 sx, sy, doc_w, doc_h;
    int vscale, hscale;         /* scrollbar units per pixel divisor */
    HDC memdc;
    HBITMAP band, band_old;
    int band_w, band_h, bpp;
    int disp_flags;             /* ui_display_class of the display, from sww_display_check (D-174) */
    int disp_pretend, disp_pretend_bits, disp_pretend_w, disp_pretend_h;   /* test mode only: display pretend */
    int native565;       /* 1: the band is a 5-6-5 DIB section and 16-bit BI_BITFIELDS 5-6-5 sources drew exactly (D6.1) */
    int odd565;          /* 1: the odd-column stretch workaround is needed on this driver (D6.1) */
    mp_u8 *band_bits;           /* the band's pixels if it is a DIB section (D-117) */
    long band_stride;
    int mask_off;               /* test: masks not drawn (mask verify) */
    const sw_rec *paint_stop;   /* test: draw_area stops at this mask record ... */
    int paint_stop_incl;        /* ... after drawing it (1) or before it (0) */
    HRGN rgn;
    HGDIOBJ font_old;
    unsigned long fonts_created;
    sww_font fonts[SW_MAX_FONT_IDS];
    int hover;                  /* a region is under the pointer */
    int scroll_full;            /* scroll by full repaint, not ScrollWindowEx */
    unsigned long scroll_copies, scroll_full_paints; /* scrolls of each kind */
    unsigned long spans_invalidated;    /* row spans invalidated for layers by scrolls by copy */
    unsigned long span_fallbacks;       /* scrolls whose spans collapsed to one (too many disjoint) */
    unsigned long paint_rects, paint_rows; /* rectangles drawn by paint(), and their rows, in all */

    /* test mode: a copy of what the window was given (D-083), for displays
     * that cannot be read back */
    HDC shadow_dc;
    HBITMAP shadow, shadow_old;
    int shadow_w, shadow_h;
    unsigned long shadow_pal;   /* drawing palette (pal_serial) of the last full paint */

    /* GDI objects this program created and has not deleted */
    long gdi_live, gdi_peak, gdi_created;

    /* counters of the last paint */
    unsigned long drawn_records, culled_records, text_pieces, bands;
    unsigned long pal8_index_draws, pal8_colour_draws; /* PAL8 images drawn, by table (D-108) */
    unsigned long pal_query_msgs, pal_changed_msgs, pal_changed_own; /* palette messages seen */
    unsigned long paints; /* WM_PAINT messages of the viewport since the start */
    int errors;                 /* test failures */
    int skipped;                /* checks not possible on this machine */
} sww_app;

extern sww_app G;

/* net.c */
int net_init(void);
void net_shutdown(void);
void net_navigate(const char *url);
void net_back(void);
void net_forward(void);
void net_reload(void);
void net_stop(void);
int net_feature(int id);
sw_u16 net_offered_features(int all);
int net_apply_settings(int plaintext_on, const char *server, unsigned port, const char *home);

/* settings.c */
extern const int settings_item_ids[];
int settings_open(void);
void settings_fill(HWND d, int plaintext, const char *server, const char *port, const char *home);
void settings_error(HWND d, char *out, int cap);
void net_writer_begin(sw_writer *w);
int net_writer_end(sw_writer *w, const char *what);

/* dl.c */
void dl_offer(const sw_msg_download_offer *m);
void dl_choose(void);
void dl_chunk(const sw_u8 *p, sw_u32 n);
void dl_end(const sw_msg_download_end *m);
void dl_closed(void);
void dl_cancel_user(void);
void dl_flush(void);
void dl_tick(void);
void dl_shutdown(void);
const char *dl_suggested(void);
const char *dl_lost_note(void);
int dl_active(void);
/* dlwin.c: the download progress window */
#define DLW_COMPLETE     0
#define DLW_CANCELLED    1
#define DLW_FAILED       2
#define DLW_NOT_IN_PLACE 3    /* received, but kept in the partial file */
void dlw_open(const char *file, const char *dest, const char *url);
void dlw_progress(unsigned long got, int known, unsigned long size, const char *state);
void dlw_final(int outcome, const char *detail);
void dlw_cancelling(void);
int dlw_message(MSG *msg);
void dlw_destroy(void);
void dlw_shutdown(void);
void dlw_text(char *out, int cap);
void dlw_test_close(int answer_yes);
int dlw_test_running(void);
void dlw_test_press(void);
void dlw_test_autoclose(int on);
void dlw_test_focus_dest(int on);
int dlw_test_layout(void);
HWND dlw_window(void);
int net_click(const sw_hit *hit, sw_u32 revision, sw_u32 seq, sw_i32 scroll_x, sw_i32 scroll_y);
int net_input_text(sw_u32 revision, sw_u32 seq, sw_u32 target, sw_u8 flags, const sw_u8 *text, sw_u32 len);

/* interact.c: interaction (feature 13) */
int ia_enabled(void);
void ia_session(int on);
void ia_shutdown(void);
void ia_net_closed(void);
void ia_nav_sent(void);
void ia_app(WPARAM w);
void ia_click(const sw_hit *hit, sw_u32 revision, sw_i32 scroll_x, sw_i32 scroll_y);
void ia_doc_began(int same_page);
void ia_doc_ended(int same_page);
int ia_result_msg(const sw_msg_result *r);
void ia_test_arm(int mode, const char *text);
int ia_test_last(sw_u8 *outcome, sw_u8 *flags);
int ia_test_boxes(void);
int ia_test_boxes_open(void);
int ia_test_entry_open(void);
unsigned long ia_test_results(void);
const char *ia_test_outcome_name(sw_u8 o);
void net_resized(void);
void net_check_caps(const char *why);
void net_pong(sw_u32 token);
void net_client_error(sw_u16 code, sw_u32 subject);
void net_ready(sw_u32 max_message, sw_u16 ping_interval);
void net_close(const char *why);
unsigned long net_out_free(void);
unsigned long net_static_bytes(void);
void net_tick(void);
void net_event(UINT msg, WPARAM w, LPARAM l);
void net_test_reuse(long ms, const char *url);
void net_id_stats(unsigned *waiting, unsigned long *refused);
void net_transport_connected(void);
void net_transport_readable(void);
void net_transport_writable(void);
void net_transport_eof(void);
int net_peer_eof(void);
void net_transport_closed(const char *why);

/* main.c */
void sww_status(const char *fmt, ...);
void sww_title(void);
void sww_display_check(int startup);
void sww_fit_frame(const RECT *wa, int initial);
void sww_indicator(void);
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
int doc_open_net(void);
void doc_net_input(void);
void doc_net_closed(void);
void doc_net_tick(void);
void doc_paint_end(pp_paint *pp);
void doc_mem_check(int force);
void doc_mem_log_stats(const char *tag);
const char *doc_images_note(void);
int doc_reports_flush(void);
const char *doc_face_family(sw_u16 face_id, sw_u8 *style);
void *mem_alloc(void *user, sw_size n);
void mem_free(void *user, void *p, sw_size n);

/* view.c */
LRESULT CALLBACK view_proc(HWND h, UINT m, WPARAM w, LPARAM l);
void view_document_changed(void);
void view_scroll_to(sw_i32 y, int update);
void view_place(sw_i32 x, sw_i32 y);
void view_same_page(int on);
void view_pan_to(sw_i32 x, int update);
int view_hit(int c, int r, sw_hit *hit);
void view_click(int c, int r);
HCURSOR view_link_cursor(void);
HCURSOR view_arrow_cursor(void);
void view_cursor_release(void);
void view_cursor_builtin(void);
void view_refresh_hover(void);

/* draw.c */
int draw_init(void);
void draw_free(void);
void draw_fonts_release(void);
void draw_area(const RECT *r);
void draw_paint(HDC hdc, const RECT *r);
void draw_begin(const RECT *r);
void draw_end(void);
void draw_decoding(void *user, const sw_image_info *info);
const void *draw_pixels(sw_u32 image_id, const sw_image **im);
int draw_rec_rows(const sw_rec *rec, sw_i32 *top, sw_i32 *bottom);
void draw_session_palette(int identity);
int draw_declare_palette(sw_u8 *rgb, int identity);
int draw_pal8_table(void);
void draw_session_colours(pc_rgb *out);
int draw_display_changed(const char *why);
/* D7 E5 (D-167): software stretching; the workspace is released at the session's end */
void draw_stretch_release(void);
void draw_stretch_test(int gdi, unsigned fail_next, const char *tag);   /* tests: mode, fault injection, counters */
unsigned long draw_stretch_bytes(void);                                  /* the workspace held now */
void draw_ssdiff(int colw, int rowh, int mut);                            /* tests: GDI against strips, read back */
int draw_dibmap(void);        /* D6.1: report only; 1 when it could not run (no workspace) */
int draw_dibcheck(void);      /* D6.1: RGB555 via BI_RGB vs RGB565 via BI_BITFIELDS, read back; failures */
int draw_mask_place(const sw_rec *rec, const RECT *area, sw_drect *d, sw_drect *v);
void draw_test_fill(int x0, int y0, int x1, int y1, int r, int g, int b);
HGDIOBJ gdi_new(HGDIOBJ o);
void gdi_delete(HGDIOBJ o);

/* test.c */
void log_open(void);
void log_close(void);
void log_line(const char *fmt, ...);
int script_start(const char *path);   /* 1, 0 unreadable, -1 no workspace (D-164) */
void script_step(void);
void test_info(void);
void test_mem(const char *label);
void test_mirror_scroll(int dx, int dy);
void test_release(void);
void test_display_changing(int done);
void test_fail(const char *what);
void test_mask_cmd(char *p);
void script_kick(void);
void script_timer(UINT id);
void test_input_seen(void);
int test_dl_choice(char *path);
void test_dialog_timer(void);
void test_settings_tick(HWND dlg);
int test_settings_confirm(void);
int test_dl_fail_due(unsigned long written, unsigned long n);
int test_dl_cancel_due(unsigned long written);
LONGLONG clock_now(void);
unsigned long clock_us(LONGLONG since);   /* microseconds since a clock_now() */
sw_u32 clock_ticks(void);
unsigned long clock_ticks_to_us(sw_u32 ticks);

/* perf.c: D1/D5.3 instrumentation, active only with the log open */
void perf_start(int on);
int perf_on(void);
LONGLONG perf_msg_begin(void);
void perf_msg_end(LONGLONG t, UINT id);
LONGLONG perf_rx_begin(void);
void perf_rx_read(LONGLONG t, long n);
void perf_rx_slice(LONGLONG t);
void perf_rx_phase(LONGLONG t, int which);
#define PERF_RX_OTHER   0       /* a slice started by: doc_feed, a script */
#define PERF_RX_FDREAD  1
#define PERF_RX_TIMER   2       /* TIMER_INPUT: a cut slice, bytes left, a yield */
#define PERF_RX_FDWRITE 3
#define PERF_RX_FDCLOSE 4
void perf_rx_source(int src);
void perf_rx_yield(void);
void perf_rx_end(int why, int first);
void perf_rx_stats(const char *label);
void perf_decode_begin(const sw_image_info *info);
void perf_decode_end(void);
sw_u32 perf_clock_fn(void *user);
void perf_decode_phase_done(void *user, const sw_image_info *info, const sw_decode_phase *ph);
void perf_gdi_dib(unsigned long us, int stretched);   /* stretched: 0 1:1, 1 GDI stretch, 2 software stretch (D-167) */
void perf_gdi_blit(unsigned long us);
void perf_scroll_swex(unsigned long us);
void perf_scroll_op(unsigned long us);
void perf_paint_begin(void);
void perf_paint_end(void);
void perf_input_done(void);
void perf_placeholder(int server, int reason);
void perf_report(const char *label);
void perf_reset(void);
void perf_crc(int on);
void perf_off(void);

#endif
