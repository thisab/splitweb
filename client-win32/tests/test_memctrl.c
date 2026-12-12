/* Host synthetic-trace tests for Strategy E memory budgeting and adaptive
 * pressure control (D5.2; docs/d/D5-WIN9X-MEMORY.md §13), with the D7.1
 * correction (docs/d/D7.1-MEMORY-CONTROLLER.md §9, §15). C89. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "splitweb.h"
#include "caps.h"
#include "imgmem.h"
#include "palcore.h"
#include "memctrl.h"
#include "d6_snapshots.h"

#define KIB 1024UL
#define MIB (1024UL * 1024UL)

static unsigned checks, fails;

static void chk(int ok, const char *what, int line)
{
    checks++;
    if (!ok) {
        fails++;
        fprintf(stderr, "FAIL line %d: %s\n", line, what);
    }
}
#define C(x, w) chk((x) != 0, w, __LINE__)

static mc_snapshot make_sn(sw_u32 ptot, sw_u32 pfree, sw_u32 ccur, sw_u32 cmin,
                           sw_u32 swap_use, sw_u32 swap_sz, sw_u32 po)
{
    mc_snapshot sn;
    memset(&sn, 0, sizeof(sn));
    sn.phys_total = ptot;
    sn.phys_free = pfree;
    sn.cache_current = ccur;
    sn.cache_min = cmin;
    sn.swap_in_use = swap_use;
    sn.swap_size = swap_sz;
    sn.page_outs = po;
    sn.cache_reliable = 1;
    sn.paging_reliable = 1;
    sn.read_failed = 0;
    return sn;
}

/* ----------------------------------------------------- 1. kappa & profiles */

static void test_kappa_and_profiles(void)
{
    sw_u32 prev = 1025UL, p;
    caps_over ov;
    caps_budget b_orig, b_e;
    mc_snapshot sn;
    sw_u32 kappa = 0, rcache = 0, veff;
    const caps_profile *pf;

    /* Exact boundary values */
    C(mc_kappa_1024(0) == 1024UL, "kappa 0 B");
    C(mc_kappa_1024(8UL * MIB) == 1024UL, "kappa 8 MiB");
    C(mc_kappa_1024(16UL * MIB) == 1024UL, "kappa 16 MiB");
    C(mc_kappa_1024(15990UL * KIB) == 1024UL, "kappa 15.6 MiB");
    C(mc_kappa_1024(31UL * MIB + 512UL * KIB) == 1024UL, "kappa 31.5 MiB");
    C(mc_kappa_1024(32UL * MIB) == 1024UL, "kappa 32 MiB");
    C(mc_kappa_1024(47UL * MIB + 512UL * KIB) == 768UL, "kappa 47.5 MiB midpoint == 0.75");
    C(mc_kappa_1024(63UL * MIB) == 512UL, "kappa 63 MiB upper knee == 0.50");
    C(mc_kappa_1024(65020UL * KIB) == 512UL, "kappa P233 65020 KiB == 0.50");
    C(mc_kappa_1024(64UL * MIB) == 512UL, "kappa 64 MiB == 0.50");
    C(mc_kappa_1024(128UL * MIB) == 512UL, "kappa 128 MiB == 0.50");
    C(mc_kappa_1024(0xFFFFFFFFUL) == 512UL, "kappa UINT32_MAX overflow-safe");

    /* Monotonic non-increasing across intermediate capacities */
    for (p = 32UL * MIB; p <= 64UL * MIB; p += 256UL * KIB) {
        sw_u32 k = mc_kappa_1024(p);
        C(k <= prev && k >= 512UL && k <= 1024UL, "kappa monotonic in [512, 1024]");
        prev = k;
    }

    caps_over_none(&ov);

    /* P233 D5.1 actual baseline (65,020 KiB, free 7.23 MiB, cache 39.09 MiB, min 2.47 MiB) */
    sn = make_sn(65020UL * KIB, 7577600UL, 40984576UL, 2592768UL, 0, 16UL * MIB, 39);
    pf = caps_profile_for(0, sn.phys_total);
    C(pf && pf->mib == 8, "P233 selects profile 8");
    veff = mc_effective_avail(&sn, &kappa, &rcache);
    C(kappa == 512UL, "P233 kappa 0.50");
    C(rcache == 38391808UL, "P233 R_cache exact");
    C(veff == 7577600UL + 38391808UL / 2UL, "P233 V_eff == free + 0.5 * R");
    caps_budget_compute(&b_orig, sn.phys_total, sn.phys_free, caps_other(pf, pf->draw_cap), &ov);
    caps_budget_compute(&b_e, sn.phys_total, veff, caps_other(pf, pf->draw_cap), &ov);
    C(b_orig.tier == 0 && b_orig.budget == 0, "P233 counterfactual Policy A collapses to tier 0");
    C(b_e.tier == 1 && b_e.budget > 17UL * MIB && b_e.budget <= b_e.cap30,
      "P233 Strategy E restores tier 1 within 0.30 P cap");

    /* 32 MiB machine with heavy VCache: Policy A tier 0, Strategy E (kappa=1.0) tier 1 capped by 0.30 P */
    sn = make_sn(32256UL * KIB, 2UL * MIB, 18UL * MIB, 2UL * MIB, 0, 16UL * MIB, 0);
    pf = caps_profile_for(0, sn.phys_total);
    C(pf && pf->mib == 8, "31.5 MiB selects profile 8");
    veff = mc_effective_avail(&sn, &kappa, &rcache);
    C(kappa == 1024UL && rcache == 16UL * MIB && veff == 18UL * MIB, "32 MiB kappa 1.0");
    caps_budget_compute(&b_orig, sn.phys_total, sn.phys_free, caps_other(pf, pf->draw_cap), &ov);
    caps_budget_compute(&b_e, sn.phys_total, veff, caps_other(pf, pf->draw_cap), &ov);
    C(b_orig.tier == 0 && b_e.tier == 1 && b_e.budget == b_e.cap30,
      "32 MiB Strategy E recovers tier 1 and preserves 0.30 P cap");

    /* 16 MiB machine (15.6 MiB OS-reported): profile 4, O+W+H = 3.96 MiB, kappa = 1.0 */
    sn = make_sn(15990UL * KIB, 2UL * MIB, 5UL * MIB, 1UL * MIB, 0, 16UL * MIB, 0);
    pf = caps_profile_for(0, sn.phys_total);
    C(pf && pf->mib == 4, "15.6 MiB selects profile 4");
    veff = mc_effective_avail(&sn, &kappa, &rcache);
    C(kappa == 1024UL && veff == 6UL * MIB, "16 MiB kappa 1.0 V_eff 6 MiB");
    caps_budget_compute(&b_orig, sn.phys_total, sn.phys_free, caps_other(pf, pf->draw_cap), &ov);
    caps_budget_compute(&b_e, sn.phys_total, veff, caps_other(pf, pf->draw_cap), &ov);
    C(b_orig.tier == 0 && b_e.tier == 1 && b_e.budget > 2UL * MIB && b_e.budget <= b_e.cap30,
      "16 MiB Strategy E recovers tier 1 (profile 4)");

    /* 8 MiB machine: profile 2, kappa = 1.0, lowering-only override respected */
    sn = make_sn(7936UL * KIB, 1500UL * KIB, 3UL * MIB, 512UL * KIB, 0, 8UL * MIB, 0);
    pf = caps_profile_for(0, sn.phys_total);
    C(pf && pf->mib == 2, "8 MiB selects profile 2");
    veff = mc_effective_avail(&sn, &kappa, &rcache);
    C(kappa == 1024UL && veff == 1500UL * KIB + 2560UL * KIB, "8 MiB kappa 1.0");
    caps_budget_compute(&b_e, sn.phys_total, veff, caps_other(pf, pf->draw_cap), &ov);
    C(b_e.budget <= b_e.cap30, "8 MiB preserves 0.30 P cap");
    ov.budget_kib = 512UL;
    caps_budget_compute(&b_orig, sn.phys_total, veff, caps_other(pf, pf->draw_cap), &ov);
    C(b_orig.budget <= 512UL * KIB && b_orig.lowered, "lowering-only override still lowers Strategy E");

    /* Overflow safety in V_eff arithmetic near UINT32_MAX */
    sn = make_sn(0xFFFFFFFFUL, 0xE0000000UL, 0xC0000000UL, 0x10000000UL, 0, 0, 0);
    veff = mc_effective_avail(&sn, &kappa, &rcache);
    C(veff == 0xFFFFFFFFUL, "V_eff saturates at phys_total without 32-bit overflow");
}

