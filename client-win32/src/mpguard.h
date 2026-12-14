/* Splitweb Win32 client: decision logic of the test-mode memory-pressure helper's job-wide paging limits
 * (D8.4 R7; used only by the `mempress grow N job` test command in test.c, which exists only in the -t script
 * interpreter). Portable C89 (no windows.h), so that it can be checked on the host.
 *
 * These are trip-wires on sampled counters, not bounds: the counters are read when the helper samples them (at the
 * start of a command and after each allocated chunk). Paging by the operating system between two samples is not
 * seen until the next one, and can exceed the limits. */
#ifndef MPGUARD_H
#define MPGUARD_H

#include "memctrl.h"

#define MPG_NONE      0
#define MPG_SWAP      1     /* swap use grew by more than MC_SWAP_GROWTH_THRESH since the baseline */
#define MPG_PAGEOUTS  2     /* more than MC_PAGEOUT_GROWTH_THRESH page-outs since the baseline */

/* The limit exceeded by `now` against `base` (both snapshots must have reliable paging counters; otherwise MPG_NONE).
   A page-out counter that went backwards (a reset or wrap) is not growth. */
int mpg_exceeded(const mc_snapshot *base, const mc_snapshot *now);

/* swap_in_use(now) - swap_in_use(base) as a signed value, saturated to the range of a long */
long mpg_swap_delta(const mc_snapshot *base, const mc_snapshot *now);

#endif
