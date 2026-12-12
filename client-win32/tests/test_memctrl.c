/* Host synthetic-trace tests for Strategy E memory budgeting and adaptive
 * pressure control (D5.2; docs/d/D5-WIN9X-MEMORY.md §13). C89. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "splitweb.h"
#include "caps.h"
#include "imgmem.h"
#include "palcore.h"
#include "memctrl.h"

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

/* --------------------- 3. historical swap, delayed growth, settled plateau */

static void test_swap_lifecycle(void)
{
    mc_ctrl mc;
    mc_snapshot sn;
    unsigned act;
    sw_u32 t = 10000UL;
    int i;

    /* Session starts with 4 MiB historical swap already occupied */
    sn = make_sn(64UL * MIB, 8UL * MIB, 30UL * MIB, 2UL * MIB, 4UL * MIB, 32UL * MIB, 100);
    mc_init(&mc, 8UL * MIB, 4UL * MIB, &sn, t);
    C(mc.swap_init == 4UL * MIB && mc.swap_ref == 4UL * MIB && mc.state == MC_NORMAL,
      "historical swap anchored at init");

    /* Small noise (+192 KiB <= 256 KiB): no trigger */
    t += 500UL;
    sn.swap_in_use = 4UL * MIB + 192UL * KIB;
    act = mc_update(&mc, &sn, 4UL * MIB, t, 0);
    C(act == MC_ACT_NONE && mc.state == MC_NORMAL, "swap +192 KiB does not trigger");

    /* Delayed D5.1-style burst: +640 KiB -> triggers escalation 1 */
    t += 500UL;
    sn.swap_in_use = 4UL * MIB + 640UL * KIB;
    act = mc_update(&mc, &sn, 4UL * MIB, t, 0);
    C((act & MC_ACT_CAP_CHANGED) && (act & MC_ACT_STATE_CHANGED), "swap +640 KiB escalates");
    C(mc.state == MC_PRESSURED && mc.l1_soft_cap == 2UL * MIB && mc.last_reason == MC_TRIG_SWAP,
      "L_soft halves from l1_used (4 -> 2 MiB)");

    /* In-flight growth during 2 s cooldown: +1536 KiB then +1856 KiB, then settles */
    t += 500UL;
    sn.swap_in_use = 4UL * MIB + 1536UL * KIB;
    act = mc_update(&mc, &sn, 2UL * MIB, t, 0);
    C(act == MC_ACT_NONE && mc.escalations == 1, "in-flight swap during cooldown suppressed");

    t += 500UL;
    sn.swap_in_use = 4UL * MIB + 1856UL * KIB;
    act = mc_update(&mc, &sn, 2UL * MIB, t, 0);
    C(act == MC_ACT_NONE && mc.escalations == 1, "in-flight swap at +1000 ms suppressed");

    t += 500UL;
    /* Settled at 4 MiB + 1856 KiB */
    act = mc_update(&mc, &sn, 2UL * MIB, t, 0);
    C(act == MC_ACT_NONE && mc.escalations == 1, "settled swap at +1500 ms");

    /* Cooldown expires at +2000 ms while swap is still elevated & settled: MUST NOT re-trigger! */
    t += 500UL;
    act = mc_update(&mc, &sn, 2UL * MIB, t, 0);
    C(act == MC_ACT_NONE && mc.escalations == 1 && mc.swap_ref == 4UL * MIB + 1856UL * KIB,
      "settled elevated swap absorbed at cooldown expiry without re-triggering");

    /* Recovery proceeds all the way to NORMAL even while swap stays at 4 MiB + 1856 KiB! */
    for (i = 0; i < 40 && mc.state != MC_NORMAL; i++) {
        t += 500UL;
        mc_update(&mc, &sn, 2UL * MIB, t, 0);
    }
    C(mc.state == MC_NORMAL && mc.l1_soft_cap == 8UL * MIB && mc.recoveries >= 6,
      "gradual additive recovery reaches NORMAL despite stabilized elevated swap");

    /* Swap drops to 1 MiB -> swap_ref tracks downward immediately */
    t += 500UL;
    sn.swap_in_use = 1UL * MIB;
    mc_update(&mc, &sn, 2UL * MIB, t, 0);
    C(mc.swap_ref == 1UL * MIB, "swap_ref lowers when swap_in_use falls");

    /* Subsequent +320 KiB growth from lowered floor triggers immediately */
    t += 500UL;
    sn.swap_in_use = 1UL * MIB + 320UL * KIB;
    act = mc_update(&mc, &sn, 2UL * MIB, t, 0);
    C((act & MC_ACT_CAP_CHANGED) && mc.state == MC_PRESSURED && mc.l1_soft_cap == 1UL * MIB,
      "growth from lowered swap_ref triggers");
}

/* -------------------- 4. page-outs, low-free vs VCache shrink, alloc fail */

