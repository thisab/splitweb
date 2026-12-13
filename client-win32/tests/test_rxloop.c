/* The network receive slice (rxloop.c, D7 E1) against a deterministic model
 * of Windows Sockets 1.1 notification (WSAAsyncSelect, Windows Sockets 1.1,
 * 20 January 1993, pp. 92-93):
 * - recv re-enables FD_READ posting, even when it fails ("would block");
 * - posting is level-triggered: after a recv that leaves data, or when data
 *   arrive while posting is enabled, one FD_READ is posted and posting stops
 *   until the next recv;
 * - FD_CLOSE is posted when the peer closes (1.1: possibly with data still
 *   queued; the current documentation: only once the data are read; both
 *   are modelled), and no FD_READ announces the close; recv then returns 0;
 * - messages already queued stay queued: stale FD_READs of a closed socket,
 *   and spurious ones, reach the handler.
 * The window thread is modelled too: a FIFO message queue, WM_TIMER only
 * when the queue holds nothing due, one TIMER_INPUT (SetTimer replaces it),
 * user input that makes doc_net_input yield once, output-room and report
 * waits resumed by FD_WRITE. The wrapper around rx_slice is doc_net_input's,
 * line for line (yield, END closes, the continuation rule).
 *
 * The bytes are local fixture streams (gen_scenes.py) decoded by a real
 * libsplitweb session; every run is compared with the same stream decoded
 * in one call: the frame and event sequence (op, frame number), every image
 * and download byte in order, the bytes consumed. A run stalls when the whole
 * stream has arrived, the peer sends nothing more, the queue is empty, no
 * timer is set and bytes remain unread: nothing will ever read them. There is
 * no recovery path in the client, so every byte read is read through a
 * notification, FD_WRITE or TIMER_INPUT (counted by source).
 *
 * Negative controls: a socket that re-enables FD_READ only on a failed recv
 * (not the documented behaviour) makes the "short" rule stall and leaves the
 * accepted loop correct; a socket that drops one posted FD_READ makes both
 * stall where the dropped message was the only way on. These show that a
 * stall is detected even though the data had all arrived.
 *
 * Connection lifecycle (D8.2, D-171). Every message carries the message
 * number registered for its socket and the socket's handle, and reaches the
 * production identity rule and event mapping (netid.c); the connection layer
 * around them is net.c's (FD_CONNECT starts the session, FD_CLOSE sets the
 * peer's close and the 5 s EOF bound of net_tick, an error closes). A new
 * attempt in the same handler as the close (closesocket: the old socket posts
 * nothing more, what it posted stays queued, Windows Sockets 1.1 4.3.7) gets
 * the old handle again or a new one. Scenarios: stale FD_CLOSE (graceful,
 * reset), FD_READ and FD_CONNECT (success, failure) of the previous attempt;
 * messages of unrelated handles; repeated FD_CONNECT and FD_CLOSE; graceful
 * close with unread data and after a reconnect; reset; connection failure;
 * rapid attempts left at random points with messages queued behind them;
 * the bound of the generation numbers. Negative controls: the rule before
 * D-171 (handle alone), the message number alone, no new generation, FD_CLOSE
 * dropped, and the two state guards removed must each fail a scenario; the
 * rule before D-171 must fail only when a handle is reused.
 *
 * This is a model: it shows the loop correct under the documented rules,
 * not that the Windows 98 stack follows them (that is the hardware test).
 * In particular, whether Windows 98 reuses a handle at once and delivers a
 * message queued before closesocket is for the hardware to show.
 *
 * Usage: test_rxloop DIR NAME...   (NAME: fixture streams of DIR) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rxloop.h"
#include "netid.h"
#include "caps.h"
#include "imgmem.h"
#include "palcore.h"

static int checks, failures;
#define CHECK(c, what) do { checks++; if (!(c)) { failures++; printf("FAIL: %s (line %d)\n", what, __LINE__); } } while (0)

/* ------------------------------------------------------------ session */

static void *t_alloc(void *user, sw_size n) { (void)user; return malloc(n ? n : 1); }
static void t_free(void *user, void *p, sw_size n) { (void)user; (void)n; free(p); }
static const sw_allocator A = { t_alloc, t_free, 0 };

typedef struct {
    sw_session *s;
    im_env env;
    unsigned long sig, nsig, chunk_bytes, consumed;
    int fatal;
} dec;

static void sig_add(dec *d, unsigned long v)
{
    d->sig = (d->sig ^ (v & 0xFFFFFFFFUL)) * 16777619UL & 0xFFFFFFFFUL;
}

static int dec_open(dec *d)
{
    const caps_profile *pf = caps_profile_for(0, 64UL * CAPS_MIB);
    caps_over o;
    caps_budget b;
    sw_limits l;
    sw_session_params p;
    pc_rgb pal[PC_N];
    sw_u8 rgb[768];
    int i;
    memset(d, 0, sizeof(*d));
    d->sig = 2166136261UL;
    pc_standin(pal, 0);
    for (i = 0; i < PC_N; i++) {
        rgb[3 * i] = pal[i].r;
        rgb[3 * i + 1] = pal[i].g;
        rgb[3 * i + 2] = pal[i].b;
    }
    caps_over_none(&o);
    caps_budget_compute(&b, 64UL * CAPS_MIB, 21UL * CAPS_MIB, caps_other(pf, pf->draw_cap), &o);
    caps_limits(&l, pf, &b);
    caps_session_params(&p, pf, &b, &l,
                        (sw_u16)(SW_FEATURE_BIT(SW_FEAT_STICKY_LAYERS) | SW_FEATURE_BIT(SW_FEAT_IMAGE_STRETCH)
                                 | SW_FEATURE_BIT(SW_FEAT_DOWNLOADS) | SW_FEATURE_BIT(SW_FEAT_SCROLL_POSITION)
                                 | SW_FEATURE_BIT(SW_FEAT_MASKS) | SW_FEATURE_BIT(SW_FEAT_MASKS_2BPP)
                                 | caps_codec_features(&b)),
                        SW_PF_PAL8,
                        (sw_u16)(SW_FORMAT_BIT(SW_PF_PAL8) | SW_FORMAT_BIT(SW_PF_RGB555)
                                 | SW_FORMAT_BIT(SW_PF_RGB888)), rgb);
    d->env.granule = p.mem_granule;
    d->env.overhead = p.mem_overhead;
    im_sink(&d->env, &p.sink);
    im_copy_ops(&d->env, &p.copy);
    d->s = (sw_session *)malloc(sizeof(sw_session));
    return d->s && sw_session_init(d->s, &A, &p) == SW_OK;
}

static void dec_close(dec *d)
{
    sw_session_release(d->s);
    free(d->s);
    d->s = 0;
}

/* Feeds p[0..n): returns the bytes used; stops at SW_EV_NEED_INPUT or a fatal event. */
static unsigned long dec_feed(dec *d, const unsigned char *p, unsigned long n)
{
    unsigned long pos = 0;
    while (pos < n && !d->fatal) {
        sw_size used = 0;
        int ev = sw_session_feed(d->s, p + pos, (sw_size)(n - pos), &used);
        pos += (unsigned long)used;
        if (ev == SW_EV_IMAGE_CHUNK || ev == SW_EV_DOWNLOAD_CHUNK) {
            sw_u32 k;
            for (k = 0; k < d->s->dec.chunk_len; k++)
                sig_add(d, d->s->dec.chunk[k]);
            d->chunk_bytes += d->s->dec.chunk_len;
        } else if (ev != SW_EV_NEED_INPUT) {
            sig_add(d, (unsigned long)ev << 24 ^ (unsigned long)d->s->dec.op << 8 ^ d->s->dec.frames);
            d->nsig++;
        }
        d->s->changed = 0;
        if (ev == SW_EV_FATAL)
            d->fatal = 1;
        if (ev == SW_EV_NEED_INPUT || ev == SW_EV_BUSY)
            break;
    }
    d->consumed += pos;
    return pos;
}

/* -------------------------------------------------- socket and thread */

enum { M_FDREAD = 1, M_FDCLOSE, M_FDWRITE, M_INPUT, M_RESET, M_FDCONNECT, M_CONNFAIL,
       M_LOOKUP, M_MARK, M_LMARK };
/* how a connection ended (net_close's causes); CL_REFUSED: no slot free, the attempt never began */
enum { CL_OPEN = 0, CL_END, CL_RESET, CL_EOF, CL_CONNFAIL, CL_SENDFAIL, CL_LOCAL, CL_REFUSED };
/* the order the window thread retrieves posted messages in: as posted; in any order across message
   numbers but as posted within one (all D-171 relies on); in any order at all (a negative control of
   that reliance) */
enum { D_FIFO, D_BYNUM, D_ANY, D_N };
static const char *const dmode_name[D_N] = { "posting order", "any order across numbers", "any order" };
/* the connection layer's states (G.net_state) */
enum { ST_IDLE, ST_CONNECTING, ST_OPEN };
/* which rule tells the current connection's messages apart: the production rule (netid.c) and,
   as negative controls, rules known to be wrong */
