/* A test allocator: counts allocations and live bytes, enforces a byte
 * budget, and can fail the k-th allocation. */
#ifndef SW_TESTALLOC_H
#define SW_TESTALLOC_H

#include "splitweb.h"

typedef struct sw_testalloc {
    unsigned long count;      /* successful allocations */
    unsigned long attempts;   /* calls to alloc */
    unsigned long frees;
    unsigned long live;       /* bytes currently allocated */
    unsigned long peak;       /* highest live */
    unsigned long budget;     /* 0 = unlimited */
    unsigned long fail_at;    /* fail the attempt with this number (1-based), 0 = never */
    unsigned long errors;     /* frees with a wrong size or pointer */
} sw_testalloc;

void sw_testalloc_init(sw_testalloc *t, sw_allocator *a);

#endif
