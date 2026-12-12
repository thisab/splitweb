# D5: Windows 9x memory availability and the image budget

Status: D5.1 accepted and Strategy E approved with D5.2 refinements (2026-12-12). The finalized
numeric specification is in §13 (written before implementation). The original policy stays as the
automatic fallback whenever cache or paging counters are unavailable or unreliable. D5.2 was
implemented and validated (§14), independently reviewed and corrected (§15, D-154), and D5 closed
on 2026-12-12.

This document keeps five kinds of statement apart, and labels each:
- **[doc]** verified against Microsoft documentation;
- **[hist]** historical community observations (not technical evidence);
- **[hw]** measured on the project's physical test machine;
- **[hyp]** hypotheses and inferences not yet shown;
- **[prop]** proposed changes, for review.

## 1. Summary

- **[hw]** On the Pentium MMX 233 (Windows 98, 65,020 KiB), `GlobalMemoryStatus().dwAvailPhys`
  equals the VMM's free-page counter (System Monitor "Unused physical memory",
  `VMM\cpgFree`) exactly, in all 25 samples of job `20261212-044220-76beaae0`. It does not
  include the disk cache.
- **[hw]** At about 19.5 h of uptime the disk cache (VCache) held **38.0 MiB** of the 63.5 MiB
  of RAM, against 8.3 MiB free. The memory actually held by programs and the system (allocated
  memory minus the cache) was about 23.4 MiB, and nothing was in the swap file.
- **[hw]** A complete client run retained no memory after exit apart from 136 KiB of growth in
  the cache. Two runs of a minimal control process changed free memory by −12 KiB and 0.
- **Conclusion.** The fall in available memory seen across D1–D4 (from about 23 MB to 7 MB in
  one day) is the expected growth of the disk cache, not application retention. The image
  budget reads `dwAvailPhys` as the memory the client can use. That is wrong on Windows 9x: it
  ignores cache memory that the system frees on demand by design. As a result, a normal
  Windows 98 machine that has done some file I/O drops to tier 0 (no images).
- **[hw] D5.1 VCache reclamation experiment (`job 20261212-070956-083cd965`, §11):** at 22.0 h
  uptime (`cpgFree = 7.23 MiB`, `cpgDiskcache = 39.09 MiB`, reclaimable `R = 36.61 MiB`),
  committing and touching 15.0 MiB in 512 KiB increments completed in 745 ms, shrinking VCache by
  7.73 MiB (`~25 ms` per 512 KiB vs `~10.3 ms` from free RAM) with **0 synchronous page-outs and
  0 swapfile use during growth**. However, holding 15.0 MiB with `cpgFree = 0` caused Windows 98
  to expand `cpgSwapfile` (16 → 32 MiB) and asynchronously back 1.86 MiB into `cpgSwapfileInUse`
  starting ~1.5 s into hold **without incrementing `VMM\cPageOuts`** (delta 0). Full release
  immediately returned `cpgFree` to 15.01 MiB and dropped `cpgSwapfileInUse` to 256 KiB;
  responsiveness (`Sleep(1)` median 4.995 vs 4.990 ms) did not degrade. A recommended hybrid
  memory-budget policy (Strategy E, §12) awaits architectural review.

## 2. The current policy and why it fails

`docs/IMAGES.md` §4.1: `A_safe = min(0.30 P, V − O − W_max − H)`, where V is `dwAvailPhys`, read
once per session before the first image is allocated. The swap guard (§4.8) reads
`dwAvailPhys` again before any decoded copy of 1 MiB or more. On the 64 MiB machine, O is
3,631,104 B, W_max is 393,216 B and H is 4,161,280 B (P/16). Tier 1 therefore needs
V ≥ O + W_max + H + A_min = 8,185,600 + 131,072 = 8,316,672 B (7.93 MiB).

| Run (P233) | V at session start (KiB) | A |
|---|---:|---|
| checkpoint B, 2026-12-09 | 22,116 (system available at start) | (0.3 client) |
| C2g smokes, 2026-12-11 morning | 21,952–22,976 | 13.6–15.0 MiB |
| D1 jobs | 13,880–16,548 | 5.7–8.4 MiB |
| D2 jobs | 11,712–11,972 | 3.7–3.9 MiB |
| D3 job 3 | 8,644 | 0.64 MiB |
| D4 jobs 1 and 3 | 7,280 / 7,132 | 0 (tier 0) |
| D5 job 1 | 6,888 | 0 (tier 0) |

(Computed values; the D1T/D2 runs whose `[images]` setting lowered A to 160 KiB are left out.) Under this policy the client loses images after ordinary use, and gets them back
only after a reboot. That is the outcome the D5 brief rules out.

**On 16 and 32 MiB [hyp].** The same formula leaves even less margin. On 16 MiB, A = V − 3.97
MiB, so tier 1 needs about 4.1 MiB free. Windows 98 on 16 MiB rarely has that much free once
the cache has grown, so tier 0 would be the common case after the first few minutes of use.
No 16 or 32 MiB machine has been measured. The values in IMAGES.md §4.7 for those sizes are
assumptions.

**Correction to IMAGES.md §4.7.** The "measured" V of 21,768 KiB for 64 MiB is the *closing*
value of the checkpoint B log (`mem closed`). The session-start value was 22,116 KiB. Both are
from one point in time and say nothing about uptime.

## 3. Verified facts [doc]

- **Win98 Resource Kit, ch. 26 (Performance Tuning)** says that memory divides into the disk
  cache (VCACHE) and memory allocated to programs (VMM), and that the cache and the swap file
  are sized dynamically. Of System Monitor's Memory Manager items:
  - "Free memory" is free RAM and "is not related to Allocated memory";
  - "Allocated", "Other" and "Locked memory" *include* the disk cache, so the Resource Kit
    says to subtract "Disk cache size" from them;
  - the minimum, maximum and "mid" disk cache sizes are fixed when the system starts.
  The Windows 95 Resource Kit has the same table, without "Mid disk cache size" and "Unused
  physical memory". <https://learn.microsoft.com/en-us/previous-versions/cc768196(v=technet.10)>,
  <https://learn.microsoft.com/en-us/previous-versions/cc751096(v=technet.10)>
- **KB174631, "How To Access the Performance Registry Under Windows 95"**, gives the interface
  memdiag uses:
  - query the value `OBJECT\COUNTER` under `HKEY_DYN_DATA\PerfStats\StartStat` to start the
    counter, read it under `StatData`, and query it under `StopStat` when finished;
  - every value is a 4-byte DWORD;
  - objects and counters are enumerated under
    `HKLM\System\CurrentControlSet\Control\PerfStats\Enum`, each counter with `Name`,
    `Description` and `Differentiate` (TRUE: a cumulative counter, use the difference over
    time).
  The interface is documented for Windows 95 and uses only registry functions present there.
- **KB253912** says that VCache sets its maximum size from the RAM present at startup and
  reserves the address range for it. This explains why "max disk cache" (57.9 MiB here) is
  almost all of RAM.
- **KB128327** says the Windows 95 swap file stays at 0 KB until it is needed and by default
  grows into free disk space.
- **The MEMORYSTATUS documentation** has no Windows 9x-specific definition of `dwAvailPhys`
  ("bytes of physical memory available"), nor of `dwAvailPageFile` or `dwMemoryLoad`. The
  current page's definition of `dwAvailPhys` (standby, free and zero lists) is NT-specific.
- **GetProcessMemoryInfo** (PSAPI) is not a Windows 9x API. **VirtualQuery** is, and gives a
  process's committed pages but not its residency.
- **Correction.** KB236567, cited in the D5 brief, is "Windows 98 SE Mtsutil.txt File
  Contents", a README for fix utilities, not an article about memory accounting. One of its
  items ("cached page mapping") was not read.

## 4. Historical observations [hist]

- **aumha.org, "Windows 98 & WinME memory management"** (unnamed author, partly first-hand)
  says:
  - Windows 95 had a VCache bug in which the cache did not release RAM; Windows 98 and ME fixed
    it, so `[vcache]` limits are not needed;
  - a large cache is not a leak.
- **The VOGONS (t=65291) and TechRepublic threads** cited in the brief could not be fetched
  (HTTP 403). The brief's summary of the VOGONS report matches the [hw] result here. Allocated
  memory grows until almost all RAM looks used, applications still run, and limiting VCache
  removes the effect. That is consistent with the cache being counted as allocated and not
  as available.
- Community tuning advice (MaxFileCache at about 25% of RAM) conflicts with aumha. The project
  does not use it: changing SYSTEM.INI is the operator's choice, and the client must work
  without it.

## 5. Hardware evidence [hw]

### 5.1 The diagnostic

`client-win32/diag/memdiag.c` (`make memdiag`, 33,280 B; Windows 95 imports and the 486/387
baseline checked by `tests/check_diag.py`). It does the following:
- it records uptime, every `GlobalMemoryStatus` field, its own committed private pages, and all
  28 VMM and VCACHE counters that the machine enumerates;
- it runs a 2 s idle baseline, then two runs of a minimal control process (itself with
  `--idle`), then a child command line, sampled every 500 ms, then samples 0, 1, 3 and 10 s
  after the child ends;
- it allocates nothing beyond small static buffers, applies no memory pressure, and writes its
  output once at exit.

The counter units, read from the values: the VMM `cpg*` memory counters are in **bytes**, despite
their names, apart from `cpgLockedNoncache` and `cpgSharedPages`, which are in 4 KiB pages. The
VCACHE `c*Pages` counters are in 4 KiB pages (`cCurPages` × 4096 = `cpgDiskcache`). The display
names are localized (this machine shows them in Portuguese); the `Enum` key names are not.

### 5.2 Job `20261212-044220-76beaae0` (2026-12-12)

Target: P233, runner instance 13f0ca51, Windows 98 4.10.2222, 65,020 KiB, identity from memdiag
and the client's `info` lines. Payload 553,768 B (memdiag, the D4 client 519,680 B built at
`8fffbbc`, `D1.INI`, the D4 smoke script). Exit 0, 19.5 s, no screenshot. Output: MEMDIAG.TXT
11,736 B and SPLITWEB.LOG.