enum { R_PROD, R_LEGACY, R_SLOTONLY, R_NOGEN, R_ROTATE, R_NOCLOSE, R_NOCONNGUARD, R_NOEOFGUARD, R_CANCELOK, R_N };
static const char *const rule_name[R_N] = {
    "production (slot, handle, retirement barrier)", "handle alone (before D-171)", "message number alone",
    "same slot again at once", "64 slots in turn, no barrier (e326467)", "FD_CLOSE dropped",
    "repeated FD_CONNECT handled", "repeated FD_CLOSE extends the EOF bound",
    "lookup cancellation result ignored (b78c7ee)"
};
#define EOF_US 5000000L                 /* net.c EOF_MS */
#define TICK_US 250000L                 /* TIMER_NET */
#define ERR_RESET 10054                 /* WSAECONNRESET */
#define ERR_REFUSED 10061               /* WSAECONNREFUSED */
/* The queue holds what PostMessage's documented per-queue limit allows (10,000 posted messages;
   no figure is documented for Windows 95). A schedule needing more is not one Windows could deliver:
   the run fails. Nothing is ever dropped silently; the one deliberate loss (drop_nth) is counted. */
#define QMAX 10000
#define RECV_US 200L                    /* model cost of a recv call */
#define CAP 4096L
#define LIMIT 16384UL
#define NOTIME (-1L)

typedef struct { long t; unsigned long k; } arrival;

typedef struct {
    /* the stream and when it arrives */
    const unsigned char *d;
    unsigned long n, arrived, rd;
    arrival *arr;
    int narr, ai;
    long t_close;                       /* the peer's graceful close, NOTIME for silence */
    unsigned long reset_at;             /* recv fails once this many bytes are read (0: never) */
    /* the socket: its handle; the identity the client keeps (netid.c) */
    unsigned long h, next_h;
    netid id;
    int armed, peer_closed, fdclose_posted, reset_posted, sock_connected, connect_fails, dup_connect;
    long t_connect;                     /* the pending connection completes then (NOTIME: none) */
    long t_extra;                       /* a scheduled extra message of the socket (NOTIME: none) */
    int extra_type;
    long t_lookup, connect_us;          /* the pending name lookup completes then; the connection after it */
    unsigned long task, next_task;      /* its task handle */
    int task_reuse;                     /* every lookup gets task handle 1 again */
    int cancel_fails;                   /* WSACancelAsyncRequest fails (WSAENETDOWN): the lookup goes on */
    long t_orphan;                      /* such a lookup completes then (NOTIME: none) */
    int orphan_hold;                    /* scenario control: not before it is released */
    unsigned orphan_slot;
    unsigned long orphan_task, orphan_owner;
    unsigned long buf_owner;            /* the attempt whose lookup last wrote the shared result buffer */
    unsigned long lookups_refused;      /* lookups not started while an orphan may write the buffer */
    unsigned long att, next_att;        /* the current attempt (owner of what its socket posts) */
    /* model options */
    int edge_only;                      /* negative control: recv re-enables only when it fails */
    long drop_nth;                      /* negative control: this posted FD_READ is lost (0: none) */
    int close_after_drain;              /* FD_CLOSE only once the data are read (current documentation) */
    int race_pct, short_pct, spurious_pct, wait_pct, input_pct;
    unsigned long rng;
    /* the thread */
    long now, timer;
    struct { long t; int type; unsigned slot, num; unsigned long h, owner; } q[QMAX];
    int qh, qn, dmode, qhigh;
    unsigned long posted, suppressed, injected_lost;    /* posts; FD_READ arrivals while disabled; drop_nth */
    unsigned long in_n, in_max;         /* input messages retrieved, the longest wait (us) */
    double in_sum;
    long posted_fdread, dispatch_limit, dispatched;
    /* the client */
    unsigned char buf[CAP];
    long len, pos;
    int alive, peer_eof, yielded, reports_waiting, room_blocked, mode, ended;
    int rule, state, close_why, connects;
    long t_eof, t_closed;
    dec dc;
    /* counts */
    unsigned long recvs, empty, fdread_msgs, stale, ignored, src_slices[5], src_empty[5], yields, why[RX_NWHY];
    unsigned long foreign;              /* messages acted on for an attempt that did not post them */
    unsigned long refused;              /* attempts refused: no slot free */
} sim;

static unsigned rnd(sim *m, unsigned n)
{
    m->rng = m->rng * 1103515245UL + 12345UL;
    return n ? (unsigned)((m->rng >> 8) % n) : 0;
}

/* a posted message: its message number (a slot's socket or lookup number, or the client's own), the
   handle in wParam, and the attempt that posted it (for the check only: the client cannot see it) */
static void post_full(sim *m, int type, unsigned slot, unsigned long h, unsigned long owner)
{
    if (m->qn < QMAX) {
        int i = (m->qh + m->qn) % QMAX;
        m->q[i].t = m->now;
        m->q[i].type = type;
        m->q[i].slot = slot;
        m->q[i].num = type == M_INPUT ? 2 * NETID_SLOTS : type == M_LOOKUP || type == M_LMARK ? NETID_SLOTS + slot : slot;
        m->q[i].h = h;
        m->q[i].owner = owner;
        m->qn++;
        if (m->qn > m->qhigh)
            m->qhigh = m->qn;
        m->posted++;
    } else {
        CHECK(0, "model queue full: the schedule needs more than a Windows queue holds");
    }
}

static void post_as(sim *m, int type, unsigned slot, unsigned long h)
{
    post_full(m, type, slot, h, 0);     /* no attempt posted it (unrelated handles) */
}

/* the current socket's message (or the client's own, for M_INPUT) */
static void post(sim *m, int type)
{
    if (type == M_FDREAD && m->drop_nth && ++m->posted_fdread == m->drop_nth) {
        m->injected_lost++;             /* fault injection: this notification is lost on purpose */
        return;
    }
    post_full(m, type, netid_slot(&m->id), m->h, m->att);
}

static void conn_close(sim *m, int why)
{
    m->alive = 0;
    m->state = ST_IDLE;
    m->ended = 1;
    m->timer = NOTIME;
    m->close_why = why;
    m->t_closed = m->now;
}

/* level-triggered FD_READ: posted when enabled and data wait */
static void level(sim *m)
{
    if (m->armed && m->arrived > m->rd) {
        post(m, M_FDREAD);
        m->armed = 0;
    } else if (m->arrived > m->rd) {
        m->suppressed++;                /* no message until a recv re-enables it (4.3.7) */
    }
}

static void close_check(sim *m)
{
    if (m->peer_closed && !m->fdclose_posted && (!m->close_after_drain || m->rd == m->arrived)) {
        post(m, M_FDCLOSE);
        m->fdclose_posted = 1;
    }
}

static void arrive(sim *m, unsigned long k)
{
    m->arrived += k;
    if (m->arrived > m->n)
        m->arrived = m->n;
    level(m);
}

static void deliver_due(sim *m)
{
    if (m->t_lookup != NOTIME && m->now >= m->t_lookup) {
        m->t_lookup = NOTIME;
        post_full(m, M_LOOKUP, netid_slot(&m->id), m->task, m->att);
        m->buf_owner = m->att;          /* the result is copied, then the message posted */
    }
    if (m->t_orphan != NOTIME && !m->orphan_hold && m->now >= m->t_orphan) {
        m->t_orphan = NOTIME;
        post_full(m, M_LOOKUP, m->orphan_slot, m->orphan_task, m->orphan_owner);
        m->buf_owner = m->orphan_owner;
    }
    if (m->t_connect != NOTIME && m->now >= m->t_connect) {
        m->t_connect = NOTIME;
        if (m->connect_fails) {
            post(m, M_CONNFAIL);
        } else {
            m->sock_connected = 1;
            post(m, M_FDCONNECT);
            if (m->dup_connect)
                post(m, M_FDCONNECT);   /* not documented: the client must not start twice */
            post(m, M_FDWRITE);         /* the first FD_WRITE follows the connection (4.3.7) */
        }
    }
    if (m->t_extra != NOTIME && m->now >= m->t_extra) {
        post(m, m->extra_type);
        m->t_extra = NOTIME;
    }
    if (!m->sock_connected)
        return;                         /* the peer sends nothing before the connection */
    while (m->ai < m->narr && m->arr[m->ai].t <= m->now)
        arrive(m, m->arr[m->ai++].k);
    if (m->ai == m->narr && m->t_close != NOTIME && m->now >= m->t_close && !m->peer_closed) {
        m->peer_closed = 1;
        close_check(m);
    }
}

/* data arriving immediately before or after a recv: only an arrival that falls within the recv itself
   moves to its edge (earlier, every next arrival was pulled forward from any distance, which compressed
   the one-byte schedules to the client's own recv rate) */
static void deliver_next_now(sim *m)
{
    if (m->ai < m->narr && m->arr[m->ai].t <= m->now + RECV_US) {
        m->arr[m->ai].t = m->now;
        deliver_due(m);
    }
}

/* the client's operations (doc.c), on the model */
static int o_alive(void *u) { sim *m = (sim *)u; return m->alive; }
static int o_room(void *u) { sim *m = (sim *)u; return !m->room_blocked && !m->reports_waiting; }
static int o_buffered(void *u) { sim *m = (sim *)u; return m->pos < m->len; }
static int o_eof(void *u) { sim *m = (sim *)u; return m->peer_eof; }

