/* Splitweb Win32 client: the session, its memory and its input.
 *
 * The input is either a local stream fixture (a server-to-client stream with
 * its preamble, read in 4 KiB pieces; each fixture is a new session, and the
 * answers the client would send are encoded and logged), or the connection
 * to a server (net.c; each connection is a new session, and answers are
 * sent). */
#include <string.h>
#include "sw_win.h"

/* --------------------------------------------------------------- memory */

/* Every allocation, the library's included, comes from this program's
 * private heap and is counted here: requested bytes, not the heap's own
 * overhead. The library also charges its own model of it (D-068). */
void *mem_alloc(void *user, sw_size n)
{
    void *p;
    (void)user;
    p = HeapAlloc(G.heap, 0, n ? n : 1);
    if (!p) {
        G.heap_fail++;
        return 0;
    }
    G.heap_live += (unsigned long)n;
    if (G.heap_live > G.heap_peak)
        G.heap_peak = G.heap_live;
    G.heap_count++;
    return p;
}

void mem_free(void *user, void *p, sw_size n)
{
    (void)user;
    if (!p)
        return;
    HeapFree(G.heap, 0, p);
    G.heap_live -= (unsigned long)n;
}

/* ------------------------------------------------------------ image sink */

/* Bottom-up DIB storage (D-035, D-067): row y of the image is stored at
 * (height - 1 - y) x stride, so the block is drawn as a standard DIB with a
 * positive height. Spans are written in place; there is no second copy. */
static void *sink_create(void *user, const sw_allocator *mem, const sw_image_info *info)
{
    (void)user;
    return mem->alloc(mem->user, (sw_size)info->data_size);
}

static void sink_write(void *user, void *image, const sw_image_info *info, sw_u16 row,
                       sw_u32 x, const sw_u8 *p, sw_u32 n)
{
    sw_u8 *b = (sw_u8 *)image + (sw_u32)(info->height - 1 - row) * info->stride + x;
    (void)user;
    memcpy(b, p, (size_t)n);
}

static void sink_destroy(void *user, const sw_allocator *mem, void *image,
                         const sw_image_info *info)
{
    (void)user;
    mem->free(mem->user, image, (sw_size)info->data_size);
}

/* ---------------------------------------------------------------- faces */

/* The declared faces (D-079): SCALABLE, windows-1252, no advance tables
 * until milestone 2.5d. Face ids are fixed; a face not installed is not
 * declared. */
static const struct { sw_u16 id; const char *family; sw_u8 style; } faces[12] = {
    { 1, "Arial", 0 }, { 2, "Arial", 1 }, { 3, "Arial", 2 }, { 4, "Arial", 3 },
    { 5, "Times New Roman", 0 }, { 6, "Times New Roman", 1 },
    { 7, "Times New Roman", 2 }, { 8, "Times New Roman", 3 },
    { 9, "Courier New", 0 }, { 10, "Courier New", 1 },
    { 11, "Courier New", 2 }, { 12, "Courier New", 3 },
};

static int CALLBACK face_found(const LOGFONTA *lf, const TEXTMETRICA *tm, DWORD type, LPARAM l)
{
    (void)lf;
    (void)tm;
    if (type & TRUETYPE_FONTTYPE)
        *(int *)l = 1;
    return 1;
}

const char *doc_face_family(sw_u16 face_id, sw_u8 *style)
{
    if (face_id < 1 || face_id > 12)
        return 0;
    *style = faces[face_id - 1].style;
    return faces[face_id - 1].family;
}