/* ------------------------------------------- 2. reliability & invalid snap */

static void test_reliability_and_validation(void)
{
    mc_snapshot sn;
    mc_ctrl mc;
    unsigned act;

    /* Dual-reliability gate: both cache AND paging must be reliable */
    sn = make_sn(64UL * MIB, 4UL * MIB, 30UL * MIB, 2UL * MIB, 0, 16UL * MIB, 0);
    C(mc_effective_avail(&sn, 0, 0) == 18UL * MIB, "both reliable -> V_eff uses cache");

    sn.paging_reliable = 0;
    C(mc_effective_avail(&sn, 0, 0) == 4UL * MIB, "paging unreliable -> Policy A fallback");

    sn.paging_reliable = 1;
    sn.cache_reliable = 0;
    C(mc_effective_avail(&sn, 0, 0) == 4UL * MIB, "cache unreliable -> Policy A fallback");

    sn.paging_reliable = 0;
    sn.cache_reliable = 0;
    C(mc_snapshot_valid(&sn) == 1, "neither reliable (NT/Win95 fallback) is still valid snapshot");
    mc_init(&mc, 8UL * MIB, 4UL * MIB, &sn, 1000UL);
    C(mc.cache_enabled == 0 && mc.state == MC_NORMAL, "fallback init stays NORMAL with cache_enabled=0");
    act = mc_update(&mc, &sn, 1UL * MIB, 2000UL, 0);
    C(act == MC_ACT_NONE && mc.state == MC_NORMAL && mc.degraded_events == 0,
      "fallback updates do not spuriously degrade");

    /* Invalid snapshot cases */
    sn = make_sn(64UL * MIB, 4UL * MIB, 30UL * MIB, 2UL * MIB, 0, 16UL * MIB, 0);
    sn.read_failed = 1;
    C(mc_snapshot_valid(&sn) == 0 && mc_effective_avail(&sn, 0, 0) == 4UL * MIB, "read_failed rejected");

    sn = make_sn(0, 0, 0, 0, 0, 0, 0);
    C(mc_snapshot_valid(&sn) == 0, "phys_total=0 rejected");

    sn = make_sn(64UL * MIB, 65UL * MIB, 0, 0, 0, 0, 0);
    C(mc_snapshot_valid(&sn) == 0, "phys_free > phys_total rejected");

    sn = make_sn(64UL * MIB, 4UL * MIB, 65UL * MIB, 2UL * MIB, 0, 0, 0);
    C(mc_snapshot_valid(&sn) == 0, "cache_current > phys_total rejected");

    sn = make_sn(64UL * MIB, 4UL * MIB, 2UL * MIB, 4UL * MIB, 0, 0, 0);
    C(mc_snapshot_valid(&sn) == 0, "cache_min > cache_current rejected");

    sn = make_sn(64UL * MIB, 4UL * MIB, 20UL * MIB, 2UL * MIB, 20UL * MIB, 16UL * MIB, 0);
    C(mc_snapshot_valid(&sn) == 0, "swap_in_use > swap_size rejected");

    sn = make_sn(64UL * MIB, 4UL * MIB, 20UL * MIB, 2UL * MIB, 0x90000000UL, 0, 0);
    C(mc_snapshot_valid(&sn) == 0, "swap_in_use > 2 GiB rejected");
}

/* ------------------------------------------------- 3. D7.1 helpers & P233 */

/* P233 constants from the D6 logs: P, H = P/16, a typical A, VCache minimum. */
#define P233_P    66580480UL
#define P233_H    (P233_P / 16UL)
#define P233_A    15405312UL
#define P233_CMIN 2592768UL

static unsigned downs, ups;

/* One sample: counts downward and upward cap changes; mirrors the client
   (trim requests are applied by the caller when it has a store). */
static unsigned step1(mc_ctrl *mc, const mc_snapshot *sn, sw_u32 l1, sw_u32 t)
{
    sw_u32 before = mc->l1_soft_cap;
    unsigned act = mc_update(mc, sn, l1, t, 0);
    if (mc->l1_soft_cap < before)
        downs++;
    else if (mc->l1_soft_cap > before)
        ups++;
    return act;
}

/* n identical samples dt ms apart from *t (advanced). */
static void feed(mc_ctrl *mc, const mc_snapshot *sn, sw_u32 l1, sw_u32 *t, unsigned n, sw_u32 dt)
{
    unsigned i;
    for (i = 0; i < n; i++) {
        *t += dt;
        step1(mc, sn, l1, *t);
    }
}

static mc_snapshot p233_sn(sw_u32 pfree, sw_u32 cache, sw_u32 swap, sw_u32 po)
{
    return make_sn(P233_P, pfree, cache, P233_CMIN, swap, 0, po);
}

/* T1. Stationary low free memory with a large VCache (the D6 state): no
   change in 120 one-second samples, nor in 240 paint-rate samples. Replaces
   the D5.2 LOW_FREE assertion: low free memory is not evidence on Win9x. */
static void test_stationary_low_free(void)
{
    mc_ctrl mc;
    mc_snapshot sn = p233_sn(36UL * KIB, 50541363UL, 6UL * MIB, 500UL);
    sw_u32 t = 1000UL;
    mc_init(&mc, P233_A, P233_H, &sn, t);
    downs = ups = 0;
    feed(&mc, &sn, 1228800UL, &t, 120, 1000UL);
    feed(&mc, &sn, 1228800UL, &t, 240, 500UL);
    C(downs == 0 && mc.state == MC_NORMAL && mc.l1_soft_cap == P233_A && mc.escalations == 0
      && mc.clamps == 0, "T1 stationary free 36 KiB with 48 MB VCache: NORMAL, 0 changes");
    C(mc.last_t == P233_A, "T1 capacity target T = A");
    /* free 0 and L1 0 (the 17.8 MB -> 0 case): still nothing */
    sn = p233_sn(0, 53UL * MIB, 6UL * MIB, 500UL);
    mc_init(&mc, 17932544UL, P233_H, &sn, t);
    downs = 0;
    feed(&mc, &sn, 0, &t, 120, 1000UL);
    C(downs == 0 && mc.state == MC_NORMAL, "T1 free 0, L1 0: NORMAL");
}

/* T2. Replay of the 94 D6 trigger snapshots: 0 reductions; minimum
   (V_eff - H) / A recorded. */
static void test_d6_replay(void)
{
    unsigned i, red = 0;
    sw_u32 min_pm = 0xFFFFFFFFUL;
    for (i = 0; i < D6_SNAPS; i++) {
        const d6_snap *d = &d6_snaps[i];
        sw_u32 h = d->phys / 16UL > 2UL * MIB ? d->phys / 16UL : 2UL * MIB;
        mc_ctrl mc;
        mc_snapshot s0 = make_sn(d->phys, d->free, d->cache, d->cache_min, d->swap0, 0, d->po0);
        mc_snapshot sn = make_sn(d->phys, d->free, d->cache, d->cache_min, d->swap, 0, d->po);
        sw_u32 t = 5000UL, v = mc_effective_avail(&sn, 0, 0), pm;
        mc_init(&mc, d->budget, h, &s0, t);
        downs = 0;
        feed(&mc, &sn, d->l1, &t, 120, 1000UL);
        feed(&mc, &sn, d->l1, &t, 20, 500UL);
        if (downs || mc.state != MC_NORMAL)
            red++;
        pm = v > h ? (v - h) / (d->budget / 1000UL) : 0;
        if (pm < min_pm)
            min_pm = pm;
    }
    C(D6_SNAPS == 94, "T2 94 D6 trigger snapshots");
    C(red == 0, "T2 D6 replay: 0 reductions over 94 events");
    C(min_pm >= 1170UL, "T2 minimum (V_eff - H)/A >= 1.17");
    printf("D6 replay: %u events, %u reductions, min (V_eff - H)/A = %lu/1000\n",
           (unsigned)D6_SNAPS, red, (unsigned long)min_pm);
}

/* T3. Large cache shrinking under the client's own allocation (D5.1 grow
   phase: free ~0, VCache gives 512 KiB per 500 ms): no reduction; T does not
   fall as L1 grows (kappa < 1: it rises). */