static void resume_later(sim *m, int *flag)
{
    *flag = 1;
    /* FD_WRITE once the output drains: a later message (modelled as queued now, after what is queued) */
    post(m, M_FDWRITE);
}

static long o_read(void *u)
{
    sim *m = (sim *)u;
    unsigned long avail, k;
    m->now += RECV_US;
    deliver_due(m);
    if ((unsigned)rnd(m, 100) < (unsigned)m->race_pct)
        deliver_next_now(m);
    m->recvs++;
    avail = m->arrived - m->rd;
    if (m->reset_at && m->rd >= m->reset_at) {
        if (!m->reset_posted)
            post(m, M_RESET);           /* FD_CLOSE with WSAECONNRESET */
        m->reset_posted = 1;
        return -1;                      /* WSAECONNRESET */
    }
    if (!avail) {
        m->armed = 1;                   /* re-enabled by the failing call */
        level(m);
        m->empty++;
        return m->peer_closed ? -1 : 0; /* 0 bytes: the end; otherwise would block */
    }
    k = avail < (unsigned long)CAP ? avail : (unsigned long)CAP;
    if (k > 1 && (unsigned)rnd(m, 100) < (unsigned)m->short_pct)
        k = 1 + rnd(m, (unsigned)k - 1);    /* a short read although more is queued */
    memcpy(m->buf, m->d + m->rd, k);
    m->rd += k;
    m->len = (long)k;
    m->pos = 0;
    if (!m->edge_only)
        m->armed = 1;
    level(m);
    close_check(m);
    if (m->reset_at && m->rd >= m->reset_at && !m->reset_posted) {
        post(m, M_RESET);               /* the reset arrives right after these bytes */
        m->reset_posted = 1;
    }
    if ((unsigned)rnd(m, 100) < (unsigned)m->race_pct)
        deliver_next_now(m);
    return (long)k;
}

static int o_decode(void *u)
{
    sim *m = (sim *)u;
    while (m->pos < m->len) {
        unsigned long take, used;
        if ((unsigned)rnd(m, 100) < (unsigned)m->wait_pct) {
            resume_later(m, &m->reports_waiting);
            return 2;                   /* reports first: FD_WRITE resumes */
        }
        take = (unsigned long)(m->len - m->pos);
        if (take > 1 && rnd(m, 4) == 0)
            take = 1 + rnd(m, (unsigned)take);  /* the decoder stops at an event inside the buffer */
        used = dec_feed(&m->dc, m->buf + m->pos, take);
        m->now += (long)(used / 4 + 20);
        m->pos += (long)used;
        if (m->dc.fatal)
            return 0;
        if (used < take)
            break;                      /* SW_EV_NEED_INPUT with bytes left: not expected */
    }
    return 1;
}

static const rx_ops OPS = { 0, o_alive, o_room, o_buffered, o_read, o_decode, o_eof };

static void set_timer(sim *m) { m->timer = m->now + 1000; }

static int input_waiting(sim *m)
{
    int i;
    for (i = 0; i < m->qn; i++)
        if (m->q[(m->qh + i) % QMAX].type == M_INPUT)
            return 1;
    return 0;
}

/* doc_net_input, line for line around rx_slice */
static void net_input(sim *m, int src)
{
    rx_ops o = OPS;
    rx_stats st;
    int why;
    if (!m->alive)
        return;
    if (!m->yielded && input_waiting(m)) {
        m->yielded = 1;
        m->yields++;
        set_timer(m);
        return;
    }
    m->yielded = 0;
    o.u = m;
    why = rx_slice(&o, CAP, LIMIT, m->mode, &st);
    m->why[why]++;
    m->src_slices[src]++;
    if (st.first == 0)
        m->src_empty[src]++;
    if (why == RX_END)
        conn_close(m, CL_END);          /* net_close: "the server closed the connection" */
    if (m->alive && !m->room_blocked && !m->reports_waiting && (m->pos < m->len || st.bytes >= LIMIT))
        set_timer(m);
}

/* pt_event and the connection layer (net.c) for one socket message */
static int accepts(const sim *m, unsigned slot, unsigned long h)
{
    if (m->rule == R_LEGACY)
        return m->id.active && m->id.has_sock && h == m->id.sock;
    if (m->rule == R_SLOTONLY)
        return m->id.active && m->id.has_sock && slot == netid_slot(&m->id);
    return netid_socket_msg(&m->id, slot, h);
}

static int accepts_lookup(const sim *m, unsigned slot, unsigned long task)
{
    if (m->rule == R_LEGACY)
        return m->id.active && m->id.lookup && task == m->id.lookup;
    if (m->rule == R_SLOTONLY)
        return m->id.active && m->id.lookup && slot == netid_slot(&m->id);
    return netid_lookup_msg(&m->id, slot, task);
}

static void dispatch(sim *m, int type, unsigned slot, unsigned long h, unsigned long owner)
{
    unsigned ev = type == M_FDREAD ? NETID_FD_READ : type == M_FDWRITE ? NETID_FD_WRITE
                : type == M_FDCONNECT || type == M_CONNFAIL ? NETID_FD_CONNECT : NETID_FD_CLOSE;
    int err = type == M_RESET ? ERR_RESET : type == M_CONNFAIL ? ERR_REFUSED : 0;
    int act;
    if (type == M_MARK || type == M_LMARK) {    /* pt_event: a retirement marker came back */
        netid_marker(&m->id, slot);
        return;
    }
    if (type == M_LOOKUP) {
        if (netid_orphan_msg(&m->id, slot, h))
            return;                     /* the uncancelled lookup's own result: its number retired */
        if (!accepts_lookup(m, slot, h)) {
            m->stale++;
            return;
        }
        if (owner != m->att || m->buf_owner != m->att)
            m->foreign++;               /* another attempt's lookup result (message or buffer) taken */
        netid_set_lookup(&m->id, 0);
        netid_set_socket(&m->id, m->h, 1);      /* pt_connect with the address found */
        m->t_connect = m->now + m->connect_us;
        m->arr[0].t = m->t_connect + 500;
        return;
    }
    if (!accepts(m, slot, h)) {
        m->stale++;                     /* a message queued for an earlier socket */
        return;
    }
    if (owner != m->att)
        m->foreign++;                   /* acted on for an attempt that did not post it */
    if (m->rule == R_NOCLOSE && ev == NETID_FD_CLOSE)
        return;
    act = netid_action(ev, err, m->state == ST_CONNECTING || m->rule == R_NOCONNGUARD);
    switch (act) {
    case NE_CONNECTED:                  /* net_transport_connected: preamble and HELLO */
        m->connects++;
        if (!m->sock_connected)
            conn_close(m, CL_SENDFAIL); /* send on a socket not connected: WSAENOTCONN */
        else if (m->state != ST_IDLE) {
            m->state = ST_OPEN;
            m->alive = 1;
        }
        break;
    case NE_CONNECT_FAILED:
        conn_close(m, CL_CONNFAIL);
        break;
    case NE_READ:
        m->fdread_msgs++;
        net_input(m, 1);
        break;
    case NE_WRITE:
        m->room_blocked = m->reports_waiting = 0;
        net_input(m, 3);
        break;
    case NE_PEER_CLOSED:                /* net_transport_eof */
        if (!m->peer_eof || m->rule == R_NOEOFGUARD)
            m->t_eof = m->now;
        m->peer_eof = 1;
        net_input(m, 4);
        break;
    case NE_FAILED:
        conn_close(m, CL_RESET);
        break;
    default:
        m->ignored++;
        break;
    }
}

/* The queue entry the thread retrieves next, from the head (only entries already due; the head is due):
   D_FIFO the head; D_BYNUM any entry that is the first of its message number; D_ANY any entry. */
static int pick(sim *m)
{
    int cand[64], nc = 0, i, j;
    if (m->dmode == D_FIFO) {
        /* GetMessage: posted messages before input (sent, posted, input, paint, timer) */
        for (i = 0; i < m->qn; i++)
            if (m->q[(m->qh + i) % QMAX].type != M_INPUT)
                return i;
        return 0;
    }
    for (i = 0; i < m->qn && nc < 64; i++) {
        int at = (m->qh + i) % QMAX, first = 1;
        if (m->q[at].t > m->now)
            continue;
        if (m->dmode == D_BYNUM)
            for (j = 0; j < i && first; j++)
                if (m->q[(m->qh + j) % QMAX].num == m->q[at].num)
                    first = 0;
        if (first)
            cand[nc++] = i;
    }
    return nc ? cand[rnd(m, (unsigned)nc)] : 0;
}

