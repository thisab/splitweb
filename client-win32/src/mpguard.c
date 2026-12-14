/* See mpguard.h. */
#include "mpguard.h"

int mpg_exceeded(const mc_snapshot *base, const mc_snapshot *now)
{
    sw_u32 po;
    if (!base || !now || !base->paging_reliable || !now->paging_reliable)
        return MPG_NONE;
    if (now->swap_in_use > base->swap_in_use && now->swap_in_use - base->swap_in_use > MC_SWAP_GROWTH_THRESH)
        return MPG_SWAP;
    po = (sw_u32)(now->page_outs - base->page_outs);
    if (po > MC_PAGEOUT_GROWTH_THRESH && po < 0x10000000UL)
        return MPG_PAGEOUTS;
    return MPG_NONE;
}

long mpg_swap_delta(const mc_snapshot *base, const mc_snapshot *now)
{
    sw_u32 d;
    if (now->swap_in_use >= base->swap_in_use) {
        d = now->swap_in_use - base->swap_in_use;
        return d > 0x7fffffffUL ? 0x7fffffffL : (long)d;
    }
    d = base->swap_in_use - now->swap_in_use;
    return d > 0x7fffffffUL ? -0x7fffffffL : -(long)d;
}
