#include <stdlib.h>
#include <string.h>
#include "testalloc.h"

/* Each block carries its size in a header, so a free with the wrong size is
 * detected. The header is a double-sized union for alignment. */
typedef union hdr {
    unsigned long size;
    void *align_p;
    long align_l;
} hdr;

static void *ta_alloc(void *user, sw_size n)
{
    sw_testalloc *t = (sw_testalloc *)user;
    hdr *h;
    t->attempts++;
    if (t->fail_at && t->attempts == t->fail_at)
        return 0;
    if (t->budget && (unsigned long)n > t->budget - t->live)
        return 0;
    h = (hdr *)malloc(sizeof(hdr) + n);
    if (!h)
        return 0;
    h->size = (unsigned long)n;
    t->count++;
    t->live += (unsigned long)n;
    if (t->live > t->peak)
        t->peak = t->live;
    memset(h + 1, 0xA5, n);   /* never rely on zeroed memory */
    return h + 1;
}

static void ta_free(void *user, void *p, sw_size n)
{
    sw_testalloc *t = (sw_testalloc *)user;
    hdr *h;
    if (!p) {
        t->errors++;
        return;
    }
    h = (hdr *)p - 1;
    if (h->size != (unsigned long)n || n > t->live)
        t->errors++;
    t->live -= (unsigned long)n;
    t->frees++;
    free(h);
}

void sw_testalloc_init(sw_testalloc *t, sw_allocator *a)
{
    memset(t, 0, sizeof(*t));
    a->alloc = ta_alloc;
    a->free = ta_free;
    a->user = t;
}
