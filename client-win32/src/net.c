/* Splitweb Win32 client: the connection to the server (2.5c phase B, D-086).
 *
 * Two layers. The transport moves bytes: here the development plaintext
 * channel over Winsock 1.1 (PROTOCOL.md 6.1), behind sww_transport so that
 * the secure channel of milestone 2.6 can take its place. The connection
 * layer above it opens the session, sends the client's frames from one
 * bounded output buffer, and keeps the connection state, its timeouts and
 * keepalive. Decoding stays in libsplitweb, fed by doc.c.
 *
 * Everything runs on the window thread: WSAAsyncSelect posts the socket's
 * events to the frame window, and every handler does a bounded amount of
 * work (D-086). Nothing here blocks. */
#include <string.h>
#include <winsock.h>
#include "sw_win.h"

/* Winsock 1.1 is loaded at run time, in network mode only: local fixture
 * mode keeps working on a Windows 95 installation without TCP/IP, where
 * WSOCK32.DLL may be missing (D-086). Every function below is part of the
 * Windows Sockets 1.1 specification and implemented by the WSOCK32.DLL of
 * Windows 95 and 98. */
static HINSTANCE ws_dll;
static int (PASCAL FAR *ws_startup)(WORD, LPWSADATA);
static int (PASCAL FAR *ws_cleanup)(void);
static int (PASCAL FAR *ws_lasterror)(void);
static int (PASCAL FAR *ws_asyncselect)(SOCKET, HWND, u_int, long);
static HANDLE (PASCAL FAR *ws_gethostbyname)(HWND, u_int, const char FAR *, char FAR *, int);
static int (PASCAL FAR *ws_cancel)(HANDLE);
static SOCKET (PASCAL FAR *ws_socket)(int, int, int);
static int (PASCAL FAR *ws_connect)(SOCKET, const struct sockaddr FAR *, int);
static int (PASCAL FAR *ws_recv)(SOCKET, char FAR *, int, int);
static int (PASCAL FAR *ws_send)(SOCKET, const char FAR *, int, int);
static int (PASCAL FAR *ws_setsockopt)(SOCKET, int, int, const char FAR *, int);
static int (PASCAL FAR *ws_closesocket)(SOCKET);
static u_short (PASCAL FAR *ws_htons)(u_short);
static unsigned long (PASCAL FAR *ws_inet_addr)(const char FAR *);

static int ws_load(void)
{
    static const char *const names[14] = {
        "WSAStartup", "WSACleanup", "WSAGetLastError", "WSAAsyncSelect", "WSAAsyncGetHostByName",
        "WSACancelAsyncRequest", "socket", "connect", "recv", "send", "setsockopt", "closesocket",
        "htons", "inet_addr"
    };
    FARPROC f[14];
    int i;
    ws_dll = LoadLibraryA("WSOCK32.DLL");
    if (!ws_dll)
        return 0;
    for (i = 0; i < 14; i++) {
        f[i] = GetProcAddress(ws_dll, names[i]);
        if (!f[i]) {
            log_line("network: WSOCK32.DLL lacks %s", names[i]);
            FreeLibrary(ws_dll);
            ws_dll = 0;
            return 0;
        }
    }
    *(FARPROC *)&ws_startup = f[0];
    *(FARPROC *)&ws_cleanup = f[1];
    *(FARPROC *)&ws_lasterror = f[2];
    *(FARPROC *)&ws_asyncselect = f[3];
    *(FARPROC *)&ws_gethostbyname = f[4];
    *(FARPROC *)&ws_cancel = f[5];
    *(FARPROC *)&ws_socket = f[6];
    *(FARPROC *)&ws_connect = f[7];
    *(FARPROC *)&ws_recv = f[8];
    *(FARPROC *)&ws_send = f[9];
    *(FARPROC *)&ws_setsockopt = f[10];
    *(FARPROC *)&ws_closesocket = f[11];
    *(FARPROC *)&ws_htons = f[12];
    *(FARPROC *)&ws_inet_addr = f[13];
    return 1;
}

#define WSAStartup ws_startup
#define WSACleanup ws_cleanup
#define WSAGetLastError ws_lasterror
#define WSAAsyncSelect ws_asyncselect
#define WSAAsyncGetHostByName ws_gethostbyname
#define WSACancelAsyncRequest ws_cancel
#define socket ws_socket
#define connect ws_connect
#define recv ws_recv
#define send ws_send
#define setsockopt ws_setsockopt
#define closesocket ws_closesocket
#define htons ws_htons
#define inet_addr ws_inet_addr

