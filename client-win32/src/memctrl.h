/* Splitweb Win32 client: Strategy E memory-budget and adaptive pressure
 * controller (D5.2, corrected in D7.1; docs/d/D5-WIN9X-MEMORY.md §13,
 * docs/d/D7.1-MEMORY-CONTROLLER.md §15).
 *
 * Portable C89 (no windows.h, no floating point, overflow-safe integer math):
 *  - computes RAM-dependent cache factor kappa(P) in [0.5, 1.0] (1/1024 scale);
 *  - computes cache-aware V_eff only when BOTH cache and paging counters are
 *    reliable, falling back to phys_free (Policy A) otherwise;
 *  - drives an adaptive local L1 soft ceiling L_soft in [0, A] from two
 *    separate inputs: the capacity target T (how much L1 the system can hold,
 *    from the cache-aware availability; FULL telemetry only) and pressure
 *    evidence (qualified swap growth, page-outs, allocation failure). Low
 *    free memory alone is not evidence. Never modifies negotiated protocol
 *    LIMITS or L2 (U). */
#ifndef MEMCTRL_H
#define MEMCTRL_H

#include "splitweb.h"

#define MC_KIB 1024UL
#define MC_MIB (1024UL * 1024UL)

/* Fixed-point scale for kappa(P): 1024 = 1.0, 512 = 0.5. */
#define MC_KAPPA_SCALE 1024UL
#define MC_KAPPA_MAX   1024UL   /* P <= 32 MiB */
#define MC_KAPPA_MIN   512UL    /* P >= 63 MiB (nominal 64 MiB with BIOS slack) */

/* Numeric parameters (docs/d/D7.1-MEMORY-CONTROLLER.md §15.2). */
#define MC_SAMPLE_INTERVAL_MS       500UL    /* paint-boundary sampling */
#define MC_IDLE_INTERVAL_MS         1000UL   /* paint-independent sampling (TIMER_NET) */
#define MC_SWAP_GROWTH_THRESH       (256UL * MC_KIB)
#define MC_SWAP_LARGE               (1024UL * MC_KIB)
#define MC_PAGEOUT_GROWTH_THRESH    64UL
#define MC_DWELL_SAMPLES            2U       /* capacity dwell; swap persistence */
#define MC_DWELL_MS                 1000UL
#define MC_FLAT_SAMPLES             2U       /* samples without growth that settle a reference */
#define MC_DEAD_BAND_MIN            (512UL * MC_KIB)
#define MC_COOLDOWN_MS              2000UL
#define MC_STABLE_SAMPLES_TO_RECOVER 4U
#define MC_RECOVER_WINDOW_MS        2000UL
#define MC_RECOVER_MIN_FREE         (1024UL * MC_KIB)  /* recovery gate without FULL telemetry */
#define MC_L1_FLOOR                 (64UL * MC_KIB)
#define MC_RECOVER_STEP_MIN         (256UL * MC_KIB)
#define MC_MAX_MONITOR_ERRORS       2U

/* Controller states */
#define MC_NORMAL      0
#define MC_PRESSURED   1
#define MC_RECOVERING  2
#define MC_DEGRADED    3
#define MC_CONSTRAINED 4     /* L_soft lowered to the capacity target, no evidence */

/* Actions returned by mc_update / mc_on_alloc_fail / mc_guard_allow */
#define MC_ACT_NONE             0U
#define MC_ACT_CAP_CHANGED      1U
#define MC_ACT_STATE_CHANGED    2U
#define MC_ACT_MONITOR_DEGRADED 4U
#define MC_ACT_COUNTER_RESET    8U
#define MC_ACT_TRIM_L1          16U  /* one-shot: trim L1 occupancy to c->trim_target */

/* Pressure trigger bits (c->last_reason) */
#define MC_TRIG_NONE       0U
#define MC_TRIG_SWAP       1U
#define MC_TRIG_PAGEOUT    2U
#define MC_TRIG_LOW_FREE   4U   /* D5.2 only; no longer evidence (D7.1) */
#define MC_TRIG_ALLOC_FAIL 8U
#define MC_TRIG_MONITOR    16U
#define MC_TRIG_CAPACITY   32U  /* capacity clamp (not pressure evidence) */

typedef struct mc_snapshot {
    sw_u32 phys_total;        /* OS-reported total physical RAM (bytes) */
    sw_u32 phys_free;         /* free physical RAM (bytes) */
    sw_u32 cache_current;     /* current disk cache size (bytes) */
    sw_u32 cache_min;         /* minimum disk cache size (bytes) */
    sw_u32 swap_in_use;       /* current swapfile occupancy (bytes) */
    sw_u32 swap_size;         /* swapfile container size (bytes; 0 if unknown) */
    sw_u32 page_outs;         /* cumulative page-outs (pages) */
    sw_u8 cache_reliable;     /* 1 iff cache counters present and verified */
    sw_u8 paging_reliable;    /* 1 iff paging counters present and verified */
    sw_u8 read_failed;        /* 1 iff platform sample read failed/inconsistent */
} mc_snapshot;