int doc_init(void)
{
    static sw_u8 buf[2048 + SW_HEADER_SIZE];
    sw_writer w;
    HDC dc = GetDC(NULL);
    int i, have[3] = { 0, 0, 0 };
    for (i = 0; i < 3; i++)
        EnumFontFamiliesA(dc, faces[4 * i].family, (FONTENUMPROCA)face_found, (LPARAM)&have[i]);
    ReleaseDC(NULL, dc);
    sw_w_init(&w, buf, sizeof(buf), 65536UL);
    sw_w_frame_begin(&w, SW_OP_HELLO);
    for (i = 0; i < 12; i++) {
        if (!have[i / 4])
            continue;
        sw_tlv_font_begin(&w, faces[i].id, faces[i].style, 1, SW_CS_WINDOWS_1252,
                          faces[i].family, 0);
        sw_w_tlv_end(&w);
        G.faces++;
    }
    sw_w_frame_end(&w);
    if (sw_w_status(&w) != SW_OK)
        return 0;
    G.hello_len = w.len - SW_HEADER_SIZE;
    memcpy(G.hello, buf + SW_HEADER_SIZE, (size_t)G.hello_len);
    log_line("faces declared: %d (Arial %s, Times New Roman %s, Courier New %s)", G.faces,
             have[0] ? "yes" : "no", have[1] ? "yes" : "no", have[2] ? "yes" : "no");
    return 1;
}

/* --------------------------------------------------------------- input */

/* Input from either source passes through inbuf: the fixture file is read
 * into it, and so is the socket (one recv of at most 4 KiB at a time); the
 * decoder copies frames only into its own frame buffer, and image rows go
 * straight from inbuf to the image sink. */
static sw_u8 inbuf[4096];
static DWORD in_len, in_pos;

#define NET_SLICE_BYTES 16384UL  /* network input per call, then the queue */

static void close_file(void)
{
    if (G.file && G.file != INVALID_HANDLE_VALUE)
        CloseHandle(G.file);
    G.file = 0;
    G.feeding = 0;
    in_len = in_pos = 0;
}

void doc_release(void)
{
    close_file();
    if (G.s) {
        sw_session_release(G.s);
        mem_free(0, G.s, sizeof(sw_session));
        G.s = 0;
    }
    draw_fonts_release();
}

/* LIMITS document_budget as the client declares it: the cost units its
   byte cap holds at about 1.25 bytes per unit (as in 2.5b) */
unsigned long doc_budget_units(void)
{
    return G.prof->doc_kib * 1024UL / 5UL * 4UL;
}

static int session_new(sw_u16 viewport_width)
{
    sw_session_params p;
    const sww_profile *pf = G.prof;
    G.s = (sw_session *)mem_alloc(0, sizeof(sw_session));
    if (!G.s)
        return 0;
    sw_session_params_default(&p);
    p.dec.preamble = 1;
    p.dec.max_message = pf->max_message;
    p.dec.document_budget = doc_budget_units();
    p.dec.viewport_width = viewport_width;
    p.image_cache = pf->cache_kib * 1024UL;
    p.max_images = (sw_u16)pf->max_images;
    p.doc_bytes_max = pf->doc_kib * 1024UL;
    p.keep_previous = pf->keep_previous;
    p.mem_granule = 8;
    p.mem_overhead = 8;
    p.mem_limit = pf->allot_kib * 1024UL - (unsigned long)sizeof(sw_session);
    p.fonts = G.hello;
    p.fonts_len = G.hello_len;
    p.sink.create = sink_create;
    p.sink.write = sink_write;
    p.sink.destroy = sink_destroy;
    p.sink.user = 0;
    if (G.net) {
        /* HELLO's features are set when it is sent (net.c) */
        p.dec.offered = 0;
    }
    if (sw_session_init(G.s, &G.alloc, &p) != SW_OK) {
        mem_free(0, G.s, sizeof(sw_session));
        G.s = 0;
        return 0;
    }
    G.session_serial++;
    return 1;
}

static void session_reset(void)
{
    doc_release();
    G.file_name[0] = 0;
    G.docs = G.fed = 0;
    G.paused = G.eof = G.fatal = 0;
    G.charset_ok = 1;
    view_document_changed();
}

