/* Splitweb Win32 client: which connection an asynchronous Winsock message
 * belongs to (D8.2, D-171).
 *
 * Portable (no windows.h), so the host model (tests/test_rxloop.c) drives the
 * code that runs on Windows. Windows Sockets 1.1 (20 January 1993):
 * - messages already queued when notification is cancelled
 *   (WSAAsyncSelect with no events) or the socket is closed are still
 *   delivered, while posting itself stops at once (4.3.7);
 * - a socket handle is an opaque value (2.6.1) that closesocket releases;
 *   nothing prevents the next socket from receiving the same value (the
 *   Windows 98 stack gives it at once), so a handle alone does not identify a
 *   connection;
 * - the application chooses the message (wMsg) per socket, one per socket
 *   (4.3.7); a cancelled name lookup's message may also still be queued
 *   (WSACancelAsyncRequest, WSAEALREADY);
 * - INVALID_SOCKET is never a socket (2.6.1), and 0 is never an
 *   asynchronous task handle (WSACancelAsyncRequest).
 *
 * Each connection attempt holds one of NETID_SLOTS slots; its socket and
 * lookup messages carry the slot's message numbers, and a message counts only
 * if its slot is the current attempt's and its handle the current socket's or
 * lookup's. When an attempt ends, notification is cancelled first and then a
 * retirement marker is posted on each message number the attempt registered,
 * with a wParam Winsock never sends (INVALID_SOCKET, 0). The slot is free
 * again only once every marker has come back. A window's posted messages are
 * appended to the end of its thread's queue, so every message of that number
 * posted before the marker is retrieved before it, whatever order other
 * numbers are retrieved in; and nothing is posted for the old registration
 * after the cancellation. When a slot is reused, no message of its earlier
 * attempt can therefore remain queued. With every slot still waiting for a
 * marker, a new attempt is refused: a slot is never reused early. */
#ifndef NETID_H
#define NETID_H

#define NETID_SLOTS 64U

/* the Windows Sockets 1.1 event bits (winsock.h; net.c checks that they agree) */
#define NETID_FD_READ    0x01U
#define NETID_FD_WRITE   0x02U
#define NETID_FD_CONNECT 0x10U
#define NETID_FD_CLOSE   0x20U

/* retirement markers: wParam values Winsock never sends */
#define NETID_SOCKET_MARKER 0xFFFFFFFFUL   /* INVALID_SOCKET */
#define NETID_LOOKUP_MARKER 0UL            /* not a task handle */
#define NETID_MARK_SOCKET 1U
#define NETID_MARK_LOOKUP 2U

#define NETID_FREE   0U
#define NETID_ACTIVE 0xFFU

typedef struct {
    unsigned long attempts;     /* attempts begun (log only) */
    unsigned slot;              /* the current attempt's slot, if active */
    int active;
    unsigned long sock;         /* its socket, if has_sock */
    int has_sock;
    unsigned long lookup;       /* its name lookup in progress, 0 for none */
    unsigned marks;             /* message numbers it registered: NETID_MARK_* */
    unsigned char state[NETID_SLOTS];  /* NETID_FREE, NETID_ACTIVE, or markers still queued */
    unsigned long refused;      /* attempts refused: no slot free */
} netid;

void netid_init(netid *c);
/* A new attempt: the next free slot after the last one. 0 if none is free (refused). */
int netid_begin(netid *c);
unsigned netid_slot(const netid *c);
/* its socket, registered with WSAAsyncSelect if registered */
void netid_set_socket(netid *c, unsigned long h, int registered);
void netid_drop_socket(netid *c);
void netid_set_lookup(netid *c, unsigned long task);   /* nonzero: registered */
/* The attempt ends, after its notification was cancelled: the markers to post
 * on its slot's message numbers (NETID_MARK_*; none frees the slot at once).
 * A marker that cannot be posted leaves the slot waiting for ever. */
unsigned netid_retire(netid *c);
/* a marker came back */
void netid_marker(netid *c, unsigned slot);
int netid_socket_msg(const netid *c, unsigned slot, unsigned long h);    /* 1: the current socket's */
int netid_lookup_msg(const netid *c, unsigned slot, unsigned long task); /* 1: the current lookup's */

/* What a message of the current socket asks of the connection layer. */
enum { NE_IGNORE, NE_CONNECTED, NE_CONNECT_FAILED, NE_READ, NE_WRITE, NE_PEER_CLOSED, NE_FAILED };

/* event, err: WSAGETSELECTEVENT, WSAGETSELECTERROR; connecting: no
 * FD_CONNECT handled yet for this attempt (FD_CONNECT is posted once: a
 * repeated one is ignored rather than starting the session again). */
int netid_action(unsigned event, int err, int connecting);

#endif