/* Runs until nothing can happen any more; returns the steps taken. */
static long run_loop(sim *m)
{
    long steps = 0;
    while (steps++ < 4000000L) {
        long next = NOTIME;
        deliver_due(m);
        if (m->dispatch_limit && m->dispatched >= m->dispatch_limit)
            break;                      /* the scenario acts here (a handler of its own) */
        if (m->qn && m->q[m->qh].t <= m->now) {
            int k = pick(m), type, j;
            unsigned slot;
            unsigned long hh, owner;
            int at = (m->qh + k) % QMAX;
            type = m->q[at].type;
            if (type == M_INPUT) {
                unsigned long w = (unsigned long)(m->now - m->q[at].t);
                m->in_n++;
                m->in_sum += (double)w;
                if (w > m->in_max)
                    m->in_max = w;
            }
            slot = m->q[at].slot;
            hh = m->q[at].h;
            owner = m->q[at].owner;
            for (j = k; j > 0; j--)     /* remove entry k: the ones before it move up by one */
                m->q[(m->qh + j) % QMAX] = m->q[(m->qh + j - 1) % QMAX];
            m->qh = (m->qh + 1) % QMAX;
            m->qn--;
            m->now += 30;
            if (type == M_INPUT)
                continue;
            m->dispatched++;
            dispatch(m, type, slot, hh, owner);
            if (m->alive && (unsigned)rnd(m, 100) < (unsigned)m->spurious_pct)
                post(m, M_FDREAD);      /* a duplicate notification */
            if (m->alive && (unsigned)rnd(m, 100) < (unsigned)m->input_pct)
                post(m, M_INPUT);
            continue;
        }
        if (m->timer != NOTIME && m->timer <= m->now) {   /* WM_TIMER: only when nothing is due */
            m->timer = NOTIME;
            net_input(m, 2);
            continue;
        }
        if (m->peer_eof && m->state != ST_IDLE && m->now > m->t_eof + EOF_US) {
            conn_close(m, CL_EOF);      /* net_tick: the peer's close, reading not finished */
            continue;
        }
        if (m->qn)
            next = m->q[m->qh].t;
        if (m->timer != NOTIME && (next == NOTIME || m->timer < next))
            next = m->timer;
        if (m->ai < m->narr && (next == NOTIME || m->arr[m->ai].t < next))
            next = m->arr[m->ai].t;
        if (m->ai == m->narr && m->t_close != NOTIME && !m->peer_closed && (next == NOTIME || m->t_close < next))
            next = m->t_close;
        if (m->t_connect != NOTIME && (next == NOTIME || m->t_connect < next))
            next = m->t_connect;
        if (m->t_extra != NOTIME && (next == NOTIME || m->t_extra < next))
            next = m->t_extra;
        if (m->t_orphan != NOTIME && !m->orphan_hold && (next == NOTIME || m->t_orphan < next))
            next = m->t_orphan;
        if (m->t_lookup != NOTIME && (next == NOTIME || m->t_lookup < next))
            next = m->t_lookup;
        if (m->peer_eof && m->state != ST_IDLE && (next == NOTIME || m->t_eof + EOF_US + 1 < next))
            next = m->t_eof + EOF_US + 1;
        if (next == NOTIME)
            break;                      /* quiescent */
        if (next > m->now)
            m->now = next;
    }
    return steps;
}

/* ------------------------------------------------------------- driver */

typedef struct { unsigned long sig, nsig, chunk_bytes, consumed; } ref;

static void reference(const unsigned char *d, unsigned long n, ref *r)
{
    dec x;
    CHECK(dec_open(&x), "reference session");
    dec_feed(&x, d, n);
    r->sig = x.sig;
    r->nsig = x.nsig;
    r->chunk_bytes = x.chunk_bytes;
    r->consumed = x.consumed;
    CHECK(!x.fatal && x.consumed == n, "reference: the stream decodes whole");
    dec_close(&x);
}

static const unsigned long burst_sizes[] = { 1, 2, 7, 100, 1459, 1460, 1461, 2920, 4095, 4096, 4097, 8192, 16383,
                                             16384, 16385, 30000 };
static const long gaps[] = { 0, 0, 0, 200, 1000, 5000, 20000, 100000 };

static int plan(sim *m, unsigned long seed, int shape)
{
    unsigned long left = m->n, t = 0;
    int k = 0;
    m->arr = (arrival *)malloc((size_t)(m->n + 1) * sizeof(arrival));
    if (!m->arr)
        return 0;
    while (left) {
        unsigned long b = shape == 1 ? m->n                  /* everything at once */
                        : shape == 2 || shape == 4 ? 1       /* one byte at a time */
                        : shape == 3 ? (unsigned long)CAP    /* exactly the buffer */
                        : rnd(m, 5) == 0 ? 1 + rnd(m, 20000)
                        : burst_sizes[rnd(m, sizeof(burst_sizes) / sizeof(burst_sizes[0]))];
        if (b > left)
            b = left;
        m->arr[k].t = (long)t;
        m->arr[k].k = b;
        k++;
        left -= b;
        /* shape 2: one-byte segments 0-3 ms apart, as the physical E1 fragment workload; shape 4, the
           overload experiment: 0-200 us apart, faster than the client's recv cycle */
        t += shape == 2 ? (unsigned long)rnd(m, 31) * 100UL
           : shape == 4 ? (unsigned long)rnd(m, 3) * 100UL
           : (unsigned long)gaps[rnd(m, sizeof(gaps) / sizeof(gaps[0]))];
    }
    m->narr = k;
    (void)seed;
    return 1;
}

typedef struct {
    unsigned long runs, stalls, wrong, premature, recvs, empty, fdread, stale_reads, timer, fdwrite, why[RX_NWHY];
    unsigned long qhigh, posted, suppressed, injected, in_n, in_max;
    double in_sum;
} tally;

/* One run. tail: 0 silence, 1 graceful close (1.1: FD_CLOSE at once), 2 close after the drain, 3 reset. */
static void one(const unsigned char *d, unsigned long n, const ref *r, unsigned long seed, int mode, int tail,
                int shape, int edge_only, long drop_nth, tally *t, int expect_ok)
{
    sim *m = (sim *)calloc(1, sizeof(sim));
    int ok_bytes, stalled, k;
    if (!m) {
        CHECK(0, "memory");
        return;
    }
    m->d = d;
    m->n = n;
    m->rng = seed * 2654435761UL + 1UL;
    m->mode = mode;
    m->edge_only = edge_only;
    m->drop_nth = drop_nth;
    m->armed = 1;                       /* WSAAsyncSelect at connect */
    m->alive = 1;
    netid_init(&m->id);
    netid_begin(&m->id);
    m->h = 1;
    netid_set_socket(&m->id, m->h, 1);
    m->state = ST_OPEN;
    m->sock_connected = 1;
    m->t_connect = m->t_extra = m->t_lookup = m->t_orphan = NOTIME;
    m->timer = NOTIME;
    m->race_pct = (int)(seed % 3) * 25;
    m->short_pct = (int)(seed % 4) * 20;
    m->spurious_pct = seed % 5 == 0 ? 10 : 0;
    m->wait_pct = seed % 7 == 0 ? 3 : 0;
    m->input_pct = seed % 2 ? 15 : 0;
    m->close_after_drain = tail == 2;
    m->t_close = tail == 1 || tail == 2 ? (long)(rnd(m, 3) * 50000) : NOTIME;
    if (tail == 3)
        m->reset_at = 1 + rnd(m, (unsigned)n);
    if (!plan(m, seed, shape) || !dec_open(&m->dc)) {
        CHECK(0, "run setup");
        free(m->arr);
        free(m);
        return;
    }
    if (m->t_close != NOTIME)
        m->t_close += m->arr[m->narr - 1].t;
    run_loop(m);
    ok_bytes = m->dc.consumed == n && m->dc.sig == r->sig && m->dc.nsig == r->nsig
               && m->dc.chunk_bytes == r->chunk_bytes && !m->dc.fatal;
    stalled = m->alive && m->dc.consumed < n;
    t->runs++;
    if (tail == 3) {
        /* reset: the connection closes; nothing read after the failure, nothing processed twice */
        CHECK(m->ended && !m->alive, "reset closes the connection");
        CHECK(m->dc.consumed <= m->rd && m->rd <= n, "reset: no byte invented or processed twice");
    } else {
        if (stalled)
            t->stalls++;
        if (!ok_bytes && !stalled)
            t->wrong++;
        if (m->ended && m->dc.consumed < n)
            t->premature++;
        if (expect_ok) {
            CHECK(!stalled, "no stall: every byte that arrived is read without further data");
            CHECK(ok_bytes, "the stream decodes as in one call: frames, events, bytes");
            CHECK(tail == 0 ? m->alive : m->ended, tail == 0 ? "silence keeps the connection" : "the close ends it");
            CHECK(tail == 0 || m->close_why == CL_END, "a graceful close ends by the read that reports it, not the EOF bound");
            CHECK(!(m->ended && m->dc.consumed < n), "no premature disconnect");
            CHECK(m->timer == NOTIME && m->qn == 0, "quiescent at the end");
        }
    }
    if ((unsigned long)m->qhigh > t->qhigh)
        t->qhigh = (unsigned long)m->qhigh;
    t->posted += m->posted;
    t->suppressed += m->suppressed;
    t->injected += m->injected_lost;
    t->in_n += m->in_n;
    t->in_sum += m->in_sum;
    if (m->in_max > t->in_max)
        t->in_max = m->in_max;
    t->recvs += m->recvs;
    t->empty += m->empty;
    t->fdread += m->fdread_msgs;
    t->stale_reads += m->src_empty[1];
    t->timer += m->src_slices[2];
    t->fdwrite += m->src_slices[3];
    for (k = 0; k < RX_NWHY; k++)
        t->why[k] += m->why[k];
    dec_close(&m->dc);
    free(m->arr);
    free(m);
}