int doc_open(const char *file, const char *url)
{
    char name[MAX_PATH];
    lstrcpyA(name, file);
    session_reset();
    G.file = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, NULL);
    if (G.file == INVALID_HANDLE_VALUE) {
        G.file = 0;
        sww_status("Cannot open the local fixture for %s.", url);
        sww_title();
        sww_nav_buttons();
        return 0;
    }
    /* a fixture's viewport is the stream's: no width check */
    if (!session_new(0)) {
        close_file();
        sww_status("The session could not start.");
        return 0;
    }
    lstrcpyA(G.file_name, name);
    draw_session_palette(0);    /* fixtures are generated for the stand-in */
    G.feeding = 1;
    G.step = 1;
    sww_title();
    sww_nav_buttons();
    sww_status("Loading local fixture %s ...", url);
    if (!G.test)
        PostMessageA(G.frame, WM_APP_FEED, 0, 0);
    return 1;
}

/* A new session for a new connection: nothing survives a reconnection
 * (6.1). The document shown so far is released with the old session. */
int doc_open_net(void)
{
    session_reset();
    in_len = in_pos = 0;
    if (!session_new(G.declared_w ? G.declared_w : (sw_u16)G.vw))
        return 0;
    G.feeding = 1;
    G.step = 0;
    return 1;
}

/* The connection closed: what arrived stays shown, nothing more is read. */
void doc_net_closed(void)
{
    dl_closed();
    G.feeding = 0;
    in_len = in_pos = 0;
    if (G.s && G.s->in_doc)
        log_line("network: the connection closed inside a document; it stays incomplete");
}

static void answer(sw_u16 code, sw_u32 subject)
{
    sw_u8 b[64];
    sw_writer w;
    if (G.net) {
        net_client_error(code, subject);
        return;
    }
    sw_w_init(&w, b, sizeof(b), 65536UL);
    sw_enc_client_error(&w, code, subject, 0);
    log_line("answer (not sent, local fixture): CLIENT_ERROR code %u subject %lu, %lu bytes",
             (unsigned)code, (unsigned long)subject, (unsigned long)w.len);
}

static void doc_url(char *u)
{
    const sw_doc *d = G.s ? sw_session_document(G.s) : 0;
    int n = 0;
    if (d && d->url_len) {
        n = d->url_len < SWW_URL_MAX ? d->url_len : SWW_URL_MAX;
        memcpy(u, d->url, (size_t)n);
    }
    u[n] = 0;
}

/* The INITIAL position of the document being received (10.9): applied at its
   END_DOCUMENT, forgotten at the next BEGIN_DOCUMENT or when it never ends. */
static struct {
    int valid;
    sw_u32 revision;
    sw_i32 x, y;
} initial;

/* SCROLL_TO (10.9): the decoder has checked it and says whether it applies. */
static void scroll_to(const sw_msg_scroll_to *t)
{
    if (t->disposition == SW_SCROLL_AT_END) {
        initial.valid = 1;
        initial.revision = t->revision;
        initial.x = sw_fx_round(t->x);
        initial.y = sw_fx_round(t->y);
        return;
    }
    if (t->disposition != SW_SCROLL_NOW) {
        log_line("network: SCROLL_TO for revision %lu ignored (not the document shown)",
                 (unsigned long)t->revision);
        return;
    }
    if (!(t->flags & SW_SCROLL_URL_ONLY)) {
        view_pan_to(sw_fx_round(t->x), 0);
        view_scroll_to(sw_fx_round(t->y), 0);
    }
    if (t->url.n) {
        char u[SWW_URL_MAX + 1];
        int n = t->url.n < SWW_URL_MAX ? (int)t->url.n : SWW_URL_MAX;
        memcpy(u, t->url.p, (size_t)n);     /* ascii, checked by the decoder */
        u[n] = 0;
        if (G.net)
            lstrcpyA(G.url, u);
        sww_set_address(u);
    }
    log_line("network: SCROLL_TO FRAGMENT revision %lu%s, at %ld,%ld: %s", (unsigned long)t->revision,
             (t->flags & SW_SCROLL_URL_ONLY) ? " (address only)" : "", (long)G.sx, (long)G.sy, G.url);
    if (G.net) {
        G.loading = 0;      /* the answer to a navigation request */
        sww_status("Done: %s", G.url);
        G.net_events++;
        script_kick();
    }
}