typedef struct mc_ctrl {
    sw_u32 budget_a;          /* negotiated hard A (fixed for session) */
    sw_u32 headroom_h;        /* H = max(2 MiB, P/16) (large-copy guard) */
    sw_u32 h_ctrl;            /* H/2: capacity headroom and R_low */
    sw_u32 dead_band;         /* B = max(512 KiB, A/16) */
    sw_u32 phys_total;        /* P */
    sw_u32 kappa_1024;        /* kappa(P) * 1024 */
    sw_u32 l1_soft_cap;       /* adaptive local L1 ceiling in [0, A] */
    int state;                /* MC_NORMAL .. MC_DEGRADED */
    int cache_enabled;        /* 1 iff both cache & paging were reliable at init */
    sw_u32 swap_init;         /* historical swap occupancy at session start */
    sw_u32 swap_ref;          /* sliding reference watermark */
    sw_u32 swap_peak;         /* max swap occupancy seen */
    sw_u32 prev_swap;         /* previous sample swap_in_use */
    sw_u32 po_ref;            /* cumulative page-out reference */
    sw_u32 prev_po;           /* previous sample page_outs */
    sw_u8 has_prev_paging;
    sw_u8 has_sampled;
    sw_u8 in_cooldown;
    sw_u8 swap_mark_set;      /* an unqualified swap rise awaits persistence */
    sw_u8 v_ref_set;          /* a capacity deficit was shed at V_eff = v_ref */
    sw_u32 swap_mark;         /* swap_in_use at the first unqualified rise */
    sw_u32 swap_mark_ms;
    sw_u32 v_ref;
    sw_u32 trim_target;       /* with MC_ACT_TRIM_L1 */
    sw_u32 last_sample_ms;
    sw_u32 last_escalate_ms;
    sw_u32 last_change_ms;
    sw_u32 cap_since_ms;
    unsigned cap_streak;      /* consecutive samples with T + B < L_soft */
    unsigned swap_flat;       /* consecutive samples without swap growth */
    unsigned po_flat;         /* consecutive samples without page-outs */
    unsigned stable_samples;
    unsigned monitor_errors;
    unsigned last_reason;
    /* Diagnostics */
    sw_u32 last_t;            /* capacity target T at the last FULL sample */
    sw_u32 last_v;            /* V_eff at the last FULL sample */
    sw_u32 samples;
    sw_u32 escalations;       /* evidence and allocation-failure steps */
    sw_u32 clamps;            /* capacity clamps */
    sw_u32 invalid_samples;   /* every invalid or inconsistent sample */
    sw_u32 recoveries;
    sw_u32 alloc_fails;
    sw_u32 guard_refusals;
    sw_u32 counter_resets;
    sw_u32 degraded_events;
    sw_u32 l1_soft_min;
} mc_ctrl;

/* Pure integer budget helpers (no floating point, overflow-safe). */
sw_u32 mc_kappa_1024(sw_u32 phys_total);
sw_u32 mc_reclaimable_cache(const mc_snapshot *sn);
int mc_snapshot_valid(const mc_snapshot *sn);
/* V_eff = phys_free + kappa(P) * R_cache when cache_reliable && paging_reliable,
 * else phys_free. Optional outputs kappa_out and rcache_out may be NULL. */
sw_u32 mc_effective_avail(const mc_snapshot *sn, sw_u32 *kappa_out, sw_u32 *rcache_out);

/* Controller lifecycle & updates */
void mc_init(mc_ctrl *c, sw_u32 budget_a, sw_u32 headroom_h,
             const mc_snapshot *init_sn, sw_u32 now_ms);
int mc_should_sample(const mc_ctrl *c, sw_u32 now_ms);
int mc_should_sample_idle(const mc_ctrl *c, sw_u32 now_ms);
/* Capacity target T = min(c_max, max(0, l1_used + v_now - h_ctrl)). */
sw_u32 mc_capacity(const mc_ctrl *c, sw_u32 l1_used, sw_u32 v_now);
unsigned mc_update(mc_ctrl *c, const mc_snapshot *sn, sw_u32 l1_used,
                   sw_u32 now_ms, int force);
unsigned mc_on_alloc_fail(mc_ctrl *c, sw_u32 l1_used, sw_u32 now_ms);
/* Large-copy swap guard (size >= 1 MiB) using reliable cache-aware availability
 * without double-counting already-resident client allocations. */
int mc_guard_allow(mc_ctrl *c, const mc_snapshot *sn, sw_u32 copy_size,
                   sw_u32 l1_used, sw_u32 now_ms, unsigned *act_out);
const char *mc_state_name(int state);

#endif