static void test_cache_shrinking_growth(void)
{
    mc_ctrl mc;
    mc_snapshot sn = p233_sn(100UL * KIB, 40UL * MIB, 5UL * MIB, 100UL);
    sw_u32 t = 1000UL, l1 = 0, t0;
    int i;
    mc_init(&mc, P233_A, P233_H, &sn, t);
    downs = 0;
    t += 500UL;
    step1(&mc, &sn, l1, t);
    t0 = mc.last_t;
    for (i = 0; i < 24; i++) {
        t += 500UL;
        l1 += 512UL * KIB;
        sn.cache_current -= 512UL * KIB;
        sn.phys_free = (i & 1) ? 0 : 200UL * KIB;
        step1(&mc, &sn, l1, t);
    }
    C(downs == 0 && mc.state == MC_NORMAL && mc.last_t >= t0,
      "T3 cache shrinking under client allocation: no reduction, T not falling");
}

/* T4. Genuine sustained pressure. a) VCache at its minimum: a swap rise of
   300 KiB qualifies at once (R_cache < R_low = H/2): L_soft = A/2 (a limit)
   and a one-shot trim to L1/2. b) Large cache: +300 KiB is marked, +300 KiB
   more one second later qualifies (persistence). c) Further steps need new
   evidence after the cooldown; 0 only after consecutive steps. */
static void test_genuine_pressure(void)
{
    mc_ctrl mc;
    mc_snapshot sn;
    unsigned act;
    sw_u32 t = 1000UL, a = 8UL * MIB;
    int n;

    sn = make_sn(64UL * MIB, 8UL * MIB, P233_CMIN, P233_CMIN, 4UL * MIB, 0, 10);
    mc_init(&mc, a, P233_H, &sn, t);
    sn.swap_in_use += 300UL * KIB;
    t += 1000UL;
    act = mc_update(&mc, &sn, 4UL * MIB, t, 0);
    C((act & MC_ACT_CAP_CHANGED) && (act & MC_ACT_TRIM_L1) && mc.state == MC_PRESSURED
      && mc.l1_soft_cap == a / 2UL && mc.trim_target == 2UL * MIB && mc.last_reason == MC_TRIG_SWAP,
      "T4a cache depleted: +300 KiB qualifies; L_soft = A/2, trim to L1/2");

    sn = p233_sn(1UL * MIB, 40UL * MIB, 4UL * MIB, 10);
    mc_init(&mc, a, P233_H, &sn, t);
    sn.swap_in_use += 300UL * KIB;
    t += 1000UL;
    act = mc_update(&mc, &sn, 4UL * MIB, t, 0);
    C(act == MC_ACT_NONE && mc.swap_mark_set && mc.state == MC_NORMAL,
      "T4b large cache: +300 KiB alone is marked, not evidence");
    sn.swap_in_use += 300UL * KIB;
    t += 1000UL;
    act = mc_update(&mc, &sn, 4UL * MIB, t, 0);
    C((act & MC_ACT_CAP_CHANGED) && mc.state == MC_PRESSURED && mc.l1_soft_cap == a / 2UL
      && mc.escalations == 1, "T4b +300 KiB more after 1 s: persistence qualifies, one step");

    /* c) continued genuine growth: each step needs new growth after the cooldown */
    for (n = 0; n < 12; n++) {
        t += 1000UL;
        mc_update(&mc, &sn, 1UL * MIB, t, 0);     /* in cooldown or settling */
        t += 1000UL;
        sn.swap_in_use += 1200UL * KIB;
        mc_update(&mc, &sn, 1UL * MIB, t, 0);
        if (mc.l1_soft_cap == 0)
            break;
    }
    C(mc.l1_soft_cap == 0 && mc.escalations >= 6, "T4c L_soft reaches 0 only after consecutive evidence steps");
}

/* T5. Isolated swap rises of 308 / 460 KiB with 47 MB reclaimable (the two D6
   SWAP events): no step; the rise settles into swap_ref; long-session slow
   drift is absorbed too. */
static void test_isolated_swap_and_drift(void)
{
    mc_ctrl mc;
    mc_snapshot sn = p233_sn(200UL * KIB, 50UL * MIB, 5951488UL, 300UL);
    sw_u32 t = 1000UL;
    int i;
    mc_init(&mc, P233_A, P233_H, &sn, t);
    downs = 0;
    sn.swap_in_use = 6266880UL;          /* +308 KiB */
    feed(&mc, &sn, 1228800UL, &t, 5, 1000UL);
    C(downs == 0 && mc.swap_ref == 6266880UL && !mc.swap_mark_set, "T5 +308 KiB settles into swap_ref");
    sn.swap_in_use = 6737920UL;          /* +460 KiB */
    feed(&mc, &sn, 1228800UL, &t, 5, 1000UL);
    C(downs == 0 && mc.swap_ref == 6737920UL && mc.state == MC_NORMAL, "T5 +460 KiB settles, NORMAL");
    /* two hours at 1 Hz: +64 KiB swap and +4 page-outs every 60 s */
    for (i = 0; i < 7200; i++) {
        t += 1000UL;
        if (i % 60 == 59) {
            sn.swap_in_use += 64UL * KIB;
            sn.page_outs += 4UL;
        }
        step1(&mc, &sn, 1228800UL, t);
    }
    C(downs == 0 && mc.escalations == 0 && mc.state == MC_NORMAL,
      "T5 2 h slow background drift (7.5 MB swap, 480 page-outs): no evidence");
}

/* T6. A large swap rise (>= 1 MiB) in one sample: an immediate step. */
static void test_large_swap(void)
{
    mc_ctrl mc;
    mc_snapshot sn = p233_sn(1UL * MIB, 40UL * MIB, 4UL * MIB, 10);
    sw_u32 t = 1000UL;
    unsigned act;
    mc_init(&mc, P233_A, P233_H, &sn, t);
    sn.swap_in_use += 1UL * MIB;
    t += 500UL;
    act = mc_update(&mc, &sn, 2UL * MIB, t, 0);
    C((act & MC_ACT_CAP_CHANGED) && mc.state == MC_PRESSURED && mc.l1_soft_cap == P233_A / 2UL
      && (act & MC_ACT_TRIM_L1) && mc.trim_target == 1UL * MIB,
      "T6 +1 MiB swap in one sample: immediate step");
}

/* T7. Page-outs: +64 nothing, +65 a step; continuous paging accumulates. */
static void test_pageouts(void)
{
    mc_ctrl mc;
    mc_snapshot sn = p233_sn(1UL * MIB, 40UL * MIB, 4UL * MIB, 10);
    sw_u32 t = 1000UL;
    unsigned act;
    int i;
    mc_init(&mc, 4UL * MIB, P233_H, &sn, t);
    t += 500UL;
    sn.page_outs = 74;
    act = mc_update(&mc, &sn, 4UL * MIB, t, 0);
    C(act == MC_ACT_NONE && mc.state == MC_NORMAL, "T7 page_outs +64 below threshold");
    t += 500UL;
    sn.page_outs = 75;
    act = mc_update(&mc, &sn, 4UL * MIB, t, 0);
    C((act & MC_ACT_CAP_CHANGED) && mc.last_reason == MC_TRIG_PAGEOUT && mc.l1_soft_cap == 2UL * MIB,
      "T7 page_outs +65 triggers a step");
    /* 10 page-outs per sample without a pause: evidence within 7 samples */
    mc_init(&mc, 4UL * MIB, P233_H, &sn, t);
    for (i = 0; i < 7 && mc.state == MC_NORMAL; i++) {
        t += 1000UL;
        sn.page_outs += 10UL;
        mc_update(&mc, &sn, 4UL * MIB, t, 0);
    }
    C(mc.state == MC_PRESSURED && i == 7, "T7 continuous paging accumulates to evidence");
}

