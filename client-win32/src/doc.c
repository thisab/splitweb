/* Splitweb Win32 client: the session, its memory and its input.
 *
 * In phase A the input is a local stream fixture: a server-to-client stream
 * with its preamble, read in 4 KiB pieces, one piece per posted message so
 * that the window stays responsive (the shape the socket's FD_READ will have
 * in phase B). Each fixture is a new session, as a reconnection would be.
 * Answers the client would send (CLIENT_ERROR) are encoded and logged. */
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

static sw_u8 inbuf[4096];
static DWORD in_len, in_pos;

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

int doc_open(const char *file, const char *url)
{
    sw_session_params p;
    const sww_profile *pf = G.prof;
    char name[MAX_PATH];
    lstrcpyA(name, file);
    doc_release();
    G.file_name[0] = 0;
    G.docs = G.fed = 0;
    G.paused = G.eof = G.fatal = 0;
    G.charset_ok = 1;
    view_document_changed();
    G.file = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, NULL);
    if (G.file == INVALID_HANDLE_VALUE) {
        G.file = 0;
        sww_status("Cannot open the local fixture for %s.", url);
        sww_title();
        sww_nav_buttons();
        return 0;
    }
    G.s = (sw_session *)mem_alloc(0, sizeof(sw_session));
    if (!G.s) {
        close_file();
        sww_status("Out of memory.");
        return 0;
    }
    sw_session_params_default(&p);
    p.dec.preamble = 1;
    p.dec.max_message = pf->max_message;
    /* LIMITS document_budget as the client declares it: the cost units its
       byte cap holds at about 1.25 bytes per unit (as in 2.5b) */
    p.dec.document_budget = pf->doc_kib * 1024UL / 5UL * 4UL;
    p.dec.viewport_width = 0;   /* a fixture's viewport is the stream's */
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
    if (sw_session_init(G.s, &G.alloc, &p) != SW_OK) {
        mem_free(0, G.s, sizeof(sw_session));
        G.s = 0;
        close_file();
        sww_status("The session could not start.");
        return 0;
    }
    lstrcpyA(G.file_name, name);
    G.feeding = 1;
    G.step = 1;
    sww_title();
    sww_nav_buttons();
    sww_status("Loading local fixture %s ...", url);
    if (!G.test)
        PostMessageA(G.frame, WM_APP_FEED, 0, 0);
    return 1;
}

static void log_answer(sw_u16 code, sw_u32 subject)
{
    sw_u8 b[64];
    sw_writer w;
    sw_w_init(&w, b, sizeof(b), 65536UL);
    sw_enc_client_error(&w, code, subject, 0);
    log_line("answer (not sent, local fixture): CLIENT_ERROR code %u subject %lu, %lu bytes",
             (unsigned)code, (unsigned long)subject, (unsigned long)w.len);
}

static void message(void)
{
    const sw_message *m = &G.s->dec.msg;
    switch (m->op) {
    case SW_OP_HELLO_ACK:
        G.charset_ok = (m->u.hello_ack.charset == SW_CS_WINDOWS_1252);
        log_line("session: charset %u, pixel format %u", (unsigned)m->u.hello_ack.charset,
                 (unsigned)m->u.hello_ack.pixel_format);
        if (!G.charset_ok)
            sww_status("This fixture's charset (%u) is not one this client declares: its text is not drawn.",
                       (unsigned)m->u.hello_ack.charset);
        break;
    case SW_OP_BEGIN_DOCUMENT:
        sww_status("Receiving document %lu of the local fixture ...", G.docs + 1);
        break;
    case SW_OP_END_DOCUMENT:
        G.docs++;
        if (G.step)
            G.paused = 1;
        sww_status("Done: local fixture, document %lu%s.", G.docs,
                   G.step ? " (F8: next document of the stream, if any)" : "");
        break;
    case SW_OP_ERROR: {
        char t[201];
        int n = m->u.error.message.n < 200 ? m->u.error.message.n : 200;
        memcpy(t, m->u.error.message.p, (size_t)n);
        t[n] = 0;
        sww_status("Server error %u: %s", (unsigned)m->u.error.code, t);
        break;
    }
    }
}

static void end_of_stream(void)
{
    sw_session_finish(G.s);
    close_file();
    G.eof = 1;
    if (!G.fatal)
        sww_status("Local fixture complete: %lu document%s.", G.docs, G.docs == 1 ? "" : "s");
}

/* Decodes input until the next document ends (step mode), the input ends or
 * the stream stops. One 4 KiB piece per call unless whole_document. */
void doc_feed(int whole_document)
{
    int i;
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
        while (in_pos < in_len && G.feeding && !G.paused) {
            sw_size used = 0;
            int ev = sw_session_feed(G.s, inbuf + in_pos, (sw_size)(in_len - in_pos), &used);
            in_pos += (DWORD)used;
            for (i = 0; i < G.s->nresp; i++)
                log_answer(G.s->resp[i].code, G.s->resp[i].subject);
            if (ev == SW_EV_MESSAGE) {
                message();
            } else if (ev == SW_EV_FATAL) {
                G.fatal = 1;
                log_line("stream stopped: reason %u, problem %u, CLIENT_ERROR %u", (unsigned)G.s->fatal.reason,
                         (unsigned)G.s->fatal.problem, (unsigned)G.s->fatal.client_error);
                if (G.s->fatal.client_error)
                    log_answer(G.s->fatal.client_error, G.s->fatal.subject);
                close_file();
                sww_status("The local fixture's stream stopped (reason %u, problem %u); what arrived is shown.",
                           (unsigned)G.s->fatal.reason, (unsigned)G.s->fatal.problem);
            } else if (ev == SW_EV_NEED_INPUT) {
                break;
            }
        }
        if (!whole_document)
            break;
    }
    if (G.s && G.s->changed) {
        G.s->changed = 0;
        view_document_changed();
        sww_title();
        {
            const sw_doc *d = sw_session_document(G.s);
            if (d && d->url_len) {
                char u[SWW_URL_MAX + 1];
                int n = d->url_len < SWW_URL_MAX ? d->url_len : SWW_URL_MAX;
                memcpy(u, d->url, (size_t)n);
                u[n] = 0;
                sww_set_address(u);
            }
        }
    }
    sww_nav_buttons();
    if (G.feeding && !G.paused && !whole_document)
        PostMessageA(G.frame, WM_APP_FEED, 0, 0);
}

void doc_next(void)
{
    if (!G.feeding || !G.paused)
        return;
    G.paused = 0;
    sww_status("Reading the next document of the local fixture ...");
    if (!G.test)
        PostMessageA(G.frame, WM_APP_FEED, 0, 0);
}

void doc_stop(void)
{
    if (!G.feeding)
        return;
    close_file();
    sww_status("Stopped: the rest of the local fixture is not read.");
    sww_nav_buttons();
}