/* ---------------------------------------------- connection lifecycle (D8.2) */

/* A connection already open (as in one()), its whole stream arriving at once; the peer then silent. */
static sim *lc_start(const unsigned char *d, unsigned long n, int rule, int dmode)
{
    sim *m = (sim *)calloc(1, sizeof(sim));
    if (!m)
        return 0;
    m->d = d;
    m->n = n;
    m->rng = 77;
    m->mode = RX_CONFIRM;
    m->rule = rule;
    m->dmode = dmode;
    m->armed = 1;
    m->alive = 1;
    netid_init(&m->id);
    netid_begin(&m->id);
    m->att = m->next_att = 1;
    m->next_h = 0x100;
    m->next_task = 0x40;
    m->h = 0x28;
    netid_set_socket(&m->id, m->h, 1);
    m->state = ST_OPEN;
    m->sock_connected = 1;
    m->t_connect = m->t_extra = m->t_close = m->t_lookup = m->t_orphan = NOTIME;
    m->timer = NOTIME;
    m->arr = (arrival *)malloc(sizeof(arrival));
    if (!m->arr || !dec_open(&m->dc)) {
        CHECK(0, "lifecycle setup");
        free(m->arr);
        free(m);
        return 0;
    }
    m->arr[0].t = 0;
    m->arr[0].k = n;
    m->narr = 1;
    return m;
}

static void lc_free(sim *m)
{
    if (m->dc.s)
        dec_close(&m->dc);
    free(m->arr);
    free(m);
}

/* pt_close: the attempt ends after its notification was cancelled (the old socket and lookup post
   nothing more; what they posted stays queued); its retirement markers are posted (net.c). The rules
   without a barrier free the slot at once instead: 64 in turn (e326467) or the same slot again. */
static void lc_retire(sim *m)
{
    unsigned slot = netid_slot(&m->id), marks, loud;
    if (!m->id.active)
        return;
    if (m->id.lookup) {
        /* a lookup still running (its result not posted) is cancelled, unless cancel_fails; one
           already posted is WSAEALREADY: silent. R_CANCELOK takes every result as silent. */
        int running = m->t_lookup != NOTIME, silent = !running || !m->cancel_fails || m->rule == R_CANCELOK;
        if (running && m->cancel_fails) {
            CHECK(m->t_orphan == NOTIME, "model: one uncancelled lookup at a time");
            m->t_orphan = m->t_lookup;  /* it goes on and completes as it would have */
            m->orphan_slot = slot;
            m->orphan_task = m->task;
            m->orphan_owner = m->att;
        }
        netid_cancel_lookup(&m->id, silent);
    }
    netid_drop_socket(&m->id, 1);
    marks = netid_retire(&m->id, &loud);
    m->t_lookup = NOTIME;               /* a cancelled lookup posts nothing (WSACancelAsyncRequest) */
    if (m->rule == R_ROTATE || m->rule == R_NOGEN) {
        m->id.state[slot] = NETID_FREE;
        if (m->rule == R_NOGEN)
            m->id.slot = (slot + NETID_SLOTS - 1) % NETID_SLOTS;
        return;
    }
    if (marks & NETID_MARK_SOCKET)
        post_full(m, M_MARK, slot, NETID_SOCKET_MARKER, 0);
    if (marks & NETID_MARK_LOOKUP)
        post_full(m, M_LMARK, slot, NETID_LOOKUP_MARKER, 0);
}

/* In one handler: net_close, then the next attempt (ensure_connected, pt_open): a free slot or a
   refusal; the old handle again (reuse) or a new one; directly connecting (connected after
   connect_us), or a name lookup first (task handle 1 again when task_reuse). Its stream (the same
   bytes, a new session) arrives 500 us after the connection. Returns 0 if refused. */
static int lc_attempt(sim *m, int reuse, long connect_us, int lookup)
{
    if (m->state != ST_IDLE)
        conn_close(m, CL_LOCAL);
    lc_retire(m);
    m->arrived = m->rd = 0;
    m->armed = 1;
    m->peer_closed = m->fdclose_posted = m->reset_posted = m->sock_connected = 0;
    m->connect_fails = m->dup_connect = 0;
    m->reset_at = 0;
    m->t_close = m->t_extra = m->t_connect = m->t_lookup = NOTIME;
    m->len = m->pos = 0;
    m->peer_eof = 0;
    m->room_blocked = m->reports_waiting = 0;
    m->alive = 0;
    m->connects = 0;
    m->timer = NOTIME;
    m->ai = m->narr = 0;
    if (!netid_begin(&m->id)) {
        m->refused++;                   /* ensure_connected: "Cannot connect", nothing begun */
        m->state = ST_IDLE;
        m->ended = 1;
        m->close_why = CL_REFUSED;
        return 0;
    }
    if (lookup && !netid_lookup_allowed(&m->id)) {
        unsigned loud;
        netid_retire(&m->id, &loud);    /* pt_open: no lookup started, pt_close frees the slot */
        m->lookups_refused++;
        m->state = ST_IDLE;
        m->ended = 1;
        m->close_why = CL_REFUSED;
        return 0;
    }
    m->att = ++m->next_att;
    m->state = ST_CONNECTING;
    m->ended = 0;
    m->close_why = CL_OPEN;
    if (!reuse)
        m->h = m->next_h++;
    dec_close(&m->dc);
    if (!dec_open(&m->dc))
        CHECK(0, "lifecycle: new session");
    m->arr[0].k = m->n;
    m->narr = 1;
    m->connect_us = connect_us;
    if (lookup) {
        m->task = m->task_reuse ? 1 : m->next_task++;
        netid_set_lookup(&m->id, m->task);
        m->t_lookup = m->now + 1500;
        m->arr[0].t = NOTIME;           /* set when the lookup completes */
    } else {
        netid_set_socket(&m->id, m->h, 1);
        m->t_connect = m->now + connect_us;
        m->arr[0].t = m->t_connect + 500;
    }
    return 1;
}

static void lc_reopen(sim *m, int reuse, long connect_us)
{
    lc_attempt(m, reuse, connect_us, 0);
}

/* the connection is open and healthy: its whole stream decoded, nothing closed it, nothing of another
   attempt acted on */
static int lc_healthy(const sim *m, const ref *r)
{
    return m->state == ST_OPEN && m->alive && m->close_why == CL_OPEN && m->dc.consumed == m->n
           && m->dc.sig == r->sig && !m->dc.fatal && m->foreign == 0;
}

enum {
    S_STALE_CLOSE, S_STALE_RESET, S_STALE_READ, S_STALE_CONNECT, S_STALE_CONNFAIL, S_UNRELATED,
    S_DUP_CONNECT, S_DUP_CLOSE, S_GRACEFUL_UNREAD, S_GRACEFUL_LATER, S_RESET, S_CONNFAIL, S_STALE_LOOKUP,
    S_ORPHAN_BUFFER, S_ORPHAN_WRAP, S_N
};
static const char *const scen_name[S_N] = {
    "stale FD_CLOSE (graceful), then a new attempt", "stale FD_CLOSE (reset), then a new attempt",
    "stale FD_READs, then a new attempt", "stale FD_CONNECT, then a new attempt",
    "stale failed FD_CONNECT, then a new attempt", "messages of unrelated handles",
    "repeated FD_CONNECT", "repeated FD_CLOSE while reading cannot finish",
    "graceful close with unread data after a new attempt", "graceful close after all data read",
    "reset of the current connection", "connection failure of the current attempt",
    "stale lookup result (cancel too late), then a lookup with the same task handle",
    "uncancelled lookup (WSAENETDOWN) completing while a new lookup's result waits",
    "uncancelled lookup completing after 64 further attempts, same task handle"
};