/* T8. Allocation failures: the D5.2 emergency path, unchanged. */
static void test_alloc_fail(void)
{
    mc_ctrl mc;
    mc_snapshot sn = p233_sn(1UL * MIB, 40UL * MIB, 4UL * MIB, 10);
    unsigned act;
    mc_init(&mc, 4UL * MIB, P233_H, &sn, 1000UL);
    act = mc_on_alloc_fail(&mc, 1UL * MIB, 1010UL);
    C((act & MC_ACT_CAP_CHANGED) && mc.l1_soft_cap == 512UL * KIB && mc.alloc_fails == 1
      && mc.state == MC_PRESSURED, "T8 alloc fail halves the occupancy");
    act = mc_on_alloc_fail(&mc, 512UL * KIB, 1020UL);
    C((act & MC_ACT_CAP_CHANGED) && mc.l1_soft_cap == 256UL * KIB,
      "T8 alloc fail during cooldown with L1 > 0 still sheds");
    mc_on_alloc_fail(&mc, 256UL * KIB, 1030UL);
    mc_on_alloc_fail(&mc, 128UL * KIB, 1040UL);
    C(mc.l1_soft_cap == 64UL * KIB, "T8 64 KiB is not below the floor");
    mc_on_alloc_fail(&mc, 64UL * KIB, 1050UL);
    C(mc.l1_soft_cap == 0, "T8 repeated alloc fails reach 0");
    act = mc_on_alloc_fail(&mc, 0, 1060UL);
    C(act == MC_ACT_NONE && mc.alloc_fails == 6, "T8 alloc fail in cooldown with L1 = 0: counted, no step");
}

/* T9. Capacity deficit (CONSTRAINED): shed only the deficit, at most L1/2,
   after a dwell; a stationary deficit is shed once even when freed pages stay
   in the heap; V_eff falling by more than B allows one further bounded step. */
static void test_capacity_deficit(void)
{
    mc_ctrl mc;
    mc_snapshot sn;
    sw_u32 t = 1000UL, l1 = 6UL * MIB, h_ctrl = P233_H / 2UL, b;
    unsigned act;
    /* P233 profile, VCache at minimum, free 1 MiB: T = 6 + 1 - 2.08 MB */
    sn = make_sn(P233_P, 1UL * MIB, P233_CMIN, P233_CMIN, 4UL * MIB, 0, 10);
    mc_init(&mc, P233_A, P233_H, &sn, t);
    b = mc.dead_band;
    downs = 0;
    t += 1000UL;
    act = step1(&mc, &sn, l1, t);
    C(act == MC_ACT_NONE && mc.cap_streak == 1, "T9 one sample below: dwell starts, no change");
    t += 1000UL;
    act = step1(&mc, &sn, l1, t);
    C((act & MC_ACT_CAP_CHANGED) && mc.state == MC_CONSTRAINED
      && mc.l1_soft_cap == l1 + 1UL * MIB - h_ctrl && mc.clamps == 1 && mc.v_ref_set,
      "T9 dwell met: L_soft = T, shedding exactly the deficit");
    C(l1 - mc.l1_soft_cap > b, "T9 the deficit exceeds the dead band (the case that needs v_ref)");
    /* freed pages stay in the heap: V_eff unchanged, L1 now at the cap */
    l1 = mc.l1_soft_cap;
    feed(&mc, &sn, l1, &t, 600, 1000UL);
    C(downs == 1 && mc.clamps == 1, "T9 stationary deficit, pages retained: 10 min, no further shed");
    /* V_eff falls by more than B below v_ref: one further step, at most L1/2
       (the third sample still sees the occupancy before the trim) */
    sn.phys_free = 0;
    feed(&mc, &sn, l1, &t, 3, 1000UL);
    C(downs == 2 && mc.l1_soft_cap >= l1 / 2UL && mc.l1_soft_cap == l1 - h_ctrl,
      "T9 V_eff down by > B: one further bounded step");
    l1 = mc.l1_soft_cap;
    feed(&mc, &sn, l1, &t, 600, 1000UL);
    C(downs == 2 && mc.state == MC_CONSTRAINED && mc.escalations == 0,
      "T9 then stable; no evidence counted");
    /* pages returned: V_eff rises, capacity recovers to A */
    sn.phys_free = 20UL * MIB;
    feed(&mc, &sn, l1, &t, 60, 1000UL);
    C(mc.state == MC_NORMAL && mc.l1_soft_cap == P233_A, "T9 capacity returns: recovers to NORMAL");
    /* a shed is bounded by L1/2 even for a deficit larger than that */
    sn = make_sn(P233_P, 0, P233_CMIN, P233_CMIN, 4UL * MIB, 0, 10);
    mc_init(&mc, P233_A, P233_H, &sn, t);
    feed(&mc, &sn, 3UL * MIB, &t, 2, 1000UL);
    C(mc.l1_soft_cap == 3UL * MIB / 2UL, "T9 deficit 2.08 MB with L1 3 MiB: shed bounded by L1/2");
    /* one sample below and then above again: no clamp (dwell) */
    sn = make_sn(P233_P, 1UL * MIB, P233_CMIN, P233_CMIN, 4UL * MIB, 0, 10);
    mc_init(&mc, P233_A, P233_H, &sn, t);
    t += 1000UL;
    step1(&mc, &sn, 6UL * MIB, t);
    sn.phys_free = 20UL * MIB;
    t += 1000UL;
    step1(&mc, &sn, 6UL * MIB, t);
    C(mc.l1_soft_cap == P233_A && mc.cap_streak == 0, "T9 a single dip is not clamped");
}

/* T10. Idle recovery after an evidence step, samples at 1 s only: steps of
   max(256 KiB, A/8) every 4 calm samples, bounded by T, back to NORMAL; and
   recovery completes when the remaining gap to C_max is below B. */
static void test_idle_recovery(void)
{
    mc_ctrl mc;
    mc_snapshot sn = p233_sn(1UL * MIB, 40UL * MIB, 4UL * MIB, 10);
    sw_u32 t = 1000UL, t_ev, t_end = 0;
    int i;
    mc_init(&mc, P233_A, P233_H, &sn, t);
    sn.swap_in_use += 2UL * MIB;
    t += 1000UL;
    mc_update(&mc, &sn, 4UL * MIB, t, 0);
    C(mc.state == MC_PRESSURED && mc.l1_soft_cap == P233_A / 2UL, "T10 evidence step");
    t_ev = t;
    ups = downs = 0;
    for (i = 0; i < 120 && mc.state != MC_NORMAL; i++) {
        t += 1000UL;
        step1(&mc, &sn, 2UL * MIB, t);
        if (mc.state == MC_NORMAL)
            t_end = t;
    }
    C(mc.state == MC_NORMAL && mc.l1_soft_cap == P233_A && downs == 0 && ups == 4,
      "T10 idle recovery: 4 steps of A/8 from A/2 to NORMAL");
    C(t_end - t_ev <= 20000UL, "T10 recovery from A/2 within 20 s of idle sampling");
    printf("T10 idle recovery A/2 -> A: %lu ms, %u steps\n", (unsigned long)(t_end - t_ev), ups);

    /* from 0 to A: at most 8 steps, about 4 s each */
    mc.l1_soft_cap = 0;
    mc.state = MC_RECOVERING;
    mc.last_change_ms = t;
    ups = 0;
    t_ev = t;
    for (i = 0; i < 120 && mc.state != MC_NORMAL; i++) {
        t += 1000UL;
        step1(&mc, &sn, 0, t);
    }
    C(mc.state == MC_NORMAL && ups == 8 && t - t_ev <= 33000UL, "T10 from 0 to A: 8 steps within 33 s");
    printf("T10 idle recovery 0 -> A: %lu ms, %u steps\n", (unsigned long)(t - t_ev), ups);

    /* recovery bounded by T: VCache near minimum, T about 6 MB */
    sn = make_sn(P233_P, 4UL * MIB, P233_CMIN, P233_CMIN, 4UL * MIB, 0, 10);
    mc_init(&mc, P233_A, P233_H, &sn, t);
    mc.l1_soft_cap = 0;
    mc.state = MC_RECOVERING;
    feed(&mc, &sn, 4UL * MIB, &t, 120, 1000UL);
    C(mc.l1_soft_cap <= mc.last_t && mc.l1_soft_cap + mc.dead_band > mc.last_t
      && mc.state == MC_RECOVERING, "T10 recovery never exceeds T");

    /* gap to C_max smaller than B: still returns to NORMAL */
    sn = p233_sn(1UL * MIB, 40UL * MIB, 4UL * MIB, 10);
    mc_init(&mc, P233_A, P233_H, &sn, t);
    mc.l1_soft_cap = P233_A - 100UL * KIB;
    mc.state = MC_RECOVERING;
    feed(&mc, &sn, 1UL * MIB, &t, 6, 1000UL);
    C(mc.state == MC_NORMAL && mc.l1_soft_cap == P233_A, "T10 gap below B to C_max: recovers to NORMAL");
}

