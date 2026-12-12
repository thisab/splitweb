/* Splitweb Win32 client: Strategy E memory-budget and adaptive pressure
 * controller (D5.2; docs/d/D5-WIN9X-MEMORY.md §13). Portable C89. */
#include <string.h>
#include "memctrl.h"

static sw_u32 add_sat(sw_u32 a, sw_u32 b)
{
    return a > 0xFFFFFFFFUL - b ? 0xFFFFFFFFUL : a + b;
}

/* RAM-dependent cache factor kappa(P) in 1/1024 units:
 *   P <= 32 MiB (32768 KiB): 1024 (1.000)
 *   P >= 63 MiB (64512 KiB; 1 MiB BIOS/UMA slack for 64 MiB RAM): 512 (0.500)
 *   between: linear integer interpolation, overflow-safe in 32-bit unsigned. */
sw_u32 mc_kappa_1024(sw_u32 phys_total)
{
    sw_u32 p_kib = phys_total / MC_KIB;
    if (p_kib <= 32768UL)
        return MC_KAPPA_MAX;
    if (p_kib >= 64512UL)
        return MC_KAPPA_MIN;
    {
        sw_u32 above = p_kib - 32768UL;
        /* span = 31744 KiB; above * 512 < 16.3M << 2^32 */
        sw_u32 drop = (above * 512UL + 15872UL) / 31744UL;
        return drop >= 512UL ? MC_KAPPA_MIN : (MC_KAPPA_MAX - drop);
    }
}

sw_u32 mc_reclaimable_cache(const mc_snapshot *sn)
{
    if (!sn || !sn->cache_reliable || sn->read_failed)
        return 0;
    if (sn->cache_current <= sn->cache_min)
        return 0;
    return sn->cache_current - sn->cache_min;
}

int mc_snapshot_valid(const mc_snapshot *sn)
{
    if (!sn || sn->read_failed || sn->phys_total == 0)
        return 0;
    if (sn->phys_free > sn->phys_total)
        return 0;
    if (sn->cache_reliable) {
        if (sn->cache_current > sn->phys_total || sn->cache_min > sn->cache_current)
            return 0;
    }
    if (sn->paging_reliable) {
        if (sn->swap_in_use > 0x80000000UL)
            return 0;
        if (sn->swap_size > 0 && sn->swap_in_use > sn->swap_size)
            return 0;
    }
    return 1;
}

sw_u32 mc_effective_avail(const mc_snapshot *sn, sw_u32 *kappa_out, sw_u32 *rcache_out)
{
    sw_u32 k = sn ? mc_kappa_1024(sn->phys_total) : MC_KAPPA_MIN;
    sw_u32 rc = mc_reclaimable_cache(sn);
    sw_u32 add, v_eff;
    if (kappa_out)
        *kappa_out = k;
    if (rcache_out)
        *rcache_out = rc;
    if (!sn)
        return 0;
    if (!mc_snapshot_valid(sn) || !sn->cache_reliable || !sn->paging_reliable)
        return sn->phys_free;
    /* floor(rc * k / 1024) without 32-bit overflow */
    add = (rc / MC_KAPPA_SCALE) * k + ((rc % MC_KAPPA_SCALE) * k) / MC_KAPPA_SCALE;
    v_eff = add_sat(sn->phys_free, add);
    if (v_eff > sn->phys_total)
        v_eff = sn->phys_total;
    return v_eff;
}

void mc_init(mc_ctrl *c, sw_u32 budget_a, sw_u32 headroom_h,
             const mc_snapshot *init_sn, sw_u32 now_ms)
{
    memset(c, 0, sizeof(*c));
    c->budget_a = budget_a;
    c->headroom_h = headroom_h;
    c->l1_soft_cap = budget_a;
    c->l1_soft_min = budget_a;
    c->state = MC_NORMAL;
    c->last_sample_ms = now_ms;
    c->last_change_ms = now_ms;
    if (init_sn && mc_snapshot_valid(init_sn)) {
        c->phys_total = init_sn->phys_total;
        c->kappa_1024 = mc_kappa_1024(init_sn->phys_total);
        c->cache_enabled = (init_sn->cache_reliable && init_sn->paging_reliable) ? 1 : 0;
        if (init_sn->paging_reliable) {
            c->swap_init = init_sn->swap_in_use;
            c->swap_ref = init_sn->swap_in_use;
            c->swap_peak = init_sn->swap_in_use;
            c->prev_swap = init_sn->swap_in_use;
            c->po_ref = init_sn->page_outs;
            c->prev_po = init_sn->page_outs;
        }
        if (init_sn->cache_reliable) {
            c->prev_cache = init_sn->cache_current;
            c->has_prev_cache = 1;
        }
        c->has_sampled = 1;
    } else if (init_sn) {
        c->phys_total = init_sn->phys_total;
        c->kappa_1024 = mc_kappa_1024(init_sn->phys_total);
    }
}

int mc_should_sample(const mc_ctrl *c, sw_u32 now_ms)
{
    if (!c)
        return 0;
    if (!c->has_sampled)
        return 1;
    return (sw_u32)(now_ms - c->last_sample_ms) >= MC_SAMPLE_INTERVAL_MS;
}

