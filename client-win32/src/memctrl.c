/* Splitweb Win32 client: Strategy E memory-budget and adaptive pressure
 * controller (D5.2; corrected in D7.1, docs/d/D7.1-MEMORY-CONTROLLER.md §15).
 * Portable C89. */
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
    c->h_ctrl = headroom_h / 2UL;
    c->dead_band = budget_a / 16UL > MC_DEAD_BAND_MIN ? budget_a / 16UL : MC_DEAD_BAND_MIN;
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
            c->has_prev_paging = 1;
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

int mc_should_sample_idle(const mc_ctrl *c, sw_u32 now_ms)
{
    if (!c)
        return 0;
    if (!c->has_sampled)
        return 1;
    return (sw_u32)(now_ms - c->last_sample_ms) >= MC_IDLE_INTERVAL_MS;
}

static sw_u32 c_max(const mc_ctrl *c)
{
    return c->state == MC_DEGRADED ? c->budget_a / 2UL : c->budget_a;
}

sw_u32 mc_capacity(const mc_ctrl *c, sw_u32 l1_used, sw_u32 v_now)
{
    sw_u32 t = add_sat(l1_used, v_now);
    sw_u32 cm = c_max(c);
    t = t > c->h_ctrl ? t - c->h_ctrl : 0UL;
    return t > cm ? cm : t;
}

static void set_cap(mc_ctrl *c, sw_u32 next, unsigned *act)
{
    if (next == c->l1_soft_cap)
        return;
    c->l1_soft_cap = next;
    if (next < c->l1_soft_min)
        c->l1_soft_min = next;
    *act |= MC_ACT_CAP_CHANGED;
}

static void set_state(mc_ctrl *c, int st, unsigned *act)
{
    if (c->state == MC_DEGRADED || c->state == st)
        return;
    c->state = st;
    *act |= MC_ACT_STATE_CHANGED;
}

static void arm_cooldown(mc_ctrl *c, unsigned trig, sw_u32 now_ms)
{
    c->last_reason = trig;
    c->stable_samples = 0;
    c->cap_streak = 0;
    c->in_cooldown = 1;
    c->last_escalate_ms = now_ms;
    c->last_change_ms = now_ms;
}

/* Allocation failure: the exact D5.2 emergency step (halve the occupancy when
   it is below the cap, else the cap; below 64 KiB, 0). */
static unsigned alloc_step(mc_ctrl *c, sw_u32 l1_used, sw_u32 now_ms)
{
    unsigned act = MC_ACT_NONE;
    sw_u32 base, next;
    base = (l1_used > 0 && l1_used < c->l1_soft_cap) ? l1_used : c->l1_soft_cap;
    next = base / 2UL;
    if (next < MC_L1_FLOOR)
        next = 0;
    set_cap(c, next, &act);
    set_state(c, MC_PRESSURED, &act);
    arm_cooldown(c, MC_TRIG_ALLOC_FAIL, now_ms);
    if (act)
        c->escalations++;
    return act;
}

/* Swap or page-out evidence: halve the cap (a limit on future growth) and,
   separately, trim the occupancy once to half (memory released now). The
   capacity target is not applied here: it acts only through the capacity
   rule, so a deficit is never counted twice. */
static unsigned evidence_step(mc_ctrl *c, sw_u32 l1_used, unsigned trig, sw_u32 now_ms,
                              const mc_snapshot *sn)
{
    unsigned act = MC_ACT_NONE;
    sw_u32 next = c->l1_soft_cap / 2UL;
    if (next < MC_L1_FLOOR)
        next = 0;
    set_cap(c, next, &act);
    if (l1_used > 0 && l1_used / 2UL < next) {
        c->trim_target = l1_used / 2UL;
        act |= MC_ACT_TRIM_L1;
    }
    set_state(c, MC_PRESSURED, &act);
    arm_cooldown(c, trig, now_ms);
    if (act)
        c->escalations++;
    c->swap_ref = sn->swap_in_use;
    c->po_ref = sn->page_outs;
    c->swap_mark_set = 0;
    return act;
}

static unsigned degrade(mc_ctrl *c, sw_u32 now_ms)
{
    unsigned act = MC_ACT_NONE;
    if (c->state == MC_DEGRADED)
        return MC_ACT_NONE;
    c->state = MC_DEGRADED;
    c->cache_enabled = 0;
    c->v_ref_set = 0;
    c->cap_streak = 0;
    c->last_reason = MC_TRIG_MONITOR;
    c->last_change_ms = now_ms;
    c->stable_samples = 0;
    c->degraded_events++;
    act |= MC_ACT_STATE_CHANGED | MC_ACT_MONITOR_DEGRADED;
    if (c->budget_a > 0 && c->l1_soft_cap > c->budget_a / 2UL)
        set_cap(c, c->budget_a / 2UL, &act);
    return act;
}