static void message(void)
{
    const sw_message *m = &G.s->dec.msg;
    switch (m->op) {
    case SW_OP_HELLO_ACK:
        G.charset_ok = (m->u.hello_ack.charset == SW_CS_WINDOWS_1252);
        log_line("session: protocol %u.%u, features 0x%x, charset %u, pixel format %u, max_message %lu, ping interval %u s",
                 (unsigned)SW_VERSION_MAJOR, (unsigned)SW_VERSION_MINOR, (unsigned)G.s->dec.features,
                 (unsigned)m->u.hello_ack.charset, (unsigned)m->u.hello_ack.pixel_format,
                 (unsigned long)m->u.hello_ack.max_message, (unsigned)m->u.hello_ack.ping_interval);
        if (!G.charset_ok)
            sww_status("The session's charset (%u) is not one this client declares: its text is not drawn.",
                       (unsigned)m->u.hello_ack.charset);
        if (G.net)
            net_ready(m->u.hello_ack.max_message, m->u.hello_ack.ping_interval);
        break;
    case SW_OP_PING:
        if (G.net)
            net_pong(m->u.token);
        break;
    case SW_OP_DOWNLOAD_OFFER:
        dl_offer(&m->u.download_offer);
        break;
    case SW_OP_DOWNLOAD_END:
        dl_end(&m->u.download_end);
        break;
    case SW_OP_SCROLL_TO:
        scroll_to(&m->u.scroll_to);
        break;
    case SW_OP_BEGIN_DOCUMENT:
        initial.valid = 0;
        if (G.net)
            sww_status("Receiving a document from the server ...");
        else
            sww_status("Receiving document %lu of the local fixture ...", G.docs + 1);
        break;
    case SW_OP_END_DOCUMENT:
        G.docs++;
        if (initial.valid && initial.revision == m->u.end.revision) {
            view_document_changed();        /* the new document, at its top */
            view_place(initial.x, initial.y);
            log_line("network: INITIAL position %ld,%ld, at %ld,%ld", (long)initial.x, (long)initial.y,
                     (long)G.sx, (long)G.sy);
        }
        initial.valid = 0;
        if (G.net) {
            char u[SWW_URL_MAX + 1];
            const sw_doc *d = sw_session_document(G.s);
            G.loading = 0;
            doc_url(u);
            sww_status("Done: %s%s", u, d && d->incomplete ? " (incomplete: over this client's limits)"
                       : d && (d->flags & 2) ? " (shortened by the server to fit this client)" : "");
            log_line("network: document %lu, revision %lu, %s, %lu records", G.docs,
                     (unsigned long)m->u.end.revision, u, d ? (unsigned long)d->records : 0UL);
            G.net_events++;
            script_kick();
        } else {
            if (G.step)
                G.paused = 1;
            sww_status("Done: local fixture, document %lu%s.", G.docs,
                       G.step ? " (F8: next document of the stream, if any)" : "");
        }
        break;
    case SW_OP_ERROR: {
        char t[201];
        int n = m->u.error.message.n < 200 ? m->u.error.message.n : 200;
        memcpy(t, m->u.error.message.p, (size_t)n);
        t[n] = 0;
        sww_status("Server error %u: %s", (unsigned)m->u.error.code, t);
        log_line("server ERROR %u%s: %s", (unsigned)m->u.error.code, m->u.error.fatal ? " (fatal)" : "", t);
        if (G.net) {
            G.loading = 0;      /* the answer to a navigation request */
            G.net_events++;
            script_kick();
        }
        break;
    }
    }
}