/* One scenario under one rule and handle policy: 1 if what must happen happened. */
static int scenario(int sc, int rule, int reuse, int dmode, const unsigned char *d, unsigned long n, const ref *r)
{
    sim *m = lc_start(d, n, rule, dmode);
    int ok = 0, second, k, hit;
    unsigned s0;
    long t0;
    if (!m)
        return 0;
    m->rng = 77 + (unsigned long)sc * 31 + (unsigned long)dmode;
    if (sc == S_STALE_CONNECT || sc == S_STALE_CONNFAIL || sc == S_DUP_CONNECT || sc == S_CONNFAIL) {
        /* the first attempt is still connecting */
        lc_reopen(m, 1, 2000);
        if (sc == S_DUP_CONNECT)
            m->dup_connect = 1;
        if (sc == S_CONNFAIL || sc == S_STALE_CONNFAIL)
            m->connect_fails = 1;
    }
    switch (sc) {
    case S_STALE_CLOSE:
    case S_STALE_RESET:
    case S_STALE_READ:
        run_loop(m);
        CHECK(lc_healthy(m, r), "lifecycle: the first connection is healthy");
        /* the peer closes (or resets, or sends) while a handler runs; that handler closes the
           connection and starts the next before the message is dispatched (netreuse) */
        if (sc == S_STALE_CLOSE) {
            m->peer_closed = 1;
            close_check(m);
        } else if (sc == S_STALE_RESET) {
            post(m, M_RESET);
        } else {
            post(m, M_FDREAD);
            post(m, M_FDREAD);
            post(m, M_FDREAD);
        }
        lc_reopen(m, reuse, 3000);
        run_loop(m);
        ok = lc_healthy(m, r) && m->connects == 1;
        break;
    case S_STALE_CONNECT:
    case S_STALE_CONNFAIL:
        m->now = m->t_connect;
        deliver_due(m);                 /* its FD_CONNECT is queued, not dispatched */
        lc_reopen(m, reuse, 3000);
        run_loop(m);
        ok = lc_healthy(m, r) && m->connects == 1;
        break;
    case S_STALE_LOOKUP:
        m->task_reuse = reuse;
        lc_attempt(m, reuse, 3000, 1);
        m->now = m->t_lookup;
        deliver_due(m);                 /* its result is queued: the cancel comes too late (WSAEALREADY) */
        lc_attempt(m, reuse, 3000, 1);
        run_loop(m);
        ok = lc_healthy(m, r) && m->connects == 1;
        break;
    case S_ORPHAN_BUFFER:
        run_loop(m);
        m->task_reuse = reuse;
        lc_attempt(m, reuse, 3000, 1);  /* its lookup still running */
        m->cancel_fails = 1;
        second = lc_attempt(m, reuse, 3000, 1);    /* production: refused while the orphan may write */
        m->cancel_fails = 0;
        run_loop(m);                    /* both results complete before either is dispatched */
        if (!second) {
            lc_attempt(m, reuse, 3000, 1);
            run_loop(m);
        }
        ok = lc_healthy(m, r) && m->connects == 1 && !m->id.has_orphan && m->lookups_refused == (second ? 0UL : 1UL);
        break;
    case S_ORPHAN_WRAP:
        run_loop(m);
        m->task_reuse = 1;              /* every lookup: task handle 1 */
        lc_attempt(m, reuse, 3000, 1);
        s0 = netid_slot(&m->id);
        m->orphan_hold = 1;             /* its result comes when released below */
        m->cancel_fails = 1;
        lc_attempt(m, reuse, 3000, 0);
        m->cancel_fails = 0;
        run_loop(m);
        ok = lc_healthy(m, r);
        hit = 0;
        for (k = 2; k < (int)NETID_SLOTS; k++) {   /* 63 direct attempts in all, markers returning */
            lc_attempt(m, reuse, 3000, 0);
            run_loop(m);
            ok = ok && lc_healthy(m, r);
            hit |= netid_slot(&m->id) == s0;
        }
        second = lc_attempt(m, reuse, 3000, 1);    /* the 64th further attempt: a lookup */
        hit |= second && netid_slot(&m->id) == s0;
        m->orphan_hold = 0;
        m->t_orphan = m->now;           /* the uncancelled lookup completes now */
        run_loop(m);
        if (!second) {
            lc_attempt(m, reuse, 3000, 1);
            run_loop(m);
        }
        ok = ok && lc_healthy(m, r) && !hit && !m->id.has_orphan && m->lookups_refused == 1;
        break;
    case S_UNRELATED:
        run_loop(m);
        /* the current message number with handles that are not the current socket's (another
           number with the current handle is the reused-handle case of the stale scenarios) */
        post_as(m, M_FDCLOSE, netid_slot(&m->id), m->h + 0x1000);
        post_as(m, M_RESET, netid_slot(&m->id), m->h + 0x1001);
        post_as(m, M_FDCONNECT, netid_slot(&m->id), m->h + 0x1002);
        run_loop(m);
        ok = lc_healthy(m, r);
        break;
    case S_DUP_CONNECT:
        run_loop(m);
        ok = lc_healthy(m, r) && m->connects == 1;
        break;
    case S_DUP_CLOSE:
        run_loop(m);
        /* answers cannot be sent and no FD_WRITE comes: only the EOF bound ends the connection */
        m->room_blocked = 1;
        m->peer_closed = 1;
        t0 = m->now;
        close_check(m);
        m->t_extra = m->now + 3000000L;
        m->extra_type = M_FDCLOSE;      /* repeated 3 s later */
        run_loop(m);
        ok = m->close_why == CL_EOF && m->t_closed - t0 <= EOF_US + TICK_US;
        break;
    case S_GRACEFUL_UNREAD:
    case S_GRACEFUL_LATER:
        run_loop(m);
        m->peer_closed = 1;
        close_check(m);                 /* a stale FD_CLOSE as well */
        lc_reopen(m, reuse, 3000);
        /* the new peer closes as soon as its data are sent (FD_CLOSE with data unread, Windows
           Sockets 1.1), or 1 s after they were all read */
        m->t_close = m->arr[0].t + (sc == S_GRACEFUL_UNREAD ? 0 : 1000000L);
        run_loop(m);
        ok = m->close_why == CL_END && m->dc.consumed == n && m->dc.sig == r->sig && m->foreign == 0;
        break;
    case S_RESET:
        run_loop(m);
        lc_reopen(m, reuse, 3000);
        m->reset_at = 1 + n / 2;
        run_loop(m);
        ok = m->close_why == CL_RESET && m->dc.consumed <= m->rd && m->rd <= n && m->foreign == 0;
        break;
    case S_CONNFAIL:
        run_loop(m);
        ok = m->close_why == CL_CONNFAIL && m->connects == 0;
        break;
    }
    ok = ok && m->qn == 0;
    lc_free(m);
    return ok;
}

/* After the queue drains: the attempt in progress, or a new one if the last was refused, is healthy;
   then a genuine end of that connection (its peer's FIN, or a reset) still ends it by its own cause. */
static int lc_finish(sim *m, const ref *r, int genuine_reset)
{
    run_loop(m);
    if (m->state != ST_OPEN) {
        lc_attempt(m, 1, 2000, 0);
        run_loop(m);
    }
    if (!lc_healthy(m, r))
        return 0;
    if (genuine_reset) {
        post(m, M_RESET);
        run_loop(m);
        return m->close_why == CL_RESET && m->foreign == 0 && m->qn == 0;
    }
    m->peer_closed = 1;
    close_check(m);
    run_loop(m);
    return m->close_why == CL_END && m->dc.consumed == m->n && m->foreign == 0 && m->qn == 0;
}

typedef struct { unsigned long foreign, refused; int finish_ok; } lc_res;

/* Wraparound: after the first connection's FD_CLOSE and reset are queued (delayed stale), `later`
   attempts follow without one message being dispatched in between; each is connected (its FD_CONNECT
   and FD_WRITE queued) or its lookup completed, and leaves one more stale message of its own (FD_CLOSE,
   reset, FD_READ, FD_WRITE, a repeated FD_CONNECT, in turn). Then the queue drains in `dmode` order.
   Not a production sequence: the client starts at most one attempt per handler (D-171). */
static lc_res wrapk(int later, int rule, int reuse, int dmode, int lookups, int genuine_reset,
                    const unsigned char *d, unsigned long n, const ref *r)
{
    static const int kinds[5] = { M_FDCLOSE, M_RESET, M_FDREAD, M_FDWRITE, M_FDCONNECT };
    lc_res x = { 0, 0, 0 };
    sim *m = lc_start(d, n, rule, dmode);
    int i;
    if (!m)
        return x;
    m->rng = 1000 + (unsigned long)later * 7 + (unsigned long)dmode;
    m->task_reuse = reuse;
    run_loop(m);
    CHECK(lc_healthy(m, r), "wraparound: the first connection is healthy");
    post(m, M_FDCLOSE);
    post(m, M_RESET);
    for (i = 1; i <= later; i++) {
        int lk = lookups && i % 3 == 0;
        if (!lc_attempt(m, reuse, 3000, lk))
            continue;
        if (lk) {
            m->now = m->t_lookup;
            deliver_due(m);             /* its result queued */
        } else {
            m->now = m->t_connect;
            deliver_due(m);             /* FD_CONNECT, FD_WRITE queued */
            post(m, kinds[i % 5]);
        }
    }
    x.finish_ok = lc_finish(m, r, genuine_reset);
    x.foreign = m->foreign;
    x.refused = m->refused;
    lc_free(m);
    return x;
}

/* Churn: `attempts` attempts, each left after 0 to 8 dispatched messages in `dmode` order (and now and
   then a stall of 40 to 100 attempts with nothing dispatched, so that messages outlast whole rotations), with its
   peer's close, reset, FD_READ, FD_WRITE or nothing queued behind it; handles reused always (odd seeds,
   as the Windows 98 stack does) or with probability 3/4, one attempt in four through a lookup
   (task handle reused likewise). The slots wrap many times.
   No peer closes a connection it serves, so every close but the local ones comes from another
   attempt's message. */