/* T11. Identical snapshots for 10 minutes after one evidence step: exactly
   one step; then recovery; no counter growth without change. */
static void test_no_repeat_without_evidence(void)
{
    mc_ctrl mc;
    mc_snapshot sn = p233_sn(1UL * MIB, 40UL * MIB, 4UL * MIB, 10);
    sw_u32 t = 1000UL;
    mc_init(&mc, P233_A, P233_H, &sn, t);
    sn.swap_in_use += 1536UL * KIB;
    sn.page_outs += 100UL;
    downs = 0;
    feed(&mc, &sn, 3UL * MIB, &t, 600, 1000UL);
    C(downs == 1 && mc.escalations == 1 && mc.state == MC_NORMAL,
      "T11 10 min of identical snapshots after one step: one step, then NORMAL");
}

/* T12. Oscillating load: swap +1.2 MiB, then back, every 10 s for 5 min;
   then calm. Steps never exceed evidence events; during calm, monotone
   recovery to NORMAL. */
static void test_oscillation(void)
{
    mc_ctrl mc;
    mc_snapshot sn = p233_sn(1UL * MIB, 40UL * MIB, 4UL * MIB, 10);
    sw_u32 t = 1000UL, base = 4UL * MIB;
    unsigned rises = 0;
    int i;
    mc_init(&mc, P233_A, P233_H, &sn, t);
    downs = ups = 0;
    for (i = 0; i < 300; i++) {
        t += 1000UL;
        if (i % 10 == 0) {
            sn.swap_in_use = base + 1200UL * KIB;
            rises++;
        } else if (i % 10 == 5) {
            sn.swap_in_use = base;
        }
        step1(&mc, &sn, 2UL * MIB, t);
    }
    C(mc.escalations <= rises && downs <= rises, "T12 steps <= evidence events");
    downs = 0;
    feed(&mc, &sn, 2UL * MIB, &t, 120, 1000UL);
    C(downs == 0 && mc.state == MC_NORMAL, "T12 calm after oscillation: monotone recovery to NORMAL");
    printf("T12 oscillation: %u rises, %lu steps, %lu recoveries\n", rises,
           (unsigned long)mc.escalations, (unsigned long)mc.recoveries);
}

/* T13. Low-memory profiles (16 MiB = 15,990 KiB, 32 MiB = 32,256 KiB), with
   A from caps_budget_compute: stationary scarcity at the VCache minimum gives
   CONSTRAINED with at most one bounded shed and never 0 while L1 > 0;
   genuine paging still sheds. */
static void test_low_memory_profiles(void)
{
    static const sw_u32 ptot[2] = { 15990UL * KIB, 32256UL * KIB };
    static const sw_u32 pcache[2] = { 5UL * MIB, 18UL * MIB };
    caps_over ov;
    int k;
    caps_over_none(&ov);
    for (k = 0; k < 2; k++) {
        const caps_profile *pf = caps_profile_for(0, ptot[k]);
        caps_budget b;
        mc_ctrl mc;
        mc_snapshot sn = make_sn(ptot[k], 2UL * MIB, pcache[k], 1UL * MIB, 1UL * MIB, 0, 10);
        sw_u32 t = 1000UL, l1, hc;
        caps_budget_compute(&b, ptot[k], mc_effective_avail(&sn, 0, 0), caps_other(pf, pf->draw_cap), &ov);
        C(b.budget > 1UL * MIB, "T13 profile has a non-zero budget at session start");
        mc_init(&mc, b.budget, b.headroom, &sn, t);
        hc = mc.h_ctrl;
        l1 = b.budget / 2UL;
        /* VCache shrinks to its minimum, free 300 KiB, stationary for 10 min */
        sn.cache_current = sn.cache_min;
        sn.phys_free = 300UL * KIB;
        downs = 0;
        feed(&mc, &sn, l1, &t, 2, 1000UL);
        C(downs <= 1 && mc.l1_soft_cap >= l1 / 2UL && mc.l1_soft_cap > 0,
          "T13 scarcity: at most one shed, bounded by L1/2");
        printf("T13 P %lu KiB: A %lu H %lu T %lu L1 %lu -> L_soft %lu (%s)\n", (unsigned long)(ptot[k] / KIB),
               (unsigned long)b.budget, (unsigned long)b.headroom, (unsigned long)mc.last_t, (unsigned long)l1,
               (unsigned long)mc.l1_soft_cap, mc_state_name(mc.state));
        {
            sw_u32 te = l1 + 300UL * KIB > hc ? l1 + 300UL * KIB - hc : 0;
            C(mc.state == MC_CONSTRAINED && downs == 1 && mc.l1_soft_cap == (te > l1 / 2UL ? te : l1 / 2UL),
              "T13 scarcity: CONSTRAINED, L_soft = max(T, L1/2) (one bounded shed)");
        }
        l1 = mc.l1_soft_cap < l1 ? mc.l1_soft_cap : l1;
        feed(&mc, &sn, l1, &t, 600, 1000UL);
        C(downs <= 1 && mc.l1_soft_cap > 0 && mc.escalations == 0,
          "T13 10 min stationary scarcity: never 0 without evidence");
        /* genuine paging: swap grows (cache depleted, qualifies at once) */
        sn.swap_in_use += 512UL * KIB;
        t += 1000UL;
        step1(&mc, &sn, l1, t);
        C(mc.state == MC_PRESSURED && mc.escalations == 1, "T13 genuine paging sheds");
    }
}

/* T14. Telemetry: a single invalid sample changes nothing; two make FULL
   DEGRADED (A/2, permanent); without counters (NONE) and with paging
   counters only, phys_free never sheds; allocation failure always does. */
static void test_telemetry_modes(void)
{
    mc_ctrl mc;
    mc_snapshot sn;
    unsigned act;
    sw_u32 t = 1000UL;

    sn = p233_sn(1UL * MIB, 40UL * MIB, 4UL * MIB, 10);
    mc_init(&mc, 8UL * MIB, P233_H, &sn, t);
    sn.read_failed = 1;
    t += 500UL;
    act = mc_update(&mc, &sn, 2UL * MIB, t, 0);
    C(act == MC_ACT_NONE && mc.state == MC_NORMAL && mc.monitor_errors == 1 && mc.invalid_samples == 1,
      "T14 single read failure tolerated and counted");
    sn.read_failed = 0;
    t += 500UL;
    mc_update(&mc, &sn, 2UL * MIB, t, 0);
    C(mc.monitor_errors == 0 && mc.state == MC_NORMAL, "T14 a valid sample clears the error run");
    sn.cache_reliable = 0;              /* reliability lost mid-session */
    t += 500UL;
    mc_update(&mc, &sn, 2UL * MIB, t, 0);
    t += 500UL;
    act = mc_update(&mc, &sn, 2UL * MIB, t, 0);
    C((act & MC_ACT_MONITOR_DEGRADED) && mc.state == MC_DEGRADED && mc.cache_enabled == 0
      && mc.l1_soft_cap == 4UL * MIB, "T14 2nd consecutive failure: DEGRADED, L_soft = A/2");
    sn.cache_reliable = 1;
    feed(&mc, &sn, 2UL * MIB, &t, 60, 1000UL);
    C(mc.state == MC_DEGRADED && mc.l1_soft_cap == 4UL * MIB, "T14 DEGRADED is permanent and capped at A/2");
    mc_on_alloc_fail(&mc, 2UL * MIB, t + 10UL);
    C(mc.l1_soft_cap == 1UL * MIB && mc.state == MC_DEGRADED, "T14 alloc fail in DEGRADED sheds");

    /* NONE: no counters at all; free 100 KiB for 10 min: no change */
    sn = p233_sn(100UL * KIB, 40UL * MIB, 4UL * MIB, 10);
    sn.cache_reliable = sn.paging_reliable = 0;
    mc_init(&mc, 8UL * MIB, P233_H, &sn, t);
    downs = 0;
    feed(&mc, &sn, 2UL * MIB, &t, 600, 1000UL);
    C(downs == 0 && mc.state == MC_NORMAL && mc.cache_enabled == 0, "T14 NONE: phys_free never sheds");
    mc_on_alloc_fail(&mc, 2UL * MIB, t + 10UL);
    C(mc.l1_soft_cap == 1UL * MIB && mc.state == MC_PRESSURED, "T14 NONE: alloc fail sheds");
    feed(&mc, &sn, 1UL * MIB, &t, 60, 1000UL);
    C(mc.l1_soft_cap == 1UL * MIB, "T14 NONE: no recovery while phys_free < 1 MiB (D5.2 gate)");
    sn.phys_free = 2UL * MIB;
    feed(&mc, &sn, 1UL * MIB, &t, 60, 1000UL);
    C(mc.state == MC_NORMAL, "T14 NONE: recovery with phys_free >= 1 MiB");

    /* PAGING_ONLY: no R_low; +600 KiB alone is not evidence, persistence or >= 1 MiB is */
    sn = p233_sn(100UL * KIB, 40UL * MIB, 4UL * MIB, 10);
    sn.cache_reliable = 0;
    mc_init(&mc, 8UL * MIB, P233_H, &sn, t);
    sn.swap_in_use += 600UL * KIB;
    downs = 0;
    feed(&mc, &sn, 2UL * MIB, &t, 10, 1000UL);
    C(downs == 0 && mc.state == MC_NORMAL, "T14 PAGING_ONLY: +600 KiB plateau is not evidence");
    sn.swap_in_use += 300UL * KIB;
    t += 1000UL;
    step1(&mc, &sn, 2UL * MIB, t);
    sn.swap_in_use += 300UL * KIB;
    t += 1000UL;
    step1(&mc, &sn, 2UL * MIB, t);
    C(downs == 1 && mc.state == MC_PRESSURED, "T14 PAGING_ONLY: persistent growth is evidence");
}

