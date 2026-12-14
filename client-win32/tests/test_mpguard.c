/* Host test of the job-wide paging limits of the test-mode memory-pressure helper (D8.4 R7). */
#include <stdio.h>
#include <string.h>
#include "mpguard.h"

static int bad;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); bad++; } } while (0)

static mc_snapshot snap(sw_u32 swap, sw_u32 po, int reliable)
{
    mc_snapshot s;
    memset(&s, 0, sizeof(s));
    s.swap_in_use = swap;
    s.page_outs = po;
    s.paging_reliable = (sw_u8)reliable;
    return s;
}

int main(void)
{
    mc_snapshot b = snap(2445312UL, 12UL, 1), n;
    /* below, at and above the swap limit (256 KiB): growth strictly above trips */
    n = snap(2445312UL + MC_SWAP_GROWTH_THRESH, 12UL, 1);
    CHECK(mpg_exceeded(&b, &n) == MPG_NONE);
    n = snap(2445312UL + MC_SWAP_GROWTH_THRESH + 1UL, 12UL, 1);
    CHECK(mpg_exceeded(&b, &n) == MPG_SWAP);
    /* the R7A case: +1,437,696 B accumulated between two commands trips at the next sample */
    n = snap(2445312UL + 1437696UL, 12UL, 1);
    CHECK(mpg_exceeded(&b, &n) == MPG_SWAP);
    CHECK(mpg_swap_delta(&b, &n) == 1437696L);
    /* page-outs: 64 does not trip, 65 does; a counter that went backwards is not growth */
    n = snap(2445312UL, 12UL + MC_PAGEOUT_GROWTH_THRESH, 1);
    CHECK(mpg_exceeded(&b, &n) == MPG_NONE);
    n = snap(2445312UL, 12UL + MC_PAGEOUT_GROWTH_THRESH + 1UL, 1);
    CHECK(mpg_exceeded(&b, &n) == MPG_PAGEOUTS);
    n = snap(2445312UL, 3UL, 1);
    CHECK(mpg_exceeded(&b, &n) == MPG_NONE);
    /* swap use falling is not growth; the delta is signed */
    n = snap(2000000UL, 12UL, 1);
    CHECK(mpg_exceeded(&b, &n) == MPG_NONE);
    CHECK(mpg_swap_delta(&b, &n) == -445312L);
    /* unreliable counters on either side: no decision */
    n = snap(2445312UL + 10000000UL, 500UL, 0);
    CHECK(mpg_exceeded(&b, &n) == MPG_NONE);
    b.paging_reliable = 0;
    n = snap(2445312UL + 10000000UL, 500UL, 1);
    CHECK(mpg_exceeded(&b, &n) == MPG_NONE);
    CHECK(mpg_exceeded(NULL, &n) == MPG_NONE);
    CHECK(mpg_exceeded(&n, NULL) == MPG_NONE);
    /* saturation of the signed delta */
    b = snap(0UL, 0UL, 1);
    n = snap(0xf0000000UL, 0UL, 1);
    CHECK(mpg_swap_delta(&b, &n) == 0x7fffffffL);
    CHECK(mpg_swap_delta(&n, &b) == -0x7fffffffL);
    printf(bad ? "test_mpguard: FAILED (%d)\n" : "test_mpguard: ok\n", bad);
    return bad != 0;
}