static lc_res churn(int rule, int dmode, unsigned long seed, int attempts, const unsigned char *d, unsigned long n,
                    const ref *r)
{
    lc_res x = { 0, 0, 0 };
    sim *m = lc_start(d, n, rule, dmode);
    unsigned long wrong_close = 0;
    int i, burst = 0, reuse;
    if (!m)
        return x;
    m->rng = seed * 2654435761UL + 11UL;
    for (i = 0; i < attempts; i++) {
        unsigned k = rnd(m, 6);
        if (burst > 0) {
            burst--;                    /* a stall: attempts follow with nothing dispatched */
        } else {
            m->dispatch_limit = m->dispatched + (long)rnd(m, 9);
            run_loop(m);
            m->dispatch_limit = 0;
            if (rnd(m, 30) == 0)
                burst = 40 + (int)rnd(m, 61);
        }
        if (m->close_why != CL_OPEN && m->close_why != CL_LOCAL && m->close_why != CL_REFUSED)
            wrong_close++;
        if (m->state != ST_IDLE && m->sock_connected) {
            if (k == 0) {
                m->peer_closed = 1;
                close_check(m);
            } else if (k == 1) {
                post(m, M_RESET);
            } else if (k == 2) {
                post(m, M_FDREAD);
            } else if (k == 3) {
                post(m, M_FDWRITE);
            }
        }
        if (rnd(m, 5) == 0)
            post(m, M_INPUT);
        /* odd seeds: the same handle every time, as the Windows 98 stack does; even seeds: a new one in four */
        reuse = (seed & 1) || rnd(m, 4) != 0;
        m->task_reuse = reuse;
        if (lc_attempt(m, reuse, 100 + (long)rnd(m, 5000), rnd(m, 4) == 0) && burst > 0) {
            /* in a stall the attempt still gets its connection (or lookup result) queued */
            if (m->t_lookup != NOTIME) {
                m->now = m->t_lookup;
                deliver_due(m);
            } else {
                m->now = m->t_connect;
                deliver_due(m);
            }
        }
    }
    x.finish_ok = lc_finish(m, r, (int)(seed & 1));
    x.foreign = m->foreign + wrong_close;
    x.refused = m->refused;
    lc_free(m);
    return x;
}

static void lifecycle(const unsigned char *d, unsigned long n, const ref *r, unsigned long seeds, int extended)
{
    static const int ks[] = { 63, 64, 65, 128, 200 };
    int sc, rule, reuse, i, dm, fails[R_N];
    memset(fails, 0, sizeof(fails));
    for (rule = 0; rule < R_N; rule++) {
        char line[200];
        int k = 0;
        for (dm = D_FIFO; dm <= D_BYNUM; dm++)
            for (sc = 0; sc < S_N; sc++)
                for (reuse = 1; reuse >= 0; reuse--) {
                    int ok = scenario(sc, rule, reuse, dm, d, n, r);
                    if (rule == R_PROD) {
                        sprintf(line, "lifecycle (production, %s handle, %s): %s", reuse ? "reused" : "new",
                                dmode_name[dm], scen_name[sc]);
                        CHECK(ok, line);
                    }
                    if (!ok) {
                        fails[rule]++;
                        if (rule != R_PROD && k < 3 && extended) {
                            printf("    %s fails: %s (%s handle, %s)\n", rule_name[rule], scen_name[sc],
                                   reuse ? "reused" : "new", dmode_name[dm]);
                            k++;
                        }
                    }
                }
        printf("  lifecycle scenarios, %-48s failures %2d of %d\n", rule_name[rule], fails[rule], 4 * S_N);
    }
    CHECK(fails[R_PROD] == 0, "lifecycle: the production rule passes every scenario");
    for (rule = 1; rule < R_N; rule++)
        if (rule != R_ROTATE)           /* it fails only past 64 attempts: the wraparound and churn controls */
            CHECK(fails[rule] > 0, "lifecycle control: a wrong rule is detected");
    /* the defect of the rule before D-171 needs a reused handle */
    for (sc = 0, i = 0; sc < S_N; sc++)
        i += !scenario(sc, R_LEGACY, 0, D_FIFO, d, n, r);
    CHECK(i == 0, "lifecycle control: the rule before D-171 fails only when a handle is reused");
    if (!extended)
        return;
    /* wraparound: 63, 64, 65 and several full rotations without dispatching in between */
    for (i = 0; i < (int)(sizeof(ks) / sizeof(ks[0])); i++) {
        int rl;
        for (rl = 0; rl < 3; rl++) {
            int rules[3] = { R_PROD, R_ROTATE, R_LEGACY };
            unsigned long fo = 0, re = 0;
            int bad = 0, gr;
            for (dm = D_FIFO; dm <= D_BYNUM; dm++)
                for (reuse = 1; reuse >= 0; reuse--)
                    for (gr = 0; gr <= 1; gr++) {
                        lc_res x = wrapk(ks[i], rules[rl], reuse, dm, 1, gr, d, n, r);
                        fo += x.foreign;
                        re += x.refused;
                        bad += !x.finish_ok;
                        if (rules[rl] == R_PROD) {
                            char line[200];
                            sprintf(line, "wraparound %d (production, %s handle, %s, genuine %s afterwards)", ks[i],
                                    reuse ? "reused" : "new", dmode_name[dm], gr ? "reset" : "close");
                            CHECK(x.foreign == 0 && x.finish_ok, line);
                            /* the first connection and 63 more hold every slot; the rest are refused */
                            CHECK(x.refused == (unsigned long)(ks[i] > 63 ? ks[i] - 63 : 0),
                                  "wraparound: refused exactly when no slot is free");
                        }
                    }
            printf("  wraparound %3d, %-48s messages of another attempt acted on %4lu, attempts refused %4lu, "
                   "unhealthy ends %d of 8\n", ks[i], rule_name[rules[rl]], fo, re, bad);
            if (rules[rl] == R_ROTATE)
                CHECK(ks[i] < 64 ? fo == 0 : fo > 0,
                      "wraparound control: 64 slots in turn without a barrier collide from 64 attempts on");
        }
    }
    /* churn: many rotations with messages left behind, in each retrieval order */
    for (rule = 0; rule < R_N; rule++) {
        if (rule != R_PROD && rule != R_ROTATE && rule != R_LEGACY && rule != R_NOGEN)
            continue;
        for (dm = D_FIFO; dm < D_N; dm++) {
            unsigned long fo = 0, re = 0, seed;
            int bad = 0;
            for (seed = 1; seed <= seeds; seed++) {
                lc_res x = churn(rule, dm, seed, 300, d, n, r);
                fo += x.foreign;
                re += x.refused;
                bad += !x.finish_ok;
            }
            printf("  churn 300 x %lu, %-40s %-25s messages of another attempt acted on %5lu, refused %5lu, "
                   "unhealthy ends %d\n", seeds, rule_name[rule], dmode_name[dm], fo, re, bad);
            if (rule == R_PROD && dm != D_ANY)
                CHECK(fo == 0 && bad == 0, "churn: the production rule keeps every attempt to its own messages");
            if (rule == R_PROD && dm == D_ANY)
                CHECK(fo > 0, "churn control: markers overtaking their slot's messages (not Windows' order) are detected");
            if (rule != R_PROD)
                CHECK(fo > 0, "churn control: a rule without the barrier, or by handle alone, is detected");
        }
    }
}

static void report(const char *what, const tally *t)
{
    printf("  %-34s runs %5lu stalls %4lu wrong %lu premature %lu | recv %7lu empty %6lu FD_READ %6lu "
           "(first read empty %5lu) timer %5lu FD_WRITE %4lu | ends limit %lu empty %lu short %lu end %lu\n",
           what, t->runs, t->stalls, t->wrong, t->premature, t->recvs, t->empty, t->fdread, t->stale_reads,
           t->timer, t->fdwrite, t->why[RX_LIMIT], t->why[RX_EMPTY], t->why[RX_SHORT], t->why[RX_END]);
    printf("  %-34s queue: high-water %5lu, posted %8lu, FD_READ arrivals while disabled %8lu, lost on purpose %lu"
           " | input retrieved %5lu, wait mean %.0f us, max %lu us\n", "", t->qhigh, t->posted, t->suppressed,
           t->injected, t->in_n, t->in_n ? t->in_sum / (double)t->in_n : 0.0, t->in_max);
}

static unsigned char *slurp(const char *path, unsigned long *n)
{
    FILE *f = fopen(path, "rb");
    unsigned char *b;
    long k;
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    k = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = (unsigned char *)malloc((size_t)(k > 0 ? k : 1));
    if (b && k > 0 && fread(b, 1, (size_t)k, f) != (size_t)k) {
        free(b);
        b = 0;
    }
    fclose(f);
    *n = (unsigned long)(k > 0 ? k : 0);
    return b;
}

/* netid.c's edge cases on their own: marker posting failures, slot exhaustion, marker values,
   cancellation results and the uncancelled lookup (D-171) */