/* Pressure evidence from the paging counters (sn->paging_reliable). */
static unsigned paging_evidence(mc_ctrl *c, const mc_snapshot *sn, sw_u32 now_ms,
                                int full, unsigned *act)
{
    unsigned trig = MC_TRIG_NONE;
    sw_u32 swap = sn->swap_in_use, po_delta;
    int swap_grew = c->has_prev_paging && swap > c->prev_swap;
    int po_grew = c->has_prev_paging && sn->page_outs != c->prev_po;
    if (swap > c->swap_peak)
        c->swap_peak = swap;
    /* swap: growth above the reference, qualified by depleted cache, size or
       persistence; an unqualified rise is marked and settles when it stops */
    if (swap < c->swap_ref) {
        c->swap_ref = swap;
        c->swap_mark_set = 0;
    } else if (swap - c->swap_ref > MC_SWAP_GROWTH_THRESH) {
        int q = swap - c->swap_ref >= MC_SWAP_LARGE
                || (full && mc_reclaimable_cache(sn) < c->h_ctrl)
                || (c->swap_mark_set && swap > c->swap_mark
                    && swap - c->swap_mark > MC_SWAP_GROWTH_THRESH
                    && (sw_u32)(now_ms - c->swap_mark_ms) >= MC_DWELL_MS);
        if (q) {
            trig |= MC_TRIG_SWAP;
        } else if (!c->swap_mark_set) {
            c->swap_mark = swap;
            c->swap_mark_ms = now_ms;
            c->swap_mark_set = 1;
        }
    }
    /* page-outs: cumulative counter, reset/wraparound-safe */
    po_delta = (sw_u32)(sn->page_outs - c->po_ref);
    if (po_delta > 0x10000000UL) {
        c->po_ref = sn->page_outs;
        c->counter_resets++;
        *act |= MC_ACT_COUNTER_RESET;
    } else if (po_delta > MC_PAGEOUT_GROWTH_THRESH) {
        trig |= MC_TRIG_PAGEOUT;
    }
    /* a reference settles after MC_FLAT_SAMPLES samples without growth, in
       every state: slow background drift over a long session is not evidence */
    c->swap_flat = swap_grew ? 0U : (c->swap_flat < MC_FLAT_SAMPLES ? c->swap_flat + 1U : c->swap_flat);
    c->po_flat = po_grew ? 0U : (c->po_flat < MC_FLAT_SAMPLES ? c->po_flat + 1U : c->po_flat);
    if (c->swap_flat >= MC_FLAT_SAMPLES && !(trig & MC_TRIG_SWAP) && swap != c->swap_ref) {
        c->swap_ref = swap;
        c->swap_mark_set = 0;
    }
    if (c->po_flat >= MC_FLAT_SAMPLES && !(trig & MC_TRIG_PAGEOUT))
        c->po_ref = sn->page_outs;
    return trig;
}

/* Capacity rule (FULL telemetry): lower L_soft to T when T + B < L_soft over
   a dwell; never below half the occupancy in one step, and a deficit is shed
   only once per fall of V_eff by more than B (freed heap pages that the
   system does not see would otherwise repeat the shed). */
static void capacity_rule(mc_ctrl *c, sw_u32 l1_used, sw_u32 v_now, sw_u32 t,
                          sw_u32 now_ms, unsigned *act)
{
    sw_u32 b = c->dead_band;
    /* the shed level is forgotten only when availability really rose (pages
       returned, another program freed memory), not when a sample taken before
       the trim took effect makes the cap look non-binding */
    if (c->v_ref_set && v_now > add_sat(c->v_ref, b))
        c->v_ref_set = 0;
    if (add_sat(t, b) >= c->l1_soft_cap) {
        c->cap_streak = 0;
        return;
    }
    if (c->cap_streak == 0)
        c->cap_since_ms = now_ms;
    if (c->cap_streak < MC_DWELL_SAMPLES)
        c->cap_streak++;
    if (c->cap_streak < MC_DWELL_SAMPLES || (sw_u32)(now_ms - c->cap_since_ms) < MC_DWELL_MS)
        return;
    {
        int may_shed = !c->v_ref_set || (c->v_ref > b && v_now < c->v_ref - b);
        sw_u32 floor = may_shed ? l1_used / 2UL : l1_used;
        sw_u32 next = t > floor ? t : floor;
        c->cap_streak = 0;
        if (next >= c->l1_soft_cap)
            return;
        set_cap(c, next, act);
        if (next < l1_used) {
            c->v_ref = v_now;
            c->v_ref_set = 1;
        }
        if (c->state != MC_PRESSURED)
            set_state(c, MC_CONSTRAINED, act);
        c->last_reason = MC_TRIG_CAPACITY;
        c->last_change_ms = now_ms;
        c->stable_samples = 0;
        c->clamps++;
    }
}