| Quantity (KiB unless stated) | start | client running | 10 s after exit |
|---|---:|---:|---:|
| uptime | 70,168 s | | 70,187 s |
| `dwAvailPhys` = `cpgFree` | 8,532 | 6,728–6,764 | 8,376 |
| disk cache (`cpgDiskcache`) | 38,908 | 39,040 | 39,044 |
| disk cache min / max (fixed) | 2,532 / 59,324 | | |
| allocated (`cpgCommit`) − cache | 23,996 | 27,068–27,088 | 24,004 |
| locked, not cache | 4,652 | 4,664 | 4,660 |
| swap file size / in use | 16,384 / 0 | | 16,384 / 0 |
| page-outs since boot (cumulative) | 36 | 36 | 39 |
| `dwMemoryLoad` | 48% | 50% | 48% |
| `dwAvailPageFile` / `dwTotalPageFile` | 2,018,200 / 2,032,128 | | |

Observations:
1. `dwAvailPhys` = `cpgFree` / 1024 in every sample.
2. Free + cache − cache minimum was 44,908 KiB (43.9 MiB). The policy's V was 8.3 MiB.
3. During the client run, allocated memory rose by 3,068 KiB but free memory fell by only
   1,768 KiB. About 1.3 MiB of the client's commit had no physical pages behind it. Commit is
   not physical use.
4. After exit, "allocated − cache" came back to within 4 KiB of its value before the run.
   Free memory was 144 KiB lower, of which 136 KiB was growth of the cache (the executable's
   pages, `cpgSharedPages` back to its earlier value). Nothing the client did was retained by
   the system.
5. The controls: −12 KiB once (4 KiB allocated, 4 KiB locked), then 0.
6. Inside the client: V = 7,053,312 B, so tier 0 and no decodes; heap and GDI live 0 at the
   end of the session; committed private 2,188 → 2,384 KiB, released at exit (observation 4).
7. `dwAvailPageFile` reads about 1.97 GiB. On this machine it reflects the dynamic swap file's
   room on disk, not memory. `dwMemoryLoad` stays near 50% with 11–13% of RAM free, so it
   evidently does not count the cache as used **[hyp:** its formula is not documented**]**.

### 5.3 What the evidence supports

| Explanation | Verdict |
|---|---|
| Application memory retention | **Not supported.** Heap and GDI 0, committed pages released, "allocated − cache" back within 4 KiB |
| Operating-system or driver retention | **Not supported in this run** (locked-not-cache ±8 KiB). Earlier uptime effects are unmeasured |
| Reclaimable cache growth | **Supported**: 38 MiB of cache, matching the fall of `dwAvailPhys` over D1–D4 |
| Overly conservative reading of available memory | **Supported**: V ignores the cache entirely |
| Whether the cache is released promptly on demand | **Unshown** (§8) |

The figures do not show the client's executable-page residency or page-fault costs (separate
investigation), nor anything about Windows 95, which needs its own measurement (the Windows 95
Resource Kit lists the same cache counters).

## 6. Kinds of memory (for the policy)