static void netid_units(void)
{
    netid c;
    unsigned post, loud, s0, i, k, waiting;
    int hit, rc_ok;
    static const int silent_err[] = { 10037, 10022 };           /* WSAEALREADY, WSAEINVAL */
    static const int loud_err[] = { 10050, 10036, 10093, 0 };    /* WSAENETDOWN, WSAEINPROGRESS, WSANOTINITIALISED */
    CHECK(netid_lookup_silent(0, 0), "netid: a cancelled lookup posts nothing more");
    for (i = 0; i < 2; i++)
        CHECK(netid_lookup_silent(-1, silent_err[i]), "netid: WSAEALREADY and WSAEINVAL: nothing in progress");
    for (i = 0; i < 4; i++)
        CHECK(!netid_lookup_silent(-1, loud_err[i]), "netid: any other cancellation failure: it may still complete");
    CHECK(NETID_SOCKET_MARKER == 0xFFFFFFFFUL && NETID_LOOKUP_MARKER == 0UL,
          "netid: markers are INVALID_SOCKET and the never-valid task handle 0");

    /* partial and total marker loss: the slot never comes back */
    for (k = 0; k <= 1; k++) {
        netid_init(&c);
        netid_begin(&c);
        s0 = netid_slot(&c);
        netid_set_lookup(&c, 7);
        netid_set_lookup(&c, 0);        /* its result handled; then its socket */
        netid_set_socket(&c, 0x28, 1);
        netid_drop_socket(&c, 1);
        post = netid_retire(&c, &loud);
        CHECK(post == (NETID_MARK_SOCKET | NETID_MARK_LOOKUP) && loud == 0, "netid: one marker per number registered");
        if (k)
            netid_marker(&c, s0);       /* one of the two posted, one lost */
        for (i = 0, hit = 0; i < 300; i++) {
            netid_begin(&c);
            hit |= netid_slot(&c) == s0;
            netid_set_socket(&c, 0x28, 1);
            netid_drop_socket(&c, 1);
            post = netid_retire(&c, &loud);
            if (post & NETID_MARK_SOCKET)
                netid_marker(&c, netid_slot(&c));
        }
        CHECK(!hit && c.refused == 0, k ? "netid: a slot with one of its two markers lost is never reused"
                                         : "netid: a slot with every marker lost is never reused");
    }

    /* a socket whose notification could not be cancelled: no marker, the slot never comes back */
    netid_init(&c);
    netid_begin(&c);
    s0 = netid_slot(&c);
    netid_set_socket(&c, 0x28, 1);
    netid_drop_socket(&c, 0);
    post = netid_retire(&c, &loud);
    CHECK(post == 0 && loud == NETID_MARK_SOCKET, "netid: no marker for a socket that may still post");
    for (i = 0, hit = 0; i < 300; i++) {
        netid_begin(&c);
        hit |= netid_slot(&c) == s0;
        netid_set_socket(&c, 0x28, 1);
        netid_drop_socket(&c, 1);
        post = netid_retire(&c, &loud);
        netid_marker(&c, netid_slot(&c));
    }
    CHECK(!hit, "netid: a socket not known silent keeps its slot out of use");

    /* exhaustion: refused, nothing changed; one marker back frees exactly that slot */
    netid_init(&c);
    for (i = 0; i < NETID_SLOTS; i++) {
        CHECK(netid_begin(&c), "netid: 64 attempts take 64 slots");
        netid_set_socket(&c, 0x28, 1);
        netid_drop_socket(&c, 1);
        netid_retire(&c, &loud);
    }
    CHECK(!netid_begin(&c) && c.refused == 1 && !c.active, "netid: with every slot waiting, the attempt is refused");
    for (i = 0, waiting = 0; i < NETID_SLOTS; i++)
        waiting += c.state[i] == 1;
    CHECK(waiting == NETID_SLOTS, "netid: a refusal changes no slot");
    netid_marker(&c, 17);
    CHECK(netid_begin(&c) && netid_slot(&c) == 17, "netid: the slot whose marker came back is the one reused");
    netid_marker(&c, 17);               /* a marker on the active slot is not ours: ignored */
    netid_marker(&c, 40);
    netid_marker(&c, 40);               /* the free slot does not wrap below free */
    CHECK(c.state[17] == NETID_ACTIVE && c.state[40] == NETID_FREE, "netid: markers count only on waiting slots");

    /* the uncancelled lookup */
    netid_init(&c);
    netid_begin(&c);
    s0 = netid_slot(&c);
    netid_set_lookup(&c, 5);
    rc_ok = netid_lookup_silent(-1, 10050);
    netid_cancel_lookup(&c, rc_ok);
    netid_drop_socket(&c, 1);
    post = netid_retire(&c, &loud);
    CHECK(post == 0 && loud == NETID_MARK_LOOKUP && c.has_orphan && !netid_lookup_allowed(&c),
          "netid: an uncancelled lookup gets no marker and blocks new lookups");
    CHECK(!netid_orphan_msg(&c, s0 + 1, 5) && !netid_orphan_msg(&c, s0, 6) && c.has_orphan,
          "netid: only the orphan's own number and task handle complete it");
    for (i = 0, hit = 0; i < 200; i++) {
        netid_begin(&c);
        hit |= netid_slot(&c) == s0;
        netid_set_socket(&c, 0x28, 1);
        netid_drop_socket(&c, 1);
        netid_retire(&c, &loud);
        netid_marker(&c, netid_slot(&c));
    }
    CHECK(!hit, "netid: the orphan's slot is not reused before its completion");
    CHECK(netid_orphan_msg(&c, s0, 5) && c.state[s0] == NETID_FREE && netid_lookup_allowed(&c),
          "netid: its completion retires its number and allows lookups again");
    netid_init(&c);
    netid_begin(&c);
    netid_set_lookup(&c, 5);
    netid_cancel_lookup(&c, netid_lookup_silent(-1, 10037));
    post = netid_retire(&c, &loud);
    CHECK(post == NETID_MARK_LOOKUP && loud == 0 && !c.has_orphan, "netid: WSAEALREADY: the marker follows its result");
}

int main(int argc, char **argv)
{
    int i, mode, tail, shape;
    unsigned long seed, seeds = argc > 2 && getenv("RX_SEEDS") ? (unsigned long)atol(getenv("RX_SEEDS")) : 40;
    tally neg_edge[2], neg_drop[2];
    if (argc < 3) {
        fprintf(stderr, "usage: test_rxloop DIR NAME...\n");
        return 2;
    }
    memset(neg_edge, 0, sizeof(neg_edge));
    memset(neg_drop, 0, sizeof(neg_drop));
    netid_units();
    for (i = 2; i < argc; i++) {
        char path[1024];
        unsigned long n;
        unsigned char *d;
        ref r;
        sprintf(path, "%s/%s", argv[1], argv[i]);
        d = slurp(path, &n);
        CHECK(d != 0 && n > 0, "read the stream");
        if (!d)
            continue;
        reference(d, n, &r);
        printf("%s: %lu bytes, %lu frames and events, %lu image and download bytes\n", argv[i], n, r.nsig,
               r.chunk_bytes);
        for (mode = RX_CONFIRM; mode <= RX_SHORT_STOP; mode++) {
            tally t;
            memset(&t, 0, sizeof(t));
            for (tail = 0; tail <= 3; tail++)
                for (shape = 0; shape <= 3; shape++)
                    for (seed = 1; seed <= (shape ? 3 : seeds); seed++)
                        one(d, n, &r, seed + 1000UL * (unsigned long)shape, mode, tail, shape, 0, 0, &t, 1);
            report(mode ? "short: documented socket" : "confirm: documented socket", &t);
            if (n < 10000UL) {
                /* overload: one-byte segments faster than the client's recv cycle (not a physical regime of
                   this server); every recv finds new data and re-enables, so FD_READ messages pile up as
                   documented. Larger streams would need more than a Windows queue holds. */
                tally o;
                memset(&o, 0, sizeof(o));
                for (tail = 0; tail <= 3; tail++)
                    for (seed = 1; seed <= 3; seed++)
                        one(d, n, &r, seed + 4000UL, mode, tail, 4, 0, 0, &o, 1);
                report(mode ? "short: overload, 1 B per 0-200 us" : "confirm: overload, 1 B per 0-200 us", &o);
            }
            if (mode == RX_CONFIRM)
                lifecycle(d, n, &r, seeds, n < 10000UL);
            /* negative controls */
            for (seed = 1; seed <= seeds; seed++) {
                one(d, n, &r, seed, mode, 0, 0, 1, 0, &neg_edge[mode], 0);
                one(d, n, &r, seed, mode, 0, 0, 0, (long)(1 + seed % 6), &neg_drop[mode], 0);
            }
        }
        free(d);
    }
    printf("negative controls (all data arrived, then silence):\n");
    report("confirm: re-enable only on failure", &neg_edge[0]);
    report("short: re-enable only on failure", &neg_edge[1]);
    report("confirm: one FD_READ lost", &neg_drop[0]);
    report("short: one FD_READ lost", &neg_drop[1]);
    CHECK(neg_edge[0].stalls == 0 && neg_edge[0].wrong == 0,
          "control: the accepted loop does not need re-enabling by a successful recv");
    CHECK(neg_edge[1].stalls > 0, "control: the short rule stalls without re-enabling by a successful recv (detected)");
    CHECK(neg_drop[0].stalls > 0 && neg_drop[1].stalls > 0, "control: a lost notification is detected as a stall");
    CHECK(neg_edge[1].wrong == 0 && neg_drop[0].wrong == 0 && neg_drop[1].wrong == 0,
          "control: a stall never corrupts what was read");
    printf("rxloop: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