static void stream_stopped(void)
{
    G.fatal = 1;
    log_line("stream stopped: reason %u, problem %u, CLIENT_ERROR %u", (unsigned)G.s->fatal.reason,
             (unsigned)G.s->fatal.problem, (unsigned)G.s->fatal.client_error);
    if (G.s->fatal.client_error)
        answer(G.s->fatal.client_error, G.s->fatal.subject);
    if (G.net) {
        char why[160];
        if (G.s->fatal.reason == SW_STOP_PREAMBLE && G.s->fatal.problem == SW_P_BAD_MAGIC) {
            lstrcpyA(why, "the program on that port is not a Splitweb server (check the port)");
        } else if (G.s->fatal.reason == SW_STOP_PREAMBLE) {
            wsprintfA(why, "incompatible protocol: the server accepted version %u.%u, this client speaks %u.%u",
                      (unsigned)G.s->dec.pre.major, (unsigned)G.s->dec.pre.minor,
                      (unsigned)SW_VERSION_MAJOR, (unsigned)SW_VERSION_MINOR);
        } else if (G.s->fatal.reason == SW_STOP_CLOSED) {
            lstrcpyA(why, "the server ended the session with a fatal error");
        } else {
            wsprintfA(why, "the server's stream broke the protocol (reason %u, problem %u)",
                      (unsigned)G.s->fatal.reason, (unsigned)G.s->fatal.problem);
        }
        net_close(why);
    } else {
        close_file();
        sww_status("The local fixture's stream stopped (reason %u, problem %u); what arrived is shown.",
                   (unsigned)G.s->fatal.reason, (unsigned)G.s->fatal.problem);
    }
}

/* Decodes what is in inbuf. Returns 0 if the stream stopped. */
static int decode_input(void)
{
    int i;
    while (in_pos < in_len && G.feeding && !G.paused) {
        sw_size used = 0;
        int ev = sw_session_feed(G.s, inbuf + in_pos, (sw_size)(in_len - in_pos), &used);
        in_pos += (DWORD)used;
        for (i = 0; i < G.s->nresp; i++)
            answer(G.s->resp[i].code, G.s->resp[i].subject);
        if (ev == SW_EV_MESSAGE) {
            message();
        } else if (ev == SW_EV_DOWNLOAD_CHUNK) {
            dl_chunk(G.s->dec.chunk, G.s->dec.chunk_len);
        } else if (ev == SW_EV_PREAMBLE && G.s->dec.pre.status != 0) {
            /* the server refused the session (6.3); the reason is valid now */
            char r[101], why[256];
            int k = G.s->dec.pre.reason.n < 100 ? (int)G.s->dec.pre.reason.n : 100;
            memcpy(r, G.s->dec.pre.reason.p, (size_t)k);
            r[k] = 0;
            for (i = 0; i < k; i++)
                if ((unsigned char)r[i] < 0x20)
                    r[i] = '?';
            /* 6.3: 1 VERSION_UNSUPPORTED, 2 SERVER_BUSY */
            log_line("session refused by the server: preamble status %u", (unsigned)G.s->dec.pre.status);
            if (G.s->dec.pre.status == 2)
                wsprintfA(why, "the server is busy (it has too many sessions); try again later%s%s",
                          k ? ". It says: " : "", r);
            else if (G.s->dec.pre.status == 1)
                wsprintfA(why, "incompatible protocol: the server does not support version %u.%u%s%s",
                          (unsigned)SW_VERSION_MAJOR, (unsigned)SW_VERSION_MINOR, k ? ". It says: " : "", r);
            else
                wsprintfA(why, "the server refused the session (status %u%s%s)", (unsigned)G.s->dec.pre.status,
                          k ? ": " : "", r);
            G.fatal = 1;
            if (G.net) {
                net_close(why);
            } else {
                close_file();
                sww_status("The local fixture's stream: %s.", why);
            }
            return 0;
        } else if (ev == SW_EV_FATAL) {
            stream_stopped();
            return 0;
        } else if (ev == SW_EV_NEED_INPUT) {
            break;
        }
    }
    return 1;
}

#define PROGRESS_MS 300UL   /* network: a document in progress is redrawn at most this often */

static void after_input(void)
{
    static DWORD t_shown;
    /* Over the network a document can arrive in many small reads: redrawing
       it after each one starved the window's timers on the test machine
       (D-086). While it is in progress it is redrawn every PROGRESS_MS
       (doc_net_tick); its end, at once. */
    if (G.s && G.s->changed && G.net && G.s->in_doc && GetTickCount() - t_shown < PROGRESS_MS)
        return;
    if (G.s && G.s->changed) {
        char u[SWW_URL_MAX + 1];
        t_shown = GetTickCount();
        G.s->changed = 0;
        view_document_changed();
        doc_url(u);
        if (u[0]) {
            if (G.net)
                lstrcpyA(G.url, u);    /* the effective URL, as the server says */
            sww_set_address(u);
        }
        sww_title();                   /* after G.url: never the previous address */
    }
    sww_nav_buttons();
}