unsigned mc_update(mc_ctrl *c, const mc_snapshot *sn, sw_u32 l1_used,
                   sw_u32 now_ms, int force)
{
    unsigned act = MC_ACT_NONE;
    unsigned trig = MC_TRIG_NONE;
    int full, swap_calm;
    sw_u32 cm, t = 0;
    if (!c || !sn)
        return MC_ACT_NONE;
    if (!force && !mc_should_sample(c, now_ms))
        return MC_ACT_NONE;

    if (!mc_snapshot_valid(sn) || (c->cache_enabled && (!sn->cache_reliable || !sn->paging_reliable))) {
        c->monitor_errors++;
        c->invalid_samples++;
        c->last_sample_ms = now_ms;
        c->has_sampled = 1;
        if (c->monitor_errors >= MC_MAX_MONITOR_ERRORS)
            return degrade(c, now_ms);
        return MC_ACT_NONE;
    }

    c->monitor_errors = 0;
    c->samples++;
    c->last_sample_ms = now_ms;
    full = c->cache_enabled && c->state != MC_DEGRADED;
    cm = c_max(c);

    /* Expire cooldown and absorb a settled in-flight swap/page-out plateau. */
    if (c->in_cooldown && (sw_u32)(now_ms - c->last_escalate_ms) >= MC_COOLDOWN_MS) {
        c->in_cooldown = 0;
        if (sn->paging_reliable && c->has_prev_paging) {
            if (sn->swap_in_use > c->swap_ref && sn->swap_in_use <= c->prev_swap) {
                c->swap_ref = sn->swap_in_use;
                c->swap_mark_set = 0;
            }
            if (sn->page_outs == c->prev_po)
                c->po_ref = sn->page_outs;
        }
    }

    if (sn->paging_reliable)
        trig = paging_evidence(c, sn, now_ms, full, &act);
    swap_calm = !sn->paging_reliable || !c->has_prev_paging || sn->swap_in_use <= c->prev_swap;
    if (full) {
        c->last_v = mc_effective_avail(sn, 0, 0);
        c->last_t = t = mc_capacity(c, l1_used, c->last_v);
    }

    if (trig != MC_TRIG_NONE) {
        c->stable_samples = 0;
        c->cap_streak = 0;
        if (!c->in_cooldown)
            act |= evidence_step(c, l1_used, trig, now_ms, sn);
    } else {
        if (full)
            capacity_rule(c, l1_used, c->last_v, t, now_ms, &act);
        if (!c->in_cooldown && c->l1_soft_cap < cm && !(act & MC_ACT_CAP_CHANGED)) {
            /* calm: no evidence, swap not growing, and capacity above the cap
               by the dead band or not binding at all (T = C_max) */
            int headroom_ok = full ? (t >= cm || t >= add_sat(c->l1_soft_cap, c->dead_band))
                                   : sn->phys_free >= MC_RECOVER_MIN_FREE;
            if (swap_calm && headroom_ok) {
                c->stable_samples++;
                if (c->stable_samples >= MC_STABLE_SAMPLES_TO_RECOVER
                    && (sw_u32)(now_ms - c->last_change_ms) >= MC_RECOVER_WINDOW_MS) {
                    sw_u32 step = c->budget_a / 8UL;
                    sw_u32 next;
                    if (step < MC_RECOVER_STEP_MIN)
                        step = MC_RECOVER_STEP_MIN;
                    next = add_sat(c->l1_soft_cap, step);
                    if (next > cm)
                        next = cm;
                    if (full && next > t)
                        next = t;
                    c->stable_samples = 0;
                    if (next > c->l1_soft_cap) {
                        set_cap(c, next, &act);
                        c->last_change_ms = now_ms;
                        c->recoveries++;
                        c->v_ref_set = 0;
                        set_state(c, next >= c->budget_a ? MC_NORMAL : MC_RECOVERING, &act);
                    }
                }
            } else {
                c->stable_samples = 0;
            }
        }
    }

    if (sn->paging_reliable) {
        c->prev_swap = sn->swap_in_use;
        c->prev_po = sn->page_outs;
        c->has_prev_paging = 1;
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
        return alloc_step(c, l1_used, now_ms);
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
    case MC_CONSTRAINED: return "CONSTRAINED";
    default:            return "UNKNOWN";
    }
}