#define OUT_SIZE      8192UL    /* client frames waiting to be sent */
#define HANDSHAKE_MS  15000UL   /* TCP connection, preamble and HELLO_ACK */
#define RESIZE_MS     300UL     /* a RESIZE waits for the window to settle */
#define TICK_MS       250U

/* ------------------------------------------------- plaintext transport */

static SOCKET sock = INVALID_SOCKET;
static HANDLE lookup;
static char hostent_buf[MAXGETHOSTSTRUCT];
static unsigned short tr_port;
static int wsa_ok;

static void pt_close(void)
{
    if (lookup) {
        WSACancelAsyncRequest(lookup);
        lookup = 0;
    }
    if (sock != INVALID_SOCKET) {
        WSAAsyncSelect(sock, G.frame, 0, 0);
        closesocket(sock);
        sock = INVALID_SOCKET;
    }
}

static int pt_connect(unsigned long addr)
{
    struct sockaddr_in sa;
    BOOL one = TRUE;
    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock == INVALID_SOCKET)
        return 0;
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof(one));
    if (WSAAsyncSelect(sock, G.frame, WM_APP_SOCKET, FD_CONNECT | FD_READ | FD_WRITE | FD_CLOSE)
        == SOCKET_ERROR)
        return 0;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(tr_port);
    sa.sin_addr.s_addr = addr;
    if (connect(sock, (struct sockaddr *)&sa, sizeof(sa)) == SOCKET_ERROR
        && WSAGetLastError() != WSAEWOULDBLOCK)
        return 0;
    return 1;
}

/* Starts connecting to host (a dotted address, or a name looked up without
 * blocking): the server endpoint, never a website. */
static int pt_open(const char *host, unsigned short port)
{
    unsigned long a;
    if (!wsa_ok)
        return 0;
    tr_port = port;
    a = inet_addr(host);
    if (a != INADDR_NONE)
        return pt_connect(a);
    lookup = WSAAsyncGetHostByName(G.frame, WM_APP_LOOKUP, host, hostent_buf, sizeof(hostent_buf));
    return lookup != 0;
}

static long pt_read(sw_u8 *p, long cap)
{
    int n;
    if (sock == INVALID_SOCKET)
        return -1;
    n = recv(sock, (char *)p, (int)cap, 0);
    if (n > 0)
        return n;
    if (n == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK)
        return 0;
    return -1;      /* closed by the peer (0) or failed */
}

static long pt_write(const sw_u8 *p, long n)
{
    int k;
    if (sock == INVALID_SOCKET)
        return -1;
    k = send(sock, (const char *)p, (int)n, 0);
    if (k >= 0)
        return k;
    return WSAGetLastError() == WSAEWOULDBLOCK ? 0 : -1;
}

static void pt_event(UINT msg, WPARAM w, LPARAM l)
{
    int err = WSAGETSELECTERROR(l);
    if (msg == WM_APP_LOOKUP) {
        const struct hostent *he = (const struct hostent *)hostent_buf;
        if ((HANDLE)w != lookup)
            return;
        lookup = 0;
        if (WSAGETASYNCERROR(l) || !he->h_addr_list || !he->h_addr_list[0]) {
            net_transport_closed("the server's name could not be resolved");
            return;
        }
        if (!pt_connect(*(const unsigned long *)he->h_addr_list[0]))
            net_transport_closed("the connection could not be started");
        return;
    }
    if ((SOCKET)w != sock)
        return;     /* an event of a socket already closed */
    switch (WSAGETSELECTEVENT(l)) {
    case FD_CONNECT:
        if (err)
            net_transport_closed(err == WSAECONNREFUSED ? "the server refused the connection"
                                 : err == WSAETIMEDOUT ? "the server did not answer"
                                 : "the connection failed");
        else
            net_transport_connected();
        break;
    case FD_READ:
        net_transport_readable();
        break;
    case FD_WRITE:
        net_transport_writable();
        break;
    case FD_CLOSE:
        if (err)
            net_transport_closed("the connection was lost");
        else
            net_transport_eof();    /* what arrived before is still read */
        break;
    }
}

const sww_transport plaintext = {
    "development plaintext (not encrypted)", pt_open, pt_read, pt_write, pt_close, pt_event
};

/* --------------------------------------------------- connection layer */

