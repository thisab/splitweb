#include <stdlib.h>
#include <string.h>
#include "testalloc.h"

/* Each block carries its size in a header, so a free with the wrong size is
 * detected. The header is a double-sized union for alignment. A guard of GUARD
 * bytes follows each block and is checked at its free, so a write past the end
 * is counted as an error (D4: this also covers the MMX routines, which run only
 * in the OpenWatcom builds, where no sanitizer is available). */
#define GUARD 32
#define GUARD_BYTE 0x5A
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
    h = (hdr *)malloc(sizeof(hdr) + n + GUARD);
    if (!h)
        return 0;
    memset((unsigned char *)(h + 1) + n, GUARD_BYTE, GUARD);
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
    else {
        const unsigned char *g = (const unsigned char *)p + n;
        unsigned i;
        for (i = 0; i < GUARD; i++)
            if (g[i] != GUARD_BYTE) {
                t->errors++;
                break;
            }
    }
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
