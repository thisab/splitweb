/* Splitweb Win32 client: the paint's image pre-pass and the report queue
 * (C2f, IMAGES.md 5, D-134, D-135 F5).
 *
 * Portable (no windows.h): the host tests build it as it is.
 * - pp_begin opens a paint of the image store, wants every DRAW_IMAGE and
 *   DRAW_MASK record that the area can show (in paint order), and prepares
 *   them (pins; decodes what fits). The bands then draw with sw_paint_get,
 *   which never decodes.
 * - pp_end closes the paint on every path and moves its reports into the
 *   client queue at once, before another paint or feed could discard them.
 * - pp_flush sends the queue from the message loop while the output has
 *   room and the session's connection is open (pp_report_room); input
 *   waits while the queue holds any report. */
#ifndef PREPASS_H
#define PREPASS_H

#include "splitweb.h"

typedef struct pp_report {
    sw_u16 code;
    sw_u32 subject;
} pp_report;

/* A ring of cap reports; the memory is the caller's. */
typedef struct pp_queue {
    pp_report *q;
    unsigned cap, head, n;
    unsigned long queued, sent, full;
} pp_queue;

/* The queue's capacity: two reports per image (D-136 a). One paint queues
   at most one report per image (each listed image is decoded once and ends
   in one outcome), but paints are not held back while reports wait, so a
   later paint of the same document revision may queue the second:
   DECODE_NO_MEMORY, then DECODE_FAILED on a retry. DECODE_NO_MEMORY is
   queued at most once per image per revision and DECODE_FAILED once ever
   (the image stays FAILED). No input is fed while the queue holds any
   report, so no new revision or image appears until it is empty; a strict
   session holds at most max_images images. */
#define PP_QUEUE_BOUND(max_images) (2U * (unsigned)(max_images))

void pp_queue_init(pp_queue *q, pp_report *mem, unsigned cap);

/* Moves the paint's reports (sw_paint_report) into the queue. A report that
   does not fit (never, with the bound) is counted in q->full and passed to
   lost(), which logs it; returns the number queued. */
unsigned pp_drain(pp_queue *q, sw_session *s, void (*lost)(void *u, const sw_response *r), void *u);

/* Sends queued reports in order while room(u) is non-zero; returns 1 when
   the queue is empty, 0 while reports wait for room. A report counts as
   sent when it is passed to send(u). */
int pp_flush(pp_queue *q, int (*room)(void *u), void (*send)(void *u, sw_u16 code, sw_u32 subject),
             void *u);

/* Whether one report may be sent now. net: a connection is in use (a local
   fixture only logs its answers: always room). open: the connection of the
   current session is open (handshake or ready); while it is not (no
   connection, name lookup, TCP connection), reports wait and are released
   with their session. out_free: free bytes of the output buffer; need:
   what must stay free (the reserve for answers plus one report). */
int pp_report_room(int net, int open, unsigned long out_free, unsigned long need);

/* The paint. ox, oy0: the horizontal offset (-sx) and the vertical scroll sy
   of the view. list/n: the records that can reach the area in paint order
   (the visible list), or n < 0 to walk the document. want, optional, sees
   each sw_paint_want call (tests). Returns 1 when a paint was opened. */
typedef struct pp_paint {
    int open;
    unsigned wanted;          /* want calls of the open paint */
} pp_paint;

int pp_begin(pp_paint *p, sw_session *s, const sw_drect *area, sw_i32 ox, sw_i32 sy,
             const sw_rec *const *list, int n, void (*want)(void *u, sw_u32 id), void *u);
void pp_end(pp_paint *p, sw_session *s, pp_queue *q, void (*lost)(void *u, const sw_response *r),
            void *u);

/* Whether a DRAW_IMAGE or DRAW_MASK record shows in area (device rect,
   viewport coordinates) at offsets ox, oy; *id its image. */
int pp_record_shows(const sw_rec *rec, const sw_drect *area, sw_i32 ox, sw_i32 oy, sw_u32 *id);

#endif