| Kind | On Windows 9x | Readable by |
|---|---|---|
| Free physical | VMM free pages | `dwAvailPhys` = `VMM\cpgFree` |
| File and executable cache | VCache pages, reclaimable down to `cpgDiskcacheMin` | `VMM\cpgDiskcache`, `VCACHE\cCurPages` |
| Committed (charged) | counts against RAM + swap file; the swap file grows on disk | `VMM\cpgCommit` (includes the cache) |
| Physically resident | only pages that have been touched | not per process; system-wide via `cpgFree` |
| Private committed in a process | | `VirtualQuery` (the process's own) |
| Application heap | the client's counted allocators | client accounts (heap, library charges) |
| USER/GDI resources | 16-bit heaps | no documented Win32 call on Windows 95 (`GetGuiResources` is not Windows 95) |
| Paging | page-ins and page-outs, swap file in use | `VMM\cPageIns`, `cPageOuts` (cumulative), `cpgSwapfileInUse` |

## 7. Alternatives for the budget [prop, for review]

Constraint: `PROTOCOL.md` §5.6 makes the computation the client's own policy, with one SHOULD:
holding A must never depend on the system swapping. A is announced once, at HELLO, and the
server may fill it for the whole session. Only the decoded copies (L1) are under the client's
sole control during a session. Nothing below changes the protocol.

### 7.1 Cache-aware availability (recommended first step)

V_eff = free + κ · max(0, cache − cache_min), from the PerfStats counters, with κ ≤ 1 (for
example ½: the client takes at most half of the reclaimable cache, so the system keeps a working
cache). This replaces V in the existing formula; O, W_max, H, the 30% cap, A_min and the tiers
are unchanged. When PerfStats is unavailable (counters absent, or a non-9x system), the client
falls back to `dwAvailPhys` (today's behaviour).
- On the D5 job 1 state, with κ = ½: V_eff = 8.33 + 17.76 = 26.1 MiB, so A = min(19.05, 26.1 − 7.81)
  = 18.3 MiB. Tier 1, close to the fresh-boot values.
- Cost: four registry reads per session (start, read, stop) for three counters. The interface
  is documented for Windows 95, and it is plain registry access: no VxD, driver or privilege.
- Risks: whether the cache shrinks fast enough (§8); counters missing on some Windows 95
  installations (fallback); a cache minimum set high by the operator (handled by the formula).

### 7.2 GlobalMemoryStatus as advisory

`dwAvailPhys` would stay as a signal, for the log and as the fallback, but would no longer be the
gate on its own. The swap guard (§4.8) would use V_eff for its check and add a paging signal: an
increase in `cPageOuts`, or `cpgSwapfileInUse` above its value at session start, during the
session. When the system pages, the client evicts unpinned L1 copies first, instead of only
refusing new ones.

### 7.3 Allocation probing (not recommended as the gate)

The suggested probe tries an allocation of a fraction of P (for example 50%), halving on
failure. On Windows 9x:
- **Reservation** (`MEM_RESERVE`) uses address space only. It succeeds for hundreds of MiB, so
  it shows nothing.
- **Commit** (`MEM_COMMIT`, `HeapAlloc`) charges RAM plus the swap file. The swap file grows
  into free disk by default (KB128327), so a commit of 32 MiB on this machine would succeed
  whatever the RAM state. Job 1 observation 3 shows commit running ahead of physical use.
  Success therefore shows *commit* capacity, not physical RAM. **[doc + hw]**
- **Touching** the pages is the only way an allocation proves physical memory. It forces
  exactly what the budget must avoid: VCache eviction (acceptable) and, beyond the reclaimable
  cache, paging other processes' pages to disk (not acceptable). It also costs time, roughly
  one page fault and a zero-fill per 4 KiB (8,192 faults for 32 MiB) on a 486. The pages
  touched then stay committed, or must be freed and later faulted in again.
- The probe measures one moment. It says no more about the rest of the session than V does.
For these reasons a probe is not proposed as the budget gate. A small, bounded probe can serve
as the experiment of §8, not as policy.

### 7.4 Incremental (lazy) budgeting

This is what the client already does: A is a ceiling, nothing is reserved, and memory is charged
only as images arrive (IMAGES.md §4.1). Physical pages are used only when needed, so the cache
is reclaimed gradually as the session needs memory. That is the behaviour the brief prefers.
The weakness is only the initial V (fixed by §7.1). Combined with §7.1 and §7.2, a cache-aware,
lazy budget benefits from cache reclamation without forcing it.

### 7.5 Adaptive budgeting and LRU eviction

- Within a session, A cannot shrink (protocol), but the client can keep L1 smaller than
  A − U when the system is under pressure (§7.2). This only costs re-decodes.
- Between sessions, V_eff is read again at each HELLO. A reconnect after a memory change already
  gets a new A.
- Lowering U (server-held encoded images) mid-session would need a protocol change (a budget
  update message). It is not proposed.

### 7.6 Static fraction of P (fallback option)

A = min(0.30 P, fP − O − W_max − H), ignoring V. Simple, and immune to the cache, but blind to
other applications. It is kept only as the fallback when neither V_eff nor `dwAvailPhys` is
trusted, and is not proposed now.

### 7.7 Proposed decision for review

1. Adopt §7.1 (cache-aware V_eff, κ = ½, `dwAvailPhys` fallback) and §7.2 (advisory
   `dwAvailPhys`, swap guard with V_eff and a paging signal), both client-only.
2. Keep O, W_max, H, the 30% cap, A_min, tiers and §4.8's failure semantics unchanged.
3. Do not use allocation probing as policy.
4. Before adoption, run the bounded experiment of §8.
5. Log V, V_eff, the cache counters and their source at session start.

## 8. Experiment needed before adoption (needs separate approval; detailed plan in §10)

The question is whether touching memory on Windows 98 takes pages from VCache before paging, and
how fast. A bounded run of memdiag with a new `--touch N` mode would answer it:
- commit and touch N MiB in 1 MiB steps, with N at most half of the reclaimable cache (for
  example 8 MiB on the current state, so free memory is exhausted but less than a quarter of
  the cache is needed);
- sample `cpgFree`, `cpgDiskcache`, `cPageOuts` and `cpgSwapfileInUse` after each step, and the
  time per step;
- free everything, then sample for 10 s.
It is a deliberate allocation and touch, which the brief puts outside the current authorization
("do not perform large allocation probes"). It is therefore proposed, not run. A fresh-boot
memdiag sample, after an operator-controlled reboot, would add the opposite end of the uptime
range.

## 9. Open items

- VCache reclaim on demand (§8).
- Windows 95: counter availability and the VCache behaviour that aumha calls a bug.
- 16 and 32 MiB machines: unmeasured V and cache sizes.
- `dwMemoryLoad`'s formula on 9x; not needed by the proposals.
- Executable-page residency and the client-context timing excess: separate investigations.

## 10. Physical experiment plan: VCache reclamation under touched allocations (executed in D5.1, §11)

Status: executed on 2026-12-12 under the single narrowly scoped D5.1 P233 job authorisation
(`memdiag --touch`, commit `f60c32e`; results in §11, policy comparison in §12). The production
memory policy remains unchanged. The plan below is preserved as executed.

### 10.1 Questions

1. When a process commits and **touches** new pages beyond `cpgFree`, does Windows 98 take them
   from VCache (`cpgDiskcache` falls) before it pages anything out (`cPageOuts`,
   `cpgSwapfileInUse` rise)?
2. How fast: time per touched MiB while pages come from free memory, and while they come
   from the cache.
3. After the pages are released, do free memory and responsiveness recover, and does the cache
   grow back (and how fast)?
4. Which of four budget policies would have been safe and useful in the measured state (§10.5)?

### 10.2 Tool and workload

A `--touch` mode in the existing `memdiag` (C89, Windows 95 imports, 486/387 baseline checked
by `check_diag.py`; the current tool allocates nothing). One process, no child:

| Phase | Action | Sampling |
|---|---|---|
| 0. Baseline | 5 samples, 200 ms apart | every VMM/VCACHE counter (§5.1), `GlobalMemoryStatus`, uptime |
| 1. Pre-check | compute the ceilings (§10.3); if the reclaimable cache is under 8 MiB, **touch nothing**, record the state and end | |
| 2. Grow | in steps of 512 KiB: `VirtualAlloc(MEM_COMMIT)` of one block, then write one byte in each 4 KiB page; stop at the target or at the first stop condition (§10.4) | after each step: `cpgFree`, `cpgDiskcache`, `cpgCommit`, `cPageOuts`, `cpgSwapfileInUse`, step time (QPC) |
| 3. Hold | 2 s, no further allocation | 4 samples |
| 4. Adaptive reduction | release blocks back to the last step at which no stop signal had appeared, or half the total when none did | samples for 2 s |
| 5. Release | `VirtualFree(MEM_RELEASE)` of every block | samples 0, 0.5, 1, 2, 5 and 10 s after |
| 6. Responsiveness | 50 × `Sleep(1)` with QPC timing, during phase 3 and after phase 5; and re-touching 1 MiB after phase 5 (fault-in cost) | latency median and maximum |

The output is buffered in memory (about 8 KiB expected) and written once at exit.

### 10.3 Allocation ceilings

- reclaimable cache R = `cpgDiskcache` − cache minimum (the minimum is fixed, §5.2);
- target T = min(**16 MiB**, `cpgFree` + min(8 MiB, R / 4)): free memory exhausted, then at most
  a quarter of the reclaimable cache, never more than 16 MiB (a quarter of the P233's RAM);
- on the state measured in §5.2 (free 8.3 MiB, R 35.5 MiB): T = min(16, 8.3 + 8) = 16 MiB, of
  which about 7.7 MiB must come from the cache;
- the step is 512 KiB, so at most 32 steps; nothing else is allocated.

### 10.4 Stop conditions (any one ends phase 2 at once)

- the target is reached;
- `cPageOuts` rises by more than 64 pages (256 KiB) since phase 0: paging has begun;
- `cpgSwapfileInUse` rises by more than 256 KiB;
- one step takes more than 250 ms (512 KiB from the cache should take a few ms of zero-fill;
  longer means disk activity or a stall);
- `VirtualAlloc` fails;
- phase 2 has lasted 20 s.
Every stop is logged with its reason. Phases 3 to 5 always run, so the memory is always given
back before exit; process exit releases it as well if the program fails.

### 10.5 Policies compared (computed offline from the same samples)

| Policy | Budget input | What the experiment shows |
|---|---|---|
| A. Current: free memory | V = `dwAvailPhys` at start | V against the memory that was in fact obtainable without paging |
| B. Cache-aware (§7.1) | V_eff = free + κ·R, κ = ½ | whether V_eff stayed below the point where paging or slow steps began (safe), and by what margin |
| C. Empirical allocation | memory touched before the first stop signal | the upper bound a probe would find; its time cost and its effect on the cache (why it is not proposed as policy, §7.3) |
| D. Incremental with adaptive reduction | grow while no paging signal; release on a signal (phases 2 and 4) | whether a paging signal comes early enough to back off, and whether paging stops after the reduction |

D applies to the client's decoded copies (L1) only: A is announced at HELLO and cannot shrink
during a session (§7.5), so the budget announced must still come from A or B.

### 10.6 Safety constraints

- One lightweight job within D-READINESS §1.1: expected about 35 s, timeout 120 s, payload one
  executable (about 35 KiB), output under 32 KiB; target identity checked first; no retry.
- Allocation: at most 16 MiB, at most a quarter of the reclaimable cache beyond free memory,
  stopped at the first sign of paging (at most 256 KiB written to the swap file); nothing is
  locked, no driver, VxD or privileged interface, no registry writes (PerfStats is read-only
  apart from its documented start/stop keys, already used by memdiag).
- Disk: one output file written at exit. Cache pages that the system discards are clean or
  written back by the system as in normal use.
- No reboot, no change to SYSTEM.INI, VCache limits, the swap file or display settings; no
  screenshots. The test machine's Z: drive and network shares are not touched.
- The operator is told before the job that it deliberately takes memory from the disk cache
  (the machine may be briefly slower) and when it ends.
- Stop and report on any unexpected result: a failed start, an unresponsive runner, a stop
  for paging or slow steps, or a storage error.

### 10.7 Expected behaviour on 16, 32 and 64 MiB machines [calc, hyp]

Thresholds of the current formula (`IMAGES.md` §4.1, §4.5, `client-win32/src/caps.c`: `W_max =
384 KiB`, `H = max(2 MiB, P/16)`, `A_min = 128 KiB`; profile 4 for `P < 24 MiB` has `O = 1,665,024 B`
≈ `1.59 MiB`, profile 8 for `P ≥ 24 MiB` has `O = 3,631,104 B` ≈ `3.46 MiB`):

| RAM (OS-reported `P`) | Profile, `O` | `H` | `O + W_max + H` | `0.30 P` | Tier 1 needs `V ≥` |
|---|---|---:|---:|---:|---:|
| 16 MiB (`15.6 MiB`) | 4, `1.59 MiB` | `2.00 MiB` | `3.96 MiB` | `4.68 MiB` | `4.09 MiB` |
| 32 MiB (`31.6 MiB`) | 8, `3.46 MiB` | `2.00 MiB` | `5.84 MiB` | `9.48 MiB` | `5.96 MiB` |
| 64 MiB (`63.5 MiB` measured) | 8, `3.46 MiB` | `3.97 MiB` | `7.81 MiB` | `19.05 MiB` | `7.93 MiB` |

*(Correction 2026-12-12: an earlier version of this table mistakenly plugged profile 8's `O = 3.46 MiB`
and `H = P/16 = 1 MiB` into 16 MiB, printing `4.84 MiB` / `4.96 MiB`; `caps.c` selects profile 4 and
`H = 2.00 MiB`, giving `3.96 MiB` / `4.09 MiB`, matching §2 and `IMAGES.md` §4.7.)*

- 64 MiB: measured (§5.2). Policy A gives tier 0 once the cache has grown; B would give about
  18 MiB if the cache is reclaimable as hypothesised. The experiment tests exactly this case.
- 32 MiB: unmeasured. Windows 98 and its resident drivers typically leave much less free memory
  here, and VCache grows into the same free memory, so A is expected to reach tier 0 after
  ordinary file activity; B depends on the cache minimum and on R, both unknown here.
- 16 MiB: unmeasured. The fixed overheads alone (4.84 MiB) are close to what Windows 98 leaves
  free on such a machine, so neither A nor B is expected to give more than a minimal tier
  without paging; a 16 MiB profile may need a smaller O or a text-only mode, not a different
  availability estimate. **[hyp]**
- The P233 run cannot stand in for 16 and 32 MiB machines; those need their own measurement
  (an operator-configured memory limit or another machine), which is not proposed here.

## 11. D5.1 VCache reclamation experiment results [hw]

Executed on 2026-12-12 under the single separately authorised D5.1 lightweight P233 job
(`20261212-070956-083cd965`, exit 0, exec 15,640 ms, payload `MEMDIAG.EXE` 40,960 B, collected
`TOUCH.TXT` 14,228 B; no retries, no screenshots, no OS or configuration changes; tool
`client-win32/diag/memdiag.c` `--touch`, commit `f60c32e`, statically verified by
`check_diag.py`: Win95 imports only, 9,790 instructions decoded, 0 outside 486/387).

Target identity verified before and inside the run: Pentium MMX 233, runner instance `13f0ca51`,
Windows 98 4.10 build 2222 platform 1, `total physical = 65,020 KiB` (63.50 MiB), QPC
`1,193,180 Hz`, uptime `79,025 s` (21.95 h, continuous since D5 job 1).

### 11.1 Counter validity verification [hw]

Before allocating or touching any memory, Phase 1 verified all 6 required VMM counters
(`cpgFree`, `cpgDiskcache`, `cpgDiskcacheMin`, `cpgCommit`, `cPageOuts`, `cpgSwapfileInUse`),
`GlobalMemoryStatus`, `VCACHE\cCurPages`/`cMinPages`, `VMM\cpgSwapfile`, and QPC across 5
baseline samples (200 ms apart):
- `VMM\cpgFree` = `7,577,600 B` = `GlobalMemoryStatus().dwAvailPhys` (`7,400 KiB`) to the byte
  across all 5 baseline samples.
- `VMM\cpgDiskcache` = `40,984,576 B` = `VCACHE\cCurPages` (`10,006`) × 4096 exactly.
- `VMM\cpgDiskcacheMin` = `2,592,768 B` = `VCACHE\cMinPages` (`633`) × 4096 exactly.
- `VMM\cpgSwapfile` = `16,777,216 B` (16.00 MiB, page-aligned bytes); `cpgSwapfileInUse` = `0`.
- `VMM\cPageOuts` = `39` (stable, delta 0 across baseline).
- Reclaimable cache `R = 40,984,576 − 2,592,768 = 38,391,808 B` (36.61 MiB ≥ 8 MiB).
- Computed target: `T = min(16 MiB, 7,577,600 + min(8 MiB, 38,391,808 / 4)) = 15,966,208 B`
  → **30 steps × 512 KiB = 15,360 KiB (15.00 MiB)**.

### 11.2 Measured phases and transitions [hw]

| Phase / point | Elapsed (ms) | Touched (MiB) | `cpgFree` (MiB) | `cpgDiskcache` (MiB) | `vcur` (pages) | `cpgSwapfile` (MiB) | `cpgSwapfileInUse` (KiB) | `cPageOuts` | `LRURecycles` | Step time (ms) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `base4` (baseline) | 811 | 0.0 | 7.23 | 39.09 | 10,006 | 16.0 | 0 | 39 | 2,042 | — |
| `grow` steps 1–14 (free RAM) | 820–1,040 | 0.5–7.0 | 6.72→0.20 | 39.09 | 10,006 | 16.0 | 0 | 39 | 2,042 | 10.1–11.0 (spikes 56.4, 40.4) |
| `grow` step 15 (crossing `free=0`) | 1,060 | 7.5 | 0.00 | 38.87 | 9,950 | 16.0 | 0 | 39 | 2,042 | 17.0 |
| `grow` steps 16–28 (VCache reclaim) | 1,086–1,426 | 8.0–14.0 | 0.00 | 38.36→32.35 | 9,821→8,282 | 16.0 | 0 | 39 | 2,042→3,447 | 24.0–25.8 (spike 48.1 at step 21) |
| `grow` step 29 (VCache reclaim) | 1,530 | 14.5 | 0.00 | 31.85 | 8,154 | 16.0→32.0 | 0 | 39 | 3,576 | **103.5** |
| `grow` step 30 / `hold0` | 1,556 | 15.0 | 0.00 | 31.35 | 8,026 | **32.0** | 0 | 39 | 3,704 | 25.3 |
| `hold` +1.0 s | 2,561 | 15.0 | 0.00 | 31.35 | 8,026 | 32.0 | 0 | 39 | 3,704 | — |
| `hold` +1.5 s | 3,063 | 15.0 | 0.00 | 31.35 | 8,026 | 32.0 | **192** | **39** | 3,752 (+48) | — |
| `adapt0` (freed 7.5 MiB) | 3,310 | 7.5 | 7.51 | 31.35 | 8,026 | 32.0 | **640** | **39** | 3,864 (+160) | — |
| `adapt` +0.5 s | 3,821 | 7.5 | 7.51 | 31.35 | 8,026 | 32.0 | **1,536** | **39** | 4,088 (+384) | — |
| `adapt` +1.0..2.0 s (`adapt_end`) | 4,326–5,331 | 7.5 | 7.51 | 31.35 | 8,026 | 32.0 | **1,856** | **39** | 4,168 (+464) | — |
| `rel+0s` (freed all) | 5,335 | 0.0 | 15.02 | 31.35 | 8,026 | 32.0 | **256** | **39** | 4,168 | — |
| `rel+0.5s`..`rel+10s` (`end`) | 5,836–15,616 | 0.0 | 15.01 | 31.35 | 8,026 | 32.0 | 256 | 39 | 4,168 | — |

Responsiveness and re-touch measurements **[hw]**:
- **During hold (15.0 MiB touched, `cpgFree = 0`):** 50 × `Sleep(1)` completed in 247 ms;
  min 1,697 µs, **median 4,995 µs**, p90 7,023 µs, max 7,286 µs.
- **After full release (`cpgFree = 15.01 MiB`):** 50 × `Sleep(1)` completed in 249 ms;
  min 4,261 µs, **median 4,990 µs**, p90 5,109 µs, max 5,169 µs.
- **1 MiB re-touch after full release:** `20,475 µs` (20.48 ms; 10.24 ms per 512 KiB, matching
  the free-page rate). Process committed private pages returned to exact baseline (`232 KiB`),
  `dwMemoryLoad` fell from 49% to 43%.

### 11.3 Key experimental findings and limitations

1. **VCache shrinks promptly and deterministically under touched allocation pressure [hw].**
   Once `cpgFree` reached 0 at step 15, every subsequent 512 KiB touch shrank `cpgDiskcache` by
   exactly 512 KiB (`vcur` −128 pages/step, `LRURecycles` +128/step, `FailedRecycles = 0`),
   reclaiming **7.73 MiB** in 15.5 steps. All 30 steps (15.00 MiB) completed in **745 ms**
   (`stop=target_reached`) with zero synchronous page-outs and zero swapfile use during Phase 2.
2. **Latency of VCache reclamation vs free RAM [hw].** Touching from free RAM cost ~10.1–11.0 ms
   per 512 KiB (~20.5 ms/MiB); touching from reclaimed VCache cost ~24.0–25.8 ms per 512 KiB
   (~50 ms/MiB, ~2.5× free-page zero-fill, entirely in memory). Two brief spikes occurred during
   free-RAM steps (56.4 ms, 40.4 ms) and two during VCache reclaim (48.1 ms at step 21; 103.5 ms
   at step 29, below the 250 ms stop limit).
3. **Critical Windows 98 paging and counter finding [hw]: holding `cpgFree = 0` triggers delayed
   background swap-backing that `VMM\cPageOuts` does NOT report.**
   - By `hold0` (t=1,556 ms), `cpgSwapfile` doubled from 16.0 to 32.0 MiB (**[hyp]** likely
     coinciding with the 103.5 ms step-29 spike when Windows 98 grew `WIN386.SWP`).
   - Starting ~1.5 s into Phase 3 while `cpgFree = 0`, `cpgSwapfileInUse` rose asynchronously from
     0 → 192 KiB, then continued in flight through the start of Phase 4 to **1,856 KiB** (464
     pages, matching `VCACHE\LRURecycles` +464 and `VCACHE\Erros` +464 exactly) before stopping
     once `cpgFree` recovered to 7.51 MiB.
   - **Throughout this entire 1.86 MiB rise in `cpgSwapfileInUse`, `VMM\cPageOuts` remained 39
     (delta 0).** Freeing the remaining 7.5 MiB at Phase 5 immediately dropped `cpgSwapfileInUse`
     from 1,856 KiB to 256 KiB (releasing 400 pages belonging to the diagnostic's blocks, leaving
     64 pages of other processes' swap-backed memory).
   - **Operational consequence:** `VMM\cPageOuts` alone is **insufficient** to detect swap activity
     on Windows 98; **`VMM\cpgSwapfileInUse` is required** as a primary paging/swap-pressure
     indicator. Furthermore, holding `cpgFree` at 0 triggers swapfile expansion and lazy
     write-behind even while 31.35 MiB remains in VCache.
4. **Post-release memory state and responsiveness [hw].** Partial release immediately restored
   `cpgFree` to 7.51 MiB; full release restored `cpgFree` to **15.01 MiB** (+7.78 MiB above
   starting `cpgFree`), stable for 10 s while VCache stayed at 31.35 MiB (no regrowth without
   new file I/O). Scheduler responsiveness (`Sleep(1)`) stayed at ~5.0 ms median (max 7.29 ms
   during hold vs 5.17 ms post-release).
5. **Limitations.** Single machine (Pentium MMX 233, 64 MiB, Windows 98 Lite, flash storage),
   single uptime state (~22 h), single synthetic sequential-touch workload. Does **not** measure
   Windows 95 (including its reported VCache shrink defects `[hist]`), fresh-boot state, multi-day
   uptime, 16 or 32 MiB machines, or concurrent multi-process workloads.

## 12. Evaluation of memory-budget strategies and recommended policy [prop, for review — NOT implemented]

**Status: architectural proposal for review only. Not implemented or activated in D5.1.**

### 12.1 Offline comparison of strategies A–E on the measured state

Computed offline from `TOUCH.TXT` (`P = 63.50 MiB`, `free0 = 7.23 MiB`, `cache0 = 39.09 MiB`,
`cmin0 = 2.47 MiB`, `R = 36.61 MiB`; profile 8 fixed terms `O + W_max + H = 7.81 MiB`,
`0.30 P = 19.05 MiB`):

| Strategy | Formula / mechanism | Computed `V_eff` → `A` (measured state) | Assessment against `[hw]` evidence and design goals |
|---|---|---|---|
| **A. Existing free-memory budgeting** | `V = dwAvailPhys` (`cpgFree`) | `7.23 MiB` → **`A = 0` (tier 0)** | Rejects all images after ordinary file I/O despite 36.61 MiB reclaimable VCache and 15.0 MiB empirically usable without synchronous paging. Unacceptable without rebooting. |
| **B. Cache-aware estimation** | `V_eff = free + κ·R` | `κ=0.25`: `16.38 MiB` → **`A = 8.57 MiB` (tier 1)**; `κ=0.50`: `25.53 MiB` → **`A = 17.73 MiB` (tier 1)** | Restores tier 1 accurately at session start, but static estimation alone has no runtime feedback: if another app consumes RAM, if `cpgFree` stays at 0 and triggers background swap-backing (§11.3), or on Windows 95 if VCache does not shrink, a static `A` (especially at `κ=0.50`) could drift into swap. |
| **C. Empirical allocation probe** | Allocate & touch at startup until failure/limit | Up to `15.0 MiB` in 745 ms (on P233) | **Rejected as policy.** Virtual commit (`MEM_COMMIT`/`HeapAlloc`) succeeds into the dynamic swapfile without proving physical RAM `[doc+hw]`. Touching pages wastes startup time (~745 ms on P233; ~3+ s estimated on a 4× slower 486 `[calc]`), evicts useful OS disk cache, can itself trigger swapfile expansion (`16→32 MiB`) and background swap-backing if pushed to `cpgFree=0`, and measures only one instant. |
| **D. Incremental allocation + adaptive reduction & LRU eviction** | Lazy allocation (`A` is a ceiling) + runtime L1 eviction/cap on pressure | Cannot compute initial `A` alone (Protocol 0.4 announces `A` once at `HELLO`) | Splitweb already allocates lazily. Within a session, the client controls L1 decoded copies (`L`), which are typically much larger than `U` for compressed images. Phase 4 showed releasing memory restores `cpgFree` immediately and halts further swap growth after the ~1 s in-flight burst settles. Must be paired with a sensible initial `A` and early pressure detection (`cpgSwapfileInUse`). |
| **E. Hybrid strategy (RECOMMENDED)** | Conservative `V_eff` (validated cache counters, fallback to `free`) + lazy allocation + runtime pressure guard (`cpgSwapfileInUse`, `cPageOuts`, alloc failures) driving L1 LRU eviction & adaptive L1 cap | `κ=0.25`: `16.38 MiB` → **`A = 8.57 MiB` (tier 1)** (conservative default); falls back to A if counters unavailable/unreliable | Combines the strengths of B and D while avoiding A's false tier-0 collapse, B's lack of runtime safety net, and C's destructive startup probe. Keeps `A = 8.57 MiB` safely inside the empirically verified 15.0 MiB window, leaves ~27 MiB of VCache intact, and reacts dynamically if swap use begins. |

### 12.2 Recommended production memory-budget policy (Strategy E) [prop]

1. **Portable platform memory-advisor abstraction (client backend only; outside `libsplitweb` and
   the protocol):**
   Define a small client-side interface returning a platform memory snapshot:
   `{ phys_total, phys_free, reclaimable_cache, cache_reliable, swap_in_use, page_outs, paging_reliable }`.
   - **Windows 95 / 98 / ME:** populate `phys_total` and `phys_free` from `GlobalMemoryStatus`;
     probe `HKEY_DYN_DATA\PerfStats` (`VMM\cpgFree`, `VMM\cpgDiskcache`, `VMM\cpgDiskcacheMin`,
     `VMM\cpgSwapfileInUse`, `VMM\cPageOuts`, plus optional `VCACHE\cCurPages`/`cMinPages` unit
     cross-checks). Set `cache_reliable = 1` **only** when all required cache counters are present
     and pass consistency checks (`|cpgFree − dwAvailPhys| ≤ 256 KiB`, `cpgDiskcache ≥ cpgDiskcacheMin`,
     `cpgDiskcache ≤ dwTotalPhys`, and `VCACHE\cCurPages × 4096 ≈ cpgDiskcache` when present).
     Set `paging_reliable = 1` when `cpgSwapfileInUse` and `cPageOuts` read validly.
   - **Windows NT / 2000+ (when running the Win32 client on NT):** `PerfStats` is absent;
     `cache_reliable = 0` and `dwAvailPhys` already includes standby cache, so `V_eff = phys_free`
     automatically.
   - **Future Windows 3.11 / DOS clients (`[hyp]` portability design):** implement the same
     abstraction using `GetFreeSpace` / DPMI free physical pages (Win3.11) or conventional/XMS/EMS
     free memory (DOS) with `cache_reliable = 0`, reusing the exact same `caps_budget_compute`
     formula in portable C89.
2. **Conservative initial budget at `HELLO`:**
   - When `cache_reliable == 1`: `V_eff = phys_free + κ · reclaimable_cache`, with **conservative
     initial `κ = 0.25`** (one quarter of reclaimable cache; leaving ≥ 75% of reclaimable VCache
     to the OS and keeping total client memory well below the level that held `cpgFree = 0` in §11).
     A higher factor such as `κ = 0.50` (`A = 17.73 MiB` on the measured 64 MiB state) can be
     evaluated later once real multi-page browsing runs confirm swap behaviour under sustained load.
   - When `cache_reliable == 0`: fall back cleanly to `V_eff = phys_free` (today's behaviour;
     never treat virtual commit or `dwAvailPageFile` as physical RAM).
   - Keep `O`, `W_max`, `H = max(2 MiB, P/16)`, `0.30 P`, `A_min`, tiers, and `[images]`
     lowering-only overrides unchanged. Log `V`, `V_eff`, `R`, `κ`, `cache_reliable` and
     `paging_reliable` at session start.
3. **Runtime pressure feedback, L1 adaptive cap and swap guard:**
   - Preserve lazy allocation (`A` is a ceiling; nothing is pre-allocated).
   - Monitor runtime pressure before decoding large images and periodically during painting:
     - **Primary paging signal:** `cpgSwapfileInUse` increase above session baseline (> 256 KiB),
       because §11.3 proved `cPageOuts` missed 1.86 MiB of Win98 background swap-backing.
     - **Secondary signals:** `cPageOuts` increase (> 64 pages), sustained `phys_free ≈ 0` while
       `cpgDiskcache` stops shrinking, or any actual `HeapAlloc`/`VirtualAlloc` failure.
   - On a pressure signal:
     1. Evict unpinned L1 decoded copies (LRU) first, releasing physical pages immediately without
        violating Protocol 0.4's fixed `A` or disturbing server-managed `U`.
     2. Temporarily lower the client's local L1 target cap (e.g. halving unpinned L1 headroom)
        and refuse `≥ 1 MiB` copies cleanly via the swap guard (`DECODE_NO_MEMORY`), recovering
        gradually once `cpgSwapfileInUse` stabilizes and `phys_free` recovers.
     3. Recompute `V_eff` fresh on reconnect for the next `HELLO`.
   - Keep all existing allocation guards (`mem_limit`, `W_max`, `CAPS_SLACK`, `A`/`R` bounds)
     intact and unweakened.

### 12.3 Implications across RAM sizes, uptime and platforms (`[hw]` vs `[calc]`/`[hyp]`)

- **64 MiB (Windows 98, measured `[hw]`):** At 19.5–22.0 h uptime (`free` 7.23–8.33 MiB, `R`
  35.5–36.6 MiB), Strategy E (`κ = 0.25`) computes `A = 8.57–9.42 MiB` (tier 1) instead of
  tier 0, staying safely below the 15.0 MiB empirically touched without synchronous paging while
  monitoring `cpgSwapfileInUse` if sustained load approaches `cpgFree = 0`.
- **32 MiB (`[calc]`/`[hyp]`, unmeasured):** `O + W_max + H = 5.84 MiB`, `0.30 P = 9.60 MiB`.
  Strategy A is expected to collapse to tier 0 once VCache grows; Strategy E should recover a
  usable tier-1 budget if VCache holds several MiB of reclaimable RAM, while `cpgSwapfileInUse`
  monitoring and L1 LRU eviction guard against swapfile thrashing. Physical measurement on a
  32 MiB configuration is still required.
- **16 MiB (`[calc]`/`[hyp]`, unmeasured):** Profile 4 (`O = 1.59 MiB`, `H = 2.00 MiB`,
  `O + W_max + H = 3.96 MiB`, `0.30 P = 4.68 MiB` at `15.6 MiB` OS-reported `P`; tier 1 needs
  `V_eff ≥ 4.09 MiB`). Under the approved D5.2 policy (`κ(P) = 1.0` for `P ≤ 32 MiB`, §13),
  Strategy E counts all verified reclaimable VCache toward `V_eff` so functional browsing is
  prioritized over OS disk-cache retention while `0.30 P` (`4.68 MiB`), `H`, and the runtime
  pressure controller remain hard bounds. Calculated behaviour on 16 and 32 MiB hardware is
  **not** physical validation.
- **Extended OS uptime:** Measured at ~19.5 h (D5 job 1) and ~22.0 h (D5.1 job 1): VCache grew
  from 38.0 to 39.1 MiB (`free` 8.33 → 7.23 MiB) and still reclaimed cleanly on demand. Multi-day
  uptime and post-reboot fresh-boot baselines remain unmeasured `[hyp]`.
- **Windows 95 (`[hyp]`, unmeasured):** Counter interface (KB174631) is documented for Windows 95,
  but actual counter availability and VCache shrink responsiveness (given historical Win95 VCache
  bug reports `[hist]`) are untested. Under Strategy E, missing/inconsistent counters safely fall
  back to `dwAvailPhys`, and if VCache fails to shrink under pressure, the runtime swap-in-use
  signal triggers L1 eviction and backoff rather than thrashing swap.

## 13. Approved Strategy E numeric specification (D5.2)

Status: approved engineering policy (2026-12-12, finalized before implementation; supersedes the
fixed `κ = 0.25` draft of §12.2). No protocol change.

### 13.1 RAM-dependent cache factor `κ(P)` and initial `V_eff`

Prioritizes functional browsing on memory-constrained hardware (≤ 32 MiB) over preserving the OS
disk cache, while leaving half of reclaimable VCache untouched on 64 MiB+ machines. These factors
are engineering policy choices, not experimentally established optimal values.

- Fixed-point integer scale `SW_KAPPA_SCALE = 1024` (pure integer C89, zero floating-point
  dependencies, overflow-safe in 32-bit unsigned arithmetic).
- Nominal vs OS-reported physical RAM: PC BIOS/UMA reservations typically reduce `dwTotalPhys`
  by `0.4–1.0 MiB` below nominal RAM (e.g. 64 MiB P233 reports `65,020 KiB` = `63.50 MiB`;
  32 MiB reports `~31.5–31.6 MiB`). Therefore:
  - Lower knee: `P_LO = 32,768 KiB` (`32 MiB`) → `κ = 1.000` (`1024 / 1024`). Covers all 8, 16,
    24 and 32 MiB machines (whether reported as `31.5` or `32.0 MiB`).
  - Upper knee: `P_HI = 64,512 KiB` (`63 MiB`, allowing `1 MiB` BIOS/UMA slack for nominal
    64 MiB hardware) → `κ = 0.500` (`512 / 1024`). Covers `63.50 MiB` (P233), `64.0 MiB` and
    larger machines.
  - Between `P_LO` and `P_HI` (`32,768 < p_kib < 64,512`, span `31,744 KiB`):
    ```text
    above      = p_kib - 32768                     (1 .. 31743; above * 512 < 1.63e7 << 2^32)
    kappa_1024 = 1024 - (above * 512 + 15872) / 31744
    ```
    Example mid-point: nominal 48 MiB (`47.5 MiB` = `48,640 KiB`) gives `kappa_1024 = 768` (`0.750`).
- Reclaimable cache and effective availability (saturating 32-bit unsigned arithmetic):
  ```text
  R_cache = (cache_current > cache_min) ? (cache_current - cache_min) : 0
  credit  = (R_cache / 1024) * kappa_1024 + ((R_cache % 1024) * kappa_1024) / 1024
  V_eff   = (cache_reliable && paging_reliable) ? add_sat(phys_free, credit) : phys_free
  ```
- **Dual-reliability gate:** Cache-aware budgeting is enabled **only** when **both**
  `cache_reliable == 1` and `paging_reliable == 1`. Otherwise `V_eff = phys_free` (original
  Policy A).
- `κ(P) · R_cache` is potentially reclaimable cache considered for budgeting, never preallocated
  memory or a guarantee of physical availability.
- All existing budget invariants remain unchanged: `0.30 P` cap, `H = max(2 MiB, P/16)`, `O`,
  `W_max`, `A_min = 128 KiB`, tiers 0–3, `R = A/6`, `max_encoded = A − R`,
  `max_decoded ≤ min(16 MiB, 15/16 A)`, `caps_mem_limit`, and `[images]` lowering-only overrides.
- At session start the client computes and logs both Strategy E (`V_eff`, `κ`, `R_cache`, `A`,
  `tier`) and the counterfactual original-policy budget (`V = phys_free`, `A_orig`, `tier_orig`).

### 13.2 Platform memory advisor (`client-win32/src/memadv.c`, outside `libsplitweb`)

- Uses only Win95-compatible imports (`GlobalMemoryStatus` from `KERNEL32.DLL`; `RegOpenKeyExA`,
  `RegQueryValueExA`, `RegCloseKey` dynamically resolved from `ADVAPI32.DLL` via
  `LoadLibraryA`/`GetProcAddress`, preserving the three static DLL imports). No background threads,
  no `VirtualQuery` address-space walks, no polling timers.
- Probes `HKEY_DYN_DATA\PerfStats` (`StartStat` when the client starts, `StatData` on demand,
  `StopStat` at exit, whenever `StartStat` was queried; the advisor stays open for the process
  lifetime and serves every session; §15) for the 6 counters (`VMM\cpgFree`, `VMM\cpgDiskcache`,
  `VMM\cpgDiskcacheMin`, `VMM\cpgSwapfileInUse`, `VMM\cPageOuts`, `VMM\cpgSwapfile`) plus
  optional `VCACHE\cCurPages` and `VCACHE\cMinPages` cross-checks.
- **Validation on startup and every sample:**
  - Every counter read must return `ERROR_SUCCESS` with length `sizeof(DWORD)` (`4` bytes). The
    advisor opens `StatData` when at least five of the six answer at `StartStat`: `cpgSwapfile`
    serves only the optional `cpgSwapfileInUse <= cpgSwapfile` range check (§15).
  - Range/unit checks: `phys_total > 0`, `cpgFree <= phys_total`,
    `|cpgFree − dwAvailPhys| ≤ 256 KiB`, `cpgDiskcache >= cpgDiskcacheMin`,
    `cpgDiskcache <= phys_total`, `cpgSwapfileInUse <= cpgSwapfile` (when `cpgSwapfile > 0`, and
    `cpgSwapfile` page-aligned `(cpgSwapfile & 4095) == 0`), and `cpgSwapfileInUse <= 2 GiB`.
  - Optional VCACHE unit cross-check: `|cCurPages × 4096 − cpgDiskcache| ≤ 64 KiB` and
    `|cMinPages × 4096 − cpgDiskcacheMin| ≤ 64 KiB`.
  - Records advisor query count and cumulative QPC microseconds (`µs`) for overhead reporting.

### 13.3 Adaptive pressure controller state machine (`client-win32/src/memctrl.c`, portable C89)

> **Superseded in D7.1 (2026-12-12, D-158).** The trigger, escalation and recovery rules below are
> replaced by `docs/d/D7.1-MEMORY-CONTROLLER.md` §15: low free memory is no longer evidence, a
> capacity target limits `L_soft`, evidence halves the cap with a separate one-shot trim, references
> settle in every state, and sampling continues while nothing paints. §13.1, §13.2 and §13.4 stand.

Pure integer C89 module (no `<windows.h>`), driven by snapshots and timestamps (`sw_u32 now_ms`,
wraparound-safe unsigned subtraction `(sw_u32)(now_ms - prev_ms)`).

| Parameter | Value | Purpose |
|---|---:|---|
| `MC_SAMPLE_INTERVAL_MS` | `500 ms` | Minimum interval between periodic paint-boundary samples |
| `MC_SWAP_GROWTH_THRESH` | `256 KiB` (`262,144 B`) | Primary signal: `swap_in_use − swap_ref > 256 KiB` |
| `MC_PAGEOUT_GROWTH_THRESH` | `64` pages | Secondary signal: `(sw_u32)(page_outs − po_ref) > 64` (reset-safe) |
| `MC_LOW_FREE_BYTES` | `512 KiB` | Near-zero free RAM threshold |
| `MC_LOW_FREE_DWELL_MS` | `1,000 ms` | Minimum dwell at `phys_free < 512 KiB` with non-shrinking VCache |
| `MC_LOW_FREE_STREAK` | `2` samples | Consecutive low-free non-shrinking samples required |
| `MC_CACHE_SHRINK_MIN` | `64 KiB` | VCache drop below this is treated as non-shrinking |
| `MC_COOLDOWN_MS` | `2,000 ms` | Minimum time between pressure escalations (absorbs in-flight swap bursts) |
| `MC_STABLE_SAMPLES_TO_RECOVER` | `4` samples | Consecutive calm samples needed before recovery / each recovery step |
| `MC_RECOVER_WINDOW_MS` | `2,000 ms` | Minimum calm wall time per recovery step |
| `MC_RECOVER_MIN_FREE` | `1,024 KiB` | Minimum `phys_free` (or cache-backed headroom) required to step `L_soft` up |
| `MC_L1_FLOOR` | `64 KiB` | Below this, escalation drops `L_soft` to `0` |
| `MC_RECOVER_STEP_MIN` | `256 KiB` | Additive recovery step = `max(256 KiB, A / 8)` |
| `MC_MAX_MONITOR_ERRORS` | `2` consecutive | Invalid/failed reads trigger conservative `DEGRADED` mode |

**States and transitions:**
- **`NORMAL` (`L_soft = A`):** Effective L1 ceiling is `min(L_soft, A − U) = A − U`.
- **`NORMAL / RECOVERING → PRESSURED`:** Triggered by any of:
  1. `swap_in_use > swap_ref` and `swap_in_use − swap_ref > 256 KiB` (primary);
  2. `page_outs` forward delta `> 64` (ignoring backward resets where unsigned delta `> 0x10000000`, which re-anchor `po_ref = page_outs`);
  3. `phys_free < 512 KiB` for `≥ 2` consecutive samples spanning `≥ 1,000 ms` while `cache_current` shrank by `≤ 64 KiB`;
  4. Actual OS allocation failure (`memctrl_on_alloc_fail`, bypasses the 500 ms sampling gate).
  - **Escalation action (when outside `2,000 ms` cooldown, or on first transition from `NORMAL`):**
    - `base = (l1_used > 0 && l1_used < L_soft) ? l1_used : L_soft`
    - `L_soft_new = base / 2`; if `L_soft_new < 64 KiB` (or `L_soft_new == L_soft` while `L_soft > 0`), set `L_soft_new = 0`.
    - Advance watermarks: `swap_ref = swap_in_use`, `po_ref = page_outs`; reset `stable_count = 0`; arm `cooldown_until = now_ms + 2000`.
    - Request `sw_store_set_l1_cap(s, L_soft)` (trims unpinned L1 immediately outside paint, or defers safely to `sw_paint_end`).
- **Historical & stabilized elevated swap occupancy:**
  - `swap_ref` starts at initial `swap_in_use` (historical swap before session start produces delta `0`).
  - Whenever `swap_in_use < swap_ref`, lower `swap_ref = swap_in_use` immediately.
  - During cooldown, if `swap_in_use` rises in flight (as in §11 Phase 4) and then stops rising, `swap_ref` tracks the settled plateau at cooldown expiry so stabilized elevated swap neither re-triggers escalation nor blocks recovery. Continued growth `> 256 KiB` *after* cooldown triggers the next escalation.
- **`PRESSURED → RECOVERING → NORMAL`:**
  - A sample is **calm** iff no pressure trigger is active, `swap_in_use <= swap_ref` (not growing), and `(phys_free >= 1,024 KiB || (cache_reliable && V_eff_now >= H + 1,024 KiB))`.
  - After `4` consecutive calm samples spanning `≥ 2,000 ms` since the last state/cap change:
    - Enter `RECOVERING`, raise `L_soft = min(A, L_soft + max(256 KiB, A / 8))`, reset `stable_count = 0`, call `sw_store_set_l1_cap(s, L_soft)` (advancing `l1_soft_gen` so soft-refused images become eligible for retry).
    - When `L_soft >= A`, clamp `L_soft = A` and return to `NORMAL`.
- **`ANY → DEGRADED`:**
  - After `2` consecutive invalid/failed snapshots (or sudden loss of counter reliability), enter `DEGRADED`: stop trusting cache credit in the large-copy guard (`V_eff_now = phys_free`), cap `L_soft = min(L_soft, A / 2)` from any state (`A` was computed with cache credit that can no longer be verified; recovery in `DEGRADED` is bounded by the same `A / 2`; §15), log once, and rely on `phys_free` + allocation failures for the rest of the session.

### 13.4 Resource guarantees, retry semantics and large-copy guard

- **Hard invariant preserved:** `U + L <= A` and negotiated `LIMITS` (`A`, `R`, `max_encoded`, `max_decoded`, `max_images`) are never altered mid-session. `L_soft` is an independent byte ceiling (`0 ≤ L_soft ≤ A`); changing `U` never resets `L_soft`. Effective decoded ceiling is `L <= min(L_soft, A − U)`.
- **Four distinct refusal cases in `libsplitweb` (`sw_store.c`):**
  1. *Hard-budget exhaustion* (`U + dc > A`): `SF_MEMFAIL`, `DECODE_NO_MEMORY` once per revision, retried only on actual `released` growth or new `END_DOCUMENT`.
  2. *Temporary soft-limit refusal* (`U + dc <= A`, `dc > L_soft`): `SF_MEMFAIL | SF_SOFTFAIL`, `s->stats.soft_refusals++`, `DECODE_NO_MEMORY` once per revision, retried on actual `released` growth, new `END_DOCUMENT`, **or** `s->l1_soft_gen != im->mf_soft_gen && s->l1_soft_cap >= dc` (never fabricating `s->released`, never retrying continuously while `L_soft < dc`).
  3. *Allocation / guard failure* (`copy.create` returns `NULL`, the decoder returns `SW_DEC_NOMEM`, or the persistent PAL8 map cannot be prepared): `SF_MEMFAIL`, plus `SF_SOFTFAIL` when `L_soft < A` at that moment, so recovery unlocks retry once `l1_soft_gen` advances (implemented for all three paths in `4fa621e`, §15).
  4. *Pinning constraint* (`U + dc <= A` and `dc <= L_soft`, but pinned images in the active paint leave `< dc` room): `SF_BLOCKED`, `s->stats.pressure++`, no `DECODE_NO_MEMORY`, retried next paint.
- **Large-copy guard (`img_guard`, `size >= 1 MiB`):** takes a fresh advisor snapshot, runs the pressure controller update, refuses if active pressure is detected, and otherwise checks `caps_guard_ok(avail_now, size, H)` where `avail_now = V_eff_now` (when `cache_reliable && paging_reliable && state != DEGRADED`) else `phys_free_now`. Because fresh OS counters already reflect resident client pages, client `O`, `U`, and `L` are never subtracted a second time (no double-counting).
- **Known scope limit (L2-heavy and RAW-only workloads):** L1 eviction (`L_soft`) frees only decoded copies of compressed images. In a RAW-only session (`L = 0`) or an L2-heavy session where `U` approaches `A − R`, L1 eviction cannot free encoded blocks owned by the server (`L2`). Broader encoded-cache pressure management (e.g., protocol-level budget hints or server-side L2 eviction) remains a separate D7 investigation.
- **Note on swap occupancy:** Non-zero or rising `cpgSwapfileInUse` indicates swap-file backing reservation/activity by the OS, and does not by itself establish physical page eviction or synchronous disk I/O (`§11.3`).

## 14. D5.2 implementation, host validation and physical P233 results (2026-12-12)

### 14.1 Implementation summary

- **`libsplitweb` (`128552a`):** Minimal portable C89 L1 soft-ceiling mechanism preserving
  negotiated hard `LIMITS` (`U + L <= A`) and protocol 0.4 untouched:
  - `sw_session.{l1_soft_cap, l1_soft_gen, l1_trim_pending}`, `sw_image.mf_soft_gen`,
    `sw_store_stats.{soft_refusals, soft_evictions}`, `sw_store_set_l1_cap()`,
    `sw_store_trim_l1()`.
  - Effective L1 ceiling is `L <= min(L_soft, A - U)`; changes in `U` (L2 registration/free)
    never reset `L_soft`; server-managed L2 entries and pinned images are never evicted by
    soft-cap trims. Trims requested inside an active paint defer cleanly to `sw_paint_end()`.
  - Soft-refused images (`SF_SOFTFAIL`) deduplicate `DECODE_NO_MEMORY` once per revision, do not
    retry continuously while `L_soft < decoded_cost`, and become eligible for retry when
    `l1_soft_gen` advances with `L_soft >= decoded_cost` without fabricating `s->released`.
- **`client-win32` (`dd38b7e`, `55f8eac`):**
  - Portable C89 integer controller `src/memctrl.h`/`.c` (no `<windows.h>`, no floating point).
  - Win9x platform advisor `src/memadv.h`/`.c` outside `libsplitweb` (dynamic `ADVAPI32.DLL`
    registry queries, QPC overhead tracking, full range/unit validation, clean fallback on
    absent/invalid counters).
  - Wired into `src/main.c`, `src/doc.c` (`caps_compute`, `session_new`, `img_guard`,
    `mem_alloc`, `doc_mem_check`, `doc_mem_log_stats`), `src/draw.c` (paint boundaries),
    `src/test.c` (`memctrl` / bounded test-only `mempress`), and `tests/check_exe.py`
    (`ADVAPI32_DYNAMIC` verification).
  - Every session logs both the Strategy E budget (`V_eff`, `κ`, `R_cache`, `A`, `tier`) and the
    counterfactual Policy A budget (`V = phys_free`, `A_orig`, `tier_orig`).

### 14.2 Host validation (`[host]`)

All memory-heavy host suites ran sequentially (`make -j1`) inside a 2 GiB user cgroup scope:

- **`client-win32/tests/test_memctrl.c` (ASan/UBSan):** **231 checks, 0 failed**, covering:
  8/16/24/32/48/63.5/64/128 MiB profiles and intermediate capacities; `mc_kappa_1024`
  monotonicity and `UINT32_MAX` overflow safety; dual-reliability gate and invalid/missing
  counter fallback; historical swap occupancy, delayed burst, cooldown absorption, and recovery
  despite stabilized elevated swap; secondary `cPageOuts` trigger (`> 64`), sustained low-free
  non-shrinking vs actively shrinking VCache; real allocation failure stepping `L_soft` to `0`,
  hysteresis, and additive recovery; backward counter reset, 32-bit `page_outs`/`now_ms`
  wraparound, and `MC_DEGRADED` capping at `A / 2`; cache-aware `mc_guard_allow` without
  double-counting; integrated `memctrl` + `sw_session`/`sw_store` traces (pinned deferral,
  L2/RAW independence, `U` immutability, soft refusal dedup, recovery retry with zero
  fabricated `s->released`, clean 0-byte teardown).
- **`libsplitweb` (`test_l1_soft_cap` included):** `JPEG=turbo-mmx` GCC `test` 265,076/0, Clang
  `sanitize` 265,076/0, `differential` ok, `owlinux` 264,969/0 (exact scalar/MMX across
  `s0..s3`), `owlinux-trace` (`486` 0 MMX; `pentium`/`pentium2` 1,129 original MMX, 3 `EMMS`),
  `watcom` Win32 + 16-bit (`ms`/`mc`/`ml`) clean (peak RSS 915,332 KiB); `JPEG=ijg` `test` +
  `differential` ok; `JPEG=turbo` `test` 264,598/0 (peak RSS 81,252 KiB).
- **`client-win32` `check` & `fixturecheck`:** Both `JPEG=turbo-mmx` (`529,920 B`, 124,569
  instructions, 6 MMX regions / 2 `CPUID` / `EMMS` ok, 57/57 reviewed ambiguities, 3 static DLLs
  + dynamic `ADVAPI32.DLL`, `fixtures` 412,637/0, peak RSS 150,040 KiB) and unchanged default
  `JPEG=ijg` (`380,416 B`, 85,043 instructions, 57/57 ambiguities, `fixtures` 412,637/0, peak
  RSS 170,456 KiB) passed. `third_party verify` passed.

### 14.3 Physical P233 validation (`[hw]`)

Six sequential W9xRunner jobs on the Pentium MMX 233 reference machine (`phys_kib=65020`,
Windows 98 Lite 4.10.2222 A, 1024×768 8 bpp halftone identity palette, QPC 1,193,180 Hz) running
production `client-win32/build/turbo-mmx/SPLITWEB.EXE` (`529,920 B`) against sandboxed Chromium
`server/browse.py` + `d1_proxy.py` + `pagesrv.py`. All 6 jobs exited `0` (`RESULT: ok`, 0 errors,
0 checks skipped, `heap live 0`, `GDI objects live 0`), with **30 of 30 decoded-buffer CRCs equal**
via `d1_verify.py`.

| Job | Configuration / scenario | Initial `free` / `R_cache` | Counterfactual Policy A `A` | Strategy E `V_eff` → `A` (`κ=0.5`) | Advisor queries (avg / max) | Outcome |
|---|---|---:|---:|---:|---:|---|
| `j1` (`20261212-093229-7a87a8b0`) | MMX `s2`, 2 sessions (`d1a`→`d1b`→Back→reconnect→`d1a`) | 13.51 / 29.00 MiB | 5.70 MiB (tier 1) | 28.01 → **19.05 MiB** (tier 1, `0.30 P`) | 13 (255 / 360 µs) | `NORMAL`, 0 escalations, 5/5 CRCs |
| `j2a` (`20261212-093402-e9c50972`) | Scalar `s2` (`JpegMmx=0`), `d1a`→`d1b`→Back | 13.37 / 29.14 MiB | 5.56 MiB (tier 1) | 27.94 → **19.05 MiB** (tier 1) | 7 (1,091 / 5,943 µs*) | `NORMAL`, 0 escalations, 4/4 CRCs |
| `j2b` (`20261212-093838-f9d7e09c`) | MMX `s2`, `d1a`→`d1b`→Back (paired with `j2a`) | 13.23 / 29.27 MiB | 5.42 MiB (tier 1) | 27.86 → **19.05 MiB** (tier 1) | 7 (266 / 400 µs) | `NORMAL`, 0 escalations, 4/4 CRCs |
| `j2c` (`20261212-094151-f0f17d0c`) | MMX `s3` (`JpegIdct=fast`), `d1a`→`d1b`→Back | 13.08 / 29.40 MiB | 5.28 MiB (tier 1) | 27.78 → **19.05 MiB** (tier 1) | 7 (387 / 971 µs) | `NORMAL`, 0 escalations, 4/4 CRCs |
| `j2d` (`20261212-094426-50a505c5`) | MMX `s2`, `ImageBudgetKiB=450` (lowering override + eviction) | 12.93 / 29.54 MiB | 450 KiB (lowered) | 27.70 → **450 KiB** (lowered) | 6 (1,035 / 4,695 µs*) | `NORMAL`, 5 LRU evictions, 7/7 CRCs |
| `j3` (`20261212-094622-a9e70490`) | MMX `s2`, bounded 16 MiB pressure + release + recovery | 12.79 / 29.67 MiB | 4.99 MiB (tier 1) | 27.63 → **19.05 MiB** (tier 1) | 74 (**203 / 400 µs**) | `NORMAL→PRESSURED→RECOVERING`, 2 soft evictions, 6/6 CRCs |

*\*Single OS preemption spike (~4.7–5.9 ms) during one PerfStats read; steady-state cost across 74 queries in `j3` was **203 µs mean, 400 µs max** (~0.20 ms per sample).*

**Bounded live memory-pressure trace (`j3`, `20261212-094622-a9e70490`) `[hw]`:**
1. **Baseline (`before-press`):** `free = 11.76 MiB`, `cache = 32.14 MiB`, `swap = 224 KiB / 20 MiB`,
   `po = 54`, `L = 668,256 B` (4 decoded copies), `U = 84,167 B`, `L_soft = A = 19.05 MiB` (`NORMAL`).
   Historical `224 KiB` swap produced zero false triggers across all 6 jobs.
2. **Bounded pressure (`mempress grow 16`):** Allocated and touched `32 × 512 KiB = 16.0 MiB` in
   `695 ms` (`max_step = 235.1 ms < 250 ms`), reclaiming `4.25 MiB` from VCache (`32.14 → 27.89 MiB`),
   reaching `free = 0`, expanding swapfile `20 → 36 MiB`, with `swap_in_use = 224 KiB` (+0) and
   `po = 54` (+0) during growth.
3. **Transition `NORMAL → PRESSURED` (sample 8, ~1.8 s post-grow):** Asynchronous Win98 swap
   reservation raised `cpgSwapfileInUse` from `224 KiB → 928 KiB` (`+704 KiB > 256 KiB`) while
   `cpgFree = 0` with non-shrinking VCache dwelled `≥ 1,000 ms` (`reason = 0x5 = SWAP | LOW_FREE`),
   **while `VMM\cPageOuts` remained `54` (+0)**. The controller halved `L_soft` from `L`
   (`668,256 → 334,128 B`), immediately evicted 2 unpinned L1 copies (`soft_evictions = 2`:
   `image 2` 64 KiB + `image 5` 270 KiB), reduced `L` to `334,128 B`, restored `free` to `324 KiB`,
   and left `U = 84,167 B` and negotiated `A = 19.05 MiB` unchanged.
4. **Cooldown and stabilized elevated swap:** During the 2 s cooldown, `cpgSwapfileInUse` rose in
   flight to `1,940 KiB` and settled at `1,976 KiB` (`2,023,424 B`) after `mempress half` restored
   `free = 8.32 MiB`. No second escalation occurred (`escalations = 1`).
5. **Transition `PRESSURED → RECOVERING` and browsing recovery:** After `mempress release`
   (`free = 16.33 MiB`, `swap_in_use` stabilized at `1,976 KiB`), calm samples stepped `L_soft`
   additively twice (`334,128 → 2,830,896 → 5,327,664 B`, `recoveries = 2`, state `RECOVERING`)
   without blocking on the elevated swap plateau. Navigating `back` to `d1a.html` cleanly
   re-decoded evicted `image 2` (DEFLATE, `34 ms`) and `image 5` (JPEG MMX `s2`, `129 ms`, 6,704
   MMX calls), 6/6 CRCs equal. Exit state: `free = 16,388 KiB`, `heap live 0`, `GDI live 0`.

### 14.4 Scope separation and remaining untested conditions

- **Physically verified on P233/Win98 Lite (`[hw]`):** `memadv` PerfStats validation and ~0.20 ms
  sample overhead; Strategy E `κ = 0.5` budget (`A = 19.05 MiB`) vs counterfactual Policy A
  (`A = 4.99–5.70 MiB`); lowering-only `[images]` override (`j2d`); historical swap immunity;
  bounded VCache reclamation; asynchronous `cpgSwapfileInUse` detection with `cPageOuts = +0`;
  `NORMAL → PRESSURED` L1 soft eviction (`soft_evictions = 2`) with immutable `A` and intact `U`;
  2 s cooldown absorption of in-flight swap; `PRESSURED → RECOVERING` additive recovery across
  stabilized elevated swap; post-recovery re-decode and 0-leak exit.
- **Verified in synthetic host traces only (`[host]`, `test_memctrl` + `test_store`, NOT physically
  exercised on P233):** full return `RECOVERING → NORMAL` (script exited after 2 recovery steps),
  soft-limit refusal + recovery retry without fabricated `s->released`, `MC_DEGRADED` on repeated
  counter errors, `mc_on_alloc_fail` stepping `L_soft → 0`, `cPageOuts > 64` secondary trigger,
  32-bit wraparound/reset, L2-heavy/RAW-only stress, and `κ(P)` for `P ≤ 48 MiB`.
- **Physically untested platforms (`[calc]`/`[hyp]`):** 8/16/32 MiB machines, Windows 95, non-MMX
  486DX/Pentium CPUs, and future Win3.11/DOS clients.
- **Reminder:** Non-zero or rising `cpgSwapfileInUse` indicates Win98 swapfile backing activity,
  not necessarily physical page eviction or synchronous disk I/O. Broader encoded-cache (`L2`)
  pressure management remains deferred to D7.

## 15. Independent review of the D5.2 implementation (2026-12-12)

A different model from the one that wrote D5.2 read the six D5.2 commits against §13 and
re-read the existing physical logs (`j1`–`j3`). It ran no new physical job. The host validation
after the corrections is listed in §15.4.

### 15.1 Verified as specified

- **`κ(P)`:** `1024` up to `32,768 KiB`, integer interpolation with rounding up to `64,511 KiB`
  (continuous: `512` at `64,511`), `512` from `64,512 KiB`; the P233's `65,020 KiB` gives `0.5`.
  `κ(P)` uses OS-reported RAM. A nominal 64 MiB machine that reserves several MiB for shared
  video memory reports less and gets a slightly larger `κ` (about `0.56` at 60 MiB). This is the
  intended conservative direction for smaller effective RAM. [calc]
- **Arithmetic and units:** byte-valued VMM counters cross-checked against `dwAvailPhys`, page-
  valued VCACHE counters scaled by 4096. The credit `(R/1024)·κ + ((R mod 1024)·κ)/1024`
  reaches at most `0xFFFFFFFF` without overflow; `V_eff` saturates and is clamped to `P`.
  `GetTickCount` and `cPageOuts` wraparound are handled by unsigned differences, and backward
  `cPageOuts` jumps (`> 0x10000000`) re-anchor without a trigger.
- **Controller:** triggers, the 2 s cooldown (in-flight swap absorbed only once it has stopped
  rising), halving from `min(L, L_soft)`, the 64 KiB floor, additive recovery after four calm
  samples spanning at least 2 s, and `DEGRADED` after two consecutive monitoring errors all
  match §13.3. `test_memctrl` (231 checks) covers each transition.
- **Store invariants:** negotiated `LIMITS` are never written. `U + L ≤ A` holds, and
  `L ≤ min(L_soft, A − U)` is enforced for each new copy (`fits_l1`). Pinned copies are not on
  the LRU list and are never trimmed; a trim requested during a paint completes in
  `sw_paint_end`. A change in `U` never resets `L_soft`.
- **Retry and reports:** a soft refusal is retried only when `l1_soft_gen` has advanced **and**
  `L_soft ≥ dc` (no futile retry loop); `DECODE_NO_MEMORY` stays once per revision; image
  registration zeroes the slot, so no stale `SF_SOFTFAIL` survives reuse.
- **Allocator re-entrancy:** the controller hook in `mem_alloc` may trim L1 synchronously outside
  a paint. The charged allocator charges only after a successful base allocation, so a nested
  free keeps the accounting exact. No non-paint allocation site holds LRU pointers across the
  allocation, and every decode runs with `painting = 1`, which defers the trim.
- **ADVAPI32 and Windows 95:** registry functions are resolved through
  `LoadLibraryA`/`GetProcAddress` and released with `FreeLibrary`. The executable keeps three
  static DLLs (KERNEL32, USER32, GDI32); `check_exe.py` confirms ADVAPI32 is loaded at run time
  only. `HKEY_DYN_DATA\PerfStats` exists on Windows 95, but its counter set there is unverified.
  The advisor falls back cleanly to `phys_free` (Policy A) when it is absent.
- **Diagnostic isolation:** `memctrl` and `mempress` exist only in the `-t` script interpreter.
  `mempress` is bounded to `32 × 512 KiB` (16 MiB) and frees its chunks at teardown.

### 15.2 Defects corrected (each with regression coverage or a build check)

1. **Workspace and PAL8-map memory failures under pressure were hard failures** (`4fa621e`).
   §13.4 case 3 requires `SF_SOFTFAIL` when the soft cap is active. Only the `copy.create` path
   set it. A decode that ran out of workspace (`SW_DEC_NOMEM`), or whose PAL8 map could not be
   prepared, during pressure was then retried only after enough bytes were really released or on
   a new document, not after recovery. The three paths now share one rule (`L_soft < A`). New
   checks in `test_store.c` cover the soft case (retried after recovery, `released` unchanged)
   and the hard case (not retried by a cap change).
2. **PerfStats `StartStat` without `StopStat`** (`520e02b`). When `StartStat` was queried but
   fewer than five counters answered, the advisor returned without recording the start, so
   `memadv_close` skipped `StopStat`. This was only reachable on systems lacking counters (not on
   the P233); the fix is checked by the OpenWatcom build and `check_exe.py`.
3. **Pre-existing, outside D5.2: the `JPEG=turbo` executable failed the instruction check**
   (`42f7087`). OpenWatcom stored the initializer template of an automatic `const char *[4]` array
   at the start of `main.obj`'s code segment. Its DGROUP pointers decoded as two `BOUND`
   instructions that were not on the reviewed list. Whether such data decodes as an unlisted
   instruction depends on link addresses, so any configuration could hit it. The array is now a
   static constant in the data segment; all three JPEG configurations pass `make check`.

### 15.3 Specification text aligned, limitations and risks recorded

- **Text aligned with the implementation (§13.2–§13.4):** `DEGRADED` caps `L_soft` at `A/2` from
  any state; five of six counters suffice, with `cpgSwapfile` optional; the advisor lives for the
  process, not per session.
- **Reporting:** the `j3` escalation was triggered by swap growth **and** sustained low free RAM
  (`reason 0x5`), not by swap growth alone. The in-cooldown swap peak was 1,940 KiB; 1,976 KiB is
  the value after the cooldown, with `free` restored. §14.3 was already correct; the
  `BENCHMARKS.md` summary is corrected.
- **Limitation: sampling follows painting.** Samples are taken only at paint boundaries (at most
  every 500 ms), before large copies, and on allocation failure. With no painting there is no
  recovery: about four paints over two seconds are needed per step, and from `L_soft = 334 KiB`
  to `A = 19 MiB` takes eight steps. A soft-refused visible image is retried only at the next
  paint after a step. The physical recovery in `j3` was driven by scripted `memctrl check`
  samples, not by natural paints. Recovery with ordinary browsing is untested [hyp]. Any idle-time
  sampling or repaint-on-recovery refinement is a D7 candidate.
- **Risk: repeated low-free escalation on small machines [hyp].** After an escalation the low-free
  streak is kept. If `phys_free < 512 KiB` persists while VCache is at its minimum (so it cannot
  shrink), each cooldown expiry escalates again until `L_soft = 0`. Recovery then needs
  `phys_free ≥ 1 MiB` or cache-backed headroom (`V_eff ≥ H + 1 MiB`), which is unavailable with
  VCache at its minimum. If a 16 MiB Windows 9x machine idles in that state, decoded images could
  stay disabled for the whole session. This behaviour follows §13.3, so it is not a defect. It is
  the first item to observe on low-memory hardware, before any threshold changes.
- **Observation:** `j3` showed Windows 98 letting `cpgFree` reach 0 while VCache was still
  27.9 MiB (ten times its minimum), which is the situation the non-shrinking low-free trigger is
  designed for. [hw]
- **Tolerance note:** the `|cpgFree − dwAvailPhys| ≤ 256 KiB` check compares two non-atomic
  reads; under very fast allocation it could flag a false error, and two in a row make
  `DEGRADED` permanent. None occurred in 74 samples during the 16 MiB `j3` pressure run. [hw]
- **Unchanged scope limit:** L1 eviction cannot relieve L2-heavy or RAW-only pressure (D7).

### 15.4 Validation after the corrections [host]

`libsplitweb` (`JPEG=turbo-mmx`, the new default): `test` and Clang `sanitize` 265,090/0,
`differential` 12,864/12,864 in both modes, `watcom` Win32 and 16-bit (`ms`/`mc`/`ml`) clean,
`owlinux` 264,983/0 with the MMX routines running; `third_party verify` ok. `client-win32`:
`make check` for `turbo-mmx`, `turbo` and `ijg` (each `test_memctrl` 231/0 and `check_exe.py`
ok: 486/387 allow-list, 57/57 reviewed ambiguities), `fixturecheck` 412,637/0. Default executable
529,920 B, 124,566 instructions; MMX regions are original MMX only, with `EMMS` before every
`RET`. Two clean builds are byte-identical except for the PE `TimeDateStamp` (SHA-256 with that
field zeroed: `a6f81dfd505997fe99a2a4a11e1f68a2cd3cb7b92b36774121f3b4ca66fae1ee`). Every suite ran
alone in a 2 GiB scope with `make -j1`; peak RSS was at most 849 MiB (Clang sanitize).