static unsigned escalate(mc_ctrl *c, sw_u32 l1_used, unsigned trig, sw_u32 now_ms,
                         const mc_snapshot *sn)
{
    unsigned act = MC_ACT_NONE;
    sw_u32 base, next;
    int old_state = c->state;
    base = (l1_used > 0 && l1_used < c->l1_soft_cap) ? l1_used : c->l1_soft_cap;
    next = base / 2UL;
    if (next < MC_L1_FLOOR || (next == c->l1_soft_cap && c->l1_soft_cap > 0))
        next = 0;
    if (next != c->l1_soft_cap) {
        c->l1_soft_cap = next;
        if (next < c->l1_soft_min)
            c->l1_soft_min = next;
        act |= MC_ACT_CAP_CHANGED;
    }
    if (c->state != MC_DEGRADED)
        c->state = MC_PRESSURED;
    if (c->state != old_state)
        act |= MC_ACT_STATE_CHANGED;
    c->last_reason = trig;
    c->stable_samples = 0;
    c->in_cooldown = 1;
    c->last_escalate_ms = now_ms;
    c->last_change_ms = now_ms;
    c->escalations++;
    if (sn && sn->paging_reliable) {
        c->swap_ref = sn->swap_in_use;
        c->po_ref = sn->page_outs;
    }
    return act;
}

static unsigned degrade(mc_ctrl *c, sw_u32 now_ms)
{
    unsigned act = MC_ACT_NONE;
    if (c->state == MC_DEGRADED)
        return MC_ACT_NONE;
    c->state = MC_DEGRADED;
    c->cache_enabled = 0;
    c->last_reason = MC_TRIG_MONITOR;
    c->last_change_ms = now_ms;
    c->stable_samples = 0;
    c->degraded_events++;
    act |= MC_ACT_STATE_CHANGED | MC_ACT_MONITOR_DEGRADED;
    if (c->budget_a > 0 && c->l1_soft_cap > c->budget_a / 2UL) {
        c->l1_soft_cap = c->budget_a / 2UL;
        if (c->l1_soft_cap < c->l1_soft_min)
            c->l1_soft_min = c->l1_soft_cap;
        act |= MC_ACT_CAP_CHANGED;
    }
    return act;
}