static void test_secondary_triggers_and_hysteresis(void)
{
    mc_ctrl mc;
    mc_snapshot sn;
    unsigned act;
    sw_u32 t = 1000UL;

    sn = make_sn(64UL * MIB, 8UL * MIB, 30UL * MIB, 2UL * MIB, 0, 16UL * MIB, 10);
    mc_init(&mc, 4UL * MIB, 4UL * MIB, &sn, t);

    /* Secondary signal: page_outs +64 does not trigger, +65 does */
    t += 500UL;
    sn.page_outs = 74;
    act = mc_update(&mc, &sn, 4UL * MIB, t, 0);
    C(act == MC_ACT_NONE && mc.state == MC_NORMAL, "page_outs +64 below threshold");
    t += 500UL;
    sn.page_outs = 75;
    act = mc_update(&mc, &sn, 4UL * MIB, t, 0);
    C((act & MC_ACT_CAP_CHANGED) && mc.last_reason == MC_TRIG_PAGEOUT && mc.l1_soft_cap == 2UL * MIB,
      "page_outs +65 triggers escalation");

    /* Near-zero free RAM while VCache IS shrinking (> 64 KiB/sample): NO trigger */
    sn = make_sn(64UL * MIB, 256UL * KIB, 20UL * MIB, 2UL * MIB, 0, 16UL * MIB, 0);
    mc_init(&mc, 4UL * MIB, 4UL * MIB, &sn, 1000UL);
    t = 1500UL;
    sn.cache_current = 19UL * MIB;
    act = mc_update(&mc, &sn, 2UL * MIB, t, 0);
    C(act == MC_ACT_NONE && mc.low_free_streak == 0, "low free with shrinking cache does not trigger");
    t = 2000UL;
    sn.cache_current = 18UL * MIB;
    act = mc_update(&mc, &sn, 2UL * MIB, t, 0);
    C(act == MC_ACT_NONE && mc.state == MC_NORMAL, "continued shrinking cache stays NORMAL");

    /* Now VCache stops shrinking at low free RAM: dwell >= 1000 ms triggers */
    t = 2500UL;
    act = mc_update(&mc, &sn, 2UL * MIB, t, 0);
    C(act == MC_ACT_NONE && mc.low_free_streak == 1, "low free sample 1 starts dwell");
    t = 3000UL;
    act = mc_update(&mc, &sn, 2UL * MIB, t, 0);
    C(act == MC_ACT_NONE && mc.low_free_streak == 2, "500 ms dwell < 1000 ms not yet triggered");
    t = 3500UL;
    act = mc_update(&mc, &sn, 2UL * MIB, t, 0);
    C((act & MC_ACT_CAP_CHANGED) && mc.last_reason == MC_TRIG_LOW_FREE && mc.state == MC_PRESSURED,
      "sustained low free with non-shrinking cache triggers at 1000 ms");

    /* Allocation failure bypasses sampling interval and steps down to 0 */
    act = mc_on_alloc_fail(&mc, 1UL * MIB, t + 10UL);
    C((act & MC_ACT_CAP_CHANGED) && mc.l1_soft_cap == 512UL * KIB && mc.alloc_fails == 1,
      "alloc fail immediately halves L_soft even during cooldown when l1_used > 0");
    mc_on_alloc_fail(&mc, 512UL * KIB, t + 20UL);
    mc_on_alloc_fail(&mc, 256UL * KIB, t + 30UL);
    mc_on_alloc_fail(&mc, 128UL * KIB, t + 40UL);
    mc_on_alloc_fail(&mc, 64UL * KIB, t + 50UL);
    C(mc.l1_soft_cap == 0, "repeated alloc fail steps L_soft all the way to 0");

    /* Hysteresis: recovery step -> MC_RECOVERING, then pressure spike -> MC_PRESSURED */
    sn = make_sn(64UL * MIB, 6UL * MIB, 20UL * MIB, 2UL * MIB, 0, 16UL * MIB, 0);
    t += 3000UL;
    mc_update(&mc, &sn, 0, t, 0);
    t += 500UL; mc_update(&mc, &sn, 0, t, 0);
    t += 500UL; mc_update(&mc, &sn, 0, t, 0);
    t += 500UL; act = mc_update(&mc, &sn, 0, t, 0);
    C(mc.state == MC_RECOVERING && mc.l1_soft_cap == 512UL * KIB,
      "4 calm samples step 0 -> 512 KiB (A/8) into RECOVERING");
    t += 500UL;
    sn.swap_in_use = 512UL * KIB;
    act = mc_update(&mc, &sn, 512UL * KIB, t, 0);
    C(mc.state == MC_PRESSURED && mc.l1_soft_cap == 256UL * KIB && mc.stable_samples == 0,
      "pressure during RECOVERING returns to PRESSURED");
}

/* --------------------- 5. reset, 32-bit wraparound, monitoring degradation */