static void end_of_stream(void)
{
    sw_session_finish(G.s);
    close_file();
    G.eof = 1;
    if (!G.fatal)
        sww_status("Local fixture complete: %lu document%s.", G.docs, G.docs == 1 ? "" : "s");
}

/* Local fixture: decodes until the next document ends (step mode), the
 * input ends or the stream stops. One 4 KiB piece per call unless
 * whole_document. */
void doc_feed(int whole_document)
{
    if (G.net) {
        doc_net_input();
        return;
    }
    while (G.feeding && !G.paused) {
        if (in_pos >= in_len) {
            DWORD got = 0;
            if (!ReadFile(G.file, inbuf, sizeof(inbuf), &got, NULL) || got == 0) {
                end_of_stream();
                break;
            }
            in_len = got;
            in_pos = 0;
            G.fed += got;
        }
        if (!decode_input())
            break;
        if (!whole_document)
            break;
    }
    after_input();
    if (G.feeding && !G.paused && !whole_document)
        PostMessageA(G.frame, WM_APP_FEED, 0, 0);
}

/* Network: reads and decodes at most NET_SLICE_BYTES, then returns to the
 * message loop (D-086). It reads nothing while the user's input waits in
 * the queue (a timer resumes it after that input, which posted socket
 * events would otherwise overtake), or while the output buffer lacks room
 * for the answers that decoding may cause (FD_WRITE resumes it). */
void doc_net_input(void)
{
    static int yielded;
    unsigned long done = 0;
    LONGLONG t0;
    unsigned long us;
    if (!G.net || !G.feeding || !G.s || G.net_state == NET_IDLE)
        return;
    /* at most one yield in a row: input that keeps arriving (the mouse
       moving) cannot stop the reading */
    if (!yielded && (GetQueueStatus(QS_INPUT) >> 16)) {
        yielded = 1;
        G.net_yields++;
        SetTimer(G.frame, TIMER_INPUT, 1, NULL);
        return;
    }
    yielded = 0;
    t0 = clock_now();
    G.net_calls++;
    while (done < NET_SLICE_BYTES && G.feeding && G.net_state != NET_IDLE) {
        if (net_out_free() < NET_OUT_RESERVE)
            break;
        if (in_pos >= in_len) {
            long n = G.tr->read(inbuf, (long)sizeof(inbuf));
            if (n == 0)
                break;              /* FD_READ comes with more */
            if (n < 0) {
                net_close("the server closed the connection");
                break;
            }
            in_len = (DWORD)n;
            in_pos = 0;
            G.net_recv += (unsigned long)n;
            done += (unsigned long)n;
        }
        if (!decode_input())
            break;
    }
    after_input();
    us = clock_us(t0);
    if (us > G.net_max_us)
        G.net_max_us = us;
    /* bytes left in inbuf, or a slice used up with more maybe waiting:
       continue after what the queue holds */
    if (G.feeding && G.net_state != NET_IDLE && net_out_free() >= NET_OUT_RESERVE
        && (in_pos < in_len || done >= NET_SLICE_BYTES))
        SetTimer(G.frame, TIMER_INPUT, 1, NULL);
}

/* TIMER_NET: shows the progress of a document whose input has paused. */
void doc_net_tick(void)
{
    if (G.net && G.s)
        after_input();
}

void doc_next(void)
{
    if (G.net || !G.feeding || !G.paused)
        return;
    G.paused = 0;
    sww_status("Reading the next document of the local fixture ...");
    if (!G.test)
        PostMessageA(G.frame, WM_APP_FEED, 0, 0);
}

void doc_stop(void)
{
    if (G.net || !G.feeding)
        return;
    close_file();
    sww_status("Stopped: the rest of the local fixture is not read.");
    sww_nav_buttons();
}