unsigned mc_update(mc_ctrl *c, const mc_snapshot *sn, sw_u32 l1_used,
                   sw_u32 now_ms, int force)
{
    unsigned act = MC_ACT_NONE;
    unsigned trig = MC_TRIG_NONE;
    int valid;
    if (!c || !sn)
        return MC_ACT_NONE;
    if (!force && !mc_should_sample(c, now_ms))
        return MC_ACT_NONE;

    valid = mc_snapshot_valid(sn);
    if (!valid || (c->cache_enabled && (!sn->cache_reliable || !sn->paging_reliable))) {
        c->monitor_errors++;
        c->last_sample_ms = now_ms;
        c->has_sampled = 1;
        if (c->monitor_errors >= MC_MAX_MONITOR_ERRORS)
            return degrade(c, now_ms);
        return MC_ACT_NONE;
    }

    c->monitor_errors = 0;
    c->samples++;
    c->last_sample_ms = now_ms;

    /* Expire cooldown and absorb stabilized elevated swap/page-out plateaus. */
    if (c->in_cooldown && (sw_u32)(now_ms - c->last_escalate_ms) >= MC_COOLDOWN_MS) {
        c->in_cooldown = 0;
        if (sn->paging_reliable) {
            if (sn->swap_in_use > c->swap_ref && sn->swap_in_use <= c->prev_swap)
                c->swap_ref = sn->swap_in_use;
            if (sn->page_outs == c->prev_po)
                c->po_ref = sn->page_outs;
        }
    }

    /* 1. Primary signal: swap occupancy growth above sliding watermark. */
    if (sn->paging_reliable) {
        if (sn->swap_in_use > c->swap_peak)
            c->swap_peak = sn->swap_in_use;
        if (sn->swap_in_use < c->swap_ref) {
            c->swap_ref = sn->swap_in_use;
        } else if (sn->swap_in_use - c->swap_ref > MC_SWAP_GROWTH_THRESH) {
            trig |= MC_TRIG_SWAP;
        }
        /* 2. Secondary signal: cumulative page-outs (reset/wraparound-safe). */
        {
            sw_u32 po_delta = (sw_u32)(sn->page_outs - c->po_ref);
            if (po_delta > 0x10000000UL) {
                /* Counter reset / moved backward: re-anchor without false panic. */
                c->po_ref = sn->page_outs;
                c->counter_resets++;
                act |= MC_ACT_COUNTER_RESET;
            } else if (po_delta > MC_PAGEOUT_GROWTH_THRESH) {
                trig |= MC_TRIG_PAGEOUT;
            }
        }
    }

    /* 3. Sustained near-zero free memory with non-shrinking VCache. */
    if (sn->phys_free < MC_LOW_FREE_BYTES) {
        int cache_shrank = sn->cache_reliable && c->has_prev_cache
                           && c->prev_cache > sn->cache_current
                           && (c->prev_cache - sn->cache_current) > MC_CACHE_SHRINK_MIN;
        if (!cache_shrank) {
            if (c->low_free_streak == 0)
                c->low_free_since_ms = now_ms;
            c->low_free_streak++;
            if (c->low_free_streak >= MC_LOW_FREE_STREAK
                && (sw_u32)(now_ms - c->low_free_since_ms) >= MC_LOW_FREE_DWELL_MS)
                trig |= MC_TRIG_LOW_FREE;
        } else {
            c->low_free_streak = 0;
        }
    } else {
        c->low_free_streak = 0;
    }

    if (trig != MC_TRIG_NONE) {
        c->stable_samples = 0;
        if (!c->in_cooldown)
            act |= escalate(c, l1_used, trig, now_ms, sn);
    } else if (!c->in_cooldown) {
        sw_u32 cap_ceiling = (c->state == MC_DEGRADED) ? (c->budget_a / 2UL) : c->budget_a;
        if (c->l1_soft_cap < cap_ceiling) {
            int swap_calm = !sn->paging_reliable || sn->swap_in_use <= c->prev_swap;
            sw_u32 avail_now = (c->cache_enabled && c->state != MC_DEGRADED)
                               ? mc_effective_avail(sn, 0, 0) : sn->phys_free;
            int headroom_ok = sn->phys_free >= MC_RECOVER_MIN_FREE
                              || (c->cache_enabled && c->state != MC_DEGRADED
                                  && avail_now >= add_sat(c->headroom_h, MC_RECOVER_MIN_FREE));
            if (swap_calm && headroom_ok) {
                /* Stabilized elevated swap: align watermark once calm. */
                if (sn->paging_reliable && sn->swap_in_use > c->swap_ref
                    && sn->swap_in_use <= c->prev_swap)
                    c->swap_ref = sn->swap_in_use;
                c->stable_samples++;
                if (c->stable_samples >= MC_STABLE_SAMPLES_TO_RECOVER
                    && (sw_u32)(now_ms - c->last_change_ms) >= MC_RECOVER_WINDOW_MS) {
                    sw_u32 step = c->budget_a / 8UL;
                    sw_u32 next;
                    int old_state = c->state;
                    if (step < MC_RECOVER_STEP_MIN)
                        step = MC_RECOVER_STEP_MIN;
                    next = add_sat(c->l1_soft_cap, step);
                    if (next > cap_ceiling)
                        next = cap_ceiling;
                    if (next != c->l1_soft_cap) {
                        c->l1_soft_cap = next;
                        act |= MC_ACT_CAP_CHANGED;
                    }
                    c->stable_samples = 0;
                    c->last_change_ms = now_ms;
                    c->recoveries++;
                    if (c->state != MC_DEGRADED)
                        c->state = (next >= c->budget_a) ? MC_NORMAL : MC_RECOVERING;
                    if (c->state != old_state)
                        act |= MC_ACT_STATE_CHANGED;
                }
            } else {
                c->stable_samples = 0;
            }
        }
    }

    if (sn->cache_reliable) {
        c->prev_cache = sn->cache_current;
        c->has_prev_cache = 1;
    }
    if (sn->paging_reliable) {
        c->prev_swap = sn->swap_in_use;
        c->prev_po = sn->page_outs;
    }
    c->has_sampled = 1;
    return act;
}

unsigned mc_on_alloc_fail(mc_ctrl *c, sw_u32 l1_used, sw_u32 now_ms)
{
    if (!c)
        return MC_ACT_NONE;
    c->alloc_fails++;
    c->stable_samples = 0;
    /* Real allocation failure always sheds L1 immediately (even during cooldown
       if unpinned L1 copies are still resident), never waiting for 500 ms poll. */
    if (!c->in_cooldown || l1_used > 0)
        return escalate(c, l1_used, MC_TRIG_ALLOC_FAIL, now_ms, 0);
    return MC_ACT_NONE;
}

int mc_guard_allow(mc_ctrl *c, const mc_snapshot *sn, sw_u32 copy_size,
                   sw_u32 l1_used, sw_u32 now_ms, unsigned *act_out)
{
    unsigned act = MC_ACT_NONE;
    sw_u32 avail;
    if (!c || !sn)
        return 0;
    act = mc_update(c, sn, l1_used, now_ms, 1);
    if (act_out)
        *act_out = act;
    if (c->state == MC_PRESSURED) {
        c->guard_refusals++;
        return 0;
    }
    if (c->cache_enabled && c->state != MC_DEGRADED && mc_snapshot_valid(sn))
        avail = mc_effective_avail(sn, 0, 0);
    else
        avail = sn->phys_free;
    if (avail >= copy_size && avail - copy_size >= c->headroom_h)
        return 1;
    c->guard_refusals++;
    return 0;
}

const char *mc_state_name(int state)
{
    switch (state) {
    case MC_NORMAL:     return "NORMAL";
    case MC_PRESSURED:  return "PRESSURED";
    case MC_RECOVERING: return "RECOVERING";
    case MC_DEGRADED:   return "DEGRADED";
    default:            return "UNKNOWN";
    }
}