/* T15. Integer edges: A = 0, tiny A, L1 > T, V < H_ctrl, saturating T,
   32-bit wraparound of now_ms across dwell and cooldown, page-out wrap and
   reset. */
static void test_integer_edges(void)
{
    mc_ctrl mc;
    mc_snapshot sn = p233_sn(0, P233_CMIN, 4UL * MIB, 500UL);
    unsigned act;
    sw_u32 t;

    mc_init(&mc, 0, P233_H, &sn, 1000UL);
    downs = ups = 0;
    t = 1000UL;
    feed(&mc, &sn, 0, &t, 10, 1000UL);
    C(mc.l1_soft_cap == 0 && downs == 0 && ups == 0 && mc.last_t == 0, "T15 A = 0: inert, T = 0");
    C(mc_capacity(&mc, 0xFFFFFFFFUL, 0xFFFFFFFFUL) == 0, "T15 A = 0 caps T at 0");
    mc_init(&mc, 100UL * KIB, P233_H, &sn, 1000UL);
    C(mc_capacity(&mc, 0xFFFFFFFFUL, 0xFFFFFFFFUL) == 100UL * KIB, "T15 saturating T capped at C_max");
    C(mc_capacity(&mc, 0, 1UL * MIB) == 0, "T15 V < H_ctrl, L1 0: T = 0");
    feed(&mc, &sn, 50UL * KIB, &t, 20, 1000UL);
    C(downs == 0 && mc.l1_soft_cap == 100UL * KIB, "T15 cap below B: no capacity clamp");

    /* now_ms wraps between the dwell samples and inside the cooldown */
    sn = make_sn(P233_P, 1UL * MIB, P233_CMIN, P233_CMIN, 4UL * MIB, 0, 10);
    mc_init(&mc, P233_A, P233_H, &sn, 0xFFFFF000UL);
    t = 0xFFFFFC00UL;
    step1(&mc, &sn, 6UL * MIB, t);
    t = 0x00000200UL;                      /* 1536 ms later */
    act = step1(&mc, &sn, 6UL * MIB, t);
    C((act & MC_ACT_CAP_CHANGED) && mc.state == MC_CONSTRAINED, "T15 dwell across now_ms wraparound");
    sn = p233_sn(1UL * MIB, 40UL * MIB, 4UL * MIB, 10);
    mc_init(&mc, P233_A, P233_H, &sn, 0xFFFFF000UL);
    sn.swap_in_use += 2UL * MIB;
    mc_update(&mc, &sn, 2UL * MIB, 0xFFFFFC00UL, 1);
    sn.swap_in_use += 2UL * MIB;
    act = mc_update(&mc, &sn, 2UL * MIB, 0x00000100UL, 1);  /* 1280 ms: in cooldown */
    C(mc.escalations == 1 && !(act & MC_ACT_CAP_CHANGED), "T15 cooldown holds across wraparound");
    sn.swap_in_use += 2UL * MIB;
    mc_update(&mc, &sn, 2UL * MIB, 0x00000500UL, 1);        /* 2304 ms: expired */
    C(mc.escalations == 2, "T15 cooldown expires across wraparound");

    /* page-outs: backward reset re-anchors; 32-bit wrap +32 calm, +80 evidence */
    sn = p233_sn(1UL * MIB, 40UL * MIB, 4UL * MIB, 500UL);
    mc_init(&mc, P233_A, P233_H, &sn, 1000UL);
    sn.page_outs = 10UL;
    act = mc_update(&mc, &sn, 2UL * MIB, 2000UL, 0);
    C((act & MC_ACT_COUNTER_RESET) && mc.counter_resets == 1 && mc.state == MC_NORMAL && mc.po_ref == 10UL,
      "T15 backward page_outs re-anchors");
    sn.page_outs = 0xFFFFFFF0UL;
    mc_init(&mc, P233_A, P233_H, &sn, 1000UL);
    sn.page_outs = 0x00000010UL;
    act = mc_update(&mc, &sn, 2UL * MIB, 1500UL, 0);
    C(act == MC_ACT_NONE && mc.state == MC_NORMAL, "T15 page_outs wrap +32 calm");
    sn.page_outs = 0x00000040UL;
    act = mc_update(&mc, &sn, 2UL * MIB, 2000UL, 0);
    C((act & MC_ACT_CAP_CHANGED) && mc.last_reason == MC_TRIG_PAGEOUT, "T15 page_outs wrap +80 evidence");
}

/* ------------------------------------------- 6. large-copy guard behavior */

static void test_guard(void)
{
    mc_ctrl mc;
    mc_snapshot sn;
    unsigned act = 0;

    /* Cache-aware guard allows 2 MiB copy when free=3 MiB, V_eff=17 MiB, H=4 MiB */
    sn = make_sn(64UL * MIB, 3UL * MIB, 30UL * MIB, 2UL * MIB, 0, 16UL * MIB, 0);
    mc_init(&mc, 10UL * MIB, 4UL * MIB, &sn, 1000UL);
    C(mc_guard_allow(&mc, &sn, 2UL * MIB, 2UL * MIB, 1200UL, &act) == 1,
      "guard uses cache-aware V_eff without double-counting resident client memory");

    /* Guard refuses when V_eff - copy_size < H */
    sn.cache_current = 4UL * MIB; /* R=2 MiB -> V_eff = 3 + 1 = 4 MiB; 4 - 2 < 4 */
    C(mc_guard_allow(&mc, &sn, 2UL * MIB, 2UL * MIB, 1400UL, &act) == 0 && mc.guard_refusals == 1,
      "guard refuses when V_eff - size < H");

    /* Guard refuses under qualified swap evidence even when V_eff is high */
    sn.cache_current = 30UL * MIB;
    sn.swap_in_use = 1536UL * KIB;
    C(mc_guard_allow(&mc, &sn, 2UL * MIB, 2UL * MIB, 1600UL, &act) == 0
      && mc.state == MC_PRESSURED && (act & MC_ACT_CAP_CHANGED),
      "guard detects evidence, steps, and refuses the large copy");

    /* CONSTRAINED does not refuse by itself: only the availability check */
    sn = make_sn(P233_P, 8UL * MIB, P233_CMIN, P233_CMIN, 0, 0, 0);
    mc_init(&mc, P233_A, P233_H, &sn, 1000UL);
    mc.state = MC_CONSTRAINED;
    C(mc_guard_allow(&mc, &sn, 1UL * MIB, 2UL * MIB, 1500UL, &act) == 1,
      "guard in CONSTRAINED admits when V_eff - size >= H");

    /* Guard falls back to phys_free when DEGRADED */
    sn = make_sn(64UL * MIB, 3UL * MIB, 30UL * MIB, 2UL * MIB, 0, 16UL * MIB, 0);
    mc_init(&mc, 10UL * MIB, 4UL * MIB, &sn, 1000UL);
    sn.read_failed = 1;
    mc_update(&mc, &sn, 0, 1500UL, 0);
    mc_update(&mc, &sn, 0, 2000UL, 0);
    C(mc.state == MC_DEGRADED, "entered DEGRADED");
    sn.read_failed = 0;
    sn.cache_reliable = 0;
    sn.paging_reliable = 0;
    C(mc_guard_allow(&mc, &sn, 1UL * MIB, 0, 2500UL, &act) == 0,
      "DEGRADED guard uses phys_free (3 MiB - 1 MiB < H 4 MiB -> refused)");
    sn.phys_free = 6UL * MIB;
    C(mc_guard_allow(&mc, &sn, 1UL * MIB, 0, 3000UL, &act) == 1,
      "DEGRADED guard allows when phys_free - size >= H");
}

