/* Splitweb Win32 client: which connection an asynchronous Winsock message
 * belongs to (D8.2, D-171).
 *
 * Portable (no windows.h), so the host model (tests/test_rxloop.c) drives the
 * code that runs on Windows. Windows Sockets 1.1 (20 January 1993):
 * - messages already queued when notification is cancelled
 *   (WSAAsyncSelect with no events) or the socket is closed are still
 *   delivered: "the application must therefore be prepared to receive network
 *   event messages even after cancellation" (4.3.7);
 * - a socket handle is an opaque value (2.6.1) that closesocket releases;
 *   nothing prevents the next socket from receiving the same value, so a
 *   handle alone does not identify a connection;
 * - the application chooses the message (wMsg) per socket, one per socket
 *   (4.3.7); a cancelled name lookup's message may also still be queued
 *   (WSACancelAsyncRequest, WSAEALREADY).
 * Each connection attempt therefore takes the next generation. Its socket
 * and lookup messages carry a message number derived from the generation
 * (NETID_SLOTS numbers per kind, used in turn), and a message belongs to the
 * current connection only if both its number and its handle match. A message
 * of an earlier attempt is ignored even when its socket's handle has been
 * given to the current one. Messages are dispatched in the order they were
 * posted (one unfiltered GetMessage loop), so a stale message would have to
 * outlast NETID_SLOTS - 1 further attempts in the queue to be mistaken. */
#ifndef NETID_H
#define NETID_H

#define NETID_SLOTS 64U

/* the Windows Sockets 1.1 event bits (winsock.h; net.c checks that they agree) */
#define NETID_FD_READ    0x01U
#define NETID_FD_WRITE   0x02U
#define NETID_FD_CONNECT 0x10U
#define NETID_FD_CLOSE   0x20U

typedef struct {
    unsigned gen;               /* connection attempts begun (wraps) */
    unsigned long sock;         /* the current attempt's socket, if has_sock */
    int has_sock;
    unsigned long lookup;       /* its name lookup in progress, 0 for none */
} netid;

void netid_init(netid *c);
void netid_begin(netid *c);     /* a new attempt: next generation, no socket, no lookup */
unsigned netid_slot(const netid *c);
void netid_set_socket(netid *c, unsigned long h);
void netid_drop_socket(netid *c);
void netid_set_lookup(netid *c, unsigned long task);
int netid_socket_msg(const netid *c, unsigned slot, unsigned long h);    /* 1: the current socket's */
int netid_lookup_msg(const netid *c, unsigned slot, unsigned long task); /* 1: the current lookup's */

/* What a message of the current socket asks of the connection layer. */
enum { NE_IGNORE, NE_CONNECTED, NE_CONNECT_FAILED, NE_READ, NE_WRITE, NE_PEER_CLOSED, NE_FAILED };

/* event, err: WSAGETSELECTEVENT, WSAGETSELECTERROR; connecting: no
 * FD_CONNECT handled yet for this attempt (FD_CONNECT is posted once: a
 * repeated one is ignored rather than starting the session again). */
int netid_action(unsigned event, int err, int connecting);

#endif