static sw_u8 out[OUT_SIZE];
static unsigned long out_len, out_off;
static unsigned long peer_max = 8192UL;       /* until HELLO_ACK (6.4) */
static unsigned long ping_ms;
#define EOF_MS        5000UL    /* reading what preceded the peer's close */

static DWORD t_state, t_send, t_recv, t_resize, t_eof;
static int peer_eof;
static sw_u32 ping_token;
static char pending[SWW_URL_MAX + 1];
static int pending_len = -1;
static int resize_due;
static sw_u16 hello_w, hello_h;

int net_init(void)
{
    WSADATA wd;
    char t[16];
    G.tr = &plaintext;
    GetPrivateProfileStringA("network", "transport", "", t, sizeof(t), G.ini);
    if (!lstrcmpiA(t, "plaintext")) {
        G.net = 1;
    } else if (t[0]) {
        /* no fallback: a channel that is not available is an error (6.1) */
        log_line("network: transport \"%s\" is not available in this version", t);
        G.net_refused = 1;
        return 1;
    } else {
        return 1;   /* local fixture mode */
    }
    GetPrivateProfileStringA("network", "server", "127.0.0.1", G.server, sizeof(G.server), G.ini);
    G.port = (unsigned short)GetPrivateProfileIntA("network", "port", 8091, G.ini);
    GetPrivateProfileStringA("network", "home", "", G.home, sizeof(G.home), G.ini);
    if (!ws_load()) {
        log_line("network: WSOCK32.DLL (Winsock 1.1) is not available");
    } else if (WSAStartup(MAKEWORD(1, 1), &wd) == 0) {
        wsa_ok = 1;
        log_line("network: %s, Winsock %u.%u (%s); server %s port %u", G.tr->name,
                 (unsigned)LOBYTE(wd.wVersion), (unsigned)HIBYTE(wd.wVersion), wd.szDescription,
                 G.server, (unsigned)G.port);
    } else {
        log_line("network: WSAStartup(1.1) failed");
        FreeLibrary(ws_dll);
        ws_dll = 0;
    }
    return 1;
}

void net_shutdown(void)
{
    if (G.net_state != NET_IDLE)
        net_close(0);
    if (wsa_ok)
        WSACleanup();
    wsa_ok = 0;
    if (ws_dll)
        FreeLibrary(ws_dll);
    ws_dll = 0;
}

static void flush(void)
{
    while (out_off < out_len && G.net_state != NET_IDLE) {
        long n = G.tr->write(out + out_off, (long)(out_len - out_off));
        if (n < 0) {
            net_close("the connection was lost while sending");
            return;
        }
        if (n == 0)
            return;         /* FD_WRITE will come */
        out_off += (unsigned long)n;
        G.net_sent += (unsigned long)n;
        t_send = GetTickCount();
    }
    if (out_off == out_len)
        out_off = out_len = 0;
}

/* A writer on the free part of the output buffer. */
static void out_begin(sw_writer *w)
{
    if (out_off) {
        memmove(out, out + out_off, (size_t)(out_len - out_off));
        out_len -= out_off;
        out_off = 0;
    }
    sw_w_init(w, out + out_len, (sw_u32)(OUT_SIZE - out_len), (sw_u32)peer_max);
}

static int out_end(sw_writer *w, const char *what)
{
    if (sw_w_status(w) != SW_OK) {
        log_line("network: %s not sent (encoder status %d, %lu bytes)", what, sw_w_status(w),
                 (unsigned long)w->len);
        return 0;
    }
    out_len += w->len;
    flush();
    return 1;
}

/* For dl.c: a download message (sw_dl_*) written into the output buffer.
   The caller checks net_out_free() first; the library changes the download
   only when the message was encoded. */
void net_writer_begin(sw_writer *w)
{
    out_begin(w);
}

int net_writer_end(sw_writer *w, const char *what)
{
    return out_end(w, what);
}

/* this file's buffers (doc.c's input buffer is counted by the caller) */
unsigned long net_static_bytes(void)
{
    return (unsigned long)(sizeof(out) + sizeof(hostent_buf) + sizeof(pending));
}

unsigned long net_out_free(void)
{
    return OUT_SIZE - (out_len - out_off);
}

static sw_u16 clamp16(int v, int lo, int hi)
{
    return (sw_u16)(v < lo ? lo : v > hi ? hi : v);
}

/* Features this client lists in HELLO: the 1.1 ones only once the server's
   preamble has accepted minor 1 or later (5.9, 6.4). */