/* --------------------- 7. integrated memctrl + sw_session / sw_store trace */

typedef struct test_heap {
    unsigned long live;
} test_heap;

static void *th_alloc(void *u, sw_size n)
{
    test_heap *h = (test_heap *)u;
    void *p = malloc(n ? (size_t)n : 1);
    if (p)
        h->live += (unsigned long)n;
    return p;
}

static void th_free(void *u, void *p, sw_size n)
{
    test_heap *h = (test_heap *)u;
    if (!p)
        return;
    h->live -= (unsigned long)n;
    free(p);
}

static void feed_all(sw_session *s, const sw_u8 *buf, sw_u32 len)
{
    sw_size off = 0, used = 0;
    while (off < len) {
        int ev = sw_session_feed(s, buf + off, len - off, &used);
        off += used;
        if (ev == SW_EV_FATAL || ev == SW_EV_NEED_INPUT || ev == SW_EV_BUSY)
            break;
    }
}

static void w_reg(sw_writer *w, sw_u32 id, sw_u16 wi, sw_u16 hi, sw_u8 codec,
                  sw_u32 dsize, sw_u32 esize)
{
    sw_w_frame_begin(w, SW_OP_REGISTER_IMAGE);
    sw_w_u32(w, id);
    sw_w_u16(w, wi);
    sw_w_u16(w, hi);
    sw_w_u8(w, SW_PF_PAL8);
    sw_w_u8(w, codec);
    sw_w_u16(w, 0);
    sw_w_u32(w, dsize);
    sw_w_u32(w, esize);
    sw_w_frame_end(w);
}

static void w_data(sw_writer *w, sw_u32 id, const sw_u8 *p, sw_u32 n)
{
    sw_u32 off = 0;
    while (off < n) {
        sw_u32 k = n - off > 30000UL ? 30000UL : n - off;
        sw_w_frame_begin(w, SW_OP_IMAGE_DATA);
        sw_w_u32(w, id);
        sw_w_u32(w, off);
        sw_w_bytes(w, p + off, k);
        sw_w_frame_end(w);
        off += k;
    }
}

static void w_doc_begin(sw_writer *w, sw_u32 rev, sw_u32 cost)
{
    sw_w_frame_begin(w, SW_OP_BEGIN_DOCUMENT);
    sw_w_u32(w, rev);
    sw_w_u32(w, 640UL * 64UL);
    sw_w_u32(w, 2000UL * 64UL);
    sw_w_u32(w, 0xFFFFFFUL);
    sw_w_u16(w, 0);
    sw_w_u32(w, cost);
    sw_w_u16(w, 0);
    sw_w_u16(w, 0);
    sw_w_frame_end(w);
}

static void w_doc_draw_end(sw_writer *w, sw_u32 rev, const sw_u32 *ids, int nid, sw_u32 *oid)
{
    int i;
    for (i = 0; i < nid; i++) {
        sw_u32 id = (*oid)++;
        sw_w_frame_begin(w, SW_OP_DRAW_IMAGE);
        sw_w_u32(w, id);
        sw_w_u32(w, 0);
        sw_w_u32(w, id);
        sw_w_u8(w, 0);
        sw_w_u32(w, ids[i]);
        sw_w_u32(w, 0);
        sw_w_u32(w, (sw_u32)i * 300UL * 64UL);
        sw_w_u32(w, 256UL * 64UL);
        sw_w_u32(w, 256UL * 64UL);
        sw_w_frame_end(w);
    }
    sw_w_frame_begin(w, SW_OP_END_DOCUMENT);
    sw_w_u32(w, rev);
    sw_w_u32(w, (sw_u32)nid);
    sw_w_u32(w, 0);
    sw_w_frame_end(w);
}

/* Valid raw stored-block zlib stream of 65,536 zero bytes (256x256 PAL8).
 * Built with two 32,768-byte stored blocks + Adler-32(65536 zero bytes = 0x000F0001). */
static sw_u32 make_deflate_zero_64k(sw_u8 *out)
{
    sw_u32 p = 0;
    out[p++] = 0x78; out[p++] = 0x01;
    out[p++] = 0x00;
    out[p++] = 0x00; out[p++] = 0x80; out[p++] = 0xFF; out[p++] = 0x7F;
    memset(out + p, 0, 32768); p += 32768;
    out[p++] = 0x01;
    out[p++] = 0x00; out[p++] = 0x80; out[p++] = 0xFF; out[p++] = 0x7F;
    memset(out + p, 0, 32768); p += 32768;
    out[p++] = 0x00; out[p++] = 0x0F; out[p++] = 0x00; out[p++] = 0x01;
    return p;
}

