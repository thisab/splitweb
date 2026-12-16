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
#include "uitext.h"
#include "sw_win.h"
#include "cfgcheck.h"
#include "netid.h"

/* netid.c uses the Windows Sockets 1.1 event bits without winsock.h */
typedef char netid_fd_bits_agree[(FD_READ == NETID_FD_READ && FD_WRITE == NETID_FD_WRITE
                                  && FD_CONNECT == NETID_FD_CONNECT && FD_CLOSE == NETID_FD_CLOSE) ? 1 : -1];
typedef char netid_errors_agree[(WSAEINVAL == NETID_WSAEINVAL && WSAEALREADY == NETID_WSAEALREADY) ? 1 : -1];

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
static netid nid;           /* the current attempt's generation, socket and lookup (D-171) */
static char hostent_buf[MAXGETHOSTSTRUCT];
static unsigned short tr_port;
static int wsa_ok;
static int net_down;         /* net_shutdown: after the message loop, the frame destroyed */

/* Messages already queued for the socket are still delivered after this
   (Windows Sockets 1.1, 4.3.7), possibly once its handle has been given to
   the next socket: pt_event tells them apart by their message number. */
static void pt_drop_socket(void)
{
    int silent = 1;
    if (sock != INVALID_SOCKET) {
        /* either call stops posting (4.3.7); if both fail, nothing shows it stopped */
        int a = WSAAsyncSelect(sock, G.frame, 0, 0), c = closesocket(sock);
        silent = a == 0 || c == 0;
        if (!silent)
            log_line("network: notification of socket 0x%lx could not be cancelled (Winsock error %d)",
                     (unsigned long)sock, WSAGetLastError());
        sock = INVALID_SOCKET;
    }
    netid_drop_socket(&nid, silent);
}

/* Ends the attempt: notification cancelled first, then a retirement marker
   posted on each message number it registered (netid.h, D-171). PostMessage
   dispatches nothing, so this never re-enters the window procedure. */
static void pt_close(void)
{
    unsigned slot = netid_slot(&nid), marks, loud;
    if (lookup) {
        /* cancelled, or already completed with its message queued or dispatched; any other failure
           leaves it free to complete later (an independent operation: closing sockets does not end it) */
        int rc = WSACancelAsyncRequest(lookup), err = rc ? WSAGetLastError() : 0;
        log_line("network: name lookup of slot %u %s (Winsock error %d)", slot,
                 rc == 0 ? "cancelled" : netid_lookup_silent(rc, err) ? "already completed" : "could not be cancelled",
                 err);
        netid_cancel_lookup(&nid, netid_lookup_silent(rc, err));
        lookup = 0;
    }
    pt_drop_socket();
    marks = netid_retire(&nid, &loud);
    if (loud & NETID_MARK_SOCKET)
        log_line("network: slot %u stays unused: its socket's notification may still be posted", slot);
    if (loud & NETID_MARK_LOOKUP)
        log_line("network: slot %u waits for the uncancelled lookup's own result; no name lookup starts until "
                 "then (an IP address still works)", slot);
    if (net_down)
        return;             /* the window is gone and no attempt follows */
    if ((marks & NETID_MARK_SOCKET)
        && !PostMessageA(G.frame, WM_APP_SOCKET0 + slot, (WPARAM)NETID_SOCKET_MARKER, 0))
        log_line("network: the retirement marker of slot %u could not be posted; the slot stays unused", slot);
    if ((marks & NETID_MARK_LOOKUP)
        && !PostMessageA(G.frame, WM_APP_LOOKUP0 + slot, (WPARAM)NETID_LOOKUP_MARKER, 0))
        log_line("network: the lookup retirement marker of slot %u could not be posted; the slot stays unused", slot);
}

