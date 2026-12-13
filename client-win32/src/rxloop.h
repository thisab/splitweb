/* Splitweb Win32 client: one slice of network input (D-086, D7 E1).
 *
 * Portable (no windows.h): the loop that reads the socket into the input
 * buffer and decodes it, bounded by a byte limit, so the host tests drive the
 * code that runs on Windows. doc.c supplies the operations: the socket read,
 * the protocol decode of the buffer, and the conditions that make input wait.
 * The slice ends on the first of these:
 *   RX_LIMIT        the slice read its byte limit (the caller continues it)
 *   RX_EMPTY        a read found nothing ("would block"): FD_READ comes with more
 *   RX_SHORT        variant "short" only: a read returned less than the buffer,
 *                   the buffer is decoded and the peer has not closed; FD_READ,
 *                   re-enabled by that read, comes with more (Windows Sockets 1.1,
 *                   WSAAsyncSelect: level-triggered)
 *   RX_END          a read reported the end of the stream or an error
 *   RX_STOPPED      input stopped (no session, connection closed, fatal stream)
 *   RX_WAIT_ROOM    no room for answers or reports wait (FD_WRITE resumes)
 *   RX_WAIT_DECODE  the decoder asked to wait (reports first; a paint open) */
#ifndef RXLOOP_H
#define RXLOOP_H

typedef struct {
    void *u;
    int (*alive)(void *u);      /* input continues: session feeding, connection open */
    int (*room)(void *u);       /* output room for answers, queued reports sent */
    int (*buffered)(void *u);   /* undecoded bytes in the input buffer */
    long (*read)(void *u);      /* refills the buffer: bytes, 0 would block, < 0 end or error */
    int (*decode)(void *u);     /* 1 buffer used up or input continues, 0 stopped, 2 wait */
    int (*eof)(void *u);        /* the peer's close (FD_CLOSE) was seen */
} rx_ops;

enum { RX_LIMIT = 1, RX_EMPTY, RX_SHORT, RX_END, RX_STOPPED, RX_WAIT_ROOM, RX_WAIT_DECODE, RX_NWHY };

#define RX_CONFIRM 0            /* read until a read finds nothing (production rule, D-165) */
#define RX_SHORT_STOP 1         /* also end after a short read once its bytes are decoded:
                                   the E1 experiment, test scripts only (not adopted, D-165) */

typedef struct {
    unsigned long bytes;        /* bytes read in this slice */
    unsigned reads, empty;      /* read calls; of them "would block" */
    int first;                  /* the first read's result class: -1 none, 0 empty, 1 data, 2 end */
} rx_stats;

/* One slice: cap is the input buffer's size (a read below it is short),
 * limit the slice's byte limit. Returns the RX_ reason. */
int rx_slice(const rx_ops *o, long cap, unsigned long limit, int mode, rx_stats *st);

#endif