static void test_integrated_store(void)
{
    static sw_u8 stream[300UL * KIB];
    static sw_u8 zbuf[70UL * KIB];
    static sw_u8 rawbuf[64UL * KIB];
    test_heap th;
    sw_allocator al;
    sw_session s;
    sw_session_params p;
    im_env im;
    sw_writer w;
    sw_u32 l1_before;
    mc_ctrl mc;
    mc_snapshot sn;
    sw_u32 zlen = make_deflate_zero_64k(zbuf);
    sw_u32 ids[3] = { 1, 2, 3 };
    sw_u32 ids2[2] = { 1, 3 };
    sw_u32 oid = 1;
    sw_draw dr;
    sw_response rp;
    unsigned act;
    sw_u32 t = 1000UL;
    int i, reports;

    memset(&th, 0, sizeof(th));
    memset(rawbuf, 7, sizeof(rawbuf));
    al.alloc = th_alloc;
    al.free = th_free;
    al.user = &th;

    sw_session_params_default(&p);
    p.dec.preamble = 0;
    p.dec.strict = 1;
    p.dec.max_message = 65536UL;
    p.dec.features = SW_FEATURE_BIT(SW_FEAT_IMAGE_DEFLATE);
    p.dec.offered = p.dec.features;
    p.dec.pixel_format = SW_PF_PAL8;
    p.dec.offered_formats = SW_FORMAT_BIT(SW_PF_PAL8);
    p.dec.max_encoded = 256UL * KIB;
    p.dec.max_decoded = 256UL * KIB;
    p.palette = 256;
    p.mem_limit = 2UL * MIB;
    p.mem_granule = 8;
    p.mem_overhead = 8;
    p.max_images = 16;
    p.image_budget = 512UL * KIB;
    p.decode_reserve = 64UL * KIB;
    p.ws_max = 64UL * KIB;
    p.store = 1;

    memset(&im, 0, sizeof(im));
    im.granule = 8;
    im.overhead = 8;
    im_sink(&im, &p.sink);
    im_copy_ops(&im, &p.copy);

    C(sw_session_init(&s, &al, &p) == SW_OK, "integrated session init");

    sn = make_sn(64UL * MIB, 8UL * MIB, 20UL * MIB, 2UL * MIB, 0, 16UL * MIB, 0);
    mc_init(&mc, p.image_budget, 4UL * MIB, &sn, t);

    /* Doc 1 with 2 DEFLATE images (64 KiB decoded each) + 1 RAW (64 KiB) */
    sw_w_init(&w, stream, sizeof(stream), 65536UL);
    w_doc_begin(&w, 1, 96);
    w_reg(&w, 1, 256, 256, SW_CODEC_DEFLATE, 64UL * KIB, zlen);
    w_data(&w, 1, zbuf, zlen);
    w_reg(&w, 2, 256, 256, SW_CODEC_DEFLATE, 64UL * KIB, zlen);
    w_data(&w, 2, zbuf, zlen);
    w_reg(&w, 3, 256, 256, SW_CODEC_RAW, 64UL * KIB, 64UL * KIB);
    w_data(&w, 3, rawbuf, 64UL * KIB);
    w_doc_draw_end(&w, 1, ids, 3, &oid);
    C(sw_w_status(&w) == SW_OK, "integrated test stream built");

    feed_all(&s, stream, w.len);
    C(s.stopped == 0 && s.live == 3 && s.image_used.lo > 190UL * KIB,
      "all 3 images (2 DEFLATE + 1 RAW) registered in U");

    /* Paint 1: decode both DEFLATE images (L = 128 KiB + overhead); RAW stays in U */
    sw_paint_begin(&s);
    sw_paint_want(&s, 1);
    sw_paint_want(&s, 2);
    sw_paint_want(&s, 3);
    sw_paint_prepare(&s);
    sw_paint_get(&s, 1, &dr); C(dr.kind == SW_DRAW_PIXELS, "img 1 decoded");
    sw_paint_get(&s, 2, &dr); C(dr.kind == SW_DRAW_PIXELS, "img 2 decoded");
    sw_paint_get(&s, 3, &dr); C(dr.kind == SW_DRAW_PIXELS, "img 3 RAW available");
    C(s.l1_used >= 128UL * KIB && s.image_used.lo + s.l1_used <= p.image_budget,
      "hard invariant U + L <= A holds");

    /* Evidence INSIDE the active paint (as from the large-copy guard): the cap
       halves (a limit, A/2, above the occupancy) and the one-shot trim to L1/2
       is deferred; pinned images stay intact (T16) */
    t += 500UL;
    sn.swap_in_use = 1536UL * KIB;
    l1_before = s.l1_used;
    act = mc_update(&mc, &sn, s.l1_used, t, 0);
    C((act & MC_ACT_CAP_CHANGED) && (act & MC_ACT_TRIM_L1) && mc.l1_soft_cap == p.image_budget / 2UL
      && mc.trim_target == l1_before / 2UL, "T16 evidence: L_soft = A/2, trim target L1/2");
    sw_store_set_l1_cap(&s, mc.l1_soft_cap);
    sw_store_trim_l1(&s, mc.trim_target);
    C(s.l1_trim_pending == 1 && s.l1_used == l1_before && s.l1_trim_target == l1_before / 2UL,
      "T16 pinned images NOT evicted during active paint; trim target kept");

    /* End paint: the deferred trim honours the one-shot target, below the cap */
    sw_paint_end(&s);
    while (sw_paint_report(&s, &rp)) {
    }
    C(s.l1_trim_pending == 0 && s.l1_used <= l1_before / 2UL && s.stats.soft_evictions >= 1
      && s.l1_soft_cap == p.image_budget / 2UL && s.l1_trim_target == 0xFFFFFFFFUL,
      "T16 deferred trim reaches the one-shot target at sw_paint_end; the cap stays a limit");
    C(sw_store_check(&s) == 0, "T16 store invariants after the deferred trim");
    C(s.image_used.lo > 190UL * KIB && s.live == 3, "server-managed L2 and RAW untouched");

    /* Force L_soft = 0 via alloc failures -> both DEFLATE copies evicted, RAW still renders */
    mc_on_alloc_fail(&mc, s.l1_used, t + 10UL);
    sw_store_set_l1_cap(&s, mc.l1_soft_cap);
    C(mc.l1_soft_cap == 0 && s.l1_used == 0, "L_soft = 0 evicts all L1");

    /* Paint 2 under L_soft = 0: DEFLATE images soft-refused (dedup report once), RAW still draws */
    sw_paint_begin(&s);
    sw_paint_want(&s, 1);
    sw_paint_want(&s, 3);
    sw_paint_prepare(&s);
    sw_paint_get(&s, 1, &dr); C(dr.kind == SW_DRAW_PLACEHOLDER, "DEFLATE soft-refused under L_soft=0");
    sw_paint_get(&s, 3, &dr); C(dr.kind == SW_DRAW_PIXELS, "RAW unaffected under L_soft=0");
    sw_paint_end(&s);
    reports = 0;
    while (sw_paint_report(&s, &rp)) {
        reports++;
        C(rp.code == SW_ERR_DECODE_NO_MEMORY && rp.subject == 1, "DECODE_NO_MEMORY report for img 1");
    }
    C(reports == 1 && s.stats.soft_refusals == 1 && s.released.lo > 0,
      "single deduplicated report, soft_refusals=1, real L1 evictions recorded in s->released");

    /* Paint 3 while still L_soft = 0: skipped without re-decode or duplicate report */
    sw_paint_begin(&s);
    sw_paint_want(&s, 1);
    sw_paint_prepare(&s);
    sw_paint_end(&s);
    reports = 0;
    while (sw_paint_report(&s, &rp))
        reports++;
    C(reports == 0 && s.stats.skipped >= 1, "no continuous retry or duplicate report while L_soft=0");

    /* Unregistering an L2 image (U changes via doc 2 + FREE_IMAGE 2) MUST NOT reset L_soft */
    sw_w_init(&w, stream, sizeof(stream), 65536UL);
    w_doc_begin(&w, 2, 64);
    w_doc_draw_end(&w, 2, ids2, 2, &oid);
    sw_w_frame_begin(&w, SW_OP_FREE_IMAGE);
    sw_w_u32(&w, 2);
    sw_w_frame_end(&w);
    feed_all(&s, stream, w.len);
    C(s.stopped == 0 && s.live == 2 && s.l1_soft_cap == 0 && mc.l1_soft_cap == 0,
      "U change does not reset L_soft");

    /* Re-trigger soft refusal on doc 2 under L_soft = 0 so recovery retry is tested with ZERO released growth */
    sw_paint_begin(&s);
    sw_paint_want(&s, 1);
    sw_paint_prepare(&s);
    sw_paint_get(&s, 1, &dr); C(dr.kind == SW_DRAW_PLACEHOLDER, "img 1 still refused under L_soft=0 on doc 2");
    sw_paint_end(&s);
    while (sw_paint_report(&s, &rp)) {
    }

    /* Recovery: calm samples step L_soft back up >= 64 KiB -> img 1 retries with ZERO released growth */
    {
        sw_u32 rel_lo = s.released.lo, rel_hi = s.released.hi;
        t += 2500UL;
        sn.swap_in_use = 512UL * KIB;
        for (i = 0; i < 6 && mc.l1_soft_cap < 80UL * KIB; i++, t += 500UL) {
            act = mc_update(&mc, &sn, s.l1_used, t, 0);
            if (act & MC_ACT_CAP_CHANGED)
                sw_store_set_l1_cap(&s, mc.l1_soft_cap);
        }
        C(mc.l1_soft_cap >= 256UL * KIB && s.l1_soft_cap == mc.l1_soft_cap,
          "recovery raised L_soft above decoded image size");
        C(sw_store_soft_retry_due(&s) == 1, "T16 recovery makes the soft-refused image due (repaint)");
        C(s.released.lo == rel_lo && s.released.hi == rel_hi,
          "soft-cap recovery does not fabricate s->released");
    }

    sw_paint_begin(&s);
    sw_paint_want(&s, 1);
    sw_paint_prepare(&s);
    sw_paint_get(&s, 1, &dr);
    C(dr.kind == SW_DRAW_PIXELS, "soft-refused image retries and decodes after L_soft recovery");
    sw_paint_end(&s);
    while (sw_paint_report(&s, &rp)) {
    }
    C(sw_store_soft_retry_due(&s) == 0 && sw_store_check(&s) == 0,
      "T16 nothing left due after the retry; store invariants hold");

    /* Negotiated hard limits immutable throughout */
    C(s.prm.image_budget == p.image_budget && s.prm.decode_reserve == p.decode_reserve,
      "negotiated LIMITS immutable throughout session");

    sw_session_release(&s);
    C(th.live == 0, "integrated session releases all heap memory cleanly");
}

int main(void)
{
    test_kappa_and_profiles();
    test_reliability_and_validation();
    test_stationary_low_free();
    test_d6_replay();
    test_cache_shrinking_growth();
    test_genuine_pressure();
    test_isolated_swap_and_drift();
    test_large_swap();
    test_pageouts();
    test_alloc_fail();
    test_capacity_deficit();
    test_idle_recovery();
    test_no_repeat_without_evidence();
    test_oscillation();
    test_low_memory_profiles();
    test_telemetry_modes();
    test_integer_edges();
    test_guard();
    test_integrated_store();
    printf("test_memctrl: %u checks, %u failed\n", checks, fails);
    return fails ? 1 : 0;
}