static int pt_connect(unsigned long addr)
{
    struct sockaddr_in sa;
    BOOL one = TRUE;
    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock == INVALID_SOCKET)
        return 0;
    netid_set_socket(&nid, (unsigned long)sock, 0);
    log_line("network: connection attempt %lu, slot %u, socket handle 0x%lx", nid.attempts, netid_slot(&nid),
             (unsigned long)sock);
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof(one));
    /* the attempt's own message number (D-171) */
    if (WSAAsyncSelect(sock, G.frame, WM_APP_SOCKET0 + netid_slot(&nid), FD_CONNECT | FD_READ | FD_WRITE | FD_CLOSE)
        == SOCKET_ERROR) {
        pt_drop_socket();
        return 0;
    }
    netid_set_socket(&nid, (unsigned long)sock, 1);
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(tr_port);
    sa.sin_addr.s_addr = addr;
    if (connect(sock, (struct sockaddr *)&sa, sizeof(sa)) == SOCKET_ERROR
        && WSAGetLastError() != WSAEWOULDBLOCK) {
        log_line("network: connect failed at once, Winsock error %d", WSAGetLastError());
        pt_drop_socket();   /* not left open (nor its notification) when no connection follows */
        return 0;
    }
    return 1;
}

/* Starts connecting to host (a dotted address, or a name looked up without
 * blocking): the server endpoint, never a website. */
