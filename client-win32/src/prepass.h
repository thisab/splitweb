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
 *   room; input waits while the queue holds any report. */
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

/* The bound for one paint: at most two reports per image (DECODE_FAILED,
   DECODE_NO_MEMORY), and none is added while the queue holds any, because
   input (the only source of a new revision) waits. */
#define PP_QUEUE_BOUND(max_images) (2U * (unsigned)(max_images))

void pp_queue_init(pp_queue *q, pp_report *mem, unsigned cap);

/* Moves the paint's reports (sw_paint_report) into the queue. A report that
   does not fit (never, with the bound) is counted in q->full and passed to
   lost(), which logs it; returns the number queued. */
unsigned pp_drain(pp_queue *q, sw_session *s, void (*lost)(void *u, const sw_response *r), void *u);

/* Sends queued reports in order while room(u) is non-zero; returns 1 when
   the queue is empty, 0 while reports wait for room. */
int pp_flush(pp_queue *q, int (*room)(void *u), void (*send)(void *u, sw_u16 code, sw_u32 subject),
             void *u);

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