static void test_reset_wrap_and_degraded(void)
{
    mc_ctrl mc;
    mc_snapshot sn;
    unsigned act;

    /* Counter reset (backward page_outs) */
    sn = make_sn(64UL * MIB, 8UL * MIB, 20UL * MIB, 2UL * MIB, 0, 16UL * MIB, 500UL);
    mc_init(&mc, 8UL * MIB, 4UL * MIB, &sn, 0xFFFFFE00UL);
    sn.page_outs = 10UL;
    /* Also tests 32-bit now_ms wraparound: 0x00000100 - 0xFFFFFE00 = 0x300 = 768 ms >= 500 ms */
    C(mc_should_sample(&mc, 0x00000100UL) == 1, "now_ms 32-bit wraparound sampling gate");
    act = mc_update(&mc, &sn, 2UL * MIB, 0x00000100UL, 0);
    C((act & MC_ACT_COUNTER_RESET) && mc.counter_resets == 1 && mc.state == MC_NORMAL
      && mc.po_ref == 10UL, "backward page_outs re-anchors without false panic");

    /* 32-bit page_outs wraparound: small delta calm, large delta triggers */
    sn.page_outs = 0xFFFFFFF0UL;
    mc_init(&mc, 8UL * MIB, 4UL * MIB, &sn, 1000UL);
    sn.page_outs = 0x00000010UL; /* delta = 32 <= 64 */
    act = mc_update(&mc, &sn, 2UL * MIB, 1500UL, 0);
    C(act == MC_ACT_NONE && mc.state == MC_NORMAL, "page_outs wrap +32 stays NORMAL");
    sn.page_outs = 0x00000040UL; /* delta = 80 > 64 */
    act = mc_update(&mc, &sn, 2UL * MIB, 2000UL, 0);
    C((act & MC_ACT_CAP_CHANGED) && mc.last_reason == MC_TRIG_PAGEOUT,
      "page_outs wrap +80 triggers escalation");

    /* Monitoring failure: 1 error tolerated, 2 consecutive -> MC_DEGRADED */
    sn = make_sn(64UL * MIB, 8UL * MIB, 20UL * MIB, 2UL * MIB, 0, 16UL * MIB, 0);
    mc_init(&mc, 8UL * MIB, 4UL * MIB, &sn, 1000UL);
    sn.read_failed = 1;
    act = mc_update(&mc, &sn, 2UL * MIB, 1500UL, 0);
    C(act == MC_ACT_NONE && mc.state == MC_NORMAL && mc.monitor_errors == 1,
      "single read failure tolerated");
    act = mc_update(&mc, &sn, 2UL * MIB, 2000UL, 0);
    C((act & MC_ACT_MONITOR_DEGRADED) && mc.state == MC_DEGRADED && mc.cache_enabled == 0
      && mc.l1_soft_cap == 4UL * MIB, "2nd consecutive failure enters DEGRADED and caps L_soft at A/2");

    /* Even if snapshots later recover to phys_free-only, DEGRADED never exceeds A/2 */
    sn.read_failed = 0;
    sn.cache_reliable = 0;
    sn.paging_reliable = 0;
    mc_on_alloc_fail(&mc, 2UL * MIB, 2500UL);
    C(mc.l1_soft_cap == 1UL * MIB && mc.state == MC_DEGRADED, "alloc fail during DEGRADED drops L_soft");
    {
        sw_u32 t = 5000UL;
        int i;
        for (i = 0; i < 40; i++, t += 500UL)
            mc_update(&mc, &sn, 1UL * MIB, t, 0);
    }
    C(mc.state == MC_DEGRADED && mc.l1_soft_cap == 4UL * MIB,
      "DEGRADED recovery caps conservatively at A/2");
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

    /* Guard refuses under active swap pressure even when V_eff is high */
    sn.cache_current = 30UL * MIB;
    sn.swap_in_use = 512UL * KIB;
    C(mc_guard_allow(&mc, &sn, 2UL * MIB, 2UL * MIB, 1600UL, &act) == 0
      && mc.state == MC_PRESSURED && (act & MC_ACT_CAP_CHANGED),
      "guard detects active pressure, escalates, and refuses large copy");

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

    /* Pressure hits INSIDE active paint: trim MUST be deferred (pinned images stay intact!) */
    t += 500UL;
    sn.swap_in_use = 512UL * KIB;
    act = mc_update(&mc, &sn, s.l1_used, t, 0);
    C((act & MC_ACT_CAP_CHANGED) && mc.l1_soft_cap == s.l1_used / 2UL, "pressure drops L_soft");
    sw_store_set_l1_cap(&s, mc.l1_soft_cap);
    C(s.l1_trim_pending == 1 && s.l1_used >= 128UL * KIB,
      "pinned images NOT evicted during active paint");

    /* End paint: deferred trim runs safely, evicting 1 unpinned DEFLATE copy while RAW stays */
    sw_paint_end(&s);
    while (sw_paint_report(&s, &rp)) {
    }
    C(s.l1_trim_pending == 0 && s.l1_used <= mc.l1_soft_cap && s.stats.soft_evictions >= 1,
      "deferred trim evicts unpinned L1 at sw_paint_end");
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
    test_swap_lifecycle();
    test_secondary_triggers_and_hysteresis();
    test_reset_wrap_and_degraded();
    test_guard();
    test_integrated_store();
    printf("test_memctrl: %u checks, %u failed\n", checks, fails);
    return fails ? 1 : 0;
}