static int pt_open(const char *host, unsigned short port)
{
    unsigned long a;
    if (!wsa_ok)
        return 0;
    pt_close();             /* nothing of an earlier attempt stays */
    if (!netid_begin(&nid)) {
        /* every slot still waits for its marker: never reused early (D-171) */
        log_line("network: no connection slot free (%u attempts' messages still queued); attempt refused",
                 NETID_SLOTS);
        return 0;
    }
    tr_port = port;
    a = inet_addr(host);
    if (a != INADDR_NONE) {
        if (pt_connect(a))
            return 1;
    } else if (!netid_lookup_allowed(&nid)) {
        /* an uncancelled lookup may still write the shared result buffer */
        log_line("network: an earlier name lookup is still in progress; lookup of the server's name refused");
    } else {
        lookup = WSAAsyncGetHostByName(G.frame, WM_APP_LOOKUP0 + netid_slot(&nid), host, hostent_buf,
                                       sizeof(hostent_buf));
        netid_set_lookup(&nid, (unsigned long)lookup);
        if (lookup)
            return 1;
    }
    pt_close();             /* failed at once: the slot is retired like any other */
    return 0;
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

/* What a Winsock error means for the user; the code itself goes to the log. */
static const char *sock_reason(int err, int connecting)
{
    switch (err) {
    case WSAECONNREFUSED:
        return "nothing accepts connections there. Check that the Splitweb server is running, "
               "and its address and port (Settings, Connection)";
    case WSAETIMEDOUT:
        return connecting ? "no answer in time. Check the address and port, and that the server's "
                            "host is reachable on the network"
                          : "the connection timed out";
    case WSAENETUNREACH:
    case WSAEHOSTUNREACH:
    case WSAENETDOWN:
    case WSAEADDRNOTAVAIL:
        return "the server's network or host cannot be reached from this computer";
    case WSAECONNRESET:
    case WSAECONNABORTED:
        return "the connection was lost (reset by the network or the server)";
    }
    return connecting ? "the connection failed" : "the connection was lost";
}

static const char *fd_name(unsigned ev)
{
    return ev == FD_CONNECT ? "FD_CONNECT" : ev == FD_READ ? "FD_READ" : ev == FD_WRITE ? "FD_WRITE"
         : ev == FD_CLOSE ? "FD_CLOSE" : "event";
}

/* A message of the current attempt only: its message number and its handle
   both match (D-171). Anything else was queued before an earlier socket or
   lookup was closed or cancelled, and is ignored. */
static void pt_event(UINT msg, WPARAM w, LPARAM l)
{
    int err = WSAGETSELECTERROR(l);
    unsigned ev = WSAGETSELECTEVENT(l);
    unsigned slot;
    int mine;
    if (msg >= WM_APP_LOOKUP0) {
        const struct hostent *he = (const struct hostent *)hostent_buf;
        slot = msg - WM_APP_LOOKUP0;
        if ((unsigned long)w == NETID_LOOKUP_MARKER) {
            netid_marker(&nid, slot);   /* every earlier message of this number is behind us */
            return;
        }
        if (netid_orphan_msg(&nid, slot, (unsigned long)(HANDLE)w)) {
            log_line("network: the uncancelled name lookup of slot %u completed; lookups allowed again", slot);
            return;
        }
        if (!netid_lookup_msg(&nid, slot, (unsigned long)(HANDLE)w)) {
            G.net_stale++;
            return;
        }
        lookup = 0;
        netid_set_lookup(&nid, 0);
        if (WSAGETASYNCERROR(l) || !he->h_addr_list || !he->h_addr_list[0]) {
            log_line("network: name lookup failed, Winsock error %d", (int)WSAGETASYNCERROR(l));
            net_transport_closed("the server's name could not be resolved. Check the name, or give an IP "
                                 "address (Settings, Connection)");
            return;
        }
        if (!pt_connect(*(const unsigned long *)he->h_addr_list[0]))
            net_transport_closed("the connection could not be started");
        return;
    }
    slot = msg - WM_APP_SOCKET0;
    if ((unsigned long)w == NETID_SOCKET_MARKER) {
        netid_marker(&nid, slot);
        return;
    }
    mine = netid_socket_msg(&nid, slot, (unsigned long)w);
    if (!mine && nid.has_sock && (unsigned long)w == nid.sock) {
        /* the handle of an earlier attempt's socket, given again to the current one */
        G.net_stale_reused++;
        log_line("network: %s %s of attempt slot %u (error %d) with handle 0x%lx, now the socket of slot %u",
                 G.net_legacy_id ? "accepted (test: handle-only rule)" : "ignored stale", fd_name(ev), slot, err,
                 (unsigned long)w, netid_slot(&nid));
        mine = G.net_legacy_id;
    } else if (!mine) {
        G.net_stale++;
    }
    if (!mine)
        return;
    if (err)
        log_line("network: Winsock error %d on event 0x%x", err, ev);
    switch (netid_action(ev, err, G.net_state == NET_CONNECTING)) {
    case NE_CONNECTED:
        net_transport_connected();
        break;
    case NE_CONNECT_FAILED:
        net_transport_closed(sock_reason(err, 1));
        break;
    case NE_READ:
        net_transport_readable();
        break;
    case NE_WRITE:
        net_transport_writable();
        break;
    case NE_PEER_CLOSED:
        net_transport_eof();    /* what arrived before is still read */
        break;
    case NE_FAILED:
        net_transport_closed(sock_reason(err, 0));
        break;
    default:
        log_line("network: %s (0x%x) ignored: FD_CONNECT comes once per attempt", fd_name(ev), ev);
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

/* Winsock 1.1, loaded when network mode first needs it (D-086). */
static int ws_ready(void)
{
    WSADATA wd;
    if (wsa_ok)
        return 1;
    if (!ws_dll && !ws_load()) {
        log_line("network: WSOCK32.DLL (Winsock 1.1) is not available");
        return 0;
    }
    if (WSAStartup(MAKEWORD(1, 1), &wd) != 0) {
        log_line("network: WSAStartup(1.1) failed");
        FreeLibrary(ws_dll);
        ws_dll = 0;
        return 0;
    }
    wsa_ok = 1;
    log_line("network: Winsock %u.%u (%s)", (unsigned)LOBYTE(wd.wVersion), (unsigned)HIBYTE(wd.wVersion),
             wd.szDescription);
    return 1;
}

/* [network] of the INI file (D-086, D-089): transport=plaintext, or none
   (or nothing) for local fixture mode; anything else, or an invalid
   server or port, leaves the client without a connection: no fallback. */
static void config_load(void)
{
    char t[16], port[16];
    const char *e;
    unsigned p = 0;
    G.net = G.net_refused = 0;
    G.cfg_error[0] = 0;
    GetPrivateProfileStringA("network", "transport", "", t, sizeof(t), G.ini);
    GetPrivateProfileStringA("network", "server", "127.0.0.1", G.server, sizeof(G.server), G.ini);
    GetPrivateProfileStringA("network", "port", "8091", port, sizeof(port), G.ini);
    GetPrivateProfileStringA("network", "home", "", G.home, sizeof(G.home), G.ini);
    G.port = cfg_check_port(port, &p) ? 0 : (unsigned short)p;
    if (!lstrcmpiA(t, "plaintext")) {
        if ((e = cfg_check_server(G.server)) != 0 || (e = cfg_check_port(port, &p)) != 0) {
            wsprintfA(G.cfg_error, "the connection settings in the INI file are invalid: %s", e);
            G.net_refused = 1;
        } else {
            G.net = 1;
        }
    } else if (t[0] && lstrcmpiA(t, "none")) {
        /* no fallback: a channel that is not available is an error (6.1) */
        wsprintfA(G.cfg_error, "the INI file names the transport \"%s\", which this version does not have "
                  "(no fallback)", t);
        G.net_refused = 1;
    }
    if (G.cfg_error[0])
        log_line("network: %s", G.cfg_error);
    else if (G.net)
        log_line("network: %s, server %s port %u", G.tr->name, G.server, (unsigned)G.port);
}

int net_init(void)
{
    G.tr = &plaintext;
    netid_init(&nid);
    config_load();
    if (G.net)
        ws_ready();
    return 1;
}

/* The Settings dialog's result (settings.c): saved in the INI file, then
   applied. A changed endpoint or mode closes the session; in network mode
   the shown document (or the home page) is then requested from the new
   server. Returns 0 if the INI file could not be written (the settings
   are applied all the same, for this run). */
int net_apply_settings(int plaintext_on, const char *server, unsigned port, const char *home)
{
    char p[8];
    int saved, changed;
    changed = plaintext_on != G.net || G.net_refused || lstrcmpiA(server, G.server) || port != G.port;
    wsprintfA(p, "%u", port);
    saved = WritePrivateProfileStringA("network", "transport", plaintext_on ? "plaintext" : "none", G.ini)
            && WritePrivateProfileStringA("network", "server", server, G.ini)
            && WritePrivateProfileStringA("network", "port", p, G.ini)
            && WritePrivateProfileStringA("network", "home", home, G.ini);
    WritePrivateProfileStringA(NULL, NULL, NULL, G.ini);    /* Windows 9x: flush the cache */
    log_line("settings: transport %s, server %s, port %u, home \"%s\"%s%s", plaintext_on ? "plaintext" : "none",
             server, port, home, saved ? "" : "; the INI file could not be written",
             changed ? "; the endpoint changed" : "");
    if (changed && G.net_state != NET_IDLE)
        net_close("the connection settings changed");
    lstrcpyA(G.server, server);
    G.port = (unsigned short)port;
    lstrcpyA(G.home, home);
    G.net = plaintext_on;
    G.net_refused = 0;
    G.cfg_error[0] = 0;
    if (G.net && !ws_ready())
        sww_status("No connection: Winsock 1.1 (WSOCK32.DLL) is not available; is TCP/IP installed?");
    else if (G.net)
        sww_status("%sSplitweb server %s:%u, %s.", saved ? "Settings saved. " : "Settings NOT saved (the INI file "
                   "cannot be written); used until the program ends. ", G.server, (unsigned)G.port, G.tr->name);
    else
        sww_status("%sLocal fixture mode: no connection.", saved ? "Settings saved. " : "Settings NOT saved. ");
    sww_title();
    sww_nav_buttons();
    if (changed && G.net) {
        if (G.url[0])
            sww_navigate(G.url);
        else if (G.home[0])
            sww_navigate(G.home);
    }
    return saved;
}

void net_shutdown(void)
{
    net_down = 1;
    if (G.net_state != NET_IDLE)
        net_close(0);
    ia_shutdown();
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

/* Features this client implements and lists in HELLO (5.9, 5.10). The
   navigation controls need none; INTERACTION goes with SCROLL_POSITION,
   which it requires (D-194); the mask features only as the renderer
   supports them on this display now (D-117). all: every feature it
   implements, whatever the display (a fixture, a recorded stream). */
sw_u16 net_offered_features(int all)
{
    int caps = all ? (MASK_CAP_1BPP | MASK_CAP_2BPP) : mask_caps();
    sw_u16 f = (sw_u16)(SW_FEATURE_BIT(SW_FEAT_STICKY_LAYERS) | SW_FEATURE_BIT(SW_FEAT_IMAGE_STRETCH)
                        | SW_FEATURE_BIT(SW_FEAT_DOWNLOADS) | SW_FEATURE_BIT(SW_FEAT_SCROLL_POSITION)
                        | SW_FEATURE_BIT(SW_FEAT_INTERACTION));
    if (caps & MASK_CAP_1BPP)
        f = (sw_u16)(f | SW_FEATURE_BIT(SW_FEAT_MASKS));
    if ((caps & MASK_CAP_1BPP) && (caps & MASK_CAP_2BPP))
        f = (sw_u16)(f | SW_FEATURE_BIT(SW_FEAT_MASKS_2BPP));
    return f;
}

/* The session's enabled features must stay drawable for its lifetime (6.5).
   When the display changed so that they are not (or HELLO_ACK enabled them
   after a change), the session is closed and the page requested again over a
   new one, which offers what the renderer supports now; a mask is never drawn
   with fewer levels than negotiated. */
void net_check_caps(const char *why)
{
    static char again[SWW_URL_MAX + 1];
    if (G.net_state != NET_READY || !G.s)
        return;
    if (mask_session_ok((unsigned long)G.s->dec.features, mask_caps())) {
        log_line("network: %s; the session's features 0x%x stay drawable", why, (unsigned)G.s->dec.features);
        return;
    }
    log_line("network: %s; the session's features 0x%x cannot be drawn (renderer caps %d): reconnecting",
             why, (unsigned)G.s->dec.features, mask_caps());
    lstrcpyA(again, G.url);
    net_close("the display no longer supports the session's mask features; reconnecting");
    if (again[0])
        sww_navigate(again);
    else if (G.home[0])
        sww_navigate(G.home);
}

/* A feature the server enabled in this session. */
int net_feature(int id)
{
    return G.net_state == NET_READY && G.s && (G.s->dec.features & SW_FEATURE_BIT(id)) != 0;
}

/* The connection is open: the preamble, then HELLO at once (6.4). */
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
    const sww_caps *c = &G.caps;     /* as the session was given (doc.c) */
    sw_u16 offer = c->features;
    v.dwOSVersionInfoSize = sizeof(v);
    if (GetVersionExA(&v) && v.dwPlatformId == VER_PLATFORM_WIN32_WINDOWS)
        plat = v.dwMinorVersion >= 90 ? "windows-me" : v.dwMinorVersion >= 10 ? "windows-98" : "windows-95";
    hello_w = clamp16(G.vw, 64, 8192);
    hello_h = clamp16(G.vh, 48, 8192);
    G.declared_w = hello_w;
    out_begin(&w);
    caps_hello(&w, hello_w, hello_h, c->format, c->pal8 ? c->rgb : 0, &c->lim, G.hello, G.hello_len,
               "splitweb-win32 " SWW_VERSION, plat, offer);
    log_line("network: protocol %u.%u; HELLO, viewport %ux%u, %s, max_message %lu, document_budget %lu, image_budget %lu, decode_reserve %lu, max_encoded %lu, max_decoded %lu, max_images %lu, %d faces, features 0x%x",
             (unsigned)SW_VERSION_MAJOR, (unsigned)SW_VERSION_MINOR, (unsigned)hello_w, (unsigned)hello_h,
             c->pal8 ? (c->ident ? "PAL8 (identity palette)" : "PAL8 (stand-in palette)")
                           : c->format == SW_PF_RGB565 ? "RGB565" : "RGB555",
             (unsigned long)c->lim.max_message, (unsigned long)c->lim.document_budget, (unsigned long)c->lim.image_budget,
             (unsigned long)c->lim.decode_reserve, (unsigned long)c->lim.max_encoded, (unsigned long)c->lim.max_decoded,
             (unsigned long)c->lim.max_images, G.faces, (unsigned)offer);
    {
        char names[160];
        ui_features(names, sizeof(names), (unsigned long)offer);
        log_line("network: features offered: %s (renderer supports masks: %d)", names, mask_caps());
    }
    out_end(&w, "HELLO");
}


/* Connects if needed; the request waits for HELLO_ACK. */
static void ensure_connected(void)
{
    if (G.net_state != NET_IDLE)
        return;
    if (!ws_ready()) {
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
            ia_nav_sent();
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
        ia_nav_sent();
        G.loading = 1;
        log_line("network: BACK");
        sww_status("Going back ...");
    }
    sww_nav_buttons();
}

/* FORWARD, RELOAD, STOP (10.7): in every session, once it is ready. */
static int send_control(sw_u16 op)
{
    sw_writer w;
    const char *name = op == SW_OP_FORWARD ? "FORWARD" : op == SW_OP_RELOAD ? "RELOAD" : "STOP";
    if (G.net_state != NET_READY || !G.s)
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
    ia_nav_sent();      /* STOP too: it supersedes a pending interaction */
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

/* CLICK (10.3): seq 0 without INTERACTION, else the interaction's (the
   target is the hit region's). 1 if it was encoded. */
int net_click(const sw_hit *hit, sw_u32 revision, sw_u32 seq, sw_i32 scroll_x, sw_i32 scroll_y)
{
    sw_writer w;
    if (G.net_state != NET_READY)
        return 0;
    out_begin(&w);
    sw_enc_click(&w, revision, hit, seq, scroll_x, scroll_y);
    if (!out_end(&w, "CLICK"))
        return 0;
    G.loading = 1;      /* if the region is a link, a document follows */
    log_line("network: CLICK revision %lu layer %lu at %ld,%ld fx, scroll %ld,%ld fx, seq %lu",
             (unsigned long)revision, (unsigned long)hit->layer_id, (long)hit->x, (long)hit->y, (long)scroll_x,
             (long)scroll_y, (unsigned long)seq);
    sww_nav_buttons();
    return 1;
}

/* INPUT_TEXT (10.10): the text is never logged. 1 if it was encoded. */
int net_input_text(sw_u32 revision, sw_u32 seq, sw_u32 target, sw_u8 flags, const sw_u8 *text, sw_u32 len)
{
    sw_writer w;
    if (G.net_state != NET_READY)
        return 0;
    out_begin(&w);
    sw_enc_input_text(&w, SW_CS_WINDOWS_1252, revision, seq, target, flags, text, len);
    return out_end(&w, "INPUT_TEXT");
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
    {
        char names[160];
        ui_features(names, sizeof(names), (unsigned long)G.s->dec.features);
        log_line("network: HELLO_ACK, features enabled: %s", names);
    }
    ia_session(net_feature(SW_FEAT_INTERACTION));
    sww_status("Connected to %s:%u (%s).%s", G.server, (unsigned)G.port, G.tr->name, doc_images_note());
    sww_title();
    sww_nav_buttons();
    if (!mask_session_ok((unsigned long)G.s->dec.features, mask_caps())) {
        /* the display changed between HELLO and HELLO_ACK: a new session,
           for the request that waits or else the page shown */
        static char again[SWW_URL_MAX + 1];
        log_line("network: HELLO_ACK enabled features 0x%x the display no longer supports (renderer caps %d): reconnecting",
                 (unsigned)G.s->dec.features, mask_caps());
        lstrcpyA(again, pending_len >= 0 ? pending : G.url);
        net_close("the display no longer supports the session's mask features; reconnecting");
        if (again[0])
            sww_navigate(again);
        return;
    }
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
    ia_net_closed();    /* nothing outstanding is sent again (10.14) */
    doc_net_closed();
    if (why) {
        const char *dl = dl_lost_note();
        log_line("network: closed: %s", why);
        /* where it stopped: no connection, no session, or a session lost */
        sww_status(was == NET_CONNECTING ? "Cannot connect to the Splitweb server %s:%u: %s.%s%s"
                   : was == NET_HANDSHAKE ? "No session with the Splitweb server %s:%u: %s.%s%s"
                   : "Disconnected from the Splitweb server %s:%u: %s.%s%s",
                   G.server, (unsigned)G.port, why, dl[0] ? " " : "", dl);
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
    if (G.net_state == NET_HANDSHAKE && G.s)    /* the preamble may have failed */
        send_hello();
}

void net_transport_readable(void)
{
    t_recv = GetTickCount();
    perf_rx_source(PERF_RX_FDREAD);
    doc_net_input();
}

void net_transport_writable(void)
{
    flush();
    dl_flush();         /* download messages that waited for room */
    /* input waits while the output buffer is nearly full */
    if (G.net_state != NET_IDLE && net_out_free() >= NET_OUT_RESERVE) {
        perf_rx_source(PERF_RX_FDWRITE);
        doc_net_input();
    }
}

/* The peer closed its side: reading continues until recv reports the end
 * (doc.c then closes), bounded by EOF_MS in case reading cannot finish. */
void net_transport_eof(void)
{
    if (!peer_eof)          /* a repeated FD_CLOSE does not extend the bound */
        t_eof = GetTickCount();
    peer_eof = 1;
    perf_rx_source(PERF_RX_FDCLOSE);
    doc_net_input();
}

int net_peer_eof(void)
{
    return peer_eof;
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
            net_close(G.net_state == NET_CONNECTING
                  ? "no answer in time. Check the address and port, and that the server's host is "
                    "reachable on the network"
                  : "connected, but no Splitweb session started in time. Is a Splitweb server "
                    "listening on that port?");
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

/* Test scripts only (netreuse, D8.2): the sequence in which a message of a
 * closed socket can meet a reused handle, made deterministic. Without
 * dispatching anything, waits at most ms for an FD_CLOSE of the current socket
 * to be the first of its messages in the queue (the server closes the
 * connection after a document); closes the connection while that message
 * stays queued; and starts the next connection to url in the same handler,
 * so the message is dispatched once the new socket exists. Logs both handles
 * and whether the message was still queued after closesocket. */
void net_test_reuse(long ms, const char *url)
{
    MSG m;
    UINT old_msg;
    unsigned long old_h;
    DWORD t0 = GetTickCount();
    int seen = 0, after;
    if (G.net_state != NET_READY || sock == INVALID_SOCKET) {
        log_line("netreuse: no connection ready");
        return;
    }
    old_msg = WM_APP_SOCKET0 + netid_slot(&nid);
    old_h = (unsigned long)sock;
    for (;;) {
        if (PeekMessageA(&m, G.frame, old_msg, old_msg, PM_NOREMOVE | PM_NOYIELD)) {
            seen = WSAGETSELECTEVENT(m.lParam) == FD_CLOSE ? 1 : 2;
            if (seen == 1 || GetTickCount() - t0 >= (DWORD)ms)
                break;
        } else if (GetTickCount() - t0 >= (DWORD)ms) {
            break;
        }
        Sleep(10);
    }
    log_line("netreuse: first queued message of handle 0x%lx after %lu ms: %s (error %d)", old_h,
             (unsigned long)(GetTickCount() - t0), !seen ? "none" : fd_name(WSAGETSELECTEVENT(m.lParam)),
             seen ? WSAGETSELECTERROR(m.lParam) : 0);
    net_close("closed by the test script (netreuse)");
    after = PeekMessageA(&m, G.frame, old_msg, old_msg, PM_NOREMOVE | PM_NOYIELD);
    sww_navigate(url);
    log_line("netreuse: still queued after closesocket: %s; old handle 0x%lx, new handle 0x%lx: %s", after ? "yes" : "no",
             old_h, (unsigned long)sock, sock == INVALID_SOCKET ? "no socket" : (unsigned long)sock == old_h
             ? "reused" : "different");
}

/* slots still waiting for retirement markers; attempts refused for want of a slot */
void net_id_stats(unsigned *waiting, unsigned long *refused)
{
    unsigned i, n = 0;
    for (i = 0; i < NETID_SLOTS; i++)
        if (nid.state[i] != NETID_FREE && nid.state[i] != NETID_ACTIVE)
            n++;
    *waiting = n;
    *refused = nid.refused;
}

void net_event(UINT msg, WPARAM w, LPARAM l)
{
    if (G.tr)
        G.tr->event(msg, w, l);
}
