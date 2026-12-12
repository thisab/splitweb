# D5: Windows 9x memory availability and the image budget

Status: investigation (D5, 2026-12-12). **No policy is changed.** The current image budget
(`docs/IMAGES.md` §4) stays in force until a proposal below is reviewed and accepted.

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
- **[hyp] Not yet shown on hardware:** how quickly, and how fully, VCache gives pages back when
  an application touches new memory. Every proposal in §7 depends on it. The bounded experiment
  that would show it (§8) needs separate approval.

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

## 8. Experiment needed before adoption (needs separate approval)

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