static sw_u16 offered(void)
{
    sw_u16 f = (sw_u16)(SW_FEATURE_BIT(SW_FEAT_STICKY_LAYERS) | SW_FEATURE_BIT(SW_FEAT_IMAGE_STRETCH));
    if (G.s && G.s->dec.minor >= 1)
        f = (sw_u16)(f | SW_FEATURE_BIT(SW_FEAT_NAVIGATION_CONTROLS) | SW_FEATURE_BIT(SW_FEAT_DOWNLOADS));
    return f;
}

/* A feature the server enabled in this session. */
int net_feature(int id)
{
    return G.net_state == NET_READY && G.s && (G.s->dec.features & SW_FEATURE_BIT(id)) != 0;
}

/* The connection is open: the preamble goes first, alone. HELLO waits for
   the server's preamble, whose minor decides the features offered (6.4). */
static void send_preamble(void)
{
    sw_writer w;
    out_begin(&w);
    sw_enc_preamble(&w, SW_VERSION_MAJOR, SW_VERSION_MINOR);
    out_end(&w, "preamble");
}

static void send_hello(void)
{
    sw_writer w;
    OSVERSIONINFOA v;
    const char *plat = "windows";
    sw_u16 cs = SW_CS_WINDOWS_1252;
    sw_u16 features[SW_FEAT_LAST];
    sw_u16 offer = offered();
    int nf = 0;
    sw_u8 fmt[1];
    sw_u8 rgb[3 * 256];
    int pal8 = G.prof->mib <= 2 || G.bpp <= 8, i;
    v.dwOSVersionInfoSize = sizeof(v);
    if (GetVersionExA(&v) && v.dwPlatformId == VER_PLATFORM_WIN32_WINDOWS)
        plat = v.dwMinorVersion >= 90 ? "windows-me" : v.dwMinorVersion >= 10 ? "windows-98" : "windows-95";
    hello_w = clamp16(G.vw, 64, 8192);
    hello_h = clamp16(G.vh, 48, 8192);
    G.declared_w = hello_w;
    out_begin(&w);
    sw_w_frame_begin(&w, SW_OP_HELLO);
    sw_tlv_viewport(&w, hello_w, hello_h);
    fmt[0] = (sw_u8)(pal8 ? SW_PF_PAL8 : SW_PF_RGB555);
    sw_tlv_pixel_formats(&w, fmt, 1);
    if (pal8) {
        const RGBQUAD *p = draw_palette();
        for (i = 0; i < 256; i++) {
            rgb[3 * i] = p[i].rgbRed;
            rgb[3 * i + 1] = p[i].rgbGreen;
            rgb[3 * i + 2] = p[i].rgbBlue;
        }
        sw_tlv_palette(&w, rgb, 256);
    }
    sw_tlv_charsets(&w, &cs, 1);
    sw_tlv_limits(&w, (sw_u32)G.prof->max_message, (sw_u32)(G.prof->cache_kib * 1024UL),
                  (sw_u32)doc_budget_units());
    sw_tlv_list(&w, G.hello, G.hello_len);
    sw_tlv_peer_info(&w, "splitweb-win32 " SWW_VERSION, plat);
    for (i = 1; i <= SW_FEAT_LAST; i++)
        if (offer & SW_FEATURE_BIT(i))
            features[nf++] = (sw_u16)i;
    sw_tlv_features(&w, features, (sw_u16)nf);
    sw_w_frame_end(&w);
    G.s->dec.prm.offered = offer;       /* HELLO_ACK is checked against it */
    log_line("network: protocol 1.%u; HELLO, viewport %ux%u, %s, max_message %lu, image_cache %lu, document_budget %lu, %d faces",
             (unsigned)G.s->dec.minor, (unsigned)hello_w, (unsigned)hello_h, pal8 ? "PAL8 (stand-in palette)" : "RGB555",
             G.prof->max_message, G.prof->cache_kib * 1024UL, doc_budget_units(), G.faces);
    out_end(&w, "HELLO");
}

/* The server's preamble accepted the session (doc.c). */
void net_preamble(void)
{
    if (G.net_state == NET_HANDSHAKE)
        send_hello();
}

/* Connects if needed; the request waits for HELLO_ACK. */
static void ensure_connected(void)
{
    if (G.net_state != NET_IDLE)
        return;
    if (!wsa_ok) {
        sww_status("No connection: Winsock 1.1 (WSOCK32.DLL) is not available; is TCP/IP installed?");
        G.net_events++;
        script_kick();
        return;
    }
    if (!G.tr->open(G.server, G.port)) {
        sww_status("Cannot connect to the Splitweb server %s:%u.", G.server, (unsigned)G.port);
        G.net_events++;
        script_kick();
        return;
    }
    out_len = out_off = 0;
    peer_max = 8192UL;
    peer_eof = 0;
    G.net_state = NET_CONNECTING;
    t_state = GetTickCount();
    SetTimer(G.frame, TIMER_NET, TICK_MS, NULL);
    sww_status("Connecting to the Splitweb server %s:%u (%s) ...", G.server, (unsigned)G.port, G.tr->name);
    sww_nav_buttons();
}

void net_navigate(const char *url)
{
    int n = lstrlenA(url);
    if (n > SWW_URL_MAX)
        return;
    if (G.net_state == NET_READY) {
        sw_writer w;
        out_begin(&w);
        sw_enc_navigate(&w, SW_CS_WINDOWS_1252, (const sw_u8 *)url, (sw_u32)n);
        if (out_end(&w, "NAVIGATE")) {
            G.loading = 1;
            log_line("network: NAVIGATE %s", url);
            sww_status("Requesting %s ...", url);
        } else {
            sww_status("The address could not be sent.");
        }
        return;
    }
    memcpy(pending, url, (size_t)n + 1);
    pending_len = n;
    G.loading = 1;
    ensure_connected();
}

void net_back(void)
{
    sw_writer w;
    if (G.net_state != NET_READY)
        return;
    out_begin(&w);
    sw_enc_back(&w);
    if (out_end(&w, "BACK")) {
        G.loading = 1;
        log_line("network: BACK");
        sww_status("Going back ...");
    }
    sww_nav_buttons();
}

/* FORWARD, RELOAD, STOP (10.7): only with NAVIGATION_CONTROLS. */
static int send_control(sw_u16 op)
{
    sw_writer w;
    const char *name = op == SW_OP_FORWARD ? "FORWARD" : op == SW_OP_RELOAD ? "RELOAD" : "STOP";
    if (!net_feature(SW_FEAT_NAVIGATION_CONTROLS))
        return 0;
    out_begin(&w);
    if (op == SW_OP_FORWARD)
        sw_enc_forward(&w);
    else if (op == SW_OP_RELOAD)
        sw_enc_reload(&w);
    else
        sw_enc_stop(&w);
    if (!out_end(&w, name))
        return 0;
    log_line("network: %s", name);
    return 1;
}

void net_forward(void)
{
    if (send_control(SW_OP_FORWARD)) {
        G.loading = 1;
        sww_status("Going forward ...");
    }
    sww_nav_buttons();
}

void net_reload(void)
{
    if (send_control(SW_OP_RELOAD)) {
        G.loading = 1;
        sww_status("Reloading ...");
    }
    sww_nav_buttons();
}

/* What has begun is still completed by the server; frames in transit are
   all processed (10.7). */
void net_stop(void)
{
    if (send_control(SW_OP_STOP)) {
        G.loading = 0;
        if (G.s && G.s->in_doc) {
            sww_status("Stopping: the document being received is completed.");
        } else {
            /* the address requested is not current: the shown document's is */
            sww_status("Stopped.");
            sww_set_address(G.url);
        }
    }
    sww_nav_buttons();
}

void net_click(const sw_hit *hit, sw_u32 revision)
{
    sw_writer w;
    if (G.net_state != NET_READY)
        return;
    out_begin(&w);
    sw_enc_click(&w, revision, hit);
    if (out_end(&w, "CLICK")) {
        G.loading = 1;      /* if the region is a link, a document follows */
        log_line("network: CLICK revision %lu layer %lu at %ld,%ld fx", (unsigned long)revision,
                 (unsigned long)hit->layer_id, (long)hit->x, (long)hit->y);
        sww_nav_buttons();
    }
}

void net_resized(void)
{
    if (G.net_state == NET_READY) {
        resize_due = 1;
        t_resize = GetTickCount();
    }
}

static void send_resize(void)
{
    sw_writer w;
    sw_u16 wd = clamp16(G.vw, 64, 8192), ht = clamp16(G.vh, 48, 8192);
    resize_due = 0;
    if (wd == hello_w && ht == hello_h)
        return;
    out_begin(&w);
    sw_enc_resize(&w, wd, ht);
    if (out_end(&w, "RESIZE")) {
        hello_w = wd;
        hello_h = ht;
        /* a document laid out for the old width may still be in flight:
           the decoder accepts the widest width declared (D-086) */
        if (wd > G.declared_w) {
            G.declared_w = wd;
            if (G.s)
                G.s->dec.prm.viewport_width = wd;
        }
        log_line("network: RESIZE %ux%u", (unsigned)wd, (unsigned)ht);
    }
}

void net_pong(sw_u32 token)
{
    sw_writer w;
    out_begin(&w);
    sw_enc_pong(&w, token);
    out_end(&w, "PONG");
}

void net_client_error(sw_u16 code, sw_u32 subject)
{
    sw_writer w;
    out_begin(&w);
    sw_enc_client_error(&w, code, subject, 0);
    if (out_end(&w, "CLIENT_ERROR"))
        log_line("network: CLIENT_ERROR code %u subject %lu", (unsigned)code, (unsigned long)subject);
}

/* HELLO_ACK arrived: the session is open. */
void net_ready(sw_u32 max_message, sw_u16 ping_interval)
{
    G.net_state = NET_READY;
    peer_max = max_message;
    ping_ms = (unsigned long)ping_interval * 1000UL;
    t_recv = GetTickCount();
    sww_status("Connected to %s:%u (%s).", G.server, (unsigned)G.port, G.tr->name);
    sww_title();
    sww_nav_buttons();
    if (pending_len >= 0) {
        pending_len = -1;
        net_navigate(pending);
    }
}

void net_close(const char *why)
{
    int was = G.net_state;
    if (was == NET_IDLE)
        return;
    G.tr->close();
    G.net_state = NET_IDLE;
    G.loading = 0;
    peer_eof = 0;
    KillTimer(G.frame, TIMER_NET);
    KillTimer(G.frame, TIMER_INPUT);
    out_len = out_off = 0;
    pending_len = -1;
    resize_due = 0;
    doc_net_closed();
    if (why) {
        const char *dl = dl_lost_note();
        log_line("network: closed: %s", why);
        sww_status("Disconnected: %s.%s%s", why, dl[0] ? " " : "", dl);
    } else {
        dl_lost_note();
    }
    G.net_events++;
    sww_title();
    sww_nav_buttons();
    script_kick();
}

void net_transport_connected(void)
{
    G.net_state = NET_HANDSHAKE;
    t_recv = GetTickCount();
    if (!doc_open_net()) {
        net_close("the session could not start");
        return;
    }
    send_preamble();
}

void net_transport_readable(void)
{
    t_recv = GetTickCount();
    doc_net_input();
}

void net_transport_writable(void)
{
    flush();
    dl_flush();         /* download messages that waited for room */
    /* input waits while the output buffer is nearly full */
    if (G.net_state != NET_IDLE && net_out_free() >= NET_OUT_RESERVE)
        doc_net_input();
}

/* The peer closed its side: reading continues until recv reports the end
 * (doc.c then closes), bounded by EOF_MS in case reading cannot finish. */
void net_transport_eof(void)
{
    peer_eof = 1;
    t_eof = GetTickCount();
    doc_net_input();
}

void net_transport_closed(const char *why)
{
    net_close(why);
}

void net_tick(void)
{
    DWORD now = GetTickCount();
    if (peer_eof && G.net_state != NET_IDLE && now - t_eof > EOF_MS) {
        net_close("the server closed the connection");
        return;
    }
    if (G.net_state == NET_CONNECTING || G.net_state == NET_HANDSHAKE) {
        if (now - t_state > HANDSHAKE_MS)
            net_close(G.net_state == NET_CONNECTING ? "the server did not answer in time"
                                                    : "no session was opened in time");
        return;
    }
    if (G.net_state != NET_READY)
        return;
    doc_net_tick();
    dl_flush();
    dl_tick();
    if (resize_due && now - t_resize >= RESIZE_MS)
        send_resize();
    if (ping_ms && now - t_recv > 3 * ping_ms) {
        net_close("nothing was received from the server for three keepalive intervals");
        return;
    }
    if (ping_ms && now - t_send >= ping_ms) {
        sw_writer w;
        out_begin(&w);
        sw_enc_ping(&w, ++ping_token);
        out_end(&w, "PING");
    }
}

void net_event(UINT msg, WPARAM w, LPARAM l)
{
    G.tr->event(msg, w, l);
}
