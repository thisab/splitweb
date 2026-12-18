# D8: integrated validation and release readiness

Status: **D8.1 accepted and closed (2026-12-13): G1, G3, G4, G5 met; G2 met for swap-triggered pressure and automatic
recovery on the combined evidence (§4.4, with its limits). D8.2 accepted and closed: stale `FD_CLOSE` after
socket-handle reuse corrected (D-171, D-173; §5). D8.3 automated portion accepted and closed (2026-12-13, §7):
start-up detection of unsupported modes (D-174) and the initial-window fit (D-175) accepted. Physical rendering and
geometry passed at 800x600 and 640x480, 8 and 16 bpp. Manual visual acceptance and the physical 16-colour check are
not passed: they are deferred to one consolidated operator campaign in D8.7 (D-176, §6.2). D8.7 human exploratory
validation (D-172, §6); final checks become D8.8. D8.4 accepted and closed (2026-12-14, D-181, §8.5): the P3 933 at
8, 16 and 32 bpp (§8.2.5); the P233 with 32 MiB physical at 800x600, 8, 16 and 24 bpp (§8.3.12); 16 MiB, Windows 95, 486 and
non-MMX are physically unvalidated. D8.5 accepted and closed (2026-12-14, D-182, §9.12): server isolation with four
concurrent sessions, admission control and cleanup on the host; Chromium contained in the test environment; residual
server memory characterized with explicit limitations, its long-term boundedness deferred to D8.7. D8.6 accepted and
closed (2026-12-14, D-184, §10.8): keep; `auto` resize rules, cache policy and fit prediction unchanged.**
Baseline `55717c1` (D7 accepted and closed); decisions through D-208.
D8.4 is closed (§8.5); D8.5 is closed (§9.12); D8.6 is closed (§10.8, D-184): C6 keep (§10.1, D-183), C3 run at 24 and
16 bpp (§10.4 to §10.7), no policy change. D8.7 plan approved (§11, §11.7, D-185); stage D (session ownership review) accepted and closed
with no correction (§11.8, D-186); stage C harness accepted (§11.9); C1 run 2026-12-14: preventive stop after 8 of 30 bursts, incomplete,
criterion 4 not evaluable (§11.10); evidence accepted, stability verdict not (D-187). C2 run 2026-12-14, capped at 8 bursts (D-187):
preventive stop after burst 5, no session object surviving the collection, growth 91 % allocator-retained memory (§11.11).
C accepted and closed with limitations (D-188). B run 2026-12-14 on the P233: 389 documents, RESULT ok, G3 on every document,
10 reconnects, document time flat; cycle-point memory in two stable states set by the reference-site rounds (§11.12);
accepted with limitations (D-189, §11.13). A prepared (§11.14); A1 run 2026-12-16: G10 not accepted, D8.8 and release on
hold (§11.15, D-190). After D9 and the D-200 to D-207 corrections, G10 browsing accepted with limitations
(2026-12-18, §11.19, D-208); the manual display checks (§6.2) remain; D8.8 plan prepared (§11.20). Plan origin: `docs/d/D7-CLOSURE.md` §8.2, reconciled here with the operator's
D8 brief. Nothing here changes the protocol, production defaults or accepted D7 behaviour.

Evidence tags as in D7: **[hw]** Pentium MMX 233, 64 MB, Windows 98 Lite (4.10.2222 A), SiS driver, 1024x768;
**[host]** notebook; **[code]**; **[model]**. A result on one configuration is not claimed for another.

## 1. Reconciliation with D7-CLOSURE §8.2

| D8 stage (brief) | D7-CLOSURE items | Change from §8.2 |
|---|---|---|
| D8.1 integrated client/server stability | M1, M2, M3 | none |
| D8.2 connection lifecycle | M4 | none |
| D8.3 display compatibility | M5, C2 | none |
| D8.4 legacy hardware and operating systems | M6, M7, C1, C5 | Windows 95, 486DX and 16/32 MiB become **conditional support requirements**: validated before support is declared, otherwise documented as limitations (no release block) |
| D8.5 server concurrency and resources | C4 | basic concurrent-session isolation and the rejected-candidate gallery become **mandatory**; scalability characterisation and SSIM band conversion stay optional, only if measured consumption justifies them |
| D8.6 conditional policy reassessment | C3, C6 | unchanged; any production policy change stops for approval |
| D8.7 human exploratory validation (new, D-172) | none | mandatory pre-release gate: the operator browses freely with the physical client; human acceptance required (§6) |
| D8.8 final checks (new; D8.7 before D-172) | §10 of the closure | executable, protocol, memory-safety and licensing checks on the final candidate, after D8.7 |

## 2. Release gates and hardware dependencies

| Gate | Stage | Needs | Available now |
|---|---|---|---|
| G1 long-session stability | D8.1 | P233, notebook | yes |
| G2 repeated pressure and recovery | D8.1 | P233 | yes |
| G3 integrated client/server accounting | D8.1 | notebook (planner), P233 (client) | yes |
| G4 mixed codecs engaging the planner pressure rule | D8.1 | notebook, P233 | yes |
| G5 image-heavy reference pages | D8.1 | P233, notebook with Chromium and Internet access | yes |
| G6 connection lifecycle (stale `FD_CLOSE`, handle reuse) | D8.2 | notebook model; P233 | yes; **defect reproduced and corrected, 50/50 P233 cycles (§5)**; awaits review |
| G7 minimum resolution; unsupported-mode detection and reporting | D8.3 | P233, **operator display changes** (800x600, 640x480; a 16-colour mode for the detection check if the driver offers one) | **automated part met (§7)**; manual visual acceptance and the physical 16-colour check deferred to D8.7 (§6.2), not passed |
| G8 concurrent-session isolation, gallery workload | D8.5 | notebook | yes |
| G9 final executable, protocol, memory-safety, licensing checks | D8.8 | notebook | yes |
| G10 human exploratory acceptance (mandatory; the agent never declares it passed) | D8.7 | **the operator**, P233, production client and server at release defaults | when the operator is available |

Conditional (validated before claimed; otherwise a documented limitation): Windows 95 (an operator-provided
installation; W9xRunner support on it confirmed first), 486DX and non-MMX Pentium (operator-provided hardware;
emulation for functional checks only), physical 16/32 MiB (operator RAM change), additional drivers and 15/32 bpp
(P3 933 activation by the operator, or another machine). Emulator installation needs operator approval.

## 3. Acceptance criteria by stage

Fixed before the campaigns; a criterion that cannot be evaluated is reported as missing evidence, not as a pass.

**D8.1** (§4 details the initial stage):
- G1: one P233 session of ≥ 100 server documents with heap and GDI 0 at exit; process commit at the same script point
  in each cycle varies by ≤ 64 KiB after the first cycle; median document time of the last third ≤ 1.15x the first
  third; no stall (every `wait` within its limit).
- G2: ≥ 3 induced pressure cycles **in which the controller leaves `NORMAL` on qualified evidence** (paging or
  allocation failure); after each release it returns to `NORMAL` unattended within the script's idle window, and
  images decode again (no persistent cache-pressure placeholder). (Tightened after the first P1 run: its 16 MiB cycles
  were absorbed by VCache, the controller never left `NORMAL`, and a return to `NORMAL` alone proved nothing.)
- G3: after every document end, the client's encoded total U equals the server planner's U; 0 mismatches.
- G4: the pressure rule fires on ≥ 1 document on host and device; host model invariants hold at every document.
- G5: the five D-007 reference sites load, scroll and navigate; RESULT ok; heap/GDI 0; G3 holds on them.
- Restoration (host): after an image-free page, a heavy page receives no more placeholders than an isolated visit
  (fewer is possible: images kept from earlier visits may be reused in a smaller pressure form).
  Extra placeholders in direct heavy-to-heavy transitions are recorded (C6 input), not failed, because the previous
  document stays paintable until the next ends (IMAGES.md 4.4).

**D8.2**: the stale-`FD_CLOSE` case is reproduced (host model with handle reuse) before any attribution; if
reproduced, a narrow correction with a negative control and ≥ 50 P233 reconnects without a spurious peer close; queued
notifications of a previous connection, pending data at shutdown, graceful close and reset each tested; E1's loop
unchanged.

**D8.3**: TR/TM pass and reference pages are usable at 800x600 and 640x480 (8 and 16 bpp) where the operator sets them;
a decision, with a tested message, on start-up detection of < 256 colours, or the recorded reason it is not reliable.

**D8.4**: per configuration actually provided: start, imports, TR/TM/TP, one network session with images, heap/GDI 0;
16/32 MiB: V measured, IMAGES.md 4.7 updated from measurement, A > 0 at 16 MiB with DEFLATE and JPEG. The P3 933
criteria are fixed in §8.2; each result is stated in one evidence category (§8.1, D-177); configurations that cannot
be provided are recorded as unvalidated, with no claim of support.

Status at closure (D-181): V measured at 32 MiB (as V_eff, Strategy E) and IMAGES.md §4.7 updated; the P3 and the 32 MiB
P233 criteria met (§8.2.5, §8.3.12); "A > 0 at 16 MiB" not evaluated (16 MiB deferred: missing evidence, not a pass).

**D8.5**: ≥ 4 concurrent sessions with different negotiated limits: each session's U, ids and frees match a
single-session run of the same script; no cross-session image or state; per-session memory released after
termination; peak server RSS recorded; the gallery workload completes within the server's limits.

Status at closure (D-182): met on the host for four concurrent sessions (§9.3, §9.7, §9.10); peak RSS recorded; per-session
Chromium processes and session objects released; server process memory not returned to its start-up level, characterized
with limitations (§9.11, §9.12).

**D8.6**: a recorded keep/change proposal with measurements; no default changes without approval.

**D8.7** (D-172): the operator's acceptance after free exploratory browsing (§6). Findings classified as
release-blocking defects, non-blocking defects, known architectural limitations, unsupported website capabilities or
post-release quality improvements; every release-blocking defect corrected with a targeted regression validation.
Automated evidence (document counts, checksums, accounting) is not accepted in place of it.

**D8.8**: as `docs/d/D7-CLOSURE.md` §10, on the final candidate accepted in D8.7.

## 4. D8.1 initial stage

### 4.1 Method

- **H (host, deterministic):** the real candidate encoder and planner (`server/swcore`) with the planner test's
  independent model (`server/tests/test_imgplan.py`) checking U ≤ A − max(R, D), the image count and the release rules
  after every document. Workloads extend D7 E6 (§5 of the D7 investigation): RAW, DEFLATE and JPEG mixes, byte-limited
  by scaling A, long sessions with revisits and image-free pages, three pixel formats.
- **P (physical, P233 at 1024x768x8, the display as set):** the production executable against the live synthetic
  server (`tools/synthetic/server.py`, the shared session core and planner) on the notebook, with A lowered through
  `[images] ImageBudgetKiB` so that the photo pages exceed the room, `mempress` cycles for pressure, `imgstat` after
  every document, `mem` (commit) at fixed points, server `--log-images`. Then the browsing server against the live
  reference sites.

### 4.2 Results (2026-12-13)

Executable `6ee7c29` `turbo-mmx` (the release-checked build, sha256 prefix `68d543a464a22c17`); server code unchanged
since D6.2. Raw logs, summaries and the job and harness scripts are kept in local records (not committed).

**H, host [host].** 18 sessions of 1,000 visits each over 12 pages (heavy photograph pages, mixed, RAW-heavy,
icon pages, two image-free pages; seeded): profiles 16 and 32 MiB with A scaled by 1, 0.5 and 0.25, formats RGB555,
RGB565, PAL8. 6 min 33 s, peak RSS 303 MiB.
- Invariants: the independent model raised nothing at any of the 18,000 documents (U ≤ A − max(R, D), image count,
  release rules).
- Pressure rule: fired on 2,366 documents in 5 runs (16 MiB at 0.5 PAL8 and at 0.25 in all formats; 32 MiB at 0.25
  PAL8). Where A leaves room for every page it correctly does not fire.
- Restoration: 0 of about 1,200 heavy-page visits after an image-free page had more placeholders than an isolated
  visit.
- Heavy-to-heavy transitions: 12 extra placeholders in one run (16 MiB x 0.5, PAL8, "reuse does not fit"), 0 in the
  others. Recorded as a C6 input (cache-aware availability), not a failure.
- Other placeholders were "no eligible form" (an image above the scaled per-image limit, TOO_LARGE) and "does not
  fit" at A x 0.25, as specified. RAW, DEFLATE and JPEG were all registered in every byte-limited run; ids are far from
  exhaustion.

**P1, long byte-limited session [hw, 1024x768x8].** Synthetic server live on the notebook; client `ImageBudgetKiB=320`
(A = 327,680, below every real profile, chosen so the photograph pages exceed the room; confirmed on the host first);
13 cycles of 8 pages, 4 `mempress grow 16` / release cycles, `imgstat` after every document.

| Run (job) | Documents | U client = server | Pressure-rule documents | Commit spread after cycle 1 | Document time, last vs first third | RESULT, heap/GDI at exit |
|---|---:|---|---:|---:|---|---|
| p1a (`20261213-151255-0b7fe6dc`) | 92 of 104 navigations | 92 / 92 | 13 | 20 KiB | 135 vs 183 ms | ok, 0 / 0 |
| p1 (`20261213-151720-d2d70021`) | 104 | 104 / 104 | 25 | 16 KiB (2,748-2,764 KiB) | 116 vs 231 ms | ok, 0 / 0 |

- In p1a each cycle ended on the address the next one opened; the server answered those 12 navigations with
  `SCROLL_TO FRAGMENT` (D-115), as specified, so the run had 92 documents, below the G1 threshold. The script was
  corrected and the job repeated; the first evaluation also paired documents by position and was corrected to skip
  fragment answers.
- 0 FAIL lines, 0 refused images, 0 memory failures, L ≤ A − U at every check. `pin-blocked` misses (217 by the end of p1) are the
  specified "Image cache full for this paint" of D-134 E3 when one paint's visible decoded copies exceed L ≤ A − U at
  this artificial budget; no memory failure is recorded for them.
- Pressure and recovery: in p1a no cycle left `NORMAL` (VCache absorbed 16 MiB: free memory 0, cache about 34 MB,
  page-outs unchanged). In p1 one cycle escalated on qualified evidence (swap +1.6 MB in one sample → `PRESSURED`,
  `L_soft` 327,680 → 163,840, trim L 101,328 → 35,264), and after release returned to `NORMAL` unattended with L back to
  101,328 (images decoded again). The other three stayed `NORMAL`. `imgfail` cannot drive the controller (D7.1: copy
  injection does not reach `mem_alloc`).

**P2, reference sites [hw, 1024x768x8].** Browsing server (sandboxed Chromium) live, default production limits
(A 19,974,144); the five D-007 sites twice, with scrolling (job `20261213-152125-bfeb6385`). All 10 documents loaded,
U client = server in 10 / 10, 175 images registered on the first pass and reused on the second (4 re-registered on the
changing news portal), 0 placeholders, 0 memory failures, 0 pin-blocked, RESULT ok, heap and GDI 0. Every real-site
image was DEFLATE at this profile (no JPEG, no pressure rule): mixed-codec evidence comes from H and P1.

### 4.3 Gate status after the initial stage

| Gate | Status | Evidence |
|---|---|---|
| G1 long-session stability | **met** for one 104-document session at 8 bpp | p1 |
| G2 repeated pressure and recovery | **met for swap-triggered pressure and automatic recovery** (operator, on the combined evidence of §4.4; limits there) | p1, p1a, g2 |
| G3 integrated accounting | **met**: 206 / 206 documents (p1, p2) | p1, p2 |
| G4 pressure rule, mixed codecs | **met**: host 2,366 documents; device 25 | H, p1 |
| G5 reference sites | **met** at 8 bpp, default profile | p2 |

Not covered by this stage: 16 and 24 bpp (the display is at 8 bpp; the operator sets modes), sessions longer than
about 4 minutes, real low-memory systems (D8.4).

The operator's review of this stage accepted G1, G3, G4 and G5, the harness corrections and the existing production
behaviour, and classed G2 as inconclusive (too few genuine pressure cycles, not a controller defect). One bounded
P233 campaign was authorized for it (§4.4).

### 4.4 G2 bounded pressure campaign (2026-12-13)

**Authorization and bounds.** One P233 campaign at 1024x768x8: ≥ 3 attempted pressure/recovery cycles; progressive,
page-touched allocation of at most 32 MiB in addition to the client; release after every cycle; the D7.1 stop
conditions; no change to controller thresholds and no forced transitions.

**Method.** One session against the live synthetic server, `ImageBudgetKiB=320` as in P1, the photograph page
`/photos2` loaded once (5 images, U 179,041, three decoded copies, L 131,392). Four cycles, each: samples before;
`mempress grow` to 8, 16, 24 and 32 MiB held, with 2 s (3 s after the last step) for the controller's own sampling
after each step; one paint and `imgstat` while held; release; plain samples 1, 3, 6, 10, 20 and 40 s after the release;
one paint and `imgstat` at the end. A plain `memctrl` sample reads the counters without running a controller check, so
every transition came from the controller's own periodic and idle sampling.

Test instrumentation (test mode only; no production code): the `mempress` cap rose from 16 to 32 MiB, and since
scripts cannot branch, a held allocation now halts further growth itself. After a paging stop (swap growth > 256 KiB or
page-outs > 64 during one grow), an allocation failure, the 20 s limit, or a second 250 ms step-latency stop, later
grows are skipped until the release. Each grow still stops at the first such event. Build: `make check` in all three
configurations, `check_exe` (54 of 54 ambiguous sites reviewed, imports unchanged); executable 464,384 bytes
(+512, test code only).

**Counting rule (fixed before the run).** A cycle is genuine only if the controller left `NORMAL` on qualified evidence
(swap, page-out or allocation-failure trigger bits) and, after release, returned to `NORMAL` without input. An
allocation/release cycle without qualified pressure does not count.

**Results [hw]** (job `20261213-153659-2681385e`, 211 s; executable sha256 prefix `ebdd59c1902e57dc`):

| Cycle | Held, touched (stops) | Free min | VCache before → min | Swap in use, peak growth | Page-outs | Controller (trigger) | `L_soft`; L | Soft refusals / evictions | Return to `NORMAL` after release | Images after |
|---|---|---:|---|---:|---:|---|---|---|---|---|
| 1 | 22.5 MiB (8, 16 reached; 2 latency stops, max step 920 ms, growth halted) | 0 | 35.2 → 27.6 MB | +3,196 KiB | +0 | `PRESSURED` twice (swap, 0x1) | 327,680 → 163,840 → 81,920; trim 131,392 → 65,328 → 30,064 | 2 / 2 | 3–6 s | L 131,392, redrawn without input |
| 2 | 26.5 MiB (24 reached; 1 latency stop, one 512 KiB step 1.95 s) | 0 | 27.6 → 23.4 MB | +32 KiB | +0 | `NORMAL` throughout | unchanged | 0 / 0 | n/a | unchanged |
| 3 | 30.5 MiB (24 reached; 1 latency stop, 871 ms) | 0 | 23.4 → 19.2 MB | +228 KiB | +0 | `NORMAL` throughout | unchanged | 0 / 0 | n/a | unchanged |
| 4 | 32.0 MiB (all reached, max step 54 ms) | 36 KiB | 23.4 → 22.8 MB | +2,668 KiB | +0 | `PRESSURED` (swap, 0x1) | 327,680 → 163,840; trim 131,392 → 65,328 | 0 / 1 | 3–6 s | L 131,392, redrawn without input |

- Genuine cycles: **2 of 4** (1 and 4). In cycles 2 and 3 Windows supplied the memory from free memory and VCache
  (free 0; VCache still at least 7.4 times its 2.6 MB minimum), swap grew by less than the controller's evidence threshold, and
  the controller correctly stayed `NORMAL`: low free memory alone is not evidence (D7.1). These two cycles are not
  counted.
- **Swap backing growth versus paging activity.** Both genuine escalations rest on growth of swap in use
  (`cpgSwapfileInUse`, +2.7 and +3.2 MB). The page-out counter stayed at the same value through the whole session, so
  page-outs were not demonstrated: D7.1 had already recorded that `cPageOuts` does not register this Windows 98
  activity. The long allocation steps (0.49–1.95 s for 512 KiB) occurred with and without swap growth (cycle 2:
  1.95 s with +32 KiB). Attributing them to VCache shrinking is a hypothesis [hyp]; they do not show paging.
- Recovery: in both genuine cycles the first post-release sample still showed `PRESSURED` (1 and 3 s) and the 6 s
  sample showed `NORMAL` with `L_soft` back to A. This is consistent with the 2 s cooldown and the 2 s recovery window.
  The sample spacing bounds the latency to 3–6 s. Soft-refused images were redrawn automatically (one repaint each),
  and L returned to its pre-cycle 131,392 before the end-of-cycle paint. The imgstat "memory failures" (2, cycle 1)
  are these two soft-limit refusals (temporary, retryable), not allocation failures. There were 0 allocation failures,
  0 guard or heap refusals and 0 FAILED images, and U was unchanged throughout.
- After release, swap in use stayed 380 KiB (cycle 1) and 328 KiB (cycle 4) above its pre-cycle level, without
  further growth over the 40 s window. Over the session it rose by 968 KiB. Windows 98 releases swap pages only when
  they are touched or freed; the client's own memory returned to its baseline (below).
- Responsiveness: the message loop's longest gaps were 932 ms during cycle 1's slow step, 274 ms after cycle 1's
  release and 479 ms during cycle 4's recovery repaint. Full repaints took 92 and 117 ms while held against 70 ms
  otherwise. Every step finished within the 20 s limit; the runner stayed alive and idle after the job.
- Cleanup: every release freed exactly the held amount; RESULT ok, 0 FAIL lines; heap and GDI 0 at exit; library
  charge 414,704 bytes and process commit 2,684 KiB both before cycle 1 and at the end (5 images, 3 copies).

**G2 status: inconclusive.** This campaign produced 2 genuine cycles of the 3 required. Together with the P1 cycle
(§4.2), 3 genuine cycles exist across two sessions (16 MiB and 32 MiB loads). All were swap-triggered, and all
recovered unattended with images restored. Whether that combined evidence satisfies G2 is for the operator to decide.
As the authorization directs, no further attempt was made. Further physical validation is deferred to the actual
low-memory configuration (D8.4: physical 16/32 MiB). No controller defect was observed: every escalation had
qualified evidence, no escalation occurred without it, and every recovery needed no input.

**Operator review (2026-12-13): G2 met for swap-triggered memory pressure and automatic recovery**, on the combined
evidence: three qualifying cycles across two sessions, every qualifying escalation after a valid controller trigger,
every recovery without operator intervention, no inappropriate escalation in the non-qualifying cycles, temporary
soft-limit refusals recovered, no production defect. The test-only `mempress` changes are accepted; controller
thresholds and production behaviour are unchanged. Limits that stay recorded: pageout-triggered pressure was not shown
physically; allocator failure was not exercised; the three cycles were not consecutive; P233 only; residual swap growth
of 968 KiB over the session; the slow allocation steps are not attributed to disk-cache reclamation. The remaining
low-memory validation stays with D8.4, and the final soak monitors cumulative swap growth, process commit, heap
occupancy, GDI objects and recovery behaviour. The 32 MiB campaign is not repeated (its authorization is used up).

### 4.5 Follow-up items retained (operator review, 2026-12-13)

- **C6 evidence (cache-aware availability, D8.6).** The 12 extra heavy-to-heavy placeholders of H are retained as
  concrete evidence. Reproduction: the H workload (12 pages; weights 3 for heavy and mixed pages, 2 for RAW, icon and
  diagram pages, 1 for image-free pages), profile 16 MiB at 1024 pixels with A x 0.5 (A = 1,069,547), PAL8, 1,000 visits,
  seed CRC-32 of `ram16/0.5/pal8`, planner code as of `bb2a021`. Expected: 322 pressure-rule documents, 863
  heavy-to-heavy transitions with 12 extra placeholders (all "reuse does not fit"), 0 placeholders in isolated visits,
  0 restoration failures after image-free pages. The scripts and expected output are frozen in local records. No
  cache-policy change is made before D8.6.
- **Longer soak.** The 104-document P1 session establishes repeated-navigation stability over its interval (about
  4 minutes). A longer-duration soak is retained for final D8 validation, without repeating the full workload matrix.

## 5. D8.2 connection lifecycle (2026-12-13)

**Result: defect established and corrected (D-171).** A queued `FD_CLOSE` of a closed socket, delivered after the next
socket received the same handle, terminated the new healthy connection. Reproduced in the host model and on the P233;
with the correction, 50 of 50 P233 reuse cycles kept their new connection. Review (same day): the first correction's
64 message numbers in strict rotation could collide after wraparound, and its safety rested on how few attempts can
begin while a message is queued, which no documented guarantee bounds. A retirement marker now gates the reuse of each
number (§5.2); the invariant rests on two documented facts only (§5.1). Final checks: a marker is now posted only
for a source whose cancellation succeeded (two narrow defects corrected, §5.6), and the host transport model no longer
loses events silently (§5.7; one E1 model statement superseded, production unchanged).

### 5.1 Notification lifecycle: what is documented, assumed and observed

| Item | Documented (Windows Sockets 1.1, 20 Jan 1993) | Client assumption before D-171 | Observed [hw] P233, Windows 98 Lite |
|---|---|---|---|
| Cancellation (`WSAAsyncSelect(s, h, 0, 0)`) and `closesocket` | posting stops at once; messages already queued may still be delivered and must be expected (4.3.7) | queued messages of a closed socket are recognised by their handle | an `FD_CLOSE` queued before `closesocket` was still queued after it in 58 of 58 cycles and was dispatched afterwards |
| Socket handles | opaque, any value but `INVALID_SOCKET` (2.6.1); `closesocket` releases the descriptor; no guarantee against reuse | a new socket has a different handle | every socket of every session had handle `0x28` (74 sockets in three jobs) |
| Message number | chosen by the application per socket, one per socket (4.3.7) | one number for every socket | per-attempt numbers work as documented |
| `FD_CONNECT`, `FD_CLOSE` | no re-enabling function: posted once | (not relied on) | one each per socket |
| `FD_CLOSE` and data | posted when the peer's FIN arrives (1.1: data may still be unread); error 0 graceful, `WSAECONNRESET` reset; no `FD_READ` announces the close | reading continues until `recv` returns 0, bounded by 5 s | a document sent with FIN at once arrived whole before the close; reset reported with error 10054 |
| Cancelled name lookup | its message may still be queued (`WSACancelAsyncRequest`, `WSAEALREADY`) | recognised by its task handle | 6 pending lookups cancelled with result 0; no message from them afterwards (§5.6) |
| Dispatch order | posted messages are appended to the end of the queue and received first in, first out; retrieved before input, `WM_PAINT` and `WM_TIMER` (Win32 "About Messages and Message Queues", `GetMessage`) | first version: a stale message cannot outlast 63 further attempts. Now: only the order of messages with the same number (the retirement marker) | consistent: stale messages were dispatched before the new attempt's own |

**Reachability.** The stale message must be dispatched after the new socket exists. That happens when the close and
the new connection occur in one handler (Settings with a changed endpoint, a display change that invalidates the
session's mask features, a features mismatch at `HELLO_ACK`, test scripts) or when a posted message queued ahead of the
stale one opens the connection (a script step). When the client closes because `recv` returned 0, the queued
`FD_CLOSE` is dispatched while no socket exists and was always ignored.

**Reachability of the rotation's wraparound (review) [code].** For the first version to fail, 64 attempts must begin
while one message of an earlier attempt with the same number is still queued. Attempts begin only in
`ensure_connected`, at most one per handler: address bar, the navigation after the Settings dialog, `WM_DISPLAYCHANGE`
and a features mismatch at `HELLO_ACK` (both act only on a ready session, which needs a message of the current
attempt, posted after any stale one), one script step per posted script message, and `netreuse`. An immediate failure
(lookup, socket, `WSAAsyncSelect`, `connect`) consumed a number but starts nothing further. No loop retries
connections. Modal loops (Settings dialog, message boxes) dispatch posted messages; production code never removes
messages with a filter; input is retrieved after posted messages. Name lookups carry the same risk through their own
numbers. In production sequences only a few attempts can begin while a given message is queued; 64 are not reachable
today. The bound depends on retrieval details of Windows 95 USER that are not documented and on every future path
keeping to one attempt per handler, so it is not an invariant; the correction does not rely on it.

**Other findings [code].** A repeated `FD_CONNECT` would have started the session twice; a repeated `FD_CLOSE`
restarted the 5 s bound; `pt_connect` left its socket open, with notification registered, when `WSAAsyncSelect` or
`connect` failed at once. None was observed physically. All are corrected narrowly (D-171).

### 5.2 Correction

Each connection attempt holds one of 64 slots (`src/netid.c`, portable); its socket messages use
`WM_APP_SOCKET0 + slot` and its lookup message `WM_APP_LOOKUP0 + slot`; a message counts only if number and handle are
both the current attempt's. When the attempt ends, notification is cancelled, the socket closed, and a retirement
marker posted on each number the attempt registered (`wParam` `INVALID_SOCKET`, or 0 for the lookup: values Windows
Sockets never sends). The slot is free once its markers are dispatched back; the next attempt takes the next free slot.

**Invariant.** (1) Windows Sockets posts nothing for a registration after `WSAAsyncSelect(s, hWnd, 0, 0)`,
`closesocket` or a successful `WSACancelAsyncRequest` returns (1.1, 4.3.7; a lookup that already completed has its
message queued or dispatched). (2) Posted messages are appended to the end of the queue, so of two with the same number
the earlier is retrieved first, under any filter and whatever the order across numbers. Each marker is posted after
the cancellation, so when it comes back no message of the retired registration can remain queued; a slot is reused only
then. The number of attempts, the message loops, filters and handle values do not enter the argument. If all 64 slots
wait (reached only in the model's artificial wraparound and churn stalls, never in a production sequence), the attempt
is refused and logged rather than reusing a slot early; a marker that cannot be posted leaves its slot out of use, logged.
Mechanism costs: one `PostMessage` per registered number per attempt, one byte per slot. Reentrancy: none
(`PostMessage` dispatches nothing; markers are counted in the window procedure like any message). Genuine `FD_CLOSE` handling, pending-data reading, the E1 receive
slice, the protocol, the transport interface and every timeout are unchanged; nothing polls or waits. The rule is
connection identity: it does not depend on which event is stale, on timing or on handle values. Test-only additions:
`netid gen|legacy` and `netreuse MS URL` (test.c), and `test.invalid/end`, `end-later`, `reset` in the synthetic server
(whole document, then FIN at once, FIN after 1 s, or RST after 1 s; `server/tests/test_synthetic_close.py`).
Executable 467,456 bytes with the marker (turbo-mmx; 465,920 for the first version); imports: `Sleep` and
`PeekMessageA` added to the Windows 95 list (only `netreuse` calls them); the marker adds none. `netstats` reports the
slots waiting for markers and the attempts refused.

### 5.3 Host model [model]

`tests/test_rxloop.c` (`make rxcheck`): every message carries its message number, its handle, and (for the check only)
the attempt that posted it, and passes through `netid.c`; the connection layer around it is net.c's, including the 5 s
EOF bound and the markers. Queue order is a parameter, not an assumption: posting order (FIFO), any order across
numbers with posting order within a number (`D_BYNUM`, what the documented queue guarantees under filters), and any
order at all (`D_ANY`, a negative control that violates the documented order). Figures are from the corrected model
(§5.7): every run fails on a lost message. Wrong rules for comparison: the handle alone (before D-171), the message
number alone, the same slot again at once, the first version's 64 slots in strict rotation without markers, the
barrier that ignores lookup cancellation results (b78c7ee, §5.6), and three for the corrections.

| Rule | Scenario failures (15 scenarios × reused/new handle × FIFO/`D_BYNUM`), each of 5 streams | Wraparound: messages of another attempt acted on (8 runs each: handle reused/new, FIFO/`D_BYNUM`, genuine close/reset afterwards) | Churn (S01, S02, S06, S11; 160 runs × 300 attempts per cell): messages acted on by another attempt, FIFO / `D_BYNUM` / `D_ANY` |
|---|---|---|---|
| production (slots, markers) | 0 of 60 | 0 at 63, 64, 65, 128, 200; refused exactly *K* − 63; genuine close and reset end by their own cause | **0 / 0** / 177 (the `D_ANY` control: markers overtaking their slot's messages are detected); 18,068–18,832 attempts refused during stalls; unhealthy ends 0 / 0 / 69 of 160 |
| 64 slots in strict rotation (first version) | 0 of 60 (needs ≥ 64 attempts) | 0 at 63; **8, 12, 20, 24** at 64, 65, 128, 200 | 461 / 468 / 401 |
| handle alone (before D-171) | 16: with a reused handle, stale graceful and reset `FD_CLOSE`, stale `FD_READ`, stale `FD_CONNECT` (success, failure), stale lookup, graceful close (unread, all read) after a new attempt | 494–500 at 63 (later sizes: the last attempts are refused, so no attempt is current while the queue drains) | 14,081 / 11,805 / 13,485 |
| message number alone | 4: unrelated handles | n/a | n/a |
| same slot again at once | 20 (as the handle alone, and the uncancelled-lookup buffer case) | n/a | 36,081 / 35,947 / 37,285 |
| `FD_CLOSE` dropped | 12: genuine close after all data read, reset, EOF bound | n/a | n/a |
| repeated `FD_CONNECT` handled | 4 | n/a | n/a |
| repeated `FD_CLOSE` extends the bound | 4 | n/a | n/a |
| lookup cancellation result ignored (b78c7ee) | 8: an uncancelled lookup completing while a new lookup's result waits (the shared buffer overwritten), and after 64 further attempts with the same task handle | n/a | n/a |

Each wraparound run queues the first connection's `FD_CLOSE` and reset, then begins *K* further attempts without
dispatching anything; each is connected (or its lookup completed) and leaves one more stale message (`FD_CLOSE`,
reset, `FD_READ`, `FD_WRITE`, a repeated `FD_CONNECT`, in turn); then the queue drains. This is not a production
sequence (one attempt per handler); it shows the rule's bound. Churn interleaves attempts with 0–8 dispatched messages
and stalls of 40–100 attempts, handles always reused on odd seeds (the Windows 98 behaviour) and in 3 of 4 otherwise,
one attempt in four through a lookup; the slots wrap many times per run. A stall longer than the free slots refuses
the rest of its attempts under the production rule (an artificial sequence, like the wraparound). Stale `FD_READ`s now count as failures when
acted on (the earlier table counted only closes). Graceful close with data unread (1.1 early `FD_CLOSE`) and after all
data were read, reset and connection failure all end the connection by their own cause. The E1 receive counters of
the first D8.2 report matched the accepted D-165 figures only because both came from the same lossy model; §5.7 has
the corrected figures. 12,524 checks, 0 failures, under ASan/UBSan; peak RSS 423 MB, 127 s.

### 5.4 P233 [hw, 1024x768x8]

Live synthetic server on the notebook. Each cycle: on a ready connection, `go test.invalid/end-later` (odd cycles) or
`test.invalid/reset` (even); `netreuse 3000` waits, without dispatching, until the `FD_CLOSE` is the first queued
message of the socket (876–1,086 ms), closes, peeks again, and opens the next connection (scene page) in the same
command; the new connection must still be ready 5.6 s after its document (past the 5 s bound).

| Job | Rule | Cycles | Handle reused | `FD_CLOSE` queued after `closesocket` | Stale `FD_CLOSE` dispatched to the new socket | New connections terminated | RESULT |
|---|---|---:|---:|---:|---|---:|---|
| pilot `20261213-162711-6b8d4887` | production | 2 | 2 | 2 | 2, ignored | 0 | ok |
| control `20261213-162828-21236717` | handle alone (test switch) | 6 | 6 | 6 | 6, accepted | **6**: 3 graceful → closed by the EOF bound ("the server closed the connection"; that server never closed it), 3 reset → closed at once | 6 FAIL (expected) |
| main `20261213-163006-b10c8aee` | production | 50 (25 graceful, 25 reset) | 50 | 50 | 50, ignored | **0** | ok |

The main job then ended four connections from the server side, each by its own cause: `end` (document whole, then
"the server closed the connection"), `end-later` (same, 1.2 s), `reset` ("lost (reset ...)", 1.1 s), `drop` (closed
inside the document, kept incomplete); a final connection loaded normally. Heap and GDI 0 at exit; process commit
2,184 KiB at start and 2,380 KiB at the end with a document shown; longest input call 33 ms, longest message-loop gap
200 ms (connection set-up inside `netreuse`). Executable sha256 prefix `fbabe419a27926b1` (first version, turbo-mmx).

Confirmation of the retirement marker (review), same procedure, the gen script with more cycles:

| Job | Executable | Cycles | Attempts (slot wraps past 64) | Stale `FD_CLOSE` dispatched to the new socket | New connections terminated | Slots waiting / attempts refused at each `netstats` | RESULT |
|---|---|---:|---:|---|---:|---|---|
| `20261213-171557-45b0ab45` | `849be92a82cbdf0d` | 70 (35 graceful, 35 reset) | 75, slots in turn (11 past 64; attempt 75 in slot 10) | 70 (35 error 0, 35 error 10054), all ignored | **0** | 0 / 0 | ok |
| `20261213-172450-ba09eb31` | `4b7baa924987fc67` (final) | 2 | 7 | 2, ignored | 0 | 0 / 0 | ok |

The first job showed every marker returning on Windows 98 (no slot ever waiting at a `netstats`, none refused, the
slots reused after wraparound with the same handle `0x28`), the same genuine ends as before, heap and GDI 0 at exit. It
also logged one failed marker post at exit: `net_shutdown` runs after the message loop, when the frame is already
destroyed. The final executable posts no markers during shutdown (nothing follows); its pilot logged none. Run time
490 s for 70 cycles.

### 5.5 Limits

- Windows 98 Lite on the P233 only; Windows 95, 486 systems and other Winsock stacks are not observed (D8.4). The
  immediate reuse of handle `0x28` is this stack's behaviour, not a guarantee.
- The hazardous sequence was created deterministically by the test command; how often user actions reach it was not
  measured. A stale `FD_READ`, `FD_WRITE` or `FD_CONNECT` was not produced physically (model only); neither was a stale
  lookup message.
- The host model shows the client correct under the documented rules; that Windows follows them in other sequences is
  not shown by it. Lookup and socket cancellation failures are model-only (§5.6).
- Whether a physical workload drives rule A into the overload regime of §5.7 (for example a long download to a slow
  client on a fast network) is not measured. The retirement marker's two premises (nothing posted after cancellation; posting order within a
  message number) are documented and consistent with the P233 runs, not proven for every Winsock stack.

### 5.6 Final edge-case checks (review of the retirement marker)

| Check | Finding | Evidence |
|---|---|---|
| `PostMessage` fails during normal operation | the slot counts the markers it posted; one that never returns keeps the slot waiting for the session (logged). Refusal follows only if all 64 are lost | [code]; host unit checks: 300 later attempts never take the slot |
| one of two markers fails | the slot waits for both numbers' markers; one returning leaves it waiting | host unit check |
| marker values | `INVALID_SOCKET` is never a socket (2.6.1); 0 is never a task handle (`WSACancelAsyncRequest` notes). Only the client posts in its range (`WM_APP`+0x100 to +0x17F; its other private messages are `WM_APP`+1 to +6) | [spec, code]; a broadcast by hostile local software is outside the trusted-machine model |
| slot exhaustion | `pt_open` runs only from `ensure_connected` with the connection idle and retires the previous attempt first, so no connection exists to damage; the attempt reports "Cannot connect", logs the refusal and counts it in `netstats`. A refusal changes no slot; the slot whose marker returns first is the one reused | [code]; host unit checks |
| shutdown bypass | `net_down` is set only in `net_shutdown`, called once after the message loop has ended; ordinary reconnects never set it | [code] |
| socket cancellation | silent once `WSAAsyncSelect(s, hWnd, 0, 0)` or `closesocket` succeeds (4.3.7). **Defect corrected:** if both failed, a marker was still posted; now none is and the slot stays out of use | [spec, code]; host unit check; P233: both calls succeed on every close |
| lookup cancellation | 0, `WSAEALREADY`, `WSAEINVAL`: nothing more can be posted (completed and queued or dispatched, or no operation with that handle). **Defect corrected:** after `WSAENETDOWN` (or `WSAEINPROGRESS`, unreachable: the client makes no blocking call) the lookup may still complete, and the marker was posted anyway: its late completion could be taken by a later attempt with a reused task handle, or overwrite the shared result buffer while a newer lookup's result waits (a connection to the old name's address). Now the lookup becomes the slot's orphan: no marker, its own completion retires the number, no new lookup starts meanwhile | [spec, code]; host: scenarios "uncancelled lookup ... while a new lookup's result waits" and "... after 64 further attempts" pass for production, fail for the b78c7ee rule (8 of 60); unit checks |
| result buffer lifetime | `hostent_buf` is static for the process; Winsock copies the result before posting, so the buffer of the current lookup is read only in its own completion handler; with a cancelled or completed lookup nothing else writes it | [spec, code] |
| lookup handle reuse | a new lookup with the same task handle in another slot differs by number; in the same slot, only after the barrier | host scenarios (stale lookup, orphan after 64 attempts) |
| socket close and lookup | independent: each source is judged on its own cancellation result | [code] |

P233 [hw], final executable `2f563c6f1de82358`, server named `lookup.invalid` (never resolves) in
`20261213-185548-6a58a1be`: 6 lookups completed with `WSAHOST_NOT_FOUND` (11001), 6 pending lookups cancelled with
result 0 and no message from any of them in the following 2 s, no slot left waiting, none refused, RESULT ok, heap and
GDI 0. Socket pilot `20261213-185631-3f313ea3` (2 reuse cycles): no cancellation failure, no slot waiting, RESULT ok.
The cancellation failures themselves are host-model evidence only.

### 5.7 Transport-model integrity and E1 revalidation (D-173)

**Finding [model].** The E1 model's 8,192-entry queue silently dropped posts when full. Affected: stream S10 only,
rule A, one-byte schedule, seeds 2001 and 2003, 7 of 196 runs; 546,480 `FD_READ` or input posts and one peer reset.
With an unbounded queue those runs reach 92,421 queued messages. Cause: each `recv` that finds data re-enables
`FD_READ` and posts (documented; several reads per message may produce several messages); the one-byte schedule
delivered a segment every 0–200 µs, faster than the model client's `recv` cycle, so every read found new data and
each slice posted many messages while consuming one. A second schedule defect compressed slower one-byte schedules
the same way: the race injection pulled the next arrival forward from any distance. Input scheduling did not
contribute (input rates 0 and 15 % give the same high-water), nor did spurious duplicates. Liveness, termination and
output were not affected (0 stalls, wrong outputs and premature closes with and without the loss); the receive-loop
comparison was.

**Correction.** Queue bounded by the documented `PostMessage` limit (10,000) with a failure, never a drop, on
overflow; posted messages retrieved before input; race injection limited to arrivals within the `recv`; one-byte
segments 0–3 ms apart (the physical E1 fragment pace); the fast pace kept as a named overload experiment on streams
under 10,000 bytes; queue, posting and input-wait counters added. The deliberate "one `FD_READ` lost" injection is
counted separately (111 and 117 losses in 200 runs each).

**Revised E1 comparison [model], 196 schedules per stream and rule** (A = production `confirm`, B = `short`):

| S10 (205 KB) | A recorded (lossy) | A without loss, old schedules | A corrected | B recorded | B corrected |
|---|---:|---:|---:|---:|---:|
| `recv` / would block | 937,926 / 32,052 | 1,018,715 / 112,855 | 3,964,612 / 1,978,371 | 654,924 / 5,262 | 2,002,338 / 23,775 |
| `FD_READ` dispatched | 360,480 | 905,996 | 1,986,433 | 649,813 | 1,978,773 |
| timer slices / `FD_WRITE` | 353 / 9,712 | 353 / 9,712 | 24,078 / 21,606 | 23,741 / 9,370 | 10,906 / 21,528 |
| queue high-water | 8,192 (full) | 92,421 | 63 | not recorded | 49 |
| posted / dropped | not recorded / 546,481 | – / 0 | 2,203,070 / 0 | – / 0 | 2,195,298 / 0 |
| input wait mean / max | not measured | – | 21 µs / 70 ms | – | 14 µs / 43 ms |
| stalls, wrong, premature; graceful ends by read | 0, 0, 0; 146 | 0, 0, 0; 146 | 0, 0, 0; 147 | 0, 0, 0; 143 | 0, 0, 0; 143 |

The corrected totals are larger because the one-byte schedule is now paced, so each byte is one read (and under A one
confirmatory read). Small streams (S01, S02, S06, S11), corrected: 0 stalls, wrong outputs and premature closes for
both rules, high-water ≤ 8, `FD_READ` messages within 1 % between A and B, A about twice B's `recv` calls (the
would-block confirmation), mean input wait ≤ 12 µs. Negative controls: re-enable only after a failed read, A 0 stalls,
B 116 of 200 (recorded 111); one `FD_READ` lost, A 46, B 70 of 200 (recorded 33, 65).

**Overload experiment [model]** (one byte every 0–200 µs, 12 runs per stream and rule): A's queue reaches 378 (S01),
3,842 (S02), 2,233 (S06), 1,283 (S11) messages and input waits up to 1.21 s of model time; B stays at ≤ 3 messages
and ≤ 60 µs. Both decode every stream exactly, without stalls. On S10 the same pace needs about 92,000 queued messages,
more than a Windows queue holds, so it is not run.

**Effect on accepted conclusions.** Superseded: D7-INVESTIGATION's model statement that B raises `FD_READ` messages
(360,480 → 649,813) and timer slices (353 → 23,741); corrected, `FD_READ` messages are equal within 0.4 % and A has
more timer slices on every stream. The corrected model now agrees with the P233 measurement (92 `FD_READ` slices per
259 KB load for both rules). Retained: D-165's decision basis (physical measurements; A's tolerance of a stack that
re-enables only after a failure). New, for review: under overload, A accumulates notifications and delays input
while B does not. No physical workload has shown that regime; E1 variant A remains the production default and nothing
in production changed.

## 6. D8.7 human exploratory validation (added 2026-12-13, D-172; not begun)

**Status.** Mandatory pre-release acceptance gate (G10). It runs after the relevant technical stages and before D8
closes, may include the final extended soak, and does not begin until the operator is available. Human acceptance is
required; the agent does not declare it passed.

**Why.** Automated correctness, accounting and performance tests do not establish real-world usability. Their
workloads are predictable and chosen by those who wrote the code, and successful protocol processing does not imply
successful visual presentation.

**Method.** The operator browses manually with the physical legacy client, choosing sites and interactions
spontaneously; no site list or navigation sequence is prescribed. The production client and server run with their
release defaults. The agent prepares the environment and bounded diagnostic logging that does not noticeably change
production behaviour or perceived performance.

**Observed.** Missing images and unexpected placeholders; visual fidelity and readability; layout defects; clipping and
repaint artefacts; scrolling responsiveness; text selection; links and navigation; forms and interactive controls;
Back and Forward; rapid navigation and unexpected interaction sequences; loading behaviour; connection interruptions
and recovery; memory behaviour during extended use; differences between technically successful rendering and
acceptable usability; anything else the operator notices.

**Evidence.** Where practical: URL, configuration, interaction sequence, client and server logs, resource state.
Visual captures with the operator's approval. No unnecessary personal information, credentials or sensitive browsing
content. Confirmed reproducible defects become targeted regression tests where appropriate.

**Classification.** Release-blocking defects (corrected, with a targeted regression validation); non-blocking defects;
known architectural limitations; unsupported website capabilities; post-release quality improvements. The initial
release scope is not widened to accommodate every modern website.

### 6.1 What G1's documents represent (review requested with D8.7)

From the server's per-document records of the D8.1 sessions (`imgstat` lists the session's held images, not a
document's):

| Session | Documents | Without any image | Images per document | Placeholders |
|---|---:|---:|---|---|
| p1 (G1, synthetic server) | 104 | 0 | photos 6, photos2 5, many 40, photo-large 1, codecs 3, wikipedia workload 20, scene page 2 | 13, all `UNAVAILABLE` on the codecs scene: its intentional test placeholder, one per visit |
| p2 (G5, reference sites) | 10 | 0 | Wikipedia 31, Hacker News 1, GitHub 48, g1 23, Discourse 72 | 0 |

- **Intentional image-free test pages** exist only in the host workload H (2 of its 12 synthetic pages), where they
  serve the restoration criterion. G1 contains none.
- **Correctly rendered pages without images**: none in G1 or G5.
- **Expected placeholders**: the 13 codecs-scene placeholders above.
- **Unexpected missing content**: none recorded by the server's accounting. In p1a, 12 of 104 navigations produced no
  document at all: they reopened the page already shown and were answered by `SCROLL_TO FRAGMENT` (D-115), a harness
  artefact corrected in p1.

These are server-side records and accounting. They show what was sent and accounted for, not that the pages were visually
satisfactory, and they are not counted as evidence for G10.

### 6.2 Consolidated manual display and usability campaign (added 2026-12-13, D-176; not begun)

Every manual display and usability check runs in the G10 operator campaign, organised to minimise reboots and
display-mode changes. None of these items is passed until the operator runs and accepts it.

**Deferred items (from D8.3).**
- **16 colours.** Physical `TC16`: classification, indicator, drawing, scrolling and open/release cycles in that
  mode, with heap and GDI checked at exit.
- **Start-up warning box.** Its appearance and text outside test mode, with the production client started normally.
- **Indicator and recovery.** The "Unsupported display" indicator in the unsupported mode, and its clearing with the
  status message after the return to a supported mode.
- **640x480 usability.** Visual usability: the navigation controls, the address bar, the menus (mouse and Alt
  keys), the Connection dialog, the document viewport, and scrolling with the bars and the keyboard.
- **Visual quality.** Indexed colour (8 bpp) and direct colour (16 bpp, and 24 bpp if set).
- **Window handling.** Manual resizing, maximizing and restoring.
- **Browsing.** Exploratory real-world browsing (G10), extended human navigation, and resource monitoring with
  bounded logging (`-l`).

**Order (fewest operator actions).** One session per block. Each block starts with the runner's identity check and
an `info` line, and the operator records what was seen.
1. **The operator's release default mode.** G10 exploratory browsing, extended navigation and resource monitoring,
   direct-colour visual quality, and window handling.
2. **640x480 at 16 bpp, then at 8 bpp.** One depth change; whether this driver needs a reboot for it is for the
   operator to confirm. Visual
   usability at 640x480, and indexed- against direct-colour quality on the same pages.
3. **The 16-colour mode, last.** One reboot to enter it:
   - `TC16`, run through the runner;
   - the production client started by hand, to check the warning box and the indicator;
   - the return to a supported mode, which needs a reboot, ending at the release default: the indicator clears on
     the next start or display change.

**Evidence.** Per block: the mode from the `info` line, the client revision and the executable hash, bounded logs, and
the operator's observations classified as in §6. Screenshots only with the operator's approval.

## 7. D8.3 display compatibility (automated portion closed 2026-12-13)

### 7.1 Start-up detection of unsupported modes (D-174, with the review clarifications) [code, host]

- **Classification.** Fewer than 256 colours: `BITSPIXEL` x `PLANES` < 8, the value the band, palette and mask formats
  already follow. Smaller than 640x480: `SM_CXSCREEN` < 640 or `SM_CYSCREEN` < 480. The check runs at start-up and
  after every `WM_DISPLAYCHANGE`. It uses only imports on the reviewed Windows 95 list.
- **Reported, not refused, still unsupported.**
  - At start-up: a warning message box, except in test mode.
  - After a display change: the status strip.
  - Always: a log line.
  - The permanent indicator beside the status strip shows "Unsupported display" until the mode returns to the scope.
    Navigation does not replace it, and a return clears it with a status message.
  - The client keeps running. Below 8 bits it negotiates PAL8 without a palette or masks, and GDI maps colours to the
    driver's.
- **Message** (for a 16-colour mode): "This display mode is not supported. It shows fewer than 256 colours (4 bits
  per pixel), so pages may display incorrect colours. In Control Panel, Display, Settings, choose 256 colours or
  more." A screen smaller than 640x480 gets its size and "parts of the window may not fit". Both conditions give both
  reasons.
- **Not used.** `NUMCOLORS` reports 20 on a 256-colour palette display, and `SIZEPALETTE` describes the palette, not
  the depth.
- **Memory safety below 8 bits.**
  - The band is a compatible bitmap with no pixel pointer, every direct band access is guarded, and release follows
    the usual path.
  - Band sizing moved to `caps_band_size`, which charges at least one byte per pixel. This corrects a division by zero
    when a driver reports 0 bits per pixel.
- **Host evidence.**

  | Test | Checks | Coverage | Negative controls |
  |---|---|---|---|
  | `test_uitext` | 113 checks, 0 failures | the class at 1, 4, 7, 8, 15, 16, 24 and 32 bits and at 640x480, 800x600, 1024x768, 639x480, 640x479, 640x400 and 320x200; values a driver might report (0, negative); every message exactly; the indicator text in each state; the longest texts; truncation; 1- and 0-byte buffers | thresholds moved and an unguarded 0-byte buffer give 6, 12 and 1 failures |
  | `test_caps` (band) | 285 checks, 0 failures | band sizing at depths -1 to 5000, screens 0x0 to 40000x40000 and caps 0 to 4 MiB: bounded, within the cap or the 64x16 floor | the old rule aborts on a division by zero |

  `make check` passes for `turbo-mmx`, `turbo` and `ijg`: RESULT ok, rxloop 12,524/0, USER32 80 functions. Peak RSS
  of each check was 395-423 MB, inside a 2 GiB memory scope.
- **Device scripts.**
  - `TC.TXT`, for a mode within the scope:
    - the real classification;
    - the messages of the other classes;
    - then pretended modes through the display-change path. The indicator must survive two navigations and a
      scroll, and clear when the pretence ends.
  - `TC16.TXT`, for a 16-colour mode: the real classification and indicator, then drawing, scrolling and 10
    open/release cycles in that mode, with heap and GDI checked at exit.
  - `TL.TXT`, for window geometry. It logs every control's rectangle, the menu bar's lines, the viewport and both
    scroll bars at four points:
    - the default size;
    - a tall document scrolled to its far corner;
    - maximized;
    - restored.

    It also measures the Connection dialog against the work area and reports the minimum tracking size (320x200).
    A control outside the frame, an overlap or a wrapped menu bar fails the script.

### 7.2 Physical runs (each mode set by the operator; the agent never changes it)

Per mode, from the same client build: `TC`, `TL`, `TR` and `TM` (RESULT ok, 0 errors), then a network session with
the D-007 reference pages.

| Mode | Client revision (exe sha256 prefix) | TC | TL | TR | TM | Reference pages |
|---|---|---|---|---|---|---|
| 800x600, 8 bpp | `86560c2` (`0a7a5f6663323dad`), before D-175 | ok | ok | ok | ok | ok (5 of 5) |
| 800x600, 16 bpp | `dfa536b` (`26ec47faac766814`), with D-175 | ok | ok | ok | ok | ok (5 of 5) |
| 640x480, 8 bpp | `dfa536b` (`26ec47faac766814`), with D-175 | ok | ok | ok | ok | ok (5 of 5) |
| 640x480, 16 bpp | `dfa536b` (`26ec47faac766814`), with D-175 | ok | ok | ok | ok | ok (5 of 5) |
| a 16-colour mode (the driver offers one; entering it needs a reboot) | | `TC16` deferred to D8.7 | not run | not run | not run | not run |

D-175 changes only the frame's initial size and position. The 800x600x8 rendering and network results stand. Its
placement check is covered by `TL` at 800x600x16: the work area does not depend on colour depth, and `window fit`
also covers the 800x572 work area.

**800x600, 8 bpp [hw] (2026-12-13).** Identity checked from each job's `info` line: Windows 98 4.10.2222,
65,020 KiB physical, 800x600, 8 bits x 1 plane, 256-entry palette device. Client build `0a7a5f6663323dad` (sha256
prefix). Every job reported RESULT ok with 0 errors, 0 skipped checks, and heap and GDI 0 at exit.
- **`TC`.**
  - The real mode is classified within the scope, and the indicator is hidden.
  - The four simulated classes give the messages exactly as on the host.
  - Pretended 4 bits, 320x200 and 1 bit at 640x400 each give the expected class, status text and indicator. The
    indicator survives two navigations and a scroll.
  - `display pretend off` clears it and shows "The display mode meets Splitweb's requirements again."
- **`TL`.**
  - Default window 640x480 (client 632x434): Back 41, Forward 54, Reload 50, Stop 38, address bar 391 and Go 34
    pixels wide, all 21 high. Menu bar on one line (19 px). Viewport 612x366. No overlap and nothing outside the frame.
  - Maximized: address bar 559 px, viewport 780x466.
  - Tall fixture (800x100,000): both bars reach the far corner (sx 188, sy 99,634; the vertical bar is scaled 1:4
    above 30,000 px).
  - Connection dialog: 405x298 at (0,38), inside the 800x572 work area, with all 8 identified controls inside it.
  - Minimum tracking size 320x200 (report only): address bar 71 px, viewport 292x86, no overlap.
- **`TR`, `TM`.** Every compare identical (shadow compares: no screen read-back at this depth). Mask checks: worst level error 0, 0 wrong pixels.
- **Reference pages.** The five D-007 sites were typed into the address bar at the default window. Each loaded
  (31-138 images held, 0 refused, 0 memory failures), was laid out at the viewport width (612 px), and scrolled to
  1,500 px or to its end. Layout was unchanged throughout. The server peaked at 492 MB, inside a 2 GiB memory scope.

**Finding (usability; corrected by D-175).** The frame is created at 640x480 at the default position Windows chooses.
At 800x600 that position was (110,110), so the frame ends 18 px below the 572-px work area, under the taskbar,
which in ordinary use covers the lower part of the status strip and the frame (test mode's window is topmost). At 640x480 a 640x480 frame
cannot fit the work area at all (452 px high with the default taskbar). Proposed correction, for review: limit the
initial frame to the work area (`SystemParametersInfoA` `SPI_GETWORKAREA`, already imported) and keep it inside it.
Confirmed as a defect at review and corrected before
the matrix continued (D-175).

**800x600, 16 bpp [hw] (2026-12-13, `dfa536b`).** Identity as above, at 800x600, 16 bits (5-6-5 band), no palette.
- **`TC`.** As at 8 bpp, and "1 bit per pixel" reads correctly.
- **`TL`.**
  - Start-up placement: Windows chose (110,110) and the frame went to (110,92), inside the work area.
  - Geometry at the default size, maximized and restored: as at 8 bpp.
  - The `window fit` cases are listed in D-175.
  - A first `TL` run on `3517bd2` failed one step, `window fit 10 20 300 180`. That work area is smaller than the
    minimum tracking size, and the frame took the minimum at its corner, as designed and as the host tests expect.
    The test hook wrongly required containment there; it now requires it only when the work area holds the
    minimum (`dfa536b`). That run's other steps passed, and `TC` was repeated on `dfa536b`.
- **`TR`, `TM`.** RESULT ok. All 23 shadow compares identical (16 in TR, 7 in TM; no screen read-back at this depth). All 7 mask checks: 0 wrong pixels.
- **Reference pages.** 5 of 5 loaded through the address bar (31-150 images held, 0 refused). Each was laid out at
  612 px and scrolled. The server peaked at 304 MB, inside a 2 GiB scope.

**640x480, 8 bpp [hw] (2026-12-13, `dfa536b`).** Identity as above, at 640x480, 8 bits, 256-entry palette device.
Every job reported RESULT ok with 0 errors, 0 skipped checks, and heap and GDI 0 at exit.
- **Initial window.** Windows chose 640x480 at (0,0). The frame was fitted to the 640x452 work area at (0,0), so the
  whole window is above the taskbar.
- **Navigation controls and address bar.**
  - Back, Forward, Reload, Stop and Go keep their widths (41, 54, 50, 38 and 34 px, all 21 high).
  - The address bar is 391 px wide, 399 maximized.
  - The menu bar stays on one line. No control overlaps another or lies outside the frame.
  - All five reference pages were typed into the address bar and loaded.
- **Connection dialog.** 405x298 at (0,38), inside the 640x452 work area, with all 8 identified controls inside it.
- **Document viewport.**
  - 612x338 at the initial window and 620x346 maximized (client 640x414).
  - The minimum tracking size (report only) leaves 292x86.
  - `TR` and `TM` ask for 640x400, and the screen allows 624x378; their checks ran there.
- **Scrolling.**
  - Both bars are shown when the document exceeds the viewport.
  - On the 800x100,000 fixture the far corner was reached (sx 188, sy 99,662; horizontal range 0-799, page 612).
  - Each reference page scrolled to 1,500 px or to its end.
  - The `window fit` cases repeat the 800x600x16 results (D-175).
- **Indexed colour.** The identity palette came from the halftone palette, and its 256 system entries were verified
  at realization. TR's display-class palette expectation holds. All 23 shadow compares are identical (16 in TR, 7 in TM),
  and all 7 mask checks have 0 wrong pixels.
- **Resource cleanup.** Heap and GDI were 0 at exit in all five jobs (GDI peak 9-58 objects). TR's 10-cycle and TM's
  5-cycle open/release loops completed.
- **Reference pages.** 5 of 5 (31-141 images held, 0 refused). Each was laid out at 612 px. The server peaked at
  304 MB, inside a 2 GiB scope.
- **Not established by these measurements.** Human usability at 640x480: legibility, whether the 338-px viewport
  is comfortable, how keyboard and mouse use of the menus and dialog feels. This waits for the operator's visual
  assessment with the production client. The start-up warning box cannot appear in a supported mode; it waits for a
  16-colour mode, if the driver offers one.

**640x480, 16 bpp [hw] (2026-12-13, `dfa536b`).** Identity as above, at 640x480, 16 bits (5-6-5 band; the 5-6-5
DIB path check passed), no palette. Every job reported RESULT ok with 0 errors, 0 skipped checks, and heap and GDI 0
at exit.
- **Geometry.** As at 640x480x8: the initial frame was fitted to 640x452 at (0,0); the address bar is 391 px (399
  maximized); the viewport is 612x338 (620x346 maximized); the far corner of the tall fixture was reached; the
  Connection dialog is 405x298 inside the work area with all 8 controls inside it; no overlap.
- **Rendering.** All 23 shadow compares are identical (16 in TR, 7 in TM), and all 7 mask checks have 0 wrong pixels.
- **Reference pages.** 5 of 5 (31-139 images, 0 refused), at 612 px, scrolled. The server ran on port 8095, because
  the manual-assessment server held 8094, and peaked at 300 MB inside a 2 GiB scope.

**640x480 usability assessment.** Automated rendering checks alone do not establish usability. At 640x480 each point
below is assessed from `TL` geometry and recorded with its evidence:
- **Navigation controls:** button and address-bar sizes, the address bar's usable width, no overlap.
- **Menu accessibility:** the menu bar on one line; keyboard access (Alt+S, Alt+H) by the operator.
- **Settings dialog:** its frame within the work area; every identified control inside it.
- **Usable viewport:** its size at the default window, maximized and restored.
- **Scroll bars:** shown when the document exceeds the viewport; the range matches the document; the far corner is
  reachable.
- **Window resizing and maximizing:** layout at each size; what the minimum tracking size leaves.

What geometry cannot show is a visual check for the operator: the start-up message box outside test mode, and the
look of the window at 640x480. An unattended run would block on the message box.

The scripts ask for a 640x400 viewport. At 640x480 the frame cannot hold it, and the client logs "the screen cannot
hold the requested viewport". The checks then run at the smaller viewport, which is part of what 640x480 tests.

### 7.3 Automated closure (2026-12-13)

**Passed [hw, P233].**
- **TC, TL, TR, TM and the reference pages** at 800x600 and 640x480, 8 and 16 bpp: 20 jobs, every one RESULT ok
  with 0 errors and 0 skipped checks, heap and GDI 0 at exit. Two earlier jobs on `3517bd2` were superseded: `TC`
  passed, and `TL` failed in a test hook (§7.2).
- **Revisions.** 800x600x8 ran on `86560c2` (exe `0a7a5f6663323dad`), before D-175. The other rows ran on `dfa536b`
  (exe `26ec47faac766814`).
- **Start-up detection** (D-174): the classification, the messages, and the pretended display-change path (indicator
  kept across navigation, cleared on return) on the device.
- **Initial window** (D-175): the frame fitted to the work area at 800x600 and 640x480, and in pretended work areas
  with the taskbar on each edge.
- **Geometry at 640x480.** Navigation controls and address bar intact, menu bar on one line, the Connection dialog
  inside the work area, viewport 612x338 (620x346 maximized), both scroll bars reaching the far corner.
- **Rendering.** Indexed colour with a verified identity palette; direct colour through the verified 5-6-5 path. All
  shadow compares identical (no screen read-back at 8 or 16 bpp on this driver), 0 wrong mask pixels.

**Not passed; deferred to D8.7 (D-176, §6.2).** These are not passed:
- the physical 16-colour check (`TC16`);
- the start-up warning box outside test mode;
- the real-mode indicator and recovery;
- every manual visual and usability check.

The operator's decision: entering 16 colours needs a full reboot of the P233.

**Not run in D8.3.** C2 (additional drivers, 15 and 32 bpp) needs the P3 933 or another machine, and moves to the
D8.4 plan (§8).

**Host.** Each code change was checked by `make check` for `turbo-mmx`, `turbo` and `ijg`, one configuration at a
time in a 2 GiB memory scope (peaks 395-423 MB). Each also passed the instruction and import checks (USER32 80
functions on the reviewed Windows 95 list).

**Servers.** Every browsing server ran in a 2 GiB memory scope (peak 492 MB) and was stopped by its own pid. The
manual-assessment server was stopped after the decision to defer the manual checks; it had received no connection.

## 8. D8.4 legacy hardware and operating systems (re-planned 2026-12-13, D-177; accepted and closed 2026-12-14, D-181, §8.5)

**Scope** (§1: D7-CLOSURE M6, M7, C1, C5; C2 moved here from D8.3). Windows 95, the 486DX and 16/32 MiB are
conditional support requirements: validated before support is declared, otherwise recorded as unvalidated with no
release block. Nothing here changes the protocol, production defaults or accepted behaviour. A defect found is
corrected only with its own regression test and review.

**Hardware available (operator, D-177).** Pentium III 933 with Windows 98; Pentium MMX 233 with Windows 98;
possibly smaller SDRAM modules for the P233 (compatibility not established). No Windows 95 installation and no 486.
Preparing a 486 with Windows 95 and 16 MiB is deferred and is not a prerequisite for the initial release.

**Stages (each ends with a stop and a report).**
1. **P3 933 (C2)**, §8.2. Compatibility and regression, a small matrix.
2. **P233 with reduced RAM (M7)**, outline §8.3, planned in detail after the P3 review.
3. **Legacy targets (M6, C1, C5)** without hardware, §8.4.

### 8.1 Evidence categories (D-177)

A result is stated in exactly one category.

| Category | Meaning | Configurations now |
|---|---|---|
| Physically validated | run on the named machine, system, driver and mode | the P233 results of D5-D8.3 (1024x768 at 8, 16, 24 bpp; 800x600 and 640x480 at 8 and 16 bpp); the P3 once §8.2 runs |
| OS-limited physical | physical hardware with the OS limiting usable RAM; installed RAM stated | none yet |
| Forced-scalar | scalar decoder forced on a CPU that has MMX | P233 runs with the scalar path forced (not a non-MMX processor) |
| Static compatibility check | import and instruction verifiers (`check_exe`) | Windows 95 import list, 486/387 allow-list, all three builds |
| Intended compatibility target | stated in the architecture, no evidence | Windows 95, 486DX with x87, 16 and 32 MiB |
| Untested | everything else | see README, "Display requirements" |

The initial release may proceed without physical Windows 95 or 486 validation, provided its documentation does not
claim verified support for them. The instruction-set baseline is not raised.

### 8.2 P3 933 campaign (closed 2026-12-14; 8, 16 and 32 bpp met; §8.2.5)

**Purpose.** A second physical platform: a different CPU generation, graphics adapter and driver, hence different
destination-band formats, display modes and timing. Compatibility and regression only: the P233 performance campaign
is not repeated and nothing is optimised for the P3. Timings are recorded as context, with no target. A pass is a
physically validated result for that adapter, driver and mode only (§8.1).

**Operator actions (the minimum).** Everything else is done by the lead through the runner, one job at a time.
1. **Confirm** that the campaign may start and that the lead may use the runner on the P3 (D-177 asks for this).
2. **Power on** the P3 into Windows 98 with the network up, **leave its display mode as it is**, and tell the lead
   what that mode is.
3. **Runner arrangement (superseded 2026-12-13/14: no swap is needed).** W9xRunner 0.2.0 gives each machine its own
   operational root in one share: a **nested root**, a directory directly inside the share (`pc1` for the P233, `PC2`
   for the P3), each with its own marker, `root_id`, heartbeat, `jobs/`, `running/` and `results/`. Both runners are
   live together, and the notebook selects the target explicitly (`--config FILE --target NAME`; there is no default
   target once targets exist). See §8.2.1.
4. **Read, do not change** (Display Properties, Settings, Advanced; Control Panel, System): the adapter and driver
   names and versions, and the colour depths and resolutions the driver offers ("List All Modes"). The lead
   records these as operator-reported.
5. **Optional extra modes**, one change at a time at the same resolution, in the order 8 bpp (if not the default), 15,
   32, then 16 or 24 as not yet covered: set the mode, say which, wait. A mode that needs a reboot is the operator's
   decision. The lead never changes a mode. Without extra modes the campaign validates the default mode only.

**8.2.1 Runner configuration used (symmetric nested roots; recorded 2026-12-14).**
- **Layout.** Both machines run W9xRunner 0.2.0, each in a nested root of the same share: the P233 in `pc1`, the P3 in
  `PC2`. The earlier share-level root is abandoned (its 0.1.0 runner is stopped). Runner instances change at every
  runner start, so an instance id identifies a start, not a machine.
- **CLI.** A targets file (local, untracked) has a `[cli]` section (`root` the share's GVFS directory, `mount_check=gvfs`,
  `mount_source`) and one section per target holding only `root_id` and `root_dir`:
  `[target-pc1]` with `root_dir=pc1`, `[target-pc2]` with `root_dir=PC2`. Commands:
  `w9xrun --config FILE --target pc1|pc2 status|run|submit|wait`, global options before the command.
- **`root_dir` is case-sensitive in the CLI.** It must be spelled exactly as the directory is on the share. The
  share's top level must hold it exactly once, compared case-insensitively, so two directories differing only by case
  are refused, and a differently-cased spelling is refused with "spelled ... on the share; root_dir must match it
  exactly". Allowed characters are 1-8 of A-Z a-z 0-9 `_` `-`. The marker must carry the same `root_dir` and
  `root_id`. Target names are lowercase local labels (`a-z 0-9 _ -`, up to 25), so `--target PC2` is refused and
  `--target pc2` selects the root `PC2`.
- **Refusals observed [hw-side, CLI]:** no target; an unknown target; a wrong-case target name; `--root-id` together
  with targets. Each exits 105 before the share is opened.
- **Result store.** A nested root's results go to `<store>/roots/<root_id>/<job_id>/`, independent of the target name.
  The legacy flat store holds the results of the abandoned share-level root.
- **Reuse of the original P233 `root_id` (review).** The `pc1` marker carries the same `root_id` as the abandoned
  share-level marker, which is still present and valid, with a stale heartbeat. Result-store ambiguity is excluded by
  construction rather than by the identifiers: the share-level root's results use the flat store and the nested root's
  use `roots/<root_id>`, a store copy is reused only after it is compared byte for byte with the share's result (D-035),
  and with targets configured the CLI cannot address the share-level root at all. The residual risk is operational:
  the single-root default configuration still addresses the abandoned root, where a submitted job would never be
  claimed. Rule for this project: every `w9xrun` call passes `--config` and `--target`, and `status` is checked for the
  expected instance and root before a submission. Optional hardening for the operator (not requested here): retire the
  abandoned marker, or give the P233 root a new `root_id`.

- **Multi-runner validation (W9xRunner M3 Stage B, 2026-12-14, one bounded campaign approved by the operator).**
  - Identity by `SYSINFO` on each target: the P3 is family 6 model 8 stepping 6 (a Pentium III), 523,260 KB physical,
    Windows 4.10 build 2222 (displayed as "A"), **currently 1280x1024 at 32 bpp**; the P233 is family 5 model 4,
    65,020 KB.
  - Two 25 s jobs, one per target, submitted 0.3 s apart: both runners reported `busy` together, each with its own job,
    then both returned to `idle`. Each result carried its own runner's instance; each was collected into its own store
    namespace; a job id asked of the other target was rejected (exit 105). The nested roots worked through GVFS for
    `submit`, `run`, `wait`, `status` and a `cleanup` dry run.
  - The machines' local clocks are not synchronised (about five minutes apart), so their timestamps are not
    evidence of overlap; the simultaneous `busy` states are.
  - Not covered: killed-runner recovery, computer binding, mixed versions. Details: W9xRunner `VALIDATION.md` §10
    (uncommitted at the time of writing).
  - The P3's current mode (32 bpp) is the first display to validate, which matches priority 1 and 2 of the P3 stage.

**What the lead then does (read-only, no hardware change).**
- `status`, then a `SYSINFO.EXE` job (a tracked spike; read-only; writes only its own log): CPU (vendor and
  identifier from the registry, family level), physical and available memory, Windows version, display. Recorded
  as the identity. Each later job's `info` line must match it (build, physical memory) and must not be the P233's
  (65,020 KiB); otherwise the lead stops.
- The same client build and fixtures as the P233 (`SPLITWEB.EXE`, `turbo-mmx`), recording revision and executable
  hash.

**Test matrix (small, representative).**

| Job | What it covers | Modes |
|---|---|---|
| `SYSINFO` | identity: CPU, RAM, Windows, display, timers | once |
| `TC` | display classification (D-174), no start-up box in test mode | default |
| `TB` | `dibcheck` and `dibmap`: native 5-5-5 and 5-6-5 destination band, read back; detection of the band format | each |
| `TB8` | `dibcheck` for PAL8 on a 256-colour display with the identity palette (1,672 cases, negative control); added 2026-12-14 (the matrix had listed only `TB`) | 8 bpp |
| `TR`, `TM` | rendering regression (identical compares, 0 wrong mask pixels), masks | each |
| `TP` | 8-bit palette: identity palette, realization, stale-index checks | 8 bpp |
| `TE` | software-stretch eligibility on the band in use (D-167): logs, `stretch` counters, strips against GDI (`ssdiff`), `compare`; GDI paired paints as context | each |
| `REF` | the five D-007 reference pages through the browsing server, scrolling, `imgstat`, heap and GDI | default; 15 and 32 bpp if set |
| `LIFE` | D8.2 lifecycle on a second platform: 10 stale-`FD_CLOSE` reuse cycles and the genuine ends | default |

About 9 jobs for the default mode and 5 or 6 for each extra mode. No screenshot or BMP job, no `T1`, `TS`, `NR`, and
no `MASKBENCH`. Jobs are the lead's, one at a time, each preceded by the identity check. Servers run on a LAN port in the
8094-8096 range, inside a 2 GiB memory scope when the browsing server is used, with the
host's free memory and PSI checked first, and are stopped by their own pid.

**Expected behaviour by band, fixed before running** (D-167 and its limits; a deviation is a finding, not a pass):

| Display | Band | Expected |
|---|---|---|
| 8 bpp | palette device | PAL8 on the identity palette; strips not used; `TP` passes |
| 15 bpp (5-5-5) | direct | RGB555 session, native 5-6-5 path off, GDI stretches (strips not used on 15 bpp) |
| 16 bpp 5-6-5 | direct | native 5-6-5 path verified (or logged fallback), strips pass their check, strips equal GDI at integer ratios within the documented tolerance |
| 16 bpp reported as 5-5-5 | direct | classified by the mask actually found; if the band is not 5-6-5, GDI |
| 24 bpp | BGR | strips pass their check, same tolerance |
| 32 bpp | direct | strips not used; GDI; correct rendering through the band |

15 and 32 bpp stay on GDI even if their rendering is correct: enabling another path needs a separate decision.

**Acceptance.**
- Identity recorded as above, with the operator-reported adapter, driver and mode list marked as such.
- Every job RESULT ok, 0 errors, 0 skipped checks that the mode allows, heap and GDI 0 at exit.
- `TR` and `TM` compares identical, 0 wrong mask pixels. A failed band self-test is acceptable only if it logs the
  fallback and the rendering stays correct.
- Band classification and the eligibility lines match the table. Where strips are used, 0 pixels differ by more than
  12 in a channel at integer ratios.
- `REF`: 5 of 5 pages load, scroll and navigate; the client's total equals the planner's after every document (G3).
- `LIFE`: 10 of 10 cycles without a spurious peer close; the genuine ends end as expected.
- MMX routines run in the JPEG decodes (`perf` lines), no illegal instruction. This is the P3's own CPU: it says
  nothing about 486 or non-MMX processors.
- Resources: servers and scopes stopped by pid, no leftover run directory on the host beyond the local record, and
  the P3's runner stopped by the operator before the P233's is restarted.

**Stop conditions.** Stop at the first unexpected failure (a failed identity check, an unknown mode, a runner that
does not answer, an unexpected result), investigate before any retry, report. No reboot or disruptive test without
authorization. The P3 has no standing job-count authorization: the default limits of `docs/d/D-READINESS.md` §1.1
apply except where the operator extends them for this matrix.

**Prepared.** A local job tool (untracked) builds each job from the same fixtures, evaluates the identity, result
and eligibility lines, and keeps compact summaries. It has not been run: no hardware has been accessed.

### 8.2.2 P3 results: 1280x1024 at 32 bpp [hw, 2026-12-14]

**Configuration.** Pentium III (family 6, model 8, stepping 6), 523,260 KB physical, Windows 4.10 build 2222 ("A"),
the operator's mode 1280x1024 at 32 bpp, no palette device. The graphics adapter and driver names were not reported
by the operator and are not recorded. Client build `dfa536b` (exe sha256 prefix `26ec47faac766814`, the D8.3
build, unchanged since), on revision `b2e7882` of the repository. Runner 0.2.0 on its own nested root; identity by
`SYSINFO` and by each job's `info` line (never the P233's 65,020 KiB). One job at a time, nine in all (`SYSINFO` twice, see
"Evaluation-script defect" below), no P233 job, no display change. The server of
each network job ran in a LAN port of the 8094-8096 range, the browsing server in a 2 GiB scope, and was stopped by its
own pid.

| Job | Result | Measurements and observations |
|---|---|---|
| `SYSINFO` | identity recorded | CPU, memory, Windows and display as above; timer 1,193,180 Hz |
| `TC` | ok, 0 errors, 0 skipped, heap and GDI 0 | the real mode is within the scope, indicator hidden; the pretended-mode messages equal the host's; band **32-bit BGRX** detected; probe pixels red, green, blue, white read back as BGRX |
| `TB` | ok | `dibcheck` and `dibmap` skipped by design (the band is not a 5-6-5 DIB section); no failure |
| `TR` | ok | 16 compares **screen identical**; heap and GDI 0; imgstat 27 paints, 4 decodes, 0 failed; MMX routines ran in the JPEG decode (96 calls on the 64x48 image) |
| `TM` | ok | mask self-test 150 cases, 37,800 pixels, 0 wrong; 7 mask verifications over 8 documents, worst level error 0, 0 wrong, 0 changed outside; MASK2 drawable; viewport band blit 8.55 ms |
| `TE` | ok | **software stretch not used (display depth)**: 0 attempts, 0 workspace, 0 soft draws, `ssdiff` not available; the GDI-forced and automatic modes both draw through GDI: 21.48 and 21.55 ms per full repaint at 640x400; 6 compares identical |
| `REF` | ok | 5 of 5 reference pages loaded, scrolled and navigated (3,533, 551, 519, 279 and 444 records); 0 failed decodes, 0 refusals, 0 memory failures; **G3 holds: the client's U equals the planner's U on all 5 documents** (23,291, 23,539, 45,482, 101,573, 146,988); negotiated image budget 160,745,472, decode reserve 26,790,912; document wait 2.3-7.0 s each (21.5 s in all, includes the server's Chromium load); full repaint median 13.4 ms (range 11.7-18.4 ms, n = 15) at a 612x366 viewport in 2 bands of 1280x204; program heap peak 1,013,789 B, 0 allocation failures; GDI peak 62; private commit 3.2 MiB; system available physical stable (401,848 to 400,072 KiB) |
| `LIFE` | ok | 10 stale-`FD_CLOSE` reuse cycles: each queued `FD_CLOSE` of the old socket was ignored although the new socket reused the same handle (10 of 10 reused); 12 `ready` and 4 `idle` state checks as expected; the genuine ends (end, end-later, reset, drop) ended as expected; no spurious peer close; longest input call 2.4 ms, message-loop gap at most 70.6 ms; 446,210 bytes received |

All nine jobs ended with RESULT ok, 0 errors, 0 skipped checks, heap and GDI 0 at exit. The runner returned to idle,
no server or scope remained, the P233 was not addressed.

**Evaluation-script defect (not a device result).** The first `SYSINFO` job completed on the P3 (exit 0, log collected
by the runner). The local job tool then read the program's standard output, which `SYSINFO` leaves empty because it
writes only `SYSINFO.LOG`, and so overwrote the identity record with an empty file. The device behaved correctly. The
tool was corrected to read the collected log from the local result store by job id, and `SYSINFO` was run a second
time to produce the record used by every later job's identity comparison. No device result, count or verdict depends
on the first run. The job count above (nine) includes both.

**Skipped checks versus checks that do not apply.** The client's `RESULT` line counts *skipped checks*: assertions
a script asked for that the display could not perform, namely `compare` and `wshot` where the display cannot be read
back and there is no shadow, and palette commands that expect an identity palette on a display that has none. Any
such skip means a verification did not happen and is reported as missing evidence, never as a pass. Checks that are
**intentionally inapplicable** to a band or display class are different. They are logged as `skipped` or `not
available`, are not counted, and are not missing evidence, because the design excludes them. At 1280x1024 at 32 bpp
these were `dibcheck` and `dibmap` (they exercise the 5-6-5 DIB path only), `ssdiff` (it needs the strip path, which a
32-bit band does not use), and the palette checks (`TP` is not run on a direct-colour display). Reading the verdict:
"0 checks skipped" says every requested assertion ran, and the inapplicable lines say which assertions the mode does not
have. For each later mode the expected inapplicable checks are fixed in advance by the table of expected behaviour
(§8.2): for example `TP` and the PAL8 `dibcheck` (`TB8`) run only at 8 bpp, and the 5-6-5 `dibcheck`, `dibmap` and `ssdiff` only on a
5-6-5 or 24-bit band. (The 8 bpp form of `dibcheck` exists and is not inapplicable at 8 bpp: plain `TB` skips it there because
no palette session has been set up, so the PAL8 form needs `TB8`. This was a gap of the P3 matrix, not a defect of the client.)

**Acceptance verdict (§8.2, for this mode only): met.**
- Identity recorded, with the adapter, driver and mode list marked as not yet reported.
- Band layout, colour handling and mask rendering: correct (identical screen compares, 0 wrong mask pixels, probe pixels).
- Software-stretch eligibility: not eligible, as expected for a 32-bit band; the GDI fallback renders correctly and
  no strip workspace is allocated.
- Reference pages 5 of 5, G3 5 of 5, lifecycle 10 of 10, resources returned.
- MMX routines ran in a JPEG decode on this CPU; this says nothing about 486 or non-MMX processors.

**Limits.** One adapter and driver (unnamed) at one resolution; the 32-bpp GDI path only; timings are context with
no target and no comparison with the P233 is claimed (different CPU, display and driver). `TP` does not apply at this
depth. 15 bpp, 8 bpp and the remaining formats are not run. The strips path was not exercised on this machine,
because its eligibility rules exclude 32 bpp; the production policy is unchanged.

### 8.2.3 P3 results: 1280x1024 at 16 bpp, measured 5-6-5 [hw, 2026-12-14]

**Configuration.** The operator reported that the driver offers no 15 bpp mode and set "High Color (16 bit)". After the
change the P3's runner was restarted, so its instance id changed (the instance identifies a runner start, not a
machine). Identity again by `SYSINFO` (same CPU, memory and Windows build as §8.2.2) and by every job's `info` line.
Display: 1280x1024, 16 bits per pixel, no palette device. **Classification by measurement, not by the label:** the
probe pixels read back as `00f8 e007 1f00 ffff` (5-6-5), the band is "16-bit 5-6-5", and the native 5-6-5 DIB path
check passed. The driver draws odd columns inexactly: the 5-6-5 blit check differs at case 2 without the odd-column
workaround and passes with it (2:1 and 3:1 at both column parities, with clips, one column wide, at the band edge), so
production runs with the workaround engaged, as designed (D6.1). The software-stretch check passed on this band, so
strips are **eligible**. Adapter and driver names were not reported and are not recorded. Client `26ec47faac766814`
(`dfa536b` build), repository revision `aad7135`; `SYSINFO` once, then one job at a time; no P233 job, no display
change by the agent.

| Job | Result | Measurements and observations |
|---|---|---|
| `TC` | ok, heap and GDI 0 | in scope, indicator hidden; band 1280x409 (1,047,040 B) 16-bit 5-6-5 |
| `TB` | ok | `dibcheck` negative control detected (1 of 1 pixel); 680 edge cases and 824 cases, 23,072,000 pixels read back; 480 of 480 integer-ratio cases exact against the source words; the 5-5-5 and 5-6-5 paths agree up to the green's lowest bit in 648 cases, differ otherwise in 72 (non-integer ratios only, a known limit); no sentinel overwritten, nothing changed outside the rectangle; the odd-column compensation yields 0 differing cases |
| `TR` | ok | 16 compares **shadow identical**; imgstat 27 paints, 4 decodes, 0 failed; MMX routines ran in the JPEG decode (96 calls) |
| `TM` | ok | mask self-test 150 cases, 37,800 pixels, 0 wrong; 7 verifications over 8 documents, worst level error 0, 0 wrong, 0 changed outside; band blit 4.35 ms per viewport |
| `TE` (final run) | ok | strips used on the RGB555 and PAL8 image pages: 13 soft draws (39,168 px, 17 strips) on the first page; workspace 11,776 B (strip 8,192 B, 1,280 columns), allocated at the first strip draw, 1 attempt, 0 failures, none left at the end of the session; `ssdiff` (strips against GDI, band painted by each, read back) on 3 pages and 2 tile sizes: **0 of 256,000 pixels differ, max 0, soft draws 6 and 3**; negative controls `MUT 1` and `MUT 2` detect 2,048 and 4,896 pixels (max 248, 252); native RGB565 pages 0 soft draws, GDI path; 6 compares identical; full repaint of the RGB555 page 10.38 ms with strips and 11.76 ms with GDI forced (3 repaints each, one pair, context only) |
| `REF` | ok | the session negotiated **RGB565** (native); 5 of 5 reference pages; G3 holds on all five (U 24,120; 24,371; 48,914; 105,953; 138,631); 0 failed decodes and 0 refusals; document waits 2.6-7.9 s (including the server's Chromium load); full repaint median 7.66 ms (6.53-9.52 ms, n = 15) at 612x366; program heap peak 507,763 B, 0 allocation failures; GDI peak 57; private commit 2.7 MiB; system available physical 390,592 to 389,448 KiB; strip workspace 0 B (native RGB565 sessions use GDI by D-167) |

All jobs: RESULT ok, 0 errors, 0 checks skipped, heap and GDI 0 at exit. The server was stopped by its own pid, no
listener remained, and the runner is idle.

**Evaluation-script defects (not device results), found and corrected during this mode.**
- The first `TE` script ran `ssdiff` on a page with no stretched image in view; it reported 0 soft draws, so that comparison
  proved nothing ("the soft draws made must not be 0 for the comparison to mean anything", `draw_ssdiff`). It was
  replaced by a script that runs `ssdiff` on the RGB555 and PAL8 image pages and adds negative controls. The first run is
  superseded and kept locally. The same script at 32 bpp was not affected, because `ssdiff` does not apply there.
- The job tool pinned the runner's instance id and accepted a stale heartbeat, which broke when the runner restarted.
  It now requires the target `pc2` runner to be alive and idle, and identity rests on `SYSINFO` and `info`.

**Acceptance verdict (§8.2, this mode): met.** The format was measured (5-6-5, not assumed), strip eligibility
established by the check and then exercised, strips equal GDI at the compared pixels with a working negative control,
GDI retained for the paths D-167 excludes, accounting and cleanup correct. **Limits:** the screen cannot be read back at
this depth (`info: screen read-back no`), so `compare` uses the shadow of the window and the band's own bits, not the
screen pixels; one adapter and driver (unnamed); the `ssdiff` pages are the local fixtures, whose stretch ratios were not
varied beyond what the fixtures contain, and non-integer ratios differ from GDI by design (D-167); timings are context
with no target and no comparison with the P233 is claimed. 15 bpp is not offered by this driver, so it is untested.

**Accounting review of the strip workspace (accepted-review item, 2026-12-14).**
- **The 512 B.** The workspace is one block of `ss_ws_size`: the palette table (1,024 B) + the column map (2 B per band
  column, rounded to 4) + the strip (8,192 B, or one 24-bit row of the band if wider). At the 1,024 columns of the P233
  measurements that is 1,024 + 2,048 + 8,192 = 11,264 B (D-167). At this mode's 1,280 columns it is 1,024 + 2,560 + 8,192
  = **11,776 B**. The difference is 256 extra columns x 2 B = 512 B. It is the documented formula, not an additional
  allocation.
- **Counted once, completely.** `ss_alloc` and `ss_free` charge the whole block (`n` = `ssw.bytes`) to the program-heap
  counters, so `mem` reports it and the exit check `heap live 0` proves its release. Device check (job `TW`, 16 bpp,
  one session of the same page with GDI forced and one with strips): program heap live **139,827 B without** the
  workspace and **151,603 B with** it, a difference of exactly 11,776 B; `mem` reports "software stretch workspace
  11,776 bytes (in the program heap)"; the library charge is unchanged (120,464 B), because by D-167 the workspace is
  outside the image budget and is not an input of the D7.1 controller (which decides from system telemetry and the
  library's own charges). It is 0.007 % of the negotiated image budget (160,745,472 B). The block is acquired at the
  first strip draw of a session and released at its end (attempts 1 then 2 across sessions, heap 0 at exit, 0 failures).
  No defect: the controller does not read the workspace, as designed, and its size scales only with the band's width
  (at most 1,024 + 8,192 + 12,288 = 21,504 B at SS_MAXCOLS, 4,096 columns, where the strip grows to one 24-bit row).
- **The 72 non-integer differences are within the accepted limit.** The `TB` figures of this mode equal the D6.1
  record of the P233 exactly: 104 identical cases, 648 differing only in the green's lowest bit (1,256,476 pixels), 72
  otherwise (1,124 pixels, all the 37 to 25 horizontal shrink, where the paths pick a different source column for the
  first destination column), 848 pixels beyond the green's lowest bit among the edge cases (non-integer ratios only), 0
  pixels that are none of the source pixels around their place, 480 of 480 integer-ratio cases exact, negative control
  1 of 1. D6.1 states that these classes are not bit identity and are not claimed to be.
- **Scope of the equivalence claim.** The strip-versus-GDI comparison (`ssdiff`, with its negative controls) holds for the
  band's bits and the window's shadow. This mode cannot be read back from the screen, so no claim is made about the
  physical screen pixels.

### 8.2.4 P3 results: 1280x1024 at 8 bpp, indexed (palette device) [hw, 2026-12-14]

**Configuration.** The operator set 256 colours. The P3's runner had restarted again (instance id changed): identity
was revalidated with `SYSINFO` before any client job (family 6 model 8 stepping 6, 523,260 KB, Windows 4.10 build 2222
"A"; display 1280x1024, 8 bits per pixel, palette yes) and by every job's `info` line (`is_p233` false and identity
match true in all nine). Client `26ec47faac766814` (unchanged), repository revision `f71976a`. One job at a time on the
P3 only; no P233 job, no display change by the lead. Adapter and driver names were not reported and are not recorded.
**Classification by measurement:** "8 bits per pixel x 1 plane, palette device yes (256 entries)", band "compatible
bitmap" 1280x819 (1,048,320 B), negotiated format **PAL8 with the identity palette**; the identity palette was built
from the halftone palette and verified (256 system entries equal, 256 indices show their colour, 256 on their own entry).
The screen cannot be read back at this depth, so `compare` uses the shadow (raw indices); the equivalence claim does not
extend to physical screen pixels.

| Job | Result | Measurements and observations |
|---|---|---|
| `SYSINFO` | identity recorded | as above; timer 1,193,180 Hz |
| `TC` | ok, 0 errors, 0 skipped, heap and GDI 0 | real mode within the intended scope; the pretended modes (4 bpp, 320x200, 640x400 at 1 bpp) give flags 1, 2 and 3 with the D-174 messages; "software stretch not used (a palette display)" |
| `TP` | ok, 0 errors, 0 skipped, heap and GDI 0 | identity palette verified (256 of 256 on their own entry, largest channel error 0); index and colour tables both exact; the system-colour (background) palette: 256 indices show the nearest system colour, 0 stale; the script-forced stand-in fallback (generation 2) verified (256 system entries equal, 256 indices show their colour; 249 on their own entry, the stand-in layout's figure, not compared with another machine); palette events and activations (WM_QUERYNEWPALETTE, WM_PALETTECHANGED) as expected; seams 0; solid fill and text 0 pixels not nearest; foreground realization mean 62 us (largest 162 us), verification 47 us; cached lookup 63 ns against 3,437 ns cold; PAL8 draw of 640x16 about 88 us (index table) and 90 us (colour table); activation 6.1 and 14.6 ms with a 0.7 ms repaint |
| `TB` | ok | `dibcheck` and `dibmap` skipped by design in this script (no palette session; see the correction in §8.2) |
| `TB8` | ok, 0 errors, 0 skipped, heap and GDI 0 | PAL8 `dibcheck`: **1,672 cases (960 integer or 1:1), 5,589,196 visible pixels checked against the source, 0 wrong**, 0 outside the visible part; non-integer ratios 485,712 pixels, 0 beyond the destination pixel's footprint neighbours; negative control (one pixel changed) found. These figures equal the D6.1 P233 record (1,672 cases, 0 wrong) |
| `TR` | ok | 16 compares **shadow identical (raw indices)**; heap and GDI 0; imgstat 27 paints, 4 decodes, 0 failed |
| `TM` | ok | mask self-test on the palette band: 150 cases, 37,800 pixels, worst level error 0, 0 wrong, 0 changed outside the clip; 18,900 MASK2 pixels "not drawable here" (palette band, as designed); heap and GDI 0 |
| `TE` | ok | software stretch **not used (palette display)**: 0 attempts, 0 workspace, 0 soft draws, `ssdiff` not available (no `ssdiff` negative control applies, since no strip path exists on this band); GDI-forced and automatic paints equal in kind and time (1,978 and 1,987 us per full repaint); every compare shadow identical |
| `REF` | ok, 0 errors, 0 skipped, heap and GDI 0 | HELLO negotiated **PAL8 (identity palette)**; 5 of 5 reference pages (3,533, 555, 519, 272 and 511 records); **G3: the client's U equals the planner's U for 5 of 5 documents** (26,539, 26,752, 38,242, 138,567, 156,664); imgstat FAILED 0 and no refusals; program heap peak 488,238 B (391 allocations, 0 failures), library charge 415,016 B live, GDI peak 59; software stretch workspace 0 B; 43 paints, max 28.2 ms (decoding) |
| `LIFE` | ok, 0 errors, 0 skipped, heap and GDI 0 | 10 of 10 stale-`FD_CLOSE` reuse cycles (the old handle reused each time), no spurious close |

**Evaluation notes.** The first plan listed `TB` as the pixel check for every mode; at 8 bpp the PAL8 check is `TB8`
(§8.2 table corrected above). `TB`'s skip was the design's behaviour, so the gap was in the script matrix, and it was
closed by running `TB8` in the same session, with no further display change. The server for `REF` and `LIFE` ran on LAN
ports 8096 and 8095 and was stopped by its own pid.

**Acceptance verdict (§8.2, for this mode only): met.**
- Indexed format and palette handling verified on the P3 driver: identity palette from the halftone palette, 256 of 256
  exact, realization, activation, background and fallback paths, 0 stale indices.
- PAL8 drawing exact against the source (`TB8`, 1,672 cases, negative control found) and equal to the P233 record.
- GDI path (software stretch correctly absent), masks, scene compares, lifecycle and the five reference pages pass with
  accounting equal; heap and GDI 0 at exit in every job.
- Not covered: physical screen pixels (no read-back); adapter and driver names; 24 bpp and 15 bpp (not offered by
  this driver, recorded as unavailable and not failed, §8.2.5).

### 8.2.5 P3 stage closure (2026-12-14)

**Display depths.** [operator] The P3's driver offers 8, 16 and 32 bpp only. Neither 15 nor 24 bpp is offered. The
adapter and driver names and versions were not reported and are not recorded.

| Depth | Format (measured) | Path | Result | Section |
|---|---|---|---|---|
| 32 bpp | 32-bit BGRX | GDI (software stretch not used) | met | §8.2.2 |
| 16 bpp | 16-bit 5-6-5, odd-column workaround engaged | native 5-6-5; strips eligible and exercised | met | §8.2.3 |
| 8 bpp | PAL8, identity palette from the halftone palette | GDI (palette display) | met | §8.2.4 |
| 15 bpp | not offered by the driver | not run | **unavailable, not failed** | none |
| 24 bpp | not offered by the driver | not run | **unavailable, not failed** | none |

The unavailable depths are recorded as *untested* in the sense of §8.1 for this adapter and driver (no mode to test),
not as a failure and not as a limitation of the client. 24 bpp was physically validated on the P233 (D6.1, D7) and
stays so for that machine only; 15 bpp has no physical evidence on any machine and stays *untested* (README). No
claim is made that either works on another adapter. No further P3 test or display change is planned.

**The strip-workspace accounting discrepancy is resolved** (review in §8.2.3, `56ba0e4` and `f71976a`). The 512 B
difference between the 11,264 B recorded earlier at 1,024 columns and the 11,776 B measured here at 1,280 columns is
the column map, `(2 * columns + 3) & ~3` bytes: 256 more columns, 512 B more. A device job on the P3 at 16 bpp
confirmed it: the program heap differed by exactly 11,776 B between GDI-forced and strip sessions, the library charge
was unchanged, and the heap was 0 at exit. It is not an allocation of another kind and not a defect; the workspace is
outside the image budget and the D7.1 controller by D-167. The same review corrected a documentation figure for the
maximum workspace (21,504 B at 4,096 columns), and the 8 bpp session added no accounting difference (workspace 0 B).

**Stage verdict (operator).** All available P3 depths passed; the P3 campaign is accepted and complete. Scope of the
evidence: this adapter and driver, Windows 98 SE, 1280x1024, one machine (Pentium III 933, 512 MiB). A P3 run does not
establish 486, Windows 95, 16-bit runtime or low-memory compatibility (§8.1). Statements made for 32 and 16 bpp about
physical screen pixels are not made: screen read-back exists only at 32 bpp.

### 8.3 Reduced-RAM P233 (M7; plan accepted 2026-12-14, D-178; 32 MiB results in §8.3.1 to §8.3.10; closed §8.3.12)

**Status.** Procedure accepted by the operator (2026-12-14); the 32 MiB campaign ran after the operator confirmed the module, the boot and the runner (results: §8.3.1). The budget formula below is corrected there (Strategy E, V_eff). The operator has a physical 32 MiB module for the P233. Whether a 16 MiB module
exists, and whether Windows 98 SE can run adequately on 16 MiB with the loaded drivers, networking and the runner, is
unknown. **32 MiB physical is the priority and the only configuration planned in detail.** 16 MiB is an exploratory
operating-limit test (below), is not a release criterion, and needs a separate approval.

**Evidence category (§8.1).** 32 MiB with the module installed is *physically validated* for this machine, Windows 98
Lite, driver and mode, with the installed RAM stated. An OS-limited run (`MaxPhysPage`) is *OS-limited physical*, states
the installed RAM, and is not a claim about a machine that has less RAM installed. The previous P233 evidence at
64 MiB (D8.1, G1 to G5) is the reference; it is not repeated.

**What is already settled by design, and what this campaign measures.** The negotiated budget follows IMAGES.md §4:
A = min(0.30 P, V - O - W_max - H, manual), with profile 8 for P of 24 MiB or more (O about 3.46 MiB), W_max 384 KiB
with JPEG (48 KiB with DEFLATE only), H = max(2 MiB, P/16), and A_min = 128 KiB. For P of about 32 MiB the cap
0.30 P is about 9.4 MiB, A reaches it at V of about 15.3 MiB, and A is at least A_min only if V is at least about 6.0
MiB (5.6 MiB with DEFLATE only); below that A = 0 and every image is a placeholder with "Insufficient memory for
images". The V of 14 MiB in the §4.7 table for 32 MiB is an **assumption**; V has never been measured at 32 MiB, and
the D7.1 controller (scaled over P of 32 to 63 MiB) has never run on hardware at the 32 MiB end. At 64 MiB, V seen by
the client at session start ranged from about 16 to 31 MiB (disk cache dependent), so V at 32 MiB cannot be predicted
from it. The campaign records what the machine actually offers and checks that the client's behaviour follows the
rules for that V.

**Single operator intervention (the only one planned for the 32 MiB stage).** The lead needs the shared monitor on the
P233 and the module changed once. No DOS interaction at any point.
1. **Shut down** Windows normally on the P233 and power it off. Replace the installed module with the 32 MiB one (the
   only module installed during this stage; keep the original safe; the P233's other settings stay as they are).
2. **Power on and boot Windows 98 normally** (not Safe Mode). If the BIOS reports a changed memory size, accept its
   default; note the memory count the BIOS shows. If Windows runs a disk check or detects hardware, let it finish.
   Change no BIOS, Windows, virtual-memory, driver or display setting.
3. **Let the machine settle for about two minutes at the idle desktop** with no extra programs open, and with the
   runner started the way it always starts. This keeps the available-memory reading free of start-up activity.
4. **Switch the shared monitor to the P233. Keep its existing resolution and colour depth unchanged** (operator
   decision), so that the installed RAM is the primary experimental variable. The lead reads the mode actually in use
   from `SYSINFO` and the client's `info` line; the operator is not asked to report it.
5. **Tell the lead**: "32 MiB installed, Windows booted, runner running", and the memory count the BIOS showed if it
   was noticed. Memory, Windows and virtual-memory information is taken by the lead through `SYSINFO` and `MEMDIAG`
   (physical and available memory, the counters, the swap-file figures), not by manual reads in Control Panel. Nothing
   else is needed until the stage report. Virtual memory is left as Windows manages it; a manual look is requested
   only if the two tools leave a question open. If the machine does not boot, hangs, or the
   runner does not appear, stop and report the symptom; the lead attempts no repair.

**Lead preparation after that message (no further operator action; the P233 is not accessed before it).** A local job tool for the P233 target (explicit
`--target` of the P233 with the targets file on every call; the default configuration still addresses the abandoned
top-level root and must never be used), requiring family 5 model 4 and a physical memory of about 32 MiB, and failing
closed on any other routing. Identity is revalidated after any runner restart.

**Campaign (minimum sufficient; one job at a time, the jobs are short and bounded, about ten).**
| Step | Job | What it establishes |
|---|---|---|
| R0 | `status`, `SYSINFO` | identity (family 5 model 4, Windows build), OS-visible physical and available memory, load, the display mode actually in use |
| R1 | `MEMDIAG` (D5, read-only report) | VMM and VCache counters, swap-file and page-out figures, with the runner idle between jobs; the baseline for R5 |
| R2 | client `info` and a start with the synthetic server | the client's physical and available memory agree with `SYSINFO` (the same page counts, within the change between two reads); profile chosen; HELLO values: negotiated A, R, max_encoded, max_decoded, codecs listed. Compared with the formula above for the V measured. Repeated once for the variation of V |
| R3 | `TC`, `TR`, `TM` | start-up, rendering regression, masks at this RAM (RESULT ok, heap and GDI 0) |
| R4 | `REF`: the five D-007 pages | real navigation, scrolling and paints; `imgstat` after each page; G3 (client U equals planner U) per document; heap and GDI peaks |
| R5 | reduced D8.1 `p1`: byte-limited synthetic mixed codecs (DEFLATE and JPEG), 3 cycles, no `mempress` | allocation and cache behaviour at the negotiated budget: evictions, `DECODE_NO_MEMORY`, placeholders, recovery on the next page; the controller state log (`memctrl`) |
| R6 | degradation: a page whose decoded images exceed the budget | graceful "Image cache full" or placeholders, no crash, no FAILED image, recovery after navigation |
| R7 | controller subset, **optional and subject to a separate operator approval** (not covered by the approval of this procedure); proposed only if R2 to R6 pass, and the operator is warned first | at most one bounded `mempress grow` with an explicit ceiling at a fraction of the V measured, a stop condition and the controller's own thresholds (D-177 item 5); no pressure beyond the controller's thresholds |
| R8 | `MEMDIAG` again about ten seconds after the last job exit | cleanup: available memory back near the R1 value, swap file not left grown, accounts 0 |

Stop conditions for every job: a failed RESULT, a hang or runner unresponsive, memory failures beyond the designed
placeholder behaviour, sustained swap growth (page-outs growing from one sample to the next across the controller's
own dwell), or available memory below the controller's own floor. The first unexpected failure stops the stage; no
automatic retry; the lead reports and waits. Disk writes stay minimal (one small log per job, no BMP or screenshot
job), and the swap file is Windows' own (not changed, not resized).

**Runner and system overhead, measured independently.** What the client sees as V already includes the system, the
drivers and the runner. The runner's own share cannot be separated by a job, since a job runs under the runner. The
first measure is therefore (a) the difference of V between the R0/R2 reads with the runner serving a job, and (b) the
64 MiB references. A baseline with no runner (the operator stops the runner and starts `SYSINFO` by hand, from a
folder where a job left it) is **optional**, requested only if the margin between V and the 6.0 MiB threshold, or the
cap at 15.3 MiB, is within the runner's likely footprint (1 to 2 MiB). It would be a second, small operator action.

**Outcome classes (operator, 2026-12-14).** Every result is stated in exactly one of three classes, never merged:
1. **Full browsing functionality with a reduced image budget:** A is above 0, images are decoded and shown within A,
   text and navigation work, and any "Image cache full" or placeholder is the designed response to a budget that is
   too small for a page.
2. **Controlled degradation:** images are placeholders ("Insufficient memory for images", or per-image placeholders)
   and text navigation stays functional. **A zero image budget may satisfy the graceful-degradation criteria, but it
   does not establish full browsing functionality at that memory size**; it is reported as class 2, and the memory
   size is not stated as supported for browsing with images.
3. **Failure or resource-management defect:** a crash, hang, leak, accounting mismatch, unhandled allocation failure,
   or a controller transition against its documented thresholds (separated from OS limits as below).

**Acceptance for 32 MiB (this machine, this mode).**
- M1 Honesty: `SYSINFO`, `MEMDIAG` and the client agree on physical and available memory; the installed RAM is stated.
- M2 Adaptation: the negotiated A, R and the codec list equal the formula for the V measured (no manual override), or
  the deviation is explained; A of 0 with placeholders is a valid class 2 outcome if V is below the threshold, and is
  then not a statement of full browsing functionality.
- M3 Every job ends with RESULT ok, 0 skipped, heap and GDI 0; G3 holds on the five reference pages.
- M4 Graceful degradation: memory failures are the designed `Image cache full` or placeholder behaviour, never a crash,
  a FAILED image or an unhandled allocation failure; recovery after navigation.
- M5 Cleanup: accounts return to 0 and the OS's available memory returns near its idle value.
- M6 Responsiveness is **recorded, not graded**: full-repaint median, paint maximum, document wait (D8.1 method)
  against the 64 MiB references. A ratio above 2 triggers an investigation of whether the cause is the client or
  Windows paging; it is not a failure by itself.

**SplitWeb defect or OS limitation.** The classification is by evidence, not by outcome: a defect is a client heap or
GDI leak, an accounting mismatch (G3), A not following the rule for the V measured, an unhandled allocation failure,
a controller transition against its documented thresholds, or a crash inside the client; each needs its own
regression test before any change (D8.4 rule). An OS limitation is slowness or refusal explained by paging (page-out
counters, swap growth), system-resource exhaustion that the client's own counts do not explain, the OS, driver and
runner footprint lowering V, or a failure that reproduces without the client. The `MEMDIAG` counters, the client's
`mem` and `memctrl` lines and the runner status are read together before a verdict; an unexplained case is reported
as unexplained, not assigned.

**16 MiB (exploratory; separate approval; not a release criterion).** The decision is deferred until the 32 MiB results are available (operator, 2026-12-14); nothing below is requested now.
- If a physical 16 MiB module exists and the operator wants to try it: the same single-intervention pattern, the
  first question being whether Windows, its drivers and the runner run at all. A refusal to boot or an unusable system
  is a valid, recorded result (the OS limit), not a defect.
- Otherwise `MaxPhysPage` in the `[386Enh]` section of `SYSTEM.INI` with the 32 MiB module installed (the value is a
  hexadecimal count of 4 KiB pages: 16 MiB would be `1000`; to be confirmed against the Microsoft documentation before
  it is proposed). It would be proposed with the exact edit, a backup copy of `SYSTEM.INI` made first, and the restore
  step, and applied only after the operator approves it; the edit is made by the operator in Windows (no DOS), followed
  by one reboot, and the original file is restored and confirmed with an `info` line afterwards. The result is
  *OS-limited physical* with 32 MiB installed stated. Pressure stays minimal (R7 is not run): at 16 MiB the rule
  (profile 4, O about 1.6 MiB) needs V of about 4.1 MiB for A to reach A_min, and the §4.7 table's V of 6 MiB is an
  assumption; "A = 0, placeholders, navigation still works" is a plausible graceful outcome to verify.

**Restoration.** At the end of the stage the operator restores the original RAM configuration when convenient; an
`info` line and `SYSINFO` confirm it. No Windows, BIOS or driver setting is changed by the lead at any point.

### 8.3.1 P233 results with 32 MiB physical RAM [hw, 2026-12-14]

**Configuration.** The operator replaced the module (32 MiB installed), booted Windows 98 normally and confirmed that the
runner was operating; the P233's display was left as the operator had it. The runner's instance changed at that boot
(a runner start, not a machine; the P233 target was selected explicitly in every call). **Identity** (`SYSINFO`):
Pentium (family 5, revision 0x0403), Windows 4.10 build 2222 "A", **32,252 KB physical**, display **800x600 at 8 bits
per pixel with a palette** (the operator's existing mode; the last mode recorded before this stage was 1024x768; the lead did not
change it). Client `26ec47faac766814` (unchanged), repository revision `9b2e4f9`. One job at a time; ten jobs; the P3 was
not used. The only host-side server was the synthetic server (LAN port 8094, stopped by its pid) and the browsing
server (LAN port 8096, in a 2 GiB scope). **Reference:** the same 800x600 8 bpp mode at 64 MiB (D8.3 `TR`).

**Memory seen by the OS (`SYSINFO`, `MEMDIAG`, idle desktop, about 9 minutes after boot, runner running).** Physical
32,252 KiB; available 2,828 KiB (load 60 %); disk cache 12.4 MiB (minimum 1.2, maximum 26.0 MiB); swap file 16 MiB,
128 KiB in use; page-outs 0. The raw `dwAvailPhys` is therefore small, while the disk cache holds reclaimable memory:
the client's own start-up lines show available memory of 0.2 to 1.5 MiB at the moments the sessions began. The runner's
share is included in these figures and is not separable by a job; the optional no-runner baseline was **not requested**
(§8.3: the margin of the cache-aware V over the threshold is at least 6.1 MiB, more than the runner's likely 1 to 2 MiB).

**Correction of the plan's budget formula.** §8.3's first paragraph quoted the IMAGES.md §4 rule with the raw
`dwAvailPhys` as V. The production client uses Strategy E (D-153): the budget is computed from the cache-aware V_eff,
and the log shows the raw-V result as a counterfactual. On this machine the raw rule would give **A = 0** (V 0.2 to
0.8 MiB, "tier 0"), and the production rule gives **A = 6.2 to 6.7 MiB** (V_eff 12.1 to 12.5 MiB, "tier 1"). The plan's
expected-by-formula check is therefore A = min(0.30 P, V_eff - O - W_max - H) with O = 3,631,104 B, W_max = 393,216 B,
H = 2,097,152 B and P = 33,026,048 B (0.30 P = 9,907,814 B). This is a correction of the plan text, not a defect.

| Job | Result | Measurements and observations |
|---|---|---|
| `SYSINFO` (R0) | identity recorded | as above; timer 1,193,180 Hz |
| `MEMDIAG` (R1) | recorded, no pressure | uptime 544 s; counters as above; commit 40.0 MB; 28 counters read |
| `TC` | ok, 0 errors, 0 skipped, heap and GDI 0 | 800x600 at 8 bits; PAL8 table; client `info`: 32,252 KiB physical, 1,464 KiB available |
| `LIFE` (R2) | ok, 0 errors, 0 skipped, heap and GDI 0 | 15 sessions (10 reuse cycles); every HELLO: A 6,522,880 to 6,776,832 B (6.2 to 6.5 MiB) from V_eff 12.1 to 12.2 MiB; **codecs DEFLATE and JPEG**; max_decoded 5.8 to 6.1 MiB; profile 8; 10 of 10 handle-reuse cycles |
| `TR` (R3) | ok | 16 compares shadow identical (raw indices); 93 paints 7.27 s against 6.24 s at 64 MiB; **median paint 43.2 ms against 42.7 ms** (ratio 1.01); worst paint 818 ms against 1,045 ms |
| `TM` (R3) | ok | mask self-test 150 cases, 37,800 pixels, 0 wrong |
| `REF` (R4) | ok, 0 errors, 0 skipped, heap and GDI 0 | HELLO A 7,010,304 B (V_eff 13,131,776); 5 of 5 pages (3,533, 562, 519, 295, 529 records); **G3 5 of 5** (U 26,539 / 26,674 / 38,164 / 137,141 / 156,502); imgstat FAILED 0, memory failures 0, 0 refused, 0 evictions; no placeholders; program heap peak 488,208 B, GDI peak 59; wall 35.4 s; paints 44, max 123 ms |
| `P1` (R5) | ok, 0 errors, 0 skipped, heap and GDI 0 | D8.1 mixed-codec workload (DEFLATE and JPEG), 24 documents, **negotiated budget** (A 6,748,160 B, no override), **no `mempress`**; **G3 24 of 24**, L <= A - U, evictions 0, memory failures 0, FAILED 0; the controller stayed NORMAL (27 samples, 0 escalations, 0 recoveries, 0 soft refusals); the server's own placeholder "Image cache full" for the oversized `photo-large` image in each of the 3 cycles (designed); program heap peak 1,743,051 B |
| `P1B` (R6) | ok, 0 errors, 0 skipped, heap and GDI 0 | same workload with the manual limit `ImageBudgetKiB=320` (A 327,680 B), as at 64 MiB in D8.1: **G3 24 of 24**, L <= A - U; evictions occurred; memory failures 0, FAILED 0; designed placeholders only (local "Image cache full" 17, server "Image unavailable" 9, "Image cache full" 6, "Image too large" 3); the controller NORMAL; program heap peak 521,476 B |
| `MEMDIAG` (R8) | recorded | cleanup: available 2,824 KiB (2,828 at R1); disk cache 11.7 MiB (12.4); swap file 20 MiB (16, Windows' own growth), 2.3 MiB in use (0.12); **page-outs 12 pages between R1 and R8**, page-ins 9,435, discards 203; no defective swap pages; failed or random cache recycles 0 |

**Not run.** The optional pressure test (R7) needs the operator's separate approval and was not run, so the D7.1
controller's behaviour under pressure at 32 MiB (it never left NORMAL here) is untested. The 16 MiB decision is deferred.
The reference pages' images are small (at most 157 KB of U); the budget was exercised by the synthetic workload and the
320 KiB limit.

**Unexplained observation.** In `TR` one paint (#26) took 818 ms with only about 20 ms in the timed DIB and blit parts;
the same run at 64 MiB had one 1,045 ms paint inside the display driver's DIB call. The 818 ms is not attributed
(a paging or driver stall is possible; page-outs were 12 pages between R1 and R8). It is one paint in 32, the median is
unchanged, and it is recorded as unexplained, not as a defect or as an OS limit.

**Outcome class (§8.3, operator classes): full browsing functionality with a reduced image budget** for this machine, this
mode (800x600 at 8 bpp) and these workloads: a negotiated budget of about 6.2 to 7.0 MiB (against about 19 MiB seen at
64 MiB), both codecs listed, G3 holding, no memory failure, no FAILED image, heap and GDI 0 in every job, and placeholders
only for an image too large for the budget (and for the 320 KiB limit). It is *physically validated* at 32 MiB installed.
The acceptance points: M1 (physical memory equal in `SYSINFO` and the client, 32,252 KiB; available memory differs only
by time and activity) met; M2 (A follows the Strategy E rule for the V_eff measured, to the byte) met; M3 met; M4 met
(designed placeholders and evictions only); M5 met (available memory and cache back near R1; the swap file's growth is
Windows' own); M6 recorded (median ratio 1.01). No SplitWeb defect found; no OS-limit finding; one unexplained paint.
The run does not establish 16 MiB, Windows 95, a 486, or behaviour under the memory pressure that R7 would add.

### 8.3.2 Operator acceptance of the 32 MiB normal-operation results (2026-12-14)

Accepted for 32 MiB and 8 bpp (800x600), this machine: functional browsing with images; automatic image-budget
adaptation; correct client and server memory accounting; controlled cache eviction and placeholder generation;
rendering performance comparable to the 64 MiB baseline at the same display mode. Strategy E (D-153) showed practical
value on physical hardware with substantial reclaimable disk cache and little raw available memory. **The memory-budget
policy is preserved**, and no rendering or memory-management policy is changed because a low-memory configuration is
slower or retains fewer images. The 818 ms paint stays an **observation**: it is not a confirmed product defect or an
OS limitation without evidence.

### 8.3.3 R7: bounded memory pressure at 800x600, 8 bpp (proposal; R7A run, R7B cancelled, R7C run: §8.3.5, §8.3.6; closed §8.3.7)

**Objective.** Exercise the D7.1 controller's dynamic behaviour, not operating-system exhaustion: the transitions out of
NORMAL, the lowering of the local decoded-cache ceiling `L_soft`, evictions and placeholders, continued navigation,
recovery after the pressure is removed, accounting consistency and cleanup. If the controller cannot be driven out of
NORMAL within the bounds below, that is recorded as a limitation and the pressure is **not** raised.

**What the controller does here (from `memctrl.c`, no change).** With P = 31.5 MiB the cache factor is 1.0; V_eff = free
+ (disk cache - its minimum), about 11 MiB of reclaimable cache above 0.2 to 0.8 MiB free; H = 2 MiB, so the capacity
margin is 1 MiB; the dead band is B = 512 KiB; the negotiated A is about 6.4 MiB. The capacity target is
T = min(A, L1 + V_eff - 1 MiB), with L1 about 0.9 MiB in this workload. Capacity rule: `L_soft` is lowered when T + B <
`L_soft` over two samples and 1 s, never below half of L1 in one step; the state becomes CONSTRAINED. Evidence rule:
swap growth over 256 KiB or more than 64 page-outs makes the state PRESSURED. Recovery: four calm samples and 2 s per
step of A/8. Predicted, to be checked and not assumed: V_eff of about 12.2 MiB falls below about 6.1 MiB with
roughly 6.5 MiB of held pressure (CONSTRAINED, no trim because T stays above L1); a trim of L1 and soft evictions need
V_eff under about 1 MiB, at about 11 MiB of held pressure, which is also where the page-outs start. A level of 12 MiB is
therefore at the edge of the machine's headroom, and the paging stops below end the test there.

**Mechanism.** The existing test command `mempress grow N` allocates and touches 512 KiB chunks (`VirtualAlloc`, freed at
exit) up to a cumulative N MiB; `mempress release` frees them. It stops by itself, per command, at the first of: 20 s of
wall time, an allocation failure, one step over 250 ms (a second such stop halts growth), swap use up by more than
256 KiB, or more than 64 page-outs, the last two measured from the start of that command; **any stop other than the
target halts all further growth in that job** (later `grow` lines are skipped and logged). Windows' virtual memory is
untouched (no setting, swap file or cache parameter is changed).

**Procedure (two staged jobs, one at a time, the synthetic server on a LAN port, pages as in the D8.1 workload, no
budget override so the negotiated A applies; display unchanged at 800x600, 8 bpp; the P233 target only).
| Step | Job | Ceiling (cumulative held) and increments | Duration |
|---|---|---|---|
| 0 | `MEMDIAG` (pre) | none (read-only) | 20 s |
| 1 | `R7A` | **8 MiB**, levels 4, 6 and 8 MiB in 512 KiB chunks | about 90 s |
| 2 | `MEMDIAG` (post) | none | 20 s |
| 3 | `R7B`, only if step 2 meets the go criteria | **12 MiB**, levels 4, 8, 10 and 12 MiB | about 120 s |
| 4 | `MEMDIAG` (post) | none | 20 s |
At each level the script waits 3 s (about six controller samples), logs `memctrl` (state, `L_soft`, T, V_eff, swap,
page-outs, escalations), draws three full repaints (timing), navigates to the next page (a `go` with a 90 s wait),
logs `imgstat` and `memctrl` again. At the end of the ladder: `compare`, `mempress release`, `memctrl` at 0, 12 and 30 s
(recovery), a navigation, `imgstat`, `compare`, repaints, `mem end`. The job timeout is 600 s and the script's own is
420 s. The ladder is the only pressure; it is not repeated and not raised.

**Monitoring.** Per level: the controller line (state and reason, `L_soft` against A, T, V_eff, clamps, recoveries,
soft evictions and refusals), `imgstat` (evictions, memory failures, FAILED, pin-blocked, L <= A - U), the `mempress`
stop reason, step latency, the repaint times and the document wait. Per job: G3 (U per document equals the planner's U),
heap and GDI 0 at exit, RESULT ok. Between jobs: `MEMDIAG` page-outs, swap use, cache and available memory.

**Abort conditions.** *In the client* (automatic): the `mempress grow` stops above; at the first one growth halts and
the remaining levels are skipped. *In the job*: the 600 s timeout, a FAILED RESULT, an unhandled allocation failure, a
FAILED image or a heap or GDI leak ends the stage at that job; no retry. *Between jobs (go criteria for R7B)*: R7B runs only if all of these hold: R7A ended RESULT ok with heap and GDI 0; every
`mempress grow` of R7A reached its target (no stop for paging, latency, time or allocation); page-outs from the pre read to
the post read are 100 pages (400 KiB) or fewer; available memory is back within 1 MiB of the pre-job value 10 s after the
exit; no defective swap pages; and R7A did not already show the trim and the soft evictions (if it did, R7B adds only
paging risk and is skipped). If R7A stopped for paging at 8 MiB or below, the edge has been reached, R7B is not run, and
the stage is reported. Pressure beyond 12 MiB is not requested. The worst case allowed by the client's own stops is a paging stop of about
256 KiB of swap growth (or 64 pages) in one command, after which growth halts.

**Verification map.** Controller transitions: `memctrl` state lines (NORMAL to CONSTRAINED or PRESSURED to RECOVERING to
NORMAL) with their reasons. Dynamic cache reduction: `L_soft` below A, trims and soft evictions. Eviction and
placeholders: `imgstat` evictions and the "Image cache full" placeholders, memory failures 0 and FAILED 0. Navigation and
responsiveness: each `go` completes, repaint times against the unpressured baseline of the same job. Recovery:
`L_soft` back to A and the state NORMAL within the 30 s after release. Accounting: G3, L <= A - U, L <= `L_soft` once
trimmed. Cleanup: heap and GDI 0 and the post `MEMDIAG`. Limitation: if the state stays NORMAL at 12 MiB (or at the
level where growth halts), the result is "the controller was not driven out of NORMAL within the bounded test", stated
with the V_eff reached.

**Classification of outcomes.** Evidence of the controller working (transitions and recovery, no failure) is a pass for
R7; the absence of transitions within the bounds is a recorded limitation, not a pass or a defect; a stall, a FAILED
image, a leak, a mismatch or a controller move against its documented thresholds is a candidate defect, to be
separated from an OS limit by the `MEMDIAG` counters before any statement.

### 8.3.4 Additional 32 MiB display validation (plan after R7; operator, 2026-12-14)

The reduced-memory campaign is extended to 16 bpp and, if offered, 24 bpp, at **800x600**, to validate the interaction of
limited RAM, the negotiated formats, the rendering paths and the extra graphics allocations. It does not repeat the full
graphical matrix of the higher-RAM machines; no 32 bpp campaign is required. The 32 MiB module stays installed until the
whole reduced-memory campaign is complete; the two machines are not alternated (one shared monitor); each display change
is requested only after all useful tests of the current mode are done.
- **16 bpp (priority), requested after R7:** identity and the measured band format and path eligibility (`SYSINFO`, `info`,
  `TB`); Strategy E budget under the 16 bpp session (HELLO and `LIFE`); `REF` with G3; `TE` (software stretch eligibility,
  strips against GDI with `ssdiff` and its negative controls, workspace allocation) with the workspace and the graphics
  buffers accounted outside the negotiated image budget; `P1` (mixed codecs at the negotiated budget) and `P1B` (eviction
  and placeholders); `MEMDIAG` before and after (available memory, paging, cleanup). Compared with the 64 MiB evidence of
  the same mode where it exists, without treating timing differences as failures by themselves. R7 is **not** repeated
  automatically: after the 8 bpp R7, the lead states whether pressure at 16 bpp would give materially different evidence
  (the differences are the band's extra bytes and the strip workspace, both small against the controller's margins) and
  requests a separate approval only if so.
- **24 bpp (conditional), after 16 bpp, only if the driver offers it at 800x600:** a shorter pass: band format, automatic
  budget, `REF`, rendering-path eligibility and correctness (`TB`, `TR`), accounting, resource use and cleanup. If 24 bpp
  is not offered at 800x600, the alternatives offered are reported before any further intervention.
- **Classification for every configuration (memory and display), kept apart:** full browsing functionality with a reduced
  image budget; controlled degradation (placeholders and working text navigation; a zero image budget qualifies here and
  does not establish full browsing); operating-system resource limitations; confirmed SplitWeb defects.
- **16 MiB** stays exploratory, not a release criterion, and is decided after the complete 32 MiB campaign: if approved,
  it starts at 800x600 and 8 bpp, with a physical module preferred; otherwise `MaxPhysPage` after its documented
  semantics are verified and an explicit backup and restoration procedure is prepared. `SYSTEM.INI` is not modified and
  no memory replacement is requested now.

### 8.3.5 R7A results: bounded pressure at 800x600, 8 bpp, 32 MiB [hw, 2026-12-14]

**Authorization and instrument.** The operator approved R7A (8 MiB ceiling; levels 4, 6 and 8 MiB) and did not approve R7B.
The authorization required job-wide tracking of swap growth, page-outs and allocation latency, a halt on any safety stop,
prompt release of the artificial pressure on an abort, and the V_eff at every level. The existing `mempress` measured its
swap and page-out limits from the start of each `grow` command, halted only on a second latency stop, and kept the held
memory after a stop. **A test-mode-only change was therefore made** (`client-win32/src/test.c`, opt-in keyword
`mempress grow N job`; commit `8b70b47`; no production source file changed): the paging baseline is taken at the first such
command and the 256 KiB swap and 64 page-out limits are measured from it over the job (trip-wires on sampled counters,
not bounds; see §8.3.6, which also records the corrections made after this run), the first latency stop halts growth, any
stop other than the target releases everything at once and keeps growth halted, and the log carries `veff`. The
per-command limits are unchanged. The executable changed from `26ec47faac766814` to `cf01947e2a45bfeb` (+1,024 B); `check_exe`
passes. Scripts without the keyword behave as before. The P233 was prepared as before: `MEMDIAG` pre-read (available
2,504 KiB, disk cache 11.8 MiB, page-outs 12, swap in use 2.3 MiB), the synthetic server on a LAN port, one job.

**Result.** `RESULT: ok`, 0 errors, heap and GDI 0 at exit, **2 checks skipped**. The two skips are the `compare` lines: the
R7 script omitted the `shadow` command, and the 8 bpp display cannot be read back, so there is **no rendering comparison
in R7A**. It is a script defect, recorded as missing evidence, not as a pass. G3: the client's U (179,041; 195,746; 380,003;
382,287; 382,287) equals the planner's U for 5 of 5 documents. Memory failures 0, FAILED 0.

| Level | Artificial held | V_eff (memadv; controller) | State | L_soft | Disk cache; L1 decoded | Evictions; placeholders | Swap in use; page-outs | Repaint; navigation |
|---|---|---|---|---|---|---|---|---|
| base | 0 | 11,755,520; 12,181,504 | NORMAL | 6,236,160 (= A) | 12.82 MB; 235,456 B | 0; none | 2.45 MB; 12 | not measured (first paint: 4 decodes, 140 ms); 3.17 s (first load, `photos2`) |
| 4 MiB | 4,096 KiB (target reached, max step 30.8 ms) | 10,665,984 right after; 10,866,688 after 3 s; controller 10,665,984 | **PRESSURED** (1 escalation) | **3,118,080** (A/2) | 11.87 MB; L1 **30,064 B** after the trim (261,056 B after the next page) | **3 evictions** (soft); none | **3.89 MB** (+1.44 MB); 12 | **80.5 ms** (3 decodes: the trimmed copies decoded again); 292 ms (`many`) |
| 6 MiB | **4.5 MiB reached**: the next 512 KiB step took **1,084 ms**: **abort** (latency stop; job swap +1.44 MB also above the 256 KiB limit); all 4,608 KiB **released at once** | 10,096,640 at the stop; **14,819,328** after the release | PRESSURED | 3,118,080 | 11.30 MB; L1 261,056 then 520,912 B | 3; none new | 4.03 MB; 12 | 36.2 ms; 3.20 s (`photos`; 3.55 s for the same page's first load unpressured in `P1`) |
| 8 MiB | **not attempted** (growth halted by the abort; `grow` skipped and logged) | 14,356,480 | RECOVERING (L_soft 3,897,600) | 3,897,600 | 11.30 MB; 520,912 B | 3; designed placeholders of the `codecs` page, as unpressured | 4.03 MB; 12 | 44.6 ms; 68 ms (`codecs`) |
| after release | 0 | 14,336,000 to 14,360,576 | RECOVERING (4,677,120) then **NORMAL** by 12 s | 4,677,120 then **6,236,160** (= A) | 11.30 MB; 527,504 B | 3; same | 4.03 MB; 12 | 43.3 ms; 94 ms (`photos2`) |

Controller totals: escalations 1, recoveries 4 (steps of A/8, 779,520 B), alloc fails 0, soft refusals 0, soft evictions 3,
clamps 0 (the capacity rule did not act), degraded 0. The client's own counters show page-outs unchanged at 12; `MEMDIAG`
after the job shows 15, discards 203 to 1,059, the Windows swap file grown from 16 to 24 MiB with 4.0 MiB in use (+1.5 MiB,
Windows' own paging of other pages), disk cache 12.35 to 11.30 MiB, available memory 2,504 to 6,316 KiB, no defective swap
pages, page-ins +2,012.

**What this establishes.**
- *Verified adaptation, moderate pressure:* the controller left NORMAL on qualified swap growth at 4 MiB of pressure
  (PRESSURED), halved `L_soft`, trimmed L1 from 235 KB to 30 KB with 3 soft evictions, kept serving navigation and
  repaints at normal speed (36 to 45 ms; 80.5 ms once, while the 3 trimmed copies were decoded again), and recovered in steps to NORMAL with `L_soft` back to A within 12 s of the
  release; accounting held (G3 5 of 5, L <= `L_soft` after the trim, 0 memory failures); heap and GDI 0; the safeguards
  worked as specified (an abort on the first 1.08 s step and an immediate release, after which V_eff rose to 14.8 MiB).
- *Not verified (coverage limitation, not a defect):* the CONSTRAINED state (the capacity rule needs V_eff under about 6.1
  MiB), the DEGRADED state, behaviour with L1 large (L1 never exceeded 0.53 MB), image-level placeholders caused by
  the controller (memory failures 0), and anything under severe pressure. The strong claim is **not** made.
- *Observation:* V_eff did not fall in step with the held pressure. With 4 MiB held it fell by 1.5 MiB while the swap use rose
  1.4 MiB and the cache fell 0.95 MB: Windows met the demand largely by paging other pages out, not by giving up the
  reclaimable cache that V_eff counts. The evidence rule (swap growth) acted, as designed; the capacity rule did not.
  No SplitWeb defect and no policy change follows (D-179).
- At a level of about 4.5 MiB one 512 KiB allocation already took over 1 s; further pressure on this machine measures
  Windows' paging (and writes to its flash storage), not the controller.

**Go criteria for R7B (§8.3.3): not met.** R7A stopped on a safety criterion (step latency) at the 6 MiB level.

**Recommendation.**
1. **R7B (12 MiB) is not necessary and is not recommended.** The ceiling that matters on this machine is about 4.5 MiB,
   where Windows' paging already makes allocations take over a second; 12 MiB would exceed that by a wide margin to reach
   states (CONSTRAINED, DEGRADED) that need pressure the machine cannot absorb without heavy paging. Record them as a
   coverage limitation for 32 MiB.
2. **Optional, minimum sufficient: one repeat of the 4 MiB level only (`R7C`: ceiling 4 MiB, single level)** with the
   `shadow` command, to add the missing rendering comparison before the pressure, in the PRESSURED state and after the
   recovery. It would repeat a level that already completed with a 31 ms step and add about 1.5 MiB of swap use. It needs
   its own approval. If it is not approved, the rendering comparison under dynamic cache limits stays recorded as not done
   in R7.
3. No further pressure test at 16 or 24 bpp is proposed (§8.3.4); the 16 bpp pass will state whether anything differs.

### 8.3.6 Safeguard review, R7C results and the R7 acceptance scope [hw, 2026-12-14]

**Operator decisions.** R7A is accepted as evidence of dynamic memory-controller adaptation under moderate pressure on the
physical 32 MiB P233: NORMAL to PRESSURED, `L_soft` reduced to A/2, L1 trimmed with soft evictions, navigation continued,
accounting correct, recovery to NORMAL, resources cleaned up. **R7B is cancelled**: no pressure above what was
demonstrated; CONSTRAINED, DEGRADED and severe-pressure behaviour remain documented coverage limitations. The missing
shadow comparisons of R7A remain missing evidence. R7C (one job, at most 4 MiB) was authorized after this review.

**Safeguard review (the cumulative 256 KiB swap limit against the observed +1.44 MB at the 4 MiB level).**
- *When the counters are sampled.* Each `memadv_sample` call reads `GlobalMemoryStatus` and the PerfStats registry values
  afresh (synchronously, at the call). The helper samples at the start of a command, after every chunk and at the end of
  the command; the controller samples at paint boundaries (at least 500 ms apart) and when idle (1 s).
- *Baseline.* The job baseline is taken once, at the first `mempress grow N job` of the process, and persists until the
  process ends (not reset by `release`).
- *Where the R7A growth occurred.* **Outside any `mempress` command.** The 4 MiB command (8 chunks, 135 ms) saw 0 B of swap
  growth and 0 page-outs since the baseline at each of its samples; the +1,437,696 B first appears in the sample taken
  after the 3 s wait that followed the command (and the controller's own escalation, from its samples, took place in
  that window). The page-out counter did not move (12) while the swap-in-use counter rose, so what grew was the swap
  occupancy, not the counted page-outs. The exact moment of the growth inside that 3 s is **not resolved**: R7C sampled at
  0, 250, 500 ms and 1, 2, 3 s and saw no comparable growth (4,034,560 to 4,038,656 B), so it did not reproduce it.
- *Did a later command observe pressure accumulated between commands?* **Not before allocating.** In R7A the limits were
  evaluated only after a chunk was allocated, so the next command's first chunk was allocated first (it took 1,084 ms and
  tripped the latency stop; the job swap limit would also have tripped on that same sample). This was a gap and is fixed
  (below): the limits are now also evaluated at the start of every job-mode command, before any allocation.
- *Does the protection match its documented semantics?* The baseline and the thresholds did; the wording "cumulative
  bound" did not. **They are trip-wires on sampled counters, not hard bounds**: paging by the operating system between two
  samples is not seen until the next sample and can exceed the limits, as it did in R7A (1.44 MB against 256 KiB, 5.6
  times). No hard cumulative swap bound is claimed. What actually limited the exposure in R7A: the ceiling, the 250 ms
  step stop (which acted), the 20 s stop, the allocation-failure stop, the immediate release and the sticky halt.

**Independent review of the `test.c` change** (made by the lead against the diff and the original code; no separate
reviewer was used: the project's `code-reviewer` role is available on request). Findings, all fixed, with the portable
decision logic moved to `src/mpguard.c` and a host test (`tests/test_mpguard.c`):
1. the job limits were not evaluated at command entry (above);
2. a stop with nothing held (an allocation failure on the first chunk) did not set the sticky halt, so a later
   `release` would have re-enabled growth: every job-mode stop now sets it;
3. the logged swap delta used a signed cast that could overflow: replaced by a saturating signed difference;
4. the job state was not reset in `test_release`: now reset;
5. a notice is logged when the job baseline lacks reliable paging counters (the job limits are then inactive).
Verified: *scope*: the code is reachable only from the `-t` script interpreter (`mempress`), no production source
changed, the import list is identical to the accepted executable, `check_exe` passes; *compatibility*: without the `job`
keyword the flow is that of the earlier helper (the only visible changes are `veff=` fields appended to the `mempress grow` and
`memadv` log lines, which the existing evaluators match as "the rest of the line"); *initialization and reset*: statics
are zero-initialized, set only by `job`, reset at `test_release`; *release on every stop path*: time, allocation failure,
latency, per-command swap, per-command page-outs, job swap and job page-outs (also at start) all set the halt and, in
job mode, release everything at once; a non-`job` `grow` keeps the earlier behaviour (held until `release`) and is not
used in R7; *leaks*: no new allocations, chunks freed by `test_release`. Host checks: `make check` (all client host
suites under a 2 GiB memory scope, the 486 instruction check and `check_exe`) passes; `test_mpguard` passes. The
rebuilt executable is `822b754d4ff68ea7`.

**R7C results.** Starting conditions differed from R7A (available memory 6.7 MiB against 2.5, swap in use 4.0 MiB already, disk
cache 11.3 MiB), so the session negotiated A = 9,672,704 B (Strategy E: V_eff 15,794,176 B; the raw rule would again give
0) against 6,236,160 B in R7A. `RESULT: ok`, 0 errors, **0 checks skipped**, heap and GDI 0. The 4 MiB level was reached
(8 chunks, max step 76 ms, 151 ms, job swap growth 0 B), no safeguard triggered, nothing was released early.
| Point | Held | V_eff (memadv) | State | L_soft | Disk cache; L1 | Evictions; placeholders | Swap in use; page-outs | Repaint; navigation; compare |
|---|---|---|---|---|---|---|---|---|
| pre | 0 | 15,183,872 | NORMAL | 9,672,704 (= A) | 11.48 MB; 235 KB | 0; none | 4.03 MB; 15 | first load 3.24 s; compare identical |
| 0, 250, 500 ms | 4,096 KiB | 10,985,472 | NORMAL | 9,672,704 | 11.48 MB; 235 KB | 0 | 4.034 to 4.039 MB; 15 | |
| 1 to 3 s | 4,096 KiB | 10,981,376 | NORMAL | 9,672,704 | same | 0 | 4.039 MB; 15 | |
| after 3 repaints | 4,096 KiB | 10,977,280 | NORMAL | 9,672,704 | same | 0 | 4.039 MB; 15 | 66.7 ms; compare identical |
| next page (`many`) | 4,096 KiB | 10,936,320 | NORMAL | 9,672,704 | 11.48 MB; 261 KB | 0; none new | 4.092 MB; 15 | 235 ms (40 decodes); compare identical |
| released | 0 | 15,134,720 | NORMAL | 9,672,704 | same | 0 | 4.092 then 4.219 MB; 15 | |
| 30 s and after | 0 | 15,126,528 to 15,130,624 | NORMAL | 9,672,704 | same | 0 | 4.219 MB; 15 | 55 ms; compare identical; 66.7 ms |
The controller took 36 samples with 0 escalations, 0 recoveries, 0 soft evictions; G3 held (server U 179,041, 195,746,
195,746; client 179,041 then 195,746); L <= A - U; imgstat evictions 0, memory failures 0, FAILED 0. `MEMDIAG`
after the job: available 6,504 KiB (6,724 before), page-outs 18 (15), swap file 16 to 20 MiB with 4.22 MiB in use
(Windows' own), defective pages 0, disk cache 11.5 MiB.
**The controller did not reach PRESSURED within the approved 4 MiB ceiling: a coverage limitation**, not a defect and not
a reason to raise the pressure or to lower a threshold. V_eff fell by 4.2 MB (free memory 4.9 to 0.7 MiB) without swap growth,
so neither the evidence rule nor the capacity rule (T of about 10.2 MiB against A) had a reason to act. The R7A
transition therefore depended on the machine's state at the time (little free memory, then asynchronous swap growth); it
was **not reproduced**. The four `compare` checks are real (not skipped; each follows a repaint, and the one after the
page change follows 40 fresh decodes), but they were taken with 4 MiB of artificial pressure held and the controller
NORMAL, **not in a PRESSURED or trimmed state**: the rendering comparison after a cache trim stays **not done**. The
`compare` command has no negative control of its own.

**Final R7 acceptance scope.**
- *Demonstrated (R7A, accepted):* a NORMAL to PRESSURED to RECOVERING to NORMAL cycle on qualified swap growth at 4 MiB
  of artificial pressure; `L_soft` A to A/2 and back to A; L1 trimmed from 235 KB to 30 KB with 3 soft evictions;
  navigation and repaints continued (36 to 80 ms); G3 5 of 5; heap and GDI 0; the job-wide safeguards acted (an abort on the
  first 1.08 s step with immediate release).
- *Demonstrated (R7C):* rendering integrity (4 shadow compares, 0 skipped) and accounting (G3, L <= A - U) with 4 MiB held,
  controller NORMAL; recovery and cleanup; the guard corrections.
- *Not demonstrated (documented limitations):* the CONSTRAINED and DEGRADED states, behaviour with a large L1, controller-
  caused image placeholders, rendering comparison after a trim, reproducibility of the PRESSURED transition, and any
  behaviour under severe pressure.
- No SplitWeb defect found. No policy was changed. R7B is cancelled; no further pressure test is planned at this memory
  size (and none at 16 or 24 bpp unless the evidence there would differ materially, with its own approval).

### 8.3.7 Operator acceptance: R7 closed and test instrumentation accepted (2026-12-14)

**R7 is accepted and closed** within the scope of §8.3.6 (D-180). R7A and R7C are not repeated, and R7B is not run. The
coverage limitations listed there still apply. The fact that R7C did not reproduce PRESSURED does not invalidate the
NORMAL to PRESSURED to NORMAL transition observed in R7A. The production memory-management policy is unchanged.

**Test instrumentation accepted** (the `mpguard` extraction and the test-mode safeguard corrections of `62aaf8f`, subject
to the host regression results recorded in §8.3.6). The evidence falls into three kinds, kept apart:
- *Physical safeguard activation, before the corrections* (R7A, executable `cf01947e2a45bfeb`, commit `8b70b47`): the step
  latency stop acted on the 1,084 ms step, halted growth and released the 4,608 KiB at once.
- *Host verification of the corrected logic* (`test_mpguard`, `make check`, `check_exe`): the entry check, the sticky
  halt on every job-mode stop, the saturating swap delta and the state reset.
- *Normal physical execution of the corrected instrumentation* (R7C, executable `822b754d4ff68ea7`): the 4 MiB level was
  reached and no safeguard triggered.
None of the corrected abort paths was exercised on hardware: the check at command entry, the halt after a stop with
nothing held, and the job swap and page-out stops taken at command start. They are verified on the host only.
The instrumentation can be reached only from the `-t` script interpreter (`mempress`). Its changes are kept in their own
`test:` commits (`8b70b47`, `62aaf8f`), separate from production behaviour.

### 8.3.8 P233 results at 32 MiB, 800x600, 16 bpp [hw, 2026-12-14] (accepted, §8.3.9)

**Configuration.** The operator set the display to 800x600 at 16 bpp; the 32 MiB module stayed installed and the lead did
not change the mode. `SYSINFO` before and after: Pentium (family 5, revision 0x0403), Windows 4.10 build 2222 "A",
32,252 KB physical, 800x600 at 16 bits, no palette. Client `822b754d4ff68ea7` (only test code differs from the accepted
`26ec47faac766814`, §8.3.6), repository revision `516f9ab`. One job at a time: nine client jobs plus `SYSINFO` and `MEMDIAG` before and after; no pressure test; P3 unused.
Host servers: the synthetic server and the browsing server, each in a 2 GiB scope and stopped by its pid.
Every client job reported `RESULT: ok`, 0 errors, **0 checks skipped**, heap and GDI 0 at exit.

| Job | Result at 32 MiB, 16 bpp |
|---|---|
| `TC` | ok; screen 800x600, 16 bits, no palette |
| `TB` | probe `00f8e0071f00ffff` = **5-6-5 band** (960,000 B); the odd-column 5-6-5 workaround engaged, as at 64 MiB; strip check passed; `dibcheck` 824 cases and 680 edge cases, 0 failed, negative control found (1 of 1) |
| `TR`, `TM` | 16 and 7 shadow compares identical; mask self-test 150 cases and 7 verify passes, 0 wrong pixels |
| `TE` | strips eligible (13 soft draws, 0 GDI fallbacks); `ssdiff` MUT 0: 0 of 256,000 differ (6 soft draws, so not vacuous), MUT 1: 2,048 differ, MUT 2: 4,896 differ (controls found); PAL8 `ssdiff` 0 differ; 6 shadow compares identical |
| `TW` | workspace 10,816 B (strip 8,192, 800 columns): program heap 150,643 against 139,827 with GDI forced (difference = the workspace exactly); library charge unchanged (120,464 B), so the workspace is outside the image budget; heap 0 at exit |
| `REF` | HELLO RGB565, **A 8,468,480 B** = V_eff 14,589,952 - O - W_max - H (raw-V counterfactual: 0); 5 of 5 pages; **G3 5 of 5** (U 24,120 / 24,371 / 48,915 / 107,877 / 147,767); 0 refused, 0 evictions, 0 memory failures, no placeholders |
| `P1` | A 8,062,976 B; 24 documents, **G3 24 of 24**; 0 evictions, 0 memory failures; 3 designed `UNAVAILABLE` placeholders |
| `P1B` | A 327,680 B; G3 24 of 24; 150 evictions, 28 pin-blocked, 0 memory failures, FAILED 0; `TOO_LARGE` for `photo-large` (3 visits) |

**Format-dependent differences from 8 bpp (expected).** At RGB565 the server chooses JPEG for the photographs where it sent
DEFLATE PAL8 at 8 bpp, so `P1`'s final U is 225,291 B against 424,311 B; the decoded copies take 2 bytes per pixel (L
1,745,680 B against 874,440 B). `photo-large` (560x480) decodes to 537,600 B at RGB565, above `P1B`'s max_decoded of
307,200 B, so it becomes a `TOO_LARGE` placeholder; at PAL8 (268,800 B) it fitted. A differs from 8 bpp (8.06 to 8.47 MB
against 6.75 to 7.01 MB) because V_eff differed at the session starts, not because of the format.

**Comparison.** With the 64 MiB evidence of the same mode (§7, `dfa536b`): the same results (23 shadow compares identical in
`TR` and `TM`: on this driver, as at 64 MiB, `compare` reads the shadow bitmap, not the physical screen; 0 wrong mask pixels, 5 of 5 reference pages). With 32 MiB at 8 bpp (§8.3.1): the same functional results;
`REF` paint total 2.76 s against 1.79 s over 44 paints (maximum 116 against 123 ms); `TR` 7.21 against 7.27 s over 93
paints. Timing differences are recorded, not treated as failures.

**`MEMDIAG`** before and after: available 6,284 then 4,104 KiB; disk cache 11.5 then 13.5 MiB; swap file 16 then 20 MiB,
in use 4.21 then 5.91 MiB; page-outs 18 then 27; defective pages 0. The growth is Windows' own across the campaign (the
8 bpp campaign grew from 0.12 to 2.46 MiB in use and 0 to 12 page-outs), and every client exit was clean.

**Visual observation during `TE` (operator, photograph).** The window titled "[LOCAL FIXTURE] wikipedia" showed a
striped image and overlapping characters in a narrow, slowly drifting column. That was the step
`go http://workload.invalid/sites2`: document 1 of the synthetic workload stream (`gen_workload.py`), which keeps only the
reference profile's counts and sizes. Decoded on the host, its first image is 140x22 PAL8 with each row shifted one
pixel (diagonal stripes), and its text runs are single letters one pixel further right and about 7 rows lower each, in
fonts of 11 to 21 px. This is the documented appearance (D-085, "Workload appearance"): **a designed fixture, not a
negative control and not a rendering defect.** **Coverage of the comparisons:** this driver reports `screen read-back
no`, so `compare` reads the shadow bitmap, which receives the same band blit as the window. The automated checks cover
what the client sends to the screen, not the driver's final blit; on this machine the displayed output is evidenced
only by observation (as here). The logs, fixture and script of that job are preserved locally.

**Proposed classification:** full browsing functionality with a reduced image budget at 32 MiB, 800x600, 16 bpp. No
SplitWeb defect found; no production code changed. Pressure was not repeated (§8.3.4). Acceptance is the operator's.

### 8.3.9 Operator acceptance of the 32 MiB, 16 bpp results (2026-12-14)

Accepted for 32 MiB, 800x600 and 16 bpp, this machine, as classified in §8.3.8. The extra `TW` job is justified by
its direct workspace-accounting evidence. The `TOO_LARGE` placeholder for the decoded image above `P1B`'s artificial
budget is expected behaviour, not a defect. The comparisons cited are shadow comparisons, not a physical screen
read-back. The explanation and the evidence for the synthetic `sites2` appearance stand as recorded. The memory-
management and rendering policies are unchanged.

### 8.3.10 P233 results at 32 MiB, 800x600, 24 bpp [hw, 2026-12-14] (accepted, §8.3.12)

**Configuration.** The operator set 800x600 at 24 bpp; module, client (`822b754d4ff68ea7`) and policies as in §8.3.8;
repository revision `5ea3dce`. `SYSINFO` before and after: the same identity, 800x600 at 24 bits, no palette. A reduced
workload (§8.3.4): `TB`, `TR`, `TE`, `TW`, `REF`, `P1B`, with `MEMDIAG` and `SYSINFO` before and after; `TC`, `TM` and
`P1` were not run (identity from `SYSINFO` and each job's `info`; masks validated at 24 bpp at 64 MiB and their
eligibility reported by `TB`; unevicted caching shown by `REF`). No pressure test; P3 unused. Every client job reported
`RESULT: ok`, 0 errors, **0 checks skipped**, heap and GDI 0 at exit.

**Screen read-back is available in this mode** (`info: screen read-back yes`): unlike 8 and 16 bpp on this driver,
`compare` here reads the physical screen, so the compares below are **screen compares**.

| Job | Result at 32 MiB, 24 bpp |
|---|---|
| `TB` | probe `0000ff00ff00ff0000ffffff` = **24-bit BGR band**, 800x436 (1,046,400 B, under the 1 MiB cap: two bands per full viewport); strip check passed; mask path supported; `dibcheck` and `dibmap` not applicable (5-6-5 only) |
| `TR` | 16 screen compares identical |
| `TE` | strips eligible (13 soft draws, 21 strips, 0 GDI fallbacks); `ssdiff` MUT 0: 0 of 256,000 differ (6 soft draws), MUT 1: 2,048 and MUT 2: 4,896 differ (controls found); PAL8 0 differ; 6 screen compares identical, `sites2` included |
| `TW` | workspace 10,816 B: program heap 150,643 against 139,827 with GDI forced (difference = the workspace); library charge unchanged (120,464 B); 3 screen compares identical; heap 0 at exit |
| `REF` | HELLO RGB555, **A 9,041,920 B** = V_eff 15,163,392 - O - W_max - H (raw-V counterfactual: 0); 5 of 5 pages; **G3 5 of 5** (U 23,291 / 23,462 / 45,405 / 110,058 / 147,011); 0 refused, 0 evictions, 0 memory failures, no placeholders |
| `P1B` | A 327,680 B; **G3 24 of 24**; 150 evictions, 23 pin-blocked, 0 memory failures, FAILED 0; `TOO_LARGE` for `photo-large` (3 visits; RGB555 at 2 bytes per pixel, as at 16 bpp) and the 3 designed `UNAVAILABLE` |

**Timing (recorded, not failures).** `TR` 8.35 s over 93 paints, maximum 463 ms (16 bpp 7.21 s and 175 ms; 8 bpp 7.27 s);
`REF` 3.45 s over 44 paints, maximum 115 ms (16 bpp 2.76 s; 8 bpp 1.79 s). The 24-bit band carries 3 bytes per pixel
and is split in two bands per viewport.

**`MEMDIAG`** before and after: available 3,612 then 2,688 KiB; disk cache 14.0 then 15.1 MiB; swap in use 5.91 then
5.91 MiB (file 16 then 20 MiB); page-outs 27 then 33; defective pages 0.

**Proposed classification:** full browsing functionality with a reduced image budget at 32 MiB, 800x600, 24 bpp. No
SplitWeb defect found; no production code changed.

### 8.3.11 Consolidated 32 MiB verdict, remaining D8.4 limitations, 16 MiB assessment (2026-12-14; accepted, §8.3.12)

**Verdict (accepted, §8.3.12).** On the P233 with 32 MiB physical, Windows 98 Lite, at 800x600: **full browsing
functionality with a reduced image budget at 8, 16 and 24 bpp.** Strategy E negotiated A = 6.2 to 9.7 MB (R7 session starts included) where the raw
rule gives 0; G3 held on every document of every job; eviction and placeholders behaved as designed at the artificial
`P1B` budget; heap and GDI were 0 at every exit; the strip path and its workspace were correct and accounted outside the
image budget at 16 and 24 bpp; dynamic adaptation under moderate pressure was shown once (R7A, 8 bpp). No SplitWeb defect
was found and no memory-management or rendering policy was changed.

**Remaining D8.4 coverage limitations.**
1. *Severe memory pressure:* CONSTRAINED and DEGRADED, a large L1, controller-caused placeholders, rendering after a
   trim and the reproducibility of PRESSURED (R7, §8.3.6).
2. *Displayed pixels:* at 8 and 16 bpp on the P233 (and 8 and 16 bpp on the P3) compares read the shadow; the screen itself
   is read back only at 24 bpp on the P233 and 32 bpp on the P3. Elsewhere it is evidenced by observation only.
3. *Breadth at 32 MiB:* one resolution (800x600); `LIFE` only at 8 bpp; short jobs, one machine state per mode, no
   repetition; the runner's own memory is not separable.
4. *Corrected test-helper abort paths:* host-verified only (§8.3.7).
5. *P3:* 15 and 24 bpp not offered by its driver; adapter and driver names not reported.
6. *Legacy targets (§8.4):* Windows 95, 486DX/387, non-MMX CPUs and 16 MiB: static checks only, unvalidated.

**16 MiB (exploratory, D-178; not a release criterion): assessment.** *Estimate, not a measurement:* at 32 MiB the
memory outside the free pool and the disk cache was about 13 to 16 MB at idle (physical 32.3 MB minus 2.7 to 6.7 MiB free
minus 11.5 to 15.1 MiB of cache, runner included). If that footprint is similar at 16 MiB, Windows would have little or
no free memory and a minimal disk cache, V_eff would likely stay below the about 4.1 MiB needed for A_min, and the
session would negotiate A = 0, with Windows paging continuously.
- *For:* 16 MiB is the class of the intended legacy targets; it would establish the operating-system limit on this
  machine and could show zero-budget degradation and the controller's lower states in a natural low-memory state,
  without artificial pressure.
- *Against:* the likely result is paging-dominated (the reason R7B was cancelled), with sustained writes to the
  machine's flash storage. Windows 98 Lite on a P233 is not the Windows 95/486 target, so it would not validate that
  target. The zero-budget path already ran on this machine (a D5 session negotiated `image_budget 0`, every image a
  placeholder, navigation working). The intervention is a module of unknown availability or an OS-limited
  `SYSTEM.INI` edit with a reboot, on a working system. It is not a release criterion.
- *Recommendation:* **do not run 16 MiB now.** Record it as unvalidated, alongside the deferred combined 486 / Windows 95
  / 16 MiB campaign (§8.4). If the operator still wants it: a physical module only (no `SYSTEM.INI` edit), 800x600 at 8 bpp,
  first boot and runner viability, then `SYSINFO`, `MEMDIAG`, `TC` and one `REF`, stopping at the first sustained paging
  (page-outs or swap growth per job above an agreed limit), with no pressure helper.

### 8.3.12 Operator acceptance: 24 bpp, the consolidated 32 MiB campaign, 16 MiB deferred (2026-12-14)

- **Accepted:** the 32 MiB, 800x600, 24 bpp results (§8.3.10), and the consolidated 32 MiB campaign at 800x600 at 8, 16 and
  24 bpp (§8.3.1 to §8.3.11) on this machine. Established at 32 MiB physical: functional browsing with images, automatic
  budget adaptation, correct accounting, rendering-path correctness, cache eviction and resource cleanup. The production
  implementation and policies are unchanged.
- **Screen and shadow compares stay distinct.** The 24 bpp screen compares are physical screen read-back evidence;
  the 8 and 16 bpp compares are shadow compares (the window's shadow bitmap against an offscreen rendering), not a reading
  of the screen.
- **16 MiB is deferred:** not run before the first release, recorded as **physically unvalidated**, neither failed nor
  unsupported. `SYSTEM.INI` is not modified. The D8.4 criterion "A > 0 at 16 MiB" is therefore not evaluated (missing
  evidence, not a pass).
- **Coverage limitations accepted and kept** as listed in §8.3.11 (severe pressure states, rendering comparison after a
  controller-induced trim, PRESSURED reproducibility, limited screen read-back, limited resolution and session-duration
  coverage, host-only corrected abort paths, unavailable display formats, unavailable legacy hardware). They are not
  turned into physical results. Long-session and human visual acceptance stay in D8.7.
- **Physical configuration:** the operator may restore the original 64 MiB module in the P233.

### 8.4 Legacy targets without hardware (M6, C1, C5)

- **Windows 95.** Import compatibility stays a static check (`check_exe`, USER32 80 functions on the reviewed list).
  Functional validation is **unavailable**; no installation is made on a working Windows 98 system.
- **486DX, 387.** The instruction allow-list and the scalar decoder stay (static). Execution and performance are
  **unvalidated**.
- **Non-MMX.** The existing forced-scalar evidence is reused and labelled forced-scalar; it is not a physical non-MMX
  validation (§8.1).
- **Deferred.** The combined 486 / Windows 95 / 16 MiB campaign. No emulator or operating system is installed without a
  separate authorization. `netrx short` on older hardware (C5) is not run.
- **Release documentation** states these as intended targets with static checks only, never as verified support.

**Evidence and limits.** Tags as in §1. A result on one configuration is not claimed for another: Windows 98 Lite is
not Windows 95, the P233 and P3 are not 486s, and forced-scalar is not a non-MMX CPU.

The operator decisions that §8.2 required before the P3 campaign were made; the campaign ran and closed (§8.2.5).

### 8.5 D8.4 closure (2026-12-14, D-181)

D8.4 is accepted and closed. Absence of physical Windows 95, 486 or non-MMX validation is **not a release blocker**
(D-177, D-181). Support statements keep three levels apart:

| Level | Meaning | Configurations |
|---|---|---|
| Physically demonstrated | run on the named machine, system, driver and mode, with the installed RAM stated | Pentium MMX 233, Windows 98 Lite, SiS driver: 1024x768 at 8, 16 and 24 bpp, 800x600 and 640x480 at 8 and 16 bpp (64 MiB); 800x600 at 8, 16 and 24 bpp (32 MiB physical). Pentium III 933, Windows 98 SE: 1280x1024 at 8, 16 and 32 bpp (512 MB) |
| Static verification | checked in the build, not run on the target | Windows 95 imports (`check_exe`); 486DX/387 instruction allow-list; the scalar decoder (also run forced-scalar on MMX CPUs, which is not a non-MMX CPU) |
| Architectural compatibility (intended) | designed for, neither run nor statically proven beyond the above | Windows 95 and ME; 486DX with x87 and non-MMX Pentium; 16 MiB; other drivers and adapters; 15 bpp |

**Screen read-back by machine and mode** (`info: screen read-back`): yes at 24 bpp on the P233 and at 32 bpp on the P3;
no at 8 and 16 bpp on both. Elsewhere `compare` is a shadow compare, and displayed pixels are evidenced only by
observation, which D8.7 covers.

**Next physical configuration.** The P233 may return to 64 MiB. D8.5 is a server stage and needs no particular display
mode; the mode for D8.7 is chosen with that campaign. One monitor is shared by both machines, so no display or hardware
change is requested before a stage needs one.

## 9. D8.5 server concurrency and resources (2026-12-14; accepted and closed, §9.12)

**Scope (unchanged, §1 to §3, `docs/d/D7-CLOSURE.md` C4, gate G8).** Mandatory: basic concurrent-session isolation and
the rejected-candidate gallery workload. Optional, only if the mandatory measurements justify them: scalability
characterisation and converting the SSIM measurement band by band (removing the full-size uint8 copies,
`docs/d/D6.2-ADAPTIVE-RESIZING.md` §3); either would be proposed separately, and no production default changes without
approval. Adaptive quality (checkpoint F) is out of scope.

**What the server holds per session [code].** One thread and one sandboxed Chromium per session (about 300 to 600 MB
each, `docs/RUNNING.md`), its own planner (`swcore/session.py`) and its own resizing strategy with its classification and
fidelity caches (`imgresize.Strategy`). `--max-sessions` defaults to 4; a further session is refused with "too many
sessions".

**Isolation requirements (G8).**
- At least 4 concurrent sessions with different negotiated limits (format, image budget, decode reserve, codecs,
  viewport): each session's per-document U, image ids, registrations, reuses and frees equal a single-session run of
  the same script with the same limits.
- No cross-session image, id or state: no image registered or freed in one session appears in another; history and
  navigation stay per session; each Chromium has its own context.
- Per-session memory is released after termination: the session's Chromium process tree exits and server RSS returns
  to within a recorded margin of its baseline.
- Peak server RSS recorded (the server process and each Chromium tree).
- Negative controls: a fifth session is refused at the default limit; the comparison flags a deliberately different
  script (non-vacuity).

**Image quality and resource consumption (gallery).** A page of photographs that fail the fidelity floor (SSIM 0.80) at
reduced sizes, so that candidates are rejected: the workload completes within the server's limits (document budget,
deadlines, no planner assertion), every admitted reduction meets the floor, and SSIM runs, analysis time and peak RSS
are recorded against the D6.2 review (17 of 40 photographs admitted, 34 SSIM runs, analysis 1.28 s, peak RSS 193 to
324 MiB). Run once alone and once beside three other sessions. Visual quality judgement stays in D8.7.

**Existing material.** `tools/synthetic/check.py` (host reference client with configurable limits; stream check with a
problem count), `server/tests/test_browse.py` (end to end against a local origin), `server/tests/pages/`, the server's
per-document log (U, registered, reused, freed, placeholders), the `--max-sessions 0` busy check (`docs/BENCHMARKS.md`),
D6.2's banded-SSIM peaks (2.8, 4.6 and 8.7 MiB at 0.6, 1.9 and 6 Mpx) and the single-session G3 evidence of D8.1 and D8.4.
**Missing, to be written as test code only:** a reproducible gallery fixture (procedurally generated photographs, no
third-party images) and a harness that starts N checkers at once, collects per-session summaries and compares them with
single-session runs.

**Host and physical tests.** Host only: server isolation is a server property, and the reference client produces the
same protocol traffic with any negotiated limits, so host clients give equivalent evidence. **Simultaneous physical jobs
are not needed** and are not proposed (one monitor serves both machines); any simultaneous physical campaign would need
its own approval. An optional single P233 session against a server already carrying host sessions may be proposed after
the host results, one physical job at a time.

**Resource ceilings (host: 18 GiB, no swap).** Check free memory and pressure first; loopback only, ports 8094 to 8097;
Chromium sandboxed; one suite at a time. Measure 1 and 2 sessions inside the usual 2 GiB scope first; four sessions with
Chromium may exceed it (4 x 300 to 600 MB plus the server), so the 4-session and gallery-beside-sessions runs use one
scope whose limit is set from that measurement and approved before use. Per-job timeouts; every process started is
stopped by its pid.

**Acceptance (from §3).** All isolation requirements met with 0 problems in every checker stream; per-session memory
released; peak RSS recorded; the gallery completes within the server's limits alone and beside other sessions; the
negative controls behave as expected. Anything not met is reported as missing evidence, not as a pass.

### 9.1 First host checkpoint: 1 and 2 sessions (2026-12-14; accepted by the operator, resource figures corrected in §9.4)

All host **[host]**, loopback, Chromium sandboxed, each run inside a `systemd-run --user --scope` with `MemoryMax=2G`
and `MemorySwapMax=0`. No physical job and no production change. Test code only:
`server/tests/gallery.py`, `server/tests/obs_browse.py`, `server/tests/d85run.py`, `server/tests/test_d85.py`, and
two routes added to `server/tests/pagesrv.py`.

**Gallery fixture.** `gallery.py` generates every image from integer arithmetic alone (hashed value noise, fractal
sums, gradients, edge patterns, dot fields). It uses no third-party material, and the images are labelled "not
photographs". The pixels and PNG bytes depend only on (kind, width, height, seed); a test pins one SHA-256. Set 1 has
12 images and set 2 has 8, from 48x48 to 1000x200. `--manifest` lists each image's D6.2 classification and its SSIM at
every ladder factor (1.5, 2, 3, 4) against the unchanged floor of 0.80. The sets cover photographs that pass the floor
(noise photos, gradients), photographs rejected at every factor (textures, dots: the rejected-candidate case of §9),
one that passes only at x1.5, and images protected by compression ratio (edges) or by size (48x48).
`pagesrv.py` serves `/gallery?set=N` and `/gimg?...` (no caching).

**Harness.** `d85run.py run` starts the page server (port 8097) and the browsing server (port 8094, `--log-images`)
through `obs_browse.py`. That observer wraps two server hooks and only adds log lines (strategy counters, per-image
records, Chromium pid); it changes no decision. The harness then runs `tools/synthetic/check.py` clients, either one
after another (isolated) or all at once (concurrent). Four configurations have different negotiated limits and
viewports:

| | format | image budget / decode reserve | viewport | server options | script |
|---|---|---|---|---|---|
| A | RGB565 (balanced) | 8,000,000 / 1,333,333 | 760x498 | | long: both gallery sets, text, back, resize, reload, boxes, back |
| B | RGB555 | 1,500,000 / 250,000 | 612x366 | | short: set 2, text, back |
| C | PAL8 | 2,000,000 / 333,333 | 640x400 | `--no-jpeg` | long |
| D | RGB565 | 4,000,000 / 666,666 | 800x500 | `--no-deflate`, document budget 400,000 | short |

The harness samples every 0.25 s: cgroup `memory.current`, anon and file, each process tree's RSS, each session's
Chromium tree, `MemAvailable` and memory PSI. It aborts and stops its own processes, by pid, when any of these holds:
the cgroup exceeds 1.75 GiB, available memory falls below 4 GiB, PSI some10 exceeds 20, the process tree exceeds 40
per session, or the run exceeds 900 s. It refuses to start outside a scope of at most 2 GiB, or with free memory below
6 GiB, or with a busy port. It never runs more than four configurations.

`d85run.py compare` checks semantic equivalence field by field. The fields are:
- per client document: URL, size, flags, cost, image ids registered and freed, placeholders, problems, exit code;
- per server document: object count, bytes, U, encoded bytes per codec, registered, reused, freed, placeholders;
- per image record: every field except encode time;
- every non-timing strategy counter;
- the page outcome lines, with only durations and RSS figures masked.

Timings and memory are reported side by side but never compared for equality.

**Reproducibility and negative controls.**
- Three isolated reference runs (two of A then B, one of A, B, C, D in one server): A 1540 fields, B 482, 0
  differences. C and D have their isolated references from the third run:
  - C (PAL8, no JPEG): 8 documents, all DEFLATE, no SSIM. Each gallery document takes 11.6 to 13.8 s alone, inside
    the 60 s page deadline.
  - D: 3 documents, JPEG, 3 SSIM runs, 2 reductions, within its 400,000-byte document budget.
- Non-vacuity, in unit tests: 14 single-field mutations are each caught under their own field name, and a dropped
  document is caught.
- On the server: A running a reordered script against the reference gives 1019 of 1540 fields different.
- Refusal: with `--max-sessions 2` and two sessions live, a third client got "too many sessions" (status 2). The server
  logged SERVER_BUSY, started no Chromium for it, and the process tree had the same 17 processes before and after.

**Isolation (2 concurrent sessions, 2 runs).**
- A against its isolated reference: 0 of 1540 fields differ. B: 0 of 482 differ. This covers U, ids, registrations,
  reuses, frees, encoded sizes per codec, every image decision and every strategy counter.
- The sessions overlapped for 5.9 and 6.1 s. A completed 5 documents after B's session ended, with no difference.
- Every stream had 0 problems and exit 0. Each run ended with no leftover process, its Chromium trees gone, and the
  server exiting with 0.

**Image quality (D6.2 policy unchanged).** The decisions are identical isolated and concurrent, so this is a property
of the policy, not of concurrency.
- A (RGB565, balanced) reduced the passing photographs by x1.5 (SSIM 0.996 to 0.999). It kept the rejected textures
  and dots at full size, sent the edge pattern as DEFLATE, and protected the 48x48 image.
- Strategy counters for A: 9 classified, 7 photographs, 8 SSIM runs, 12 reductions, 2 protected by compression, 3
  views not met.
- B (RGB555, availability) runs no SSIM.
- Analysis time for A, isolated against concurrent: classification 86 against 92 to 94 ms; SSIM 273 against 286 to
  295 ms; total encode 386 against 392 to 398 ms. The totals first recorded here (1.15 to 1.19 s) counted reused images
  again in every document; the harness now counts each image once.
- The first document's wall time rises during overlap: A 2.85 s to 3.7 to 3.9 s; B 1.4 s to 3.5 to 3.7 s. That is
  CPU contention, not a different result.
- This gallery is smaller than the D6.2 review gallery (20 images, not 40 photographs). Its SSIM counts and times are
  not comparable one-to-one with D6.2 §9.
- Human visual judgement stays in D8.7.

**Resources** (cgroup `memory.peak`; RSS sums count shared pages more than once). **Correction (§9.4):** each
session's Chromium moved itself out of the scope, so these cgroup figures cover the server, the Playwright drivers and
the harness but not Chromium.

| run | cgroup memory.peak | server process peak | per-session Chromium+driver RSS peak | after release (cgroup / server RSS; baseline about 52 MiB) |
|---|---|---|---|---|
| 1 session (A alone; A then B sequential) | 408 to 470 MiB | 115 to 119 MiB | A 673, B 633 MiB | 210 MiB / 104 to 115 MiB |
| 2 concurrent (A+B) | 601 and 647 MiB | 149 MiB | A 674 to 681, B 631 to 634 MiB | 288 to 297 MiB / 148 to 149 MiB |
| 4 sessions sequential (A, B, C, D) | 431 MiB | 151 MiB | A 680, B 631, C 677, D 640 MiB | 227 MiB / 141 MiB |
Throughout: host available memory at least 8.5 GiB, PSI 0, and no `memory.events` high or max events.

**Findings.**
- No defect demonstrated.
- Each session's Chromium tree exits when the session ends.
- The server process keeps 50 to 100 MiB above its start-up baseline after release. It does not grow per session: across four sequential sessions in one
  server it was 120, 106, 140 and 141 MiB after each release. It stepped up once during C (PAL8) and then stayed
  flat. §9's "recorded margin" is therefore set at 100 MiB above the start-up baseline. Four points do not exclude a
  slow leak; long sessions are D8.7's.
- The 4-session ceiling proposal is in §9.2.

### 9.2 Proposed resource ceiling for the 4-session campaign (2026-12-14; approved and run, §9.3; its premise corrected in §9.4)

**Measured.**
- `memory.peak` was 408 to 470 MiB for one session and 601 to 647 MiB for two. Each added concurrent session adds
  150 to 240 MiB to the cgroup. Each Chromium tree's RSS is 630 to 680 MiB, but most of that is shared file-mapped
  pages.
- The scope's file charge never exceeded 13 MiB, because Chromium's binary pages were already cached under another
  cgroup. If they are evicted and read again from inside the scope, up to the headless shell's on-disk size (282 MB)
  may be charged as clean, reclaimable page cache.

**Estimate for A, B, C and D at once [model].**
- 470 + 3 x 190 = about 1.0 GiB.
- With the largest increment measured: 470 + 3 x 240 = about 1.2 GiB.
- Adding the worst-case file charge: about 1.5 GiB.
- The server process (151 MiB peak) is inside these figures.

**Proposal.** Keep the existing `MemoryMax=2G` with `MemorySwapMax=0`: no increase is requested.
- The harness keeps its abort limits: cgroup 1.75 GiB, host available memory 4 GiB, PSI some10 20, 40 processes per
  session, 900 s.
- A three-session step (A, B, C) comes first. It stops before four if its `memory.peak` exceeds 1.3 GiB, which is the
  point where adding a fourth session at the largest increment would pass 1.5 GiB. The four-session step (A, B, C, D)
  then runs twice. It includes the refusal probe at `--max-sessions 4`, a fifth client, and it is the
  gallery-beside-three-sessions run of §9.
- A lower ceiling (1.5 GiB) would cover the anonymous estimate. It would leave no margin for the abort limit before
  kernel reclaim, so it is not proposed.

**Acceptance.**
- Each session's comparison with its isolated reference shows 0 differences.
- Every stream has 0 problems.
- The fifth session is refused with no Chromium started.
- Every run ends with no leftover process and server RSS within 100 MiB of baseline.
- Any difference, including one caused by deadlines under CPU contention (8 host threads), is reported as found and
  not normalised.

### 9.3 Three- and four-session campaign (2026-12-14; functional results accepted; resource figures corrected in §9.7)

Approved as proposed in §9.2: the existing 2 GiB scope; a 1.3 GiB stage stop for three sessions; the 1.75 GiB abort for
four. Same harness, fixtures, policies and 60 s page deadline. Before the runs, the refusal probe was tightened:
- it is launched only if every accepted client is running and the server has logged no session end;
- it passes only if, at the refusal, every accepted session had started its Chromium, none had ended, and every
  client was still running afterwards.

The server logs `SERVER_BUSY` only from its `live >= max_sessions` check (`swcore/session.py`), so a refusal that
passes these checks comes from the session limit. Runs:
- stage 1: A, B and C at once;
- stage 2, twice: A, B, C and D at once, with `--max-sessions 4` and the probe.

**Isolation.**
- Every session matches its isolated reference, from the A, B, C, D sequential run and from the first reference run:
  A 0 of 1540 fields, B 0 of 482, C 0 of 1540, D 0 of 482. The two four-session runs also match each other.
- The comparison covers each session's U against its own negotiated budget, ids, registrations, reuses, frees,
  encoded bytes per codec, every image decision and every strategy counter.
- All 3 sessions were busy at once for 8.4 s; all 4 for 9.8 and 10.0 s.
- A completed 5 documents and C 7 after B and D had ended, with no difference.
- Every stream had 0 problems, every client exited with 0, the server exited with 0, and no process was left over.
- No safeguard fired. The stage 1 peak was 885 MiB, below its 1.3 GiB stop.

**Fifth-session refusal (both four-session runs).**
- The fifth client got "too many sessions" (status 2) while sessions 1 to 4 were all live.
- The server logged SERVER_BUSY for session 5 and started no Chromium for it.
- The process tree had 33 processes before and after.
- The systemd user journal shows Chromium scopes (§9.4) only for the server's start-up sandbox check and the four
  accepted sessions. None was started at or after the refusal.

**Image quality.** Decisions and encoded sizes are identical to the isolated runs at 2, 3 and 4 sessions: the same
reductions (x1.5, SSIM 0.996 to 0.999), the same rejected candidates at full size, the same protected images. C (PAL8,
no JPEG) and B and D (no SSIM or reduced budgets) keep their own decisions next to A's.

**Timing (wall time per document, ms; the first document of each script is the heavy one).**

| | isolated | 3 sessions | 4 sessions (two runs) |
|---|---|---|---|
| A, first document | 2932 | 5607 | 6763, 6820 |
| B, first document | 1416 | 5254 | 6436, 6524 |
| C, first document (PAL8, 12 images) | 13848 | 17342 | 18638, 18865 |
| C, set 2 (8 images, others mostly finished) | 11621 | 11530 | 11556, 11360 |
| D, first document | 1486 | | 6360, 6624 |
| other documents, all configurations | 599 to 1176 | 617 to 1744 | 611 to 1928 |

- The longest document took 18.9 s against the 60 s page deadline: 41 s (69%) of headroom.
- There was no deadline violation, no placeholder and no truncation; any of them would have shown as a semantic
  difference.
- C's PAL8 conversion is nearly unchanged (13.2 s alone against 13.7 to 13.8 s with four sessions).
- The work of the other sessions grows: A's SSIM 292 ms to 1005 to 1025 ms; D's SSIM 146 to 815 to 825 ms; B's
  encode 224 to 816 to 870 ms.
- The growth is CPU contention. All sessions run as threads of one server process on 8 host threads, so a shared
  interpreter lock is a likely contributor; that is not verified. It is not a protocol divergence or an isolation
  defect: every result is identical.

**Resources, as measured in the scope** (server, Playwright drivers and harness; Chromium is outside it, §9.4).

| run | scope memory.peak | server process peak | server RSS after release (baseline 52 MiB) | min host available | max PSI some10 |
|---|---|---|---|---|---|
| 3 sessions | 885 MiB | 229 MiB | 196 MiB | 7.9 GiB | 0 |
| 4 sessions, run 1 | 1176 MiB | 271 MiB | 235 MiB | 7.6 GiB | 0.47 |
| 4 sessions, run 2 | 1172 MiB | 269 MiB | 238 MiB | 7.6 GiB | 0 |

- The harness, with its in-process page server generating the gallery for four sessions, held 411 MiB of the run 2
  peak (547 MiB at most).
- The server process's residual RSS after release grows with the peak concurrency: about +60, +97, +144 and +185 MiB
  for 1, 2, 3 and 4 sessions. It did not grow across four sequential sessions (§9.1).
- The 100 MiB margin proposed in §9.1 and §9.2 is therefore **not met** at 3 and 4 sessions. The cause (allocator
  retention per session thread is one candidate) is not established. Whether repeated four-session bursts in one
  server process grow it further is not tested; each run started a new server.
- The page-time and Chromium-memory lines are recorded per page in `server.log` of each run.

### 9.4 Finding: each session's Chromium leaves the bounded scope (2026-12-14; mechanism confirmed in §9.6)

**Observed [host].**
- At every Chromium launch, the user's systemd manager started a transient unit `app-org.chromium.Chromium-<pid>.scope`
  whose pid is the browser pid logged by the server. Chromium's processes moved into that unit, outside the 2 GiB
  `systemd-run` scope.
- With 33 processes in the server's tree, the scope's `cgroup.procs` listed 11.
- This applies to every D8.5 run and to the regression suite. It very likely applies to every earlier host run that
  started Chromium inside such a scope, because the mechanism is the browser's own.
- The likely mechanism is a request from Chromium to the user's systemd over the session D-Bus. It is not yet
  confirmed in Chromium's source.

**Effect on the evidence.**
- The isolation, equivalence, refusal and release results are unaffected: they do not depend on the cgroup. Every
  process was observed through `/proc`, and every such unit had ended after each run. The only one still active belongs
  to a browser started outside these tests.
- The 2 GiB `MemoryMax` approved for these runs did **not** bound Chromium. The host stayed safe on its own margins:
  at least 7.6 GiB available, PSI at most 0.47.
- The cgroup figures in §9.1 to §9.3 exclude most of Chromium. cgroup v2 leaves memory charged to the cgroup where it
  was allocated, so what the browser allocated before it moved stayed charged to the test scope. The journal's
  accounting for each Chromium unit gives a peak of 91 to 132 MiB per session after the move (charged pages only;
  shared binary pages are charged elsewhere). §9.7 has the corrected figures.
- Summing the peaks gives an upper bound for four sessions plus harness of 1172 + 454 MiB, about 1.6 GiB. That is
  below the 2 GiB ceiling but close to the 1.75 GiB abort, and about 0.4 to 0.55 GiB of it is the harness.
- The estimate in §9.2 rested on figures that excluded Chromium.

**Relevance beyond the tests.** A deployment that bounds the server with a systemd unit or scope may not bound its
Chromium when a user session bus is reachable. This is recorded for the deployment guidance (`docs/RUNNING.md`). No
production change is made here.

**Proposed handling (not done, needs approval).**
- In the harness, fail closed: at every sample, every process in the server's tree must be in the scope's cgroup;
  otherwise abort and stop by pid.
- Contain Chromium in the test runs without any system configuration change, for example by starting the server with
  no session-bus address in its environment. Any Chromium switch would first be confirmed in Chromium's source.
- Then repeat the four-session resource measurement once, with containment verified. Optionally run repeated bursts
  in one server process to bound the residual.

### 9.5 Proposed D8.5 verdict (2026-12-14; superseded by §9.9)

- **Met.**
  - Concurrent-session isolation at 2, 3 and 4 sessions: exact semantic equivalence, independent ids, budgets,
    accounting and lifecycle, and correct operation after another session ends.
  - The fifth session is refused at the limit of 4 with no Chromium.
  - Every process ends after each run.
  - Image-quality decisions and encoded sizes do not depend on concurrency.
  - The gallery, including rejected candidates, completes within the server's limits alone and beside three other
    sessions, with 41 s of deadline headroom.
  - Negative controls are non-vacuous.
- **Not met.**
  - Bounded execution: Chromium left the scope (§9.4). The approved ceiling therefore did not bound the whole
    workload, and the cgroup peaks are not the whole footprint.
  - The proposed 100 MiB residual margin for the server process: +144 to +186 MiB at 3 and 4 sessions, with no
    accumulation shown or excluded across repeated bursts.
- **Proposal.** Accept the isolation evidence. Keep D8.5 open until the containment correction in the harness and one
  contained re-measurement of four sessions, which also records the residual margin from that measurement. Long
  sessions stay D8.7's.

### 9.6 Containment: mechanism, environment adjustment, verification (2026-12-14; accepted)

**Mechanism [host, observed].**
- Requester:
  - A read-only D-Bus monitor on the user bus caught one `StartTransientUnit` call to `org.freedesktop.systemd1` per
    Chromium launch. Each call asks for unit `app-org.chromium.Chromium-<pid>.scope` with `PIDs = [<pid>]` and
    `Delegate = true`, where `<pid>` is the browser's main process.
  - While Chromium ran, the only processes of the tree connected to the session bus were that main process (two
    connections). The browser main process therefore requests its own move, and the processes it starts afterwards
    are created in the new unit. The Playwright driver (node) and the server never connect to the bus.
- Code:
  - The binary (Playwright's `chrome-headless-shell`, build 1255) contains `StartTransientUnit`,
    `org.freedesktop.systemd1.Manager`, the name pattern `app-$1-$2.scope` and the source path
    `components/dbus/xdg/systemd.cc`, next to the XDG desktop-portal registration strings.
  - Its purpose (identifying the application to desktop portals) is inferred from that placement; the source was not
    read.
- Launch environment (same launch code as the server, `browsing.chromium.Browser`, one launch per variant):
  - With `DBUS_SESSION_BUS_ADDRESS` present, all 7 Chromium processes ended up in the new unit.
  - Without it in the launching process's environment, Chromium opened no bus connection and requested no unit.
    Every process stayed in the scope; the page worked and cleanup was complete. Chromium did not fall back to the
    default bus socket in this setup.
- Nothing in systemd, the desktop, system services or other browsers was changed. A Chromium started outside these
  tests was never touched.

**Implications of removing the variable (server process environment, tests only).**
- Security:
  - The Chromium sandbox is unchanged. `server/check_sandbox.py` with and without the variable gives the same
    result: renderers under seccomp-BPF with no_new_privs, the same AppArmor profile, "sandbox enabled". The server's
    start-up sandbox check passes in every contained run.
  - The browser process also loses access to the user's session services (systemd user manager, portals), which
    reduces what it can reach.
- Function: browsing output is identical (below). Headless Chromium's other session-bus uses (desktop portals,
  notifications, accessibility, media controls) are not used by the server; that list is inferred, not exhaustive.
- No production code changed. The adjustment is in the harness only (`--session-bus remove`, the default).

**Harness containment check (`server/tests/containment.py`, `d85run.py`).**
- Tracking:
  - Every descendant of the harness (server, drivers, Chromium, clients) is tracked by (pid, start time).
  - A process is owned only if its parent is owned, alive in the same scan and started no later.
  - A tracked process stays tracked after it is reparented or moves.
- Checking:
  - Each process's cgroup is read when it is first seen and then every 0.1 s until it ends.
  - The first owned process seen outside the scope stops the run: no further client starts, and clients are
    stopped.
- Cleanup: after the stop, owned processes still alive anywhere are ended, each identity re-checked just before it is
  signalled. Unrelated processes are never signalled.
- Limits:
  - This is detection by sampling, not prevention. A process that lives less than one scan, or that leaves and returns
    between scans, is not seen.
  - The scan interval stretched under load (largest gap 0.3 s alone, 0.5 to 0.9 s with two sessions, 2.95 s with
    four, when the harness's own threads generated the gallery).
  - Containment is therefore corroborated two other ways:
    - the systemd user journal: no `app-org.chromium` unit started during any contained run;
    - the memory samples: at each of them the scope's `cgroup.procs` held the whole server tree plus the harness. In
      the uncontained four-session run it was up to 23 processes short.

**Negative controls.**
- Unit tests:
  - fake process tables: detection, pid reuse, reparenting, cleanup limited to owned processes, a reused pid spared at
    signalling time;
  - a real child that moves itself into another transient user scope (`systemd-run --user --scope`) is detected and
    ended by identity, while a plain child is not flagged.
- Real Chromium with the variable kept (`--session-bus keep`, one session):
  - the checker stopped the run 0.67 s after start, on the server's start-up sandbox-check Chromium: 7 processes, all
    outside when first seen;
  - no client started, nothing was left.
  - The first attempt exposed a harness defect: a client was still started after an abort raised before the clients.
    It was corrected (`c9298f1`) and the control repeated.

**Staged verification (contained, `--session-bus remove`).**
- One session (A): 0 violations over 23 owned processes, and 0 of 1540 fields differ from the isolated references.
  The start-up sandbox check passed, cleanup was complete, and no unit was started.
- Two sessions (A+B, with the refusal probe at `--max-sessions 2`), run as a diagnostic (§9.8):
  - 0 violations;
  - A 0 of 1540, B 0 of 482 against the references;
  - the refusal was genuine, with no Chromium started for the refused client.
  - Two more diagnostic runs of the same pair: 0 violations, 0 problems.

### 9.7 Contained four-session run and corrected resource figures (2026-12-14; accepted)

**Contained four-session run (A, B, C, D, `--probe-refusal --max-sessions 4`; authoritative, no diagnostics).**
- Containment: 0 violations over 62 owned processes (51 Chromium), no unit started, `cgroup.procs` complete at every
  sample.
- Equivalence: A 0 of 1540, B 0 of 482, C 0 of 1540, D 0 of 482 fields differ, against the isolated references and
  against the uncontained four-session run. The environment change does not alter behaviour.
- All 4 sessions were busy at once for 10.2 s. A completed 5 documents and C 7 after B and D had ended.
- The fifth client was refused while sessions 1 to 4 were live (none ended, all clients running); 33 processes before
  and after.
- Every stream had 0 problems. Every Chromium process ended, and nothing was left. No safeguard fired: PSI some10 at
  most 0.18, host available memory at least 7.5 GiB.
- Timing, first (heavy) document:

  | | isolated | contained, 4 sessions |
  |---|---|---|
  | A | 2.9 s | 7.3 s |
  | B | 1.4 s | 6.8 s |
  | C | 13.8 s | 19.1 s |
  | D | 1.5 s | 7.0 s |

  Other documents took 0.6 to 1.8 s. The longest document left 40.9 s of the 60 s page deadline.

**Corrected memory figures.** Four kinds of figure are kept apart:
- (a) what the uncontained runs charged to the test cgroup: the server, the drivers, the harness, and Chromium's
  allocations made before it moved;
- (b) what the Chromium units recorded as their peaks after the move;
- (c) an estimate (a + b) from peaks that did not occur at the same moment, so it is not an aggregate;
- (d) the verified aggregate peak: one cgroup `memory.peak` with every owned process inside it.

| sessions | (a) uncontained, test cgroup | (b) Chromium units, sum of per-unit peaks | (c) estimate a + b | (d) contained, verified aggregate |
|---|---|---|---|---|
| 1 | 408 to 470 MiB | 129 to 130 MiB | 0.53 to 0.59 GiB | 453 MiB |
| 2 | 601 to 647 MiB | 222 MiB | 0.80 to 0.85 GiB | 745 to 793 MiB (diagnostic runs) |
| 3 | 885 MiB | 352 MiB | 1.21 GiB | not run contained |
| 4 | 1172 to 1176 MiB | 450 to 454 MiB | 1.58 to 1.59 GiB | **1401 MiB** |

- The estimate (c) overstates the verified peak by 0.1 to 0.2 GiB, as non-simultaneous peaks would.
- The verified four-session peak includes the harness: its own RSS was 301 MiB at the moment of the peak, and up to
  544 MiB at other moments.
- The server process peaked at 290 MiB.
- The 2 GiB scope with the 1.75 GiB abort holds the contained four-session workload with about 390 MiB to the abort.

**Earlier measurements with the same limitation.**
- In every host run that started Chromium inside a 2 GiB scope, the scope did not bound Chromium and its cgroup
  figures were partial. This covers D8.5 §9.1 to §9.3 and the server test suite run in D8.5. It very probably also
  covers earlier stages that used the same Chromium build, because the mechanism belongs to the browser; that is not
  verified for older builds.
- Per-process RSS figures (from `/proc` or a process's own peak) are not affected. The same goes for functional
  results, and for runs that start no Chromium: the client and library suites, codec and corpus measurements, and the
  D6.2 resizing worker measurement.
- Marked in `docs/BENCHMARKS.md`.

### 9.8 Server residual memory (2026-12-14)

The criterion proposed in §9.2 (server RSS within 100 MiB of baseline after release) is **not met**: +202 MiB after the
contained four-session run (255 against 53 MiB). It is not redefined here.

**Diagnostic runs (two sessions, contained, `--diag`).** These are separate from the authoritative figures. The server
logs RSS, glibc heap totals (`mallinfo2`), the number of malloc arenas, Python's allocated blocks, live session objects
(a weak set) and running sessions every 2 s. Once the server has been idle for 4 s, it logs one diagnostic
`gc.collect()` between two readings.

| server process | RSS | glibc heap in use | free but retained | arenas | session objects alive |
|---|---|---|---|---|---|
| start | 53 MiB | 9 MiB | 1 MiB | 3 | 0 |
| sessions ended, before the collection (stable for 16 s) | 149 MiB | 25 MiB | 73 MiB | 22 | 2 |
| after the diagnostic collection (13,701 objects freed) | 113 MiB | 10 MiB | 52 MiB | 22 | 0 |

**Findings.**
- Session objects and buffers left reachable: **not observed.**
  - After ending, the two session objects survive only as cyclic garbage: they are freed by a collection and nothing
    else holds them.
  - Until Python's automatic full collection runs, they keep their buffers (here about 36 MiB of RSS).
  - The live heap after collection is within 1 MiB of the start.
- Allocator retention: **consistent.**
  - After collection, 52 MiB stays free inside glibc's heap.
  - glibc gives each thread its own arena: 22 arenas, against 3 at start. Retention therefore grows with how many
    session threads ran at once, which matches the growth of the residual with concurrency (§9.3).
  - Large native buffers (Pillow and numpy image data) were returned: 0 bytes mmapped after release. Their smaller
    freed allocations are part of the retained heap and cannot be attributed by library.
- Persistent caches: production code has one module-level cache, `convert._utf16` (at most 256 text strings). The
  resizing caches belong to each session and go with it.
- Remaining about 7 MiB: Python object blocks (+43,000 blocks) and modules first imported during a session (inferred).
- Other leaks: none observed. Threads are back to 2, and every Chromium and driver process ended. File descriptors
  were not measured.
- Four sessions were not run with diagnostics, so the decomposition of the +202 MiB at four sessions is inferred from
  two.
- No forced collection, allocator setting or production change was made outside the diagnostic runs.

**Bounded retention or cumulative growth.** One server instance has not yet served repeated four-session bursts.
Proposed minimum design (not run):
- One contained server, the same 2 GiB scope and safeguards.
- Three bursts of A, B, C and D at once, with 15 s idle between bursts.
- Server RSS recorded at each idle point, without diagnostics, and each burst compared semantically with the
  references.
- Reading: if the residual after bursts 2 and 3 stays within 20 MiB of the residual after burst 1, retention is
  bounded; steady growth would indicate accumulation.
- A fourth, diagnostic, burst may follow to split the final figure.
- About 3 minutes, test code only (a `--bursts` option).

### 9.9 Deployment implications and proposed D8.5 verdict (2026-12-14; containment accepted, residual continued in §9.10)

**Deployment.**
- When a user session bus is reachable through `DBUS_SESSION_BUS_ADDRESS`, Playwright's Chromium (build 1255) moves
  itself into its own systemd unit. A memory limit on the server's unit, scope or cgroup then bounds the server and
  the Playwright driver, but not Chromium.
- Starting the server without that variable kept Chromium in the server's cgroup on this host, with the sandbox and
  the output unchanged. That is a **verified test-environment configuration**, on one host and one Chromium build. It
  is **not a supported deployment configuration**: other environments may provide the bus differently, and a system
  service may behave otherwise.
- No claim is made that a systemd `MemoryMax` limits the whole application. `docs/RUNNING.md` §5.8 states this and how
  to check where Chromium runs.

**Proposed verdict.**
- **Met.**
  - Functional isolation (accepted).
  - Containment in the test environment: mechanism identified, environment adjustment verified with negative
    controls, a contained four-session run with 0 violations and identical behaviour.
  - Verified aggregate peak at four sessions: 1401 MiB inside the 2 GiB ceiling.
- **Not met.** The 100 MiB residual margin (+202 MiB at four sessions).
  - The diagnostics show no reachable session state.
  - They are consistent with per-thread allocator retention and with collectable cyclic garbage.
  - Whether the residual stays bounded over repeated bursts is not shown.
- **Proposal.** Close D8.5 when the operator either:
  - accepts the residual as characterized, with the repeated-burst check moved to D8.7's long-session validation; or
  - authorizes the three-burst run above first.

  In both cases the deployment note stays, and a supported production containment configuration remains future
  work.

### 9.10 Repeated bursts in one server (2026-12-14; functional, containment and cleanup results accepted; residual continued in §9.11)

**Setup (authorized; authoritative, no diagnostics).**
- One server process, contained (`--session-bus remove`), in the 2 GiB scope with the 1.75 GiB abort and the other
  safeguards. The 60 s page deadline is unchanged.
- Three bursts of A, B, C and D at once (`d85run.py --bursts 3 --reference <isolated A, B, C, D run>`), with identical
  fixtures and scripts and no refusal probe.
- Before each burst the harness checks that every session's Chromium has ended and that no owned process other than
  the server is alive.
- Recorded:
  - the server's memory before each burst, right after release, and after 15 s idle (also at 30 and 60 s after the
    last burst), with `/proc/<pid>/smaps_rollup` read-only;
  - each burst's own aggregate peak, through a descriptor-local reset of the scope's `memory.peak`;
  - the server's peak.
- No forced collection, `malloc_trim`, allocator setting, restart or production change.

**Functional and containment results.**
- All three bursts match the isolated reference: A 0 of 1540, B 0 of 482, C 0 of 1540, D 0 of 482 fields.
- Every stream had 0 problems and every client exited with 0.
- Each burst's 4 sessions were new (ids 1 to 4, 5 to 8, 9 to 12). All four were busy at once for 9.3, 5.6 and 6.2 s.
- Containment: 0 violations over 176 owned processes and no Chromium unit started.
- Cleanup was complete before each burst and at the end.
- Longest document: 19.0 s in burst 1. Bursts 2 and 3 were faster (14.6 s at most) because the test page server had
  already generated the gallery, so that generation no longer competed for CPU.
- No safeguard fired and there were no `memory.events`. PSI was 0, and host available memory was at least 7.2 GiB.

**Memory.**

| | server RSS | private dirty (anonymous) | shared clean | change from the previous point |
|---|---|---|---|---|
| start (idle) | 53 MiB | 32 MiB | 14 MiB | |
| after burst 1 (release; 15 s later the same) | 244 MiB | 221 MiB | 19 MiB | +191 MiB |
| after burst 2 (release; 15 s later the same) | 429 MiB | 406 MiB | 19 MiB | +185 MiB |
| after burst 3 (release; 15, 30, 60 s later the same) | 409 MiB | 386 MiB | 19 MiB | -20 MiB |

| burst | server RSS before | server peak | burst aggregate peak (scope `memory.peak`) |
|---|---|---|---|
| 1 | 53 MiB | 285 MiB | 1474 MiB |
| 2 | 244 MiB | 452 MiB | 1539 MiB |
| 3 | 429 MiB | 505 MiB | **1731 MiB** |

- The test harness and its page server held 361 to 364 MiB throughout.
- The residual is private anonymous memory of the server process. Shared mappings and file pages hardly change.
- Idle time changes nothing within 60 s.

**Interpretation.**
- Not a bounded mark reached after one burst. The second burst added as much as the first (+185 MiB). §9.1 found the
  residual flat across sequential single sessions; that does not carry over to concurrent bursts.
- Not shown to be cumulative either. The third burst added nothing (-20 MiB) although the server's peak reached
  505 MiB, so memory left by earlier sessions was reused or freed during it.
- Consistent with, but not shown here:
  - session objects that survive as cyclic garbage until an automatic full collection, which can span bursts (§9.8:
    about 36 MiB for two sessions);
  - glibc retaining freed heap in its per-thread arenas.
  - Without a heap breakdown in this authoritative run, neither share is measured, and the 409 to 429 MiB is **not**
    classified as allocator retention.
- Three bursts cannot show the absence of a slow leak; long sessions stay in D8.7.

**Resource consequence.**
- Under repeated four-session turnover, the server's peak grows with its residual, and the third burst's aggregate
  peak came within 61 MiB of the 1.75 GiB abort.
- The 2 GiB ceiling holds the workload as measured, but without margin for further turnover in this test
  configuration. About 360 MiB of it is the test page server's own memory.
- The original 100 MiB residual margin is not met. Server RSS stays 356 to 376 MiB above its start after bursts 2
  and 3.

**Minimum further diagnostic (proposed, not run).** One diagnostic three-burst run, identical to the above except:
- The gallery is served from files generated once before the run (identical bytes, checked by hash) instead of being
  generated by the harness during burst 1. This removes about 300 MiB of harness memory from the scope and keeps the
  run clear of the abort. Server, fixtures and scripts are unchanged.
- The observer (`obs_browse.py`, `--diag`) logs:
  - every automatic garbage collection (generation, objects collected; through `gc.callbacks`, observation only);
  - at each recording point: live session objects (weak set), glibc heap in use, free but retained, arenas, and Python
    blocks.
- One diagnostic collection only after the final 60 s observation, so the bursts run as in the authoritative case.

This would split the residual at each point into live heap, sessions awaiting collection, and retained free heap, and
show whether a full collection ran during burst 3.

**Proposed residual-memory criterion (for the operator, not applied).**
- A fixed RSS margin does not fit a Python server whose allocator keeps freed memory, so the criterion would be
  replaced by:
  - (1) no reachable session state: after a diagnostic full collection at idle, no session object is alive and the
    glibc heap in use is within 20 MiB of its value at start;
  - (2) the rest of the residual is accounted for as retained free heap or collectable garbage;
  - (3) no new high over consecutive identical bursts after the second: the residual after burst k is no higher than
    the highest before it.
- (1) and (2) come from the mechanism found in §9.8, not from these numbers. (3) is shaped like the observed sequence,
  so it should be confirmed by the diagnostic run and by D8.7's long sessions before it counts as evidence.
- Server sizing for deployment would use measured peaks (here up to 505 MiB for the server process after three
  four-session bursts) rather than a residual margin.

**Recommendation.**
- Keep D8.5 open; run the one diagnostic three-burst run above.
- Close D8.5 if it shows no reachable session state and accounts for the residual, adopting the criterion above.
  Otherwise propose the specific cause-finding step it points to.
- Alternatively, the operator may close D8.5 with the residual documented as unresolved and carried into D8.7.

### 9.11 Diagnostic repeated-burst run (2026-12-14; accepted as diagnostic evidence, not authoritative)

**What differs from §9.10.** These differences change the measurement environment, so §9.10 stays the authoritative
resource measurement.
- The gallery was served from files generated once by a short-lived process before the server started, each checked
  against its SHA-256 (20 files, 7.9 MB). Photo 800x600 seed 11 reproduces its pinned hash. The image content keys in
  the server's records match the isolated reference.
- The observer ran in point mode (`D85_DIAG=points`):
  - tracemalloc from start-up (one frame; its own memory 6 to 21 MiB);
  - automatic collections observed through `gc.callbacks`, never triggered or tuned;
  - session-owned objects (session, worker, Chromium wrapper, planner, strategy, pages) counted through weak sets.
- Readings were taken at the harness's request at each point. The two full readings (tracemalloc snapshots) and the
  single `gc.collect()` came only after the final 60 s observation.
- Same server, configurations, scripts, 15 s idle between bursts, safeguards and containment as §9.10.

**Functional and resource results.**
- All three bursts match the isolated reference (A 0 of 1540, B 0 of 482, C 0 of 1540, D 0 of 482). Every stream had
  0 problems.
- 0 containment violations over 178 owned processes; no Chromium unit started; cleanup complete before each burst
  and at the end.
- Longest document: 16.4 s.
- Burst aggregate peaks: 1173, 1320 and 1446 MiB. The harness held 51 to 53 MiB, against about 360 MiB in §9.10
  where it generated the gallery itself.
- Server RSS after release: 270, 433 and 531 MiB (start 64), so +207, +162 and +98 MiB per burst. Idle time did not
  change it.
- This sequence differs from §9.10 (244, 429, 409) in the third burst.

**Automatic garbage collection.**
- Over the run (about 3.5 minutes, 12 sessions) the collector ran 131 collections of generation 1 and **no
  generation-2 (full) collection**. The only full collection was the diagnostic one at the end.
- Session objects survive their sessions: 4 alive after burst 1, 8 after burst 2, 10 of 12 after burst 3. The objects
  they own go with them (pages, planners, strategies, and some workers and Chromium wrappers whose threads and
  processes had already ended).
- Python threads are back to the main thread and the observer at every idle point. OS threads are back to their
  start-up count. Every Chromium process ended.

**Readings (MiB; mechanisms do not add up exactly, see below).**

| point | RSS | private anon | Python-tracked (tracemalloc) | glibc: from system | in use | free, retained | arenas | session objects alive |
|---|---|---|---|---|---|---|---|---|
| start (before burst 1) | 64 | 44 | 13 | 20 | 19 | 0 | 3 | 0 |
| after burst 1 (+15 s same) | 270 | 247 | 33 | 214 | 55 | 158 | 41 | 4 |
| after burst 2 (+15 s same) | 433 | 411 | 122 | 366 | 143 | 223 | 41 | 8 |
| after burst 3, 60 s idle | 531 | 509 | 79 | 461 | 100 | 361 | 41 | 10 |
| before the diagnostic collection | 575 | 553 | 43 | 505 | 65 | 440 | 41 | 10 |
| after the diagnostic collection (16,795 objects) | 575 | 552 | 15 | 505 | 32 | 473 | 41 | **0** |

- The two tracemalloc snapshots taken between "60 s idle" and "before" are diagnostic work. They raised RSS by 44 MiB
  and the retained free heap by 79 MiB.
- At 60 s idle, the largest Python-tracked holders were decoded Playwright protocol payloads (`json/decoder.py`
  22 MiB, `base64.py` 15 MiB) and image encoding (`swcore/imgenc.py` 10 MiB), all owned by ended sessions. They were
  released by the collection.
- numpy's tracemalloc domain held 0 bytes at both full readings.
- Pillow's block statistics show every image block freed (879 allocated, 879 freed, none cached).

**Determinations.**
- Terminated session objects remain alive until a full collection. Between bursts, 4 to 10 of them and their owned
  objects were still alive.
- Reachable session-owned state: **none found**.
  - After one full collection no session-owned object of any tracked kind is alive.
  - Python-tracked memory is 15 MiB against 13 at start (+2 MiB). That meets the provisional 20 MiB live-heap
    diagnostic criterion, which is not proof that no leak exists.
  - glibc's heap in use is 32 against 19 MiB. That includes tracemalloc's own +7 MiB.
- Tracked live memory released: the same metric throughout, tracemalloc's current total (Python-tracked
  allocations), over two intervals.
  - 79 to 43 MiB (-36 MiB) between the 60 s idle reading and the reading before the collection. That reading came
    after the first snapshot, whose allocations set off an automatic generation-1 collection of 17,939 objects (pages
    14 to 5, Chromium wrappers 8 to 6). This is the collector's normal behaviour, provoked by the diagnostic work.
  - 43 to 15 MiB (-28 MiB) across the second snapshot and the diagnostic full collection (16,795 objects).
  - In total, 79 to 15 MiB (-64 MiB).
  - glibc's heap in use, a different metric (it includes native allocations and tracemalloc's own memory), fell
    from 100 to 65 to 32 MiB over the same intervals.
  - Neither RSS nor private anonymous memory fell: the freed memory stays in glibc's arenas.
- Allocator-retained free memory: 473 MiB after the collection, 361 MiB at 60 s idle before the diagnostic work,
  across 41 arenas (3 at start).
  - Each burst's session threads get arenas of their own.
  - While ended sessions' objects wait for a full collection, a new burst allocates more from the system rather than
    reusing what those objects pin.
  - That is consistent with the residual growing by burst; it is an inference, not measured per arena.
- Unexplained residual: private anonymous memory outside glibc's heap statistics grew from 24 to 47 MiB (+23 MiB).
  Likely Python's own small-object arenas and other mappings; not broken down.
- No forced collection other than the final one, no `malloc_trim`, no threshold or allocator change, no production
  change.

**Interpretation.**
- The residual growth across bursts is explained in mechanism, not in exact accounting. Ended sessions are cyclic
  garbage that the collector did not fully collect during these runs (no full collection in 3.5 minutes). Their
  buffers, Playwright payloads and encoded images among them, stay live meanwhile. Memory freed by collections remains
  in glibc's per-thread arenas.
- Whether the retained free heap is bounded (the arena count and its reuse) is **not** shown by three bursts.
- The difference in the third burst between §9.10 and this run is consistent with a full collection happening in
  §9.10's third burst and not here (allocation patterns differ with instrumentation). That is not observed in §9.10,
  which had no collector logging.
- No ownership defect is demonstrated: nothing keeps an ended session reachable. What is demonstrated is a design
  property: a session's objects form reference cycles, so its buffers wait for the cyclic collector instead of being
  freed when the session ends. The cycles themselves were not identified. Breaking them at session end could be a
  minimal correction; it would need the cycles identified first and a separately reviewed production change. It is
  not proposed for D8.5.

**Proposed acceptance criteria (replacing the 100 MiB RSS margin, which measures allocator behaviour rather than
ownership).**
- 1. Release of session-owned resources: when a session ends, its Chromium processes, driver and threads end (process
  identity, thread counts), and every session-owned object is unreachable. Checked by one diagnostic full collection
  at idle: no session, worker, Chromium wrapper, planner, strategy or page alive. Met here.
- 2. No unjustified reachable session state: after that collection, Python-tracked memory within 20 MiB of its
  start-up value (provisional diagnostic criterion). Met here (+2 MiB). Not proof that no leak exists.
- 3. Characterized retention: memory above start-up after that collection is attributed by mechanism (glibc
  retained free heap, collector state), and the remainder is reported as unexplained. Here 473 MiB retained, +23 MiB
  unexplained, recorded as a limitation.
- 4. No materially unexplained cumulative growth under equivalent workloads: across repeated identical workloads, the
  live (post-collection) memory and the unexplained remainder must not grow materially. Retained free heap is reported
  with its trend. Here live memory is checked only at the end, and three bursts cannot show a trend, so this is open
  for D8.7's repeated-session and soak validation.
- 5. Resource peaks within operational limits: the verified aggregate peak at the maximum concurrency under repeated
  turnover stays below the ceiling in use. Here 1731 MiB (authoritative, §9.10) below the 1.75 GiB abort in the 2 GiB
  scope, with little margin, and about 360 MiB of it test harness. The server process alone reached 505 MiB
  (authoritative) and 607 MiB (diagnostic). Deployment sizing uses measured peaks, not a residual margin.
- The rule "no new residual maximum after burst 2" is not adopted.

**Proposed D8.5 closure.** Close D8.5 with:
- functional isolation, containment and cleanup accepted;
- the residual characterized (no reachable session state; growth from uncollected session cycles plus glibc arena
  retention; +23 MiB unexplained);
- these explicit limitations:
  - boundedness of the retained heap not shown;
  - full collections absent during these runs;
  - the cycles not identified;
  - the deployment caveat of `docs/RUNNING.md` §5.8;
  - the measurements are from one host and one Chromium build;
- the extended repeated-session and soak validation carried into D8.7 with criteria 1 to 5;
- optionally, as a separate future item, identifying the session reference cycles to judge a minimal correction.

### 9.12 D8.5 closure (2026-12-14; accepted, D-182)

**Accepted.** On the host:
- functional isolation of four concurrent sessions with different negotiated limits: exact semantic equivalence
  with isolated runs, deterministic image decisions and encoded sizes;
- admission control (the fifth session refused while four were live, with no Chromium started for it);
- independent session termination and complete Chromium process cleanup;
- Chromium containment in the test environment;
- aggregate resource use within the authorized 2 GiB ceiling;
- after one diagnostic full collection, no session-owned object alive;
- evidence of cyclic garbage and allocator-retained free memory.

§9.10 is the authoritative resource measurement under repeated turnover; §9.11 is diagnostic evidence.

**Kinds of measurement kept apart.**
- Verified aggregate cgroup peaks: contained runs, every owned process inside the scope (§9.6, §9.7, §9.10).
- Earlier partial cgroup figures: Chromium outside the scope (§9.1 to §9.3).
- Estimates summing independent peaks (§9.7 (c)): not aggregates.
- Per-process figures (`/proc` RSS, `smaps_rollup`, the server's own heap readings).
- Diagnostic figures (§9.11): changed by tracemalloc (its own 6 to 21 MiB), two snapshots (+44 MiB RSS and +79 MiB
  retained heap) and files serving the gallery (about 300 MiB less harness memory). They are not compared one for one
  with authoritative figures. Process, Python and allocator figures do not add up exactly.

**Residual memory: acceptance revised.**
- The original criterion (server RSS within 100 MiB of its start after release) was **not met** (+202 MiB after one
  contained four-session run, +356 to +376 MiB after the second and third of three bursts) and is **superseded**.
- Criteria 1 to 5 of §9.11 are accepted as the basis of D8.7's resource validation:

| criterion | status at D8.5 closure |
|---|---|
| 1. release of session-owned resources (processes, threads, objects unreachable after one diagnostic full collection) | met in the diagnostic run |
| 2. no unjustified reachable session state (Python-tracked memory within 20 MiB of start after that collection; **provisional diagnostic criterion**) | met (+2 MiB); not proof that no leak exists |
| 3. characterized retention (attributed by mechanism, remainder reported) | glibc retained free heap 473 MiB in 41 arenas; **23 MiB of private memory growth unexplained** |
| 4. no materially unexplained cumulative growth under equivalent workloads | **open** (three bursts; post-collection memory checked only at the end) |
| 5. resource peaks within operational limits | 1731 MiB authoritative peak below the 1.75 GiB abort in the 2 GiB scope, little margin, about 360 MiB of it test harness |

**Limitations recorded.**
- Long-term boundedness of the retained memory is not established.
- No automatic full collection was observed in the diagnostic run (about 3.5 minutes, 12 sessions).
- The session reference cycles are not identified.
- 23 MiB of private memory growth is unexplained.
- These results do not show that the server is free of memory leaks.
- The measurements come from one host, one Chromium build and one workload.
- Containment is verified for the test environment only (`docs/RUNNING.md` §5.8). It is detection by sampling, with
  scan gaps up to 2.95 s under load.
- The scope peaks include the test harness (51 to 364 MiB).

**Deferred to D8.7.** The workload, duration, safeguards and criteria are to be defined before execution.
- Extended repeated-session turnover in one persistent server, and long-session and soak tests.
- Observation of natural garbage-collection behaviour.
- Live allocations and the session-object lifecycle.
- Residual-memory progression.
- Containment and complete process cleanup.
- Resource peaks and operational headroom.

Success is not decided by RSS alone or by a single diagnostic collection.

**Bounded source-level review of session reference cycles.** This also goes to D8.7. It asks whether ending a session
could release its large buffers earlier (decoded Playwright payloads, encoded images, pages) through a minimal,
natural ownership or lifecycle correction.
- The cycles are not assumed to be defects.
- Any production correction needs concrete evidence and a separate review.
- No forced collection, `malloc_trim`, allocator or collector tuning, or periodic restart.

**Deployment.** The containment caveat stays (`docs/RUNNING.md` §5.8). Sizing uses the authoritative measured peaks,
with headroom, not the residual or a systemd limit on the server.

## 10. D8.6 conditional policy reassessment (2026-12-14; accepted and closed: keep, D-184, §10.8)

**Objectives and criteria (D7-CLOSURE §8.2 C3 and C6; §3 above: "a recorded keep/change proposal with measurements;
no default changes without approval").**
- **C3, D6.2 automatic resizing policy after the E5 renderer.** A recorded keep-or-change decision for
  `--image-resize auto` (today `balanced` for `RGB565`, `availability` for `PAL8`, `RGB555`, `RGB888`; D6.2 §4.1),
  on measured first paint, repaint and client memory.
  - Why it is open: the E5 software stretch (D-167) cut the repaint cost of an explicitly chosen `balanced` from 2.13x
    to 1.23x of `availability` at 16 bpp and from 1.44x to 1.02x at 24 bpp. D6.2 kept `availability` for these sessions
    because of the repaint cost.
- **C6, cache-aware availability prediction.** Only if placeholders occur that an isolated visit does not produce.
  - D7: none over 522 visits.
  - D8 §4.5: the frozen H workload, at the 16 MiB profile with A x 0.5 and PAL8, gives 12 extra placeholders in 863
    heavy-to-heavy transitions (all "reuse does not fit"; planner as of `bb2a021`). 16 MiB is now deferred (D-181).

**Existing implementation and evidence.**
- The D6.2 policy and its `auto` rule, which are production code and unchanged.
- D6.2 §9 to §11: server cost, the replay method (the policy's own output, deterministic), and P233 first paint, repaint
  and heap at 8 and 16 bpp before E5.
- D7 E5 measurements (D-167).
- The frozen C6 reproduction (scripts and expected output in local records).
- The D8.5 harness and generated gallery, for host-side policy output (decisions and sizes per mode) without
  repeating D8.5.

**Remaining gaps.**
- C3: post-E5 first paint, repaint and heap for `balanced` against `availability` in the sessions where `auto` is
  `availability`: `RGB888` at 24 bpp, and `PAL8` and the RGB555 fallback on a 16 bpp display with the small profile.
  Plus a check that `RGB565` stays right.
- C6: whether the extra placeholders occur at the supported profiles (32 MiB at 800x600, 64 MiB) with the current
  planner, and a re-run of the frozen reproduction on current code.

**Workloads.**
- C3: the D6.2 replay pages (image-heavy, mixed, and one page each of reduced and protected images), generated once on
  the host per mode and session format. Each served to the client as the replay does: same documents, only the mode
  differs.
- C6: the frozen H workload at its original profile and at the supported profiles; host model, no Chromium.

**Hardware.**
- C3 needs the P233 (the client's paint and memory are the measured quantity). Preferably at the release-default
  configuration, 64 MiB, which is the operator's choice, at 24 and 16 bpp, and 8 bpp only if the `PAL8` question needs
  it. The P3 is optional (its 32 bpp path uses GDI).
- C6 is host only.
- Each physical job needs operator approval; one job at a time; no display change by the agent.

**Host resources.**
- C6: one Python process, a few hundred MiB at most.
- C3 preparation: at most one browsing session at a time (about 0.6 GiB with Chromium), in the 2 GiB scope with
  Chromium contained. No concurrency campaign.

**Out of scope.** Adaptive quality profiles and automatic hardware calibration (post-release); a repeat of D8.5; any
default change without a measured keep/change record and operator approval.

### 10.1 C6 re-evaluation [host, model] (2026-12-14; accepted and closed: keep, D-183)

**Method.** Host only, no Chromium, no policy change. The frozen D8.1 H workload (§4.5) and its scripts, unmodified
(hashes equal to the frozen copies), on the current code: planner, encoder, the planner test's model and the design
profiles have not changed since the frozen baseline. A separate local harness drives the same workload through the same
calls and records, per document: the empty-client fit prediction that the resize stage uses (`imgresize.doc_demand`
against the negotiated limits; `Strategy.fit` acts only when it says "does not fit"); the planner's decisions in the
session state and in an isolated visit; cache occupancy, registrations, reuses and frees; and, for every placeholder an
isolated visit does not have, the state at `BEGIN_DOCUMENT` and an offline counterfactual on a copy of the planner. The
production planner is only observed.

**Reproduction.** All 18 runs of the D8.1 H stage reproduce exactly (every field of every run equal to the D8.1 output;
6 min 23 s, peak RSS 304 MiB). The C6 case (16 MiB design profile, A x 0.5 = 1,069,547, PAL8, seed CRC-32 of
`ram16/0.5/pal8`): 322 pressure-rule documents, 863 heavy-to-heavy transitions, 12 extra placeholders, all "reuse does
not fit", 0 isolated-visit placeholders, 0 restoration failures. The behaviour is deterministic and reproducible.

**Exact condition of the 12 placeholders.** In all 12 the image is a 960x650 photograph (`bigphoto`), registered earlier
as JPEG in its preferred form (about 44 KB), still registered, and not referred to by the previous document. Its
decoded cost (624,064 B, 58 % of A) counts in D from `BEGIN_DOCUMENT`, which lowers the room to A - 624,064 = 445,483 B.
Before `BEGIN_DOCUMENT` only images that no paintable document refers to may be freed; the previous document's images
(343,525 to 546,714 B) stay, so the reuse cannot fit and becomes `CACHE_FULL` (12 placeholders in 8 documents; 4 of the
8 documents lose two photographs). This follows the specified release rules (PROTOCOL.md §10.5, D-137 U1): it is a
planner outcome in a byte-limited cache, not an invariant failure. Offline counterfactual: planned as a new registration
after `BEGIN_DOCUMENT`, when the previous document's images may be freed, each of the 12 images fits.

**Attribution to the fit prediction.** None of the 12 is caused by the fit prediction acting: every synthetic photograph
of the workload fails the 0.80 fidelity floor at every ladder factor (SSIM_y 0.10 to 0.62), so the resize stage cannot
reduce any image in it, and the workload never runs it. Measured as a predictor, the empty-client prediction said
"fits" for each of the 8 documents (a false positive: it cannot see the previous document's images). A cache-aware
prediction could only have avoided them by reducing the photograph, which then registers under a new key at a lower
resolution; the counterfactual shows that the same image fits at full resolution as a new registration.

**Results by profile** (1,000 visits per session; supported profiles three seeds each, one of them the historical
navigation sequence, so every profile is paired on it; limits as logged in `HELLO` by the production client on the
P233; `max_images` 1,024):

| Profile (session format) | A / R / max_decoded (B) | Docs | Placeholders (extra) | Pressure docs | Registrations RAW/DEFLATE/JPEG | Frees | Peak U, U+D (% of A) | Fit prediction: correct / false positive / false negative |
|---|---|---:|---|---:|---|---:|---|---|
| 32 MiB, 800x600x8, lowest A logged (PAL8) | 6,236,160 / 1,039,360 / 5,846,400 | 3,000 | 0 (0) | 0 | 357/318/12 | 0 | 44.0, 54.0 | 3,000 / 0 / 0 |
| 32 MiB, 800x600x8, highest A logged (PAL8) | 7,206,912 / 1,201,152 / 6,756,480 | 3,000 | 0 (0) | 0 | 357/318/12 | 0 | 38.0, 46.7 | 3,000 / 0 / 0 |
| 32 MiB, 800x600x16 (RGB565; and the RGB555 fallback) | 8,062,976 / 1,343,829 / 7,559,040 | 3,000 each | 0 (0) | 0 | 330/246/111 | 0 | 14.9, 30.4 | 3,000 / 0 / 0 each |
| 32 MiB, 800x600x16, `REF` start (RGB565) | 8,468,480 / 1,411,413 / 7,939,200 | 3,000 | 0 (0) | 0 | 330/246/111 | 0 | 14.2, 28.9 | 3,000 / 0 / 0 |
| 32 MiB, 800x600x24 (RGB555, D-160) | 9,041,920 / 1,506,986 / 8,476,800 | 3,000 | 0 (0) | 0 | 330/246/111 | 0 | 13.3, 27.1 | 3,000 / 0 / 0 |
| 64 MiB, A at 0.30 P (the D8.1 reference; PAL8, RGB565, RGB555) | 19,974,144 / 3,329,024 / 16,777,216 | 3,000 each | 0 (0) | 0 | as above per format | 0 | PAL8 13.7, 16.9; RGB 6.0, 12.3 | 3,000 / 0 / 0 each |
| 64 MiB, lowest typical A logged (PAL8, RGB565, RGB555) | 13,431,040 / 2,238,506 / 12,591,600 | 3,000 each | 0 (0) | 0 | as above per format | 0 | PAL8 20.4, 25.1; RGB 9.0, 18.2 | 3,000 / 0 / 0 each |
| 16 MiB control x 1.0 (all formats) | 2,139,095 / 356,515 / 2,002,780 | 1,000 each | 0 (0) | 0 | (evictions occur) | 4,611-9,099 | up to 83.2, 100 | 1,000 / 0 / 0 each |
| 16 MiB control x 0.5, PAL8 (the C6 case) | 1,069,547 / 356,515 / 1,069,547 | 1,000 | 12 (12, "reuse does not fit") | 322 | 8,585/5,896/1,883 | 16,301 | 66.7, 100 | 992 / 8 / 0 |
| 16 MiB control x 0.5, RGB555 / RGB565 | as above | 1,000 each | 487 / 468 (0; all `TOO_LARGE`) | 0 | | | 66.7, 100 | 1,000 / 0 / 0 each |
| 16 MiB control x 0.25 (all formats) | 534,773 / 356,515 / 534,773 | 1,000 each | 736-773 (0) | 589-698 | | | 33.3, 70-78 | 1,000 / 0 / 0 each |

- 32 and 64 MiB (36 sessions, 36,000 documents): no placeholder of any kind, no pressure-rule document, no free. Each session
  registers each of the workload's 229 distinct images once (ids end at 230) and reuses it thereafter; the whole
  workload fits the cache with room to spare. The fit prediction is correct in every document. The largest image
  decodes to 624,064 B (PAL8) or 1,248,064 B (RGB555/RGB565), 10.0 % and 15.5 % of the lowest A logged for its format.
- Sensitivity (not physical configurations; the historical sequence): A x 0.5 of every supported profile, 0
  placeholders. A x 0.25 of the lowest 32 MiB 8 bpp A (1,559,040 B): 2 extra placeholders in 1,000 visits, by the same
  condition (`bigphoto` reused after `heavyC`); 0 for every other profile and format at x 0.25. For PAL8 the onset lies between 25 % and
  50 % of the lowest A logged at 32 MiB.
- Prediction classes. A false positive is a document predicted to fit that received a cache placeholder (`CACHE_FULL`
  for lack of room); a false negative is a document predicted not to fit that the session placed entirely. Documents
  predicted not to fit because an image has no eligible form (`TOO_LARGE`; RGB at 16 MiB x 0.5 and every format at
  x 0.25) are correct predictions: reducing such an image is the availability policy's purpose. Documents predicted to
  fit that the planner placed with pressure forms (320 in the C6 case) are codec-form choices, not placeholders. False
  negatives: 0 in every run. False positives: 8 documents in the C6 case and 2 at the x 0.25 onset, all "reuse does not
  fit".
- Expected policy decisions, unchanged and present in the isolated visits as well: `TOO_LARGE` ("no eligible form") for
  images above max_decoded, "does not fit (bytes)" and "does not fit (decoded)" at x 0.25, and the pressure rule.
- Image representations: PAL8 1 byte per decoded pixel, RGB555 and RGB565 2; at every supported profile every form of
  every image is eligible. Codec use follows the session format (PAL8 mostly RAW and DEFLATE; RGB with JPEG for the
  photographs). The model raised no invariant failure (U <= A - max(R, D), image count, release rules) in 59 sessions.
- Cost: the 59-session matrix took 15 min, peak RSS 177 MiB, in the 2 GiB scope; one process at a time.

**Verdict: keep** (proposed; accepted by the operator 2026-12-14, D-183). The cache-aware fit prediction (C6) is not needed for release: no placeholder of any kind
occurs at the supported profiles, the empty-client prediction is correct in all 36,000 documents there, and the extra
placeholders appear only below half of the smallest budget logged at 32 MiB. Where they do occur, a cache-aware
prediction is the wrong instrument: these photographs cannot be reduced, and when they can, it would trade resolution
for a room problem that a new full-resolution registration solves. The planner's reuse rule (`BEGIN_DOCUMENT` room
for a reused image) is the mechanism; changing it (for example, freeing a reuse that does not fit before
`BEGIN_DOCUMENT` and registering it again after) would touch the release rules and is not proposed: it has no measured
benefit at any supported profile. It is recorded as a post-release candidate for byte-limited profiles (16 MiB, D-181).
Limits: one synthetic workload (its photographs are not reducible, and its largest image is wider than the 800x600
client area, which makes it conservative for the planner); the D8.4 reference pages used at most 157 KB of U per
document at 32 MiB.

### 10.2 C3 experimental matrix (2026-12-14; approved for staged execution, D-183; criteria and procedure in §10.3)

**Recovered inputs.**
- D6.2 §4.1: `auto` is `balanced` for RGB565 only, because a stretched draw on the RGB555 fallback (§11.1) and of PAL8 on
  a 16 bpp display (§11.2) raised the cached repaint 1.6-2.3x, while first paint changed by -11 % to +1 %; 24 bpp kept
  availability by D-160.
- D-167 (E5): software strips for RGB555 and PAL8 sources on verified 5-6-5 and 24-bit BGR bands; explicitly selected
  `balanced` now repaints at 1.23x (16 bpp) and 1.02x (24 bpp) of `availability`, against 2.13x and 1.44x, measured on
  RGB555 sessions with the D6.2 page-12 streams in a 960x640 window. First paint was not claimed. Strips are not used on 15- and
  32-bit bands, for RGB565, or for PAL8 on a palette display.
- **Representation, not display depth.** The production client never negotiates RGB888 (D-160; no setting). A 24 bpp
  display gives an RGB555 session, and so do 15 and 32 bpp displays. The "RGB888 at 24 bpp" case of the brief is
  therefore the RGB555 session at 24 bpp. RGB555 on a 16 bpp display needs `[images] PixelFormat=rgb555` (the fallback
  when the 5-6-5 check fails); PAL8 on a high-colour display needs the 2 MiB budget profile (`-m 2`, or a machine of
  about 16 MiB).
- **Workloads, host-checked.** The D6.2 replay streams regenerate byte-identical with the current code (page 12: 27
  images incl. two large photographs; page 14: one 961x651 photograph; page 01: no-reduction control; RGB555, RGB565 and
  PAL8 with the `-m 2` limits). `availability` gives the same content as `off` for all three pages, and the output of
  both modes is the same under the 32 MiB, 64 MiB and design-table limits; only the document's address differs. No
  Chromium is involved. Per page and mode:

| Stream | Images reduced | Encoded (B) | Decoded total (B) |
|---|---:|---:|---:|
| RGB555 page 12, availability / balanced | 0 / 3 | 236,048 / 205,454 | 7,777,240 / 5,194,340 |
| RGB555 page 14, availability / balanced | 0 / 1 | 46,934 / 33,364 | 1,252,524 / 557,256 |
| RGB565 page 12, availability / balanced | 0 / 3 | 256,490 / 228,676 | 7,777,240 / 5,194,340 |
| RGB565 page 14 | 0 / 1 | 46,934 / 33,364 | 1,252,524 / 557,256 |
| PAL8 (`-m 2`) page 12 | 0 / 3 | 323,476 / 189,077 | 3,897,340 / 2,605,804 |
| PAL8 (`-m 2`) page 14 | 0 / 1 | 199,651 / 92,176 | 627,564 / 279,496 |
| page 01, every mode and format | 0 | identical streams | |

**Physical configuration.** P233 with the 64 MiB module restored, **1024x768**, 24 bpp first, then 16 bpp; 8 bpp not
needed (E5 does not change the palette display; D6.2 §10 stands). 1024x768 is the resolution of D6.2 §10-§11 and of
D-167, and the replay pages were prepared for its 1,008-pixel client area. At 800x600 the photographs would exceed the
client area and the pages would have to be prepared again, losing the comparison with every earlier figure; the
operator must be at the machine for the module change in any case, so the mode change adds no visit. The 32 MiB
campaign is not repeated. The P3 is not used.

**Matrix.** D6.2 §10 method: the production executable, one cell per job, first paint, 12 cached full repaints, 10
scrolls of 40 rows, heap after the first paint, decoded-pixel CRCs against the host decoder; window 1024x700. Added at
the end of each job, after the timed part: `imgstat` (U, L against A), `mem` (program heap, software stretch
workspace) and `stretch report` (software and GDI draws). Three repetitions per cell (two for page 01), seeded random
order within a display mode, identity (`SYSINFO`: 64 MiB, Windows 4.10.2222, display mode) before and after each mode,
`MEMDIAG` before and after.

| Block | Session (how obtained) | Cells | Jobs |
|---|---|---|---:|
| 24 bpp, A | RGB555 (`auto`, the production 24 bpp session) | pages 12, 14 x availability, balanced; page 01 | 14 |
| 24 bpp, B | PAL8 with `-m 2` (the small-profile session on a high-colour display) | pages 12, 14 x availability, balanced | 12 |
| 16 bpp, C | RGB565 (`auto`, control) | pages 12, 14 x availability, balanced | 12 |
| 16 bpp, D | RGB555 fallback (`PixelFormat=rgb555`) | pages 12, 14 x availability, balanced; page 01 | 14 |
| 16 bpp, E | PAL8 with `-m 2` | pages 12, 14 x availability, balanced | 12 |

64 jobs plus 8 identity and memory jobs. Metrics per cell: first paint (busy, wall), decode time, cached repaint, scroll,
heap after first paint, software stretch workspace, U and L against A, image registrations and evictions (none expected
at 64 MiB), the server-side encoded and decoded sizes and reductions (table above; quality decisions are the fidelity
floor's, recorded per reduced image), and path eligibility (soft draws, GDI fallbacks).

**Comparison.** Per page, the median of the repetitions; the balanced/availability ratio per metric, paired by
repetition order; the D6.2 §11 and D-167 values beside them (same pages, same window for D6.2; D-167's window was
960x640, so its ratios are compared in direction and size only).

**Acceptance criteria for a change proposal** (stated before measuring; all on both pages 12 and 14, for the session
format concerned):
1. every job `RESULT: ok`, CRCs equal, heap and GDI 0 at exit; the software path used for every stretched RGB555 or
   PAL8 draw (GDI fallbacks 0), the workspace present only in sessions that stretch;
2. cached repaint and scroll: balanced at most 1.10x availability;
3. first paint: balanced at least 10 % shorter on one page and no more than 5 % longer on the other;
4. heap after the first paint and decoded bytes not higher with balanced;
5. page 01: every metric within 5 % between the two streams (identical content);
6. RGB565 (control): balanced still meets 2-4; if it does not, that is reported as a finding against the current default.

If the criteria hold, a change is still bounded by what the server can tell: `RGB555` also arrives from 15 and 32 bpp
displays, where the band uses GDI and the D6.2 penalty is expected to remain (unmeasured on the P233; the P3 is not
used), and `PAL8` from 8 bpp displays (balanced a measured gain, D6.2 §10) as well as from the small profile on high
colour. A proposal would name the exact `auto` rule, the configurations measured, those it would also reach unmeasured,
and the expected gain and cost; it would not be implemented in D8.6. Repaint improvements alone do not justify it.

**Operator interventions.** (1) Replace the module with the original 64 MiB, set 1024x768 at 24 bpp, boot and confirm
the runner; (2) after the 24 bpp blocks, set 1024x768 at 16 bpp (5-6-5); (3) afterwards, any mode the operator prefers.
The agent changes no display setting.

**Duration and resources.** P233 jobs of this kind have taken about 45 s each end to end: about 30 min for the 24 bpp
blocks and 40 min for the 16 bpp blocks, plus identity checks and the mode change. Host: the replay and page servers
only (no Chromium), well under 200 MiB, in the 2 GiB scope, stopped by pid; client run directory on the P233's local
disk, no screenshots or dumps. One job at a time; stop at the first unexpected failure.

### 10.3 C3 criteria, interpretation and procedure (fixed 2026-12-14, before any measurement; D-183)

**Changes from §10.2 on approval.** Three repetitions for every cell, page 01 included, and page 01 run with both of its
streams (identical content) so that criterion 5 can be evaluated: blocks A and D have 18 jobs each, blocks B, C and E
12. Stage 1 (24 bpp, blocks A and B): 30 jobs. Stage 2 (16 bpp, blocks C, D and E; after review, possibly reduced): 42
jobs. Identity (`SYSINFO`) and `MEMDIAG` before and after each stage.

**Measurements per job** (the D6.2 §10 script, unchanged in its timed part; window 1024x700):
- first paint: `perf <cell>-first` busy ms (the D6.2 §10 figure), wall ms beside it; decode time and decodes from the
  per-image decode lines;
- cached repaint: the mean of the job's 12 full repaints; scroll: the mean of its 10 scrolls of 40 rows;
- heap after first paint: `program heap requested live` (the D6.2 figure); image-budget use: the library charge
  (encoded and RAW blocks, decoded copies) after first paint and `imgstat` (A, R, U, L, evictions) after the timed part;
- rendering path: `stretch report` after the first paint and after the timed part (software draws, pixels, strips,
  workspace state and bytes, GDI instead without workspace or by geometry), and the software stretch workspace in `mem`;
- validity: `RESULT: ok`, decoded-pixel CRCs equal to the host decoder, heap and GDI 0 at exit, identity (64 MiB,
  Windows 4.10.2222, display mode) and the session representation line in every job;
- per stream, from the host: images, reductions with factor and SSIM_y, encoded and decoded bytes, codec per image.

**Aggregation.** Each repetition is recorded. Per cell: median, minimum, maximum and relative range ((max - min) /
median). Per page and metric: ratio of the balanced median to the availability median. No repetition is excluded or
replaced except for a documented experimental reason (identity or representation mismatch, invalid CRC, a job that did
not complete, a timed block marked contaminated by the runner: re-decode during repaint or placeholders drawn); such a
case stops the campaign and is reported before anything is repeated. More repetitions only with operator approval, and
then for every cell of the comparison concerned.

**Criteria for a change proposal** (per session format; all on both pages 12 and 14):
1. validity as above in every job; for balanced cells of RGB555 and PAL8 on a 16 or 24 bpp display, software draws
   above zero and GDI instead 0 (without workspace and by geometry), with the workspace ready; for RGB565, no software
   draw and no workspace (the native GDI path, D-167);
2. cached repaint and scroll: ratio at most 1.10;
3. first paint, **meaningful improvement**: on at least one of the two pages, the ratio is at most 0.90 **and** every
   balanced repetition is below every availability repetition (with three against three, complete separation has a
   probability of 1 in 20 when there is no difference); on the other page the ratio is at most 1.05;
4. heap after first paint: ratio at most 1.00; decoded bytes (host, deterministic) not higher;
5. page 01 (identical content): every ratio between 0.95 and 1.05;
6. RGB565 control: balanced meets 2 to 4; if not, it is reported as a finding against the current default.

A criterion is decided on the stated quantities. Where a cell's relative range exceeds 15 %, the outcome is reported
with that variability beside it and is not reinterpreted. Decode time, wall time, scroll and image-budget figures are
reported for interpretation. A format that meets 1 to 5 is recorded as "balanced acceptable on this display and path";
it supports a proposal only for the sessions the server can identify as that case, which today excludes RGB555 (also 15
and 32 bpp displays through GDI) and PAL8 (also 8 bpp displays and the small profile), so such a result is recorded as
evidence for post-release policy work (D-183).

**Procedure.** pc1 only, named in every call; status (alive, idle, target pc1) before every job; one job at a time; the
replay and page servers on the host in a 2 GiB scope, stopped by pid; no Chromium; no memory pressure; stop at the first
failure. Stage 1 starts only after the operator confirms the 64 MiB module, the Windows boot, the runner and the display
at 1024x768, 24 bpp, and `SYSINFO` confirms the CPU (family 5 model 4), 65,020 KiB physical and the mode.

**Amendment after the Block A review (operator, 2026-12-14; before Block B; criteria unchanged).** The D6.2 runner marks
the scroll block of page 12 "re-decode during repaint" in every repetition, under both policies, as it did in every
D6.2 and D-167 page-12 run: one scroll paint decodes the images that enter the viewport for the first time (three on
page 12, image ids 2 to 4; about 150 ms of decode inside a paint of about 208 ms at 24 bpp, RGB555). §10.3 named that
mark as a stop condition. The runner records it without stopping, and Block A completed before the mark was reviewed;
nothing was excluded or repeated. A narrow exception now applies: the mark is recorded without stopping only when the
flagged block is the scroll block of page 12 (`pol12`, `hc12`), every image decoded in it is decoded there for the
first time in the session (no id decoded earlier, none twice), there is no eviction, and the session's decode count
equals its distinct decoded images. The campaign tool checks this in every job (all 18 Block A jobs satisfy it; a
re-decode of an earlier image, an eviction, or the same mark on another page stop it in negative controls). Every
other mark, repeated decode, accounting failure or rendering failure remains a stop condition. The page-12 scroll
figure therefore includes the same first decodes under both policies, as in the baselines.

### 10.4 C3 stage 1, Block A: RGB555 session at 24 bpp [hw] (2026-12-14; accepted as valid evidence, criterion 5 failed)

**Configuration.** P233 (pc1), 65,020 KB physical, Pentium family 5 revision 0x0403, Windows 4.10.2222 A, 1024x768 at
24 bpp (`SYSINFO`; the first identity check found 800x600 and stopped the stage until the operator set the mode).
Client `822b754d4ff68ea7`, `[images] PixelFormat` auto: every job logged "session pixel format RGB555 (display 24
bits, native 5-6-5 path not available)" and HELLO RGB555, A 19,974,144. 18 jobs (three per cell, seeded order), all
`RESULT: ok`, decoded CRCs equal to the host decoder, heap and GDI 0 at exit; 3 min 4 s in all.

| Cell | First paint busy, ms: reps (median) | Wall, ms (median) | Decode, ms | Cached repaint, ms | Scroll, ms | Heap after first paint, B |
|---|---|---|---|---|---|---|
| page 12 availability | 1125, 902, 986 (986) | 1376 | 235.5 | 251.7, 256.7, 253.1 (253.1) | 49.8 | 1,627,372 |
| page 12 balanced | 866, 816, 907 (866) | 1134 | 72.9 | 243.9, 245.7, 241.0 (243.9) | 49.7 | 657,038 |
| page 14 availability | 909, 917, 991 (917) | 1078 | 239.0 | 212.1, 212.1, 205.9 (212.1) | 30.9 | 1,422,782 |
| page 14 balanced | 795, 588, 601 (601) | 918 | 121.0 | 215.0, 218.0, 213.3 (215.0) | 30.9 | 725,204 |
| page 01 availability (control) | 426, 594, 585 (585) | 935 | 30.4 | 175.4, 174.3, 168.3 (174.3) | 31.8 | 247,295 |
| page 01 balanced (identical content) | 472, 519, 445 (472) | 772 | 32.7 | 169.8, 167.9, 173.1 (169.8) | 31.6 | 247,291 |

Relative ranges of first paint busy: 23 % (page 12 availability), 11 %, 9 %, 34 % (page 14 balanced), 29 % and 16 %
(page 01); of cached repaint, scroll and heap: 0-4 %. Ratios balanced/availability (medians): page 12 first paint busy
0.878, wall 0.824, decode 0.31, cached repaint 0.964, scroll 0.998, heap 0.404; page 14 0.655 (every balanced
repetition below every availability one), 0.852, 0.51, 1.014, 0.998, 0.510; page 01 0.807, 0.826, 1.075, 0.974,
0.993, 1.000.

- Image budget and cache (`imgstat` after the timed part): U 237,776 to 207,182 B (page 12), 46,998 to 33,428 B (page
  14); decoded copies L 1,872,864 to 921,864 B and 1,252,588 to 557,320 B; no eviction, no refusal, no memory failure.
- Streams (host): encoded 236,048 to 205,454 B and 46,934 to 33,364 B; decoded totals 7,777,240 to 5,194,340 B and
  1,252,524 to 557,256 B. Quality decisions (balanced, performance budgets): page 12 three images reduced, x2 (1000x634,
  SSIM_y 0.908), x3 (1000x872, 0.951), x1.5 (222x334, 0.934); page 14 one, x1.5 (961x651, 0.828, above the 0.80 floor).
- Rendering path (`stretch report`): balanced, software strips for every stretched draw (page 12: 2 at first paint, 26
  after the timed part; page 14: 1 and 22), GDI instead 0, workspace ready, 11,264 B; availability and page 01: no
  stretched draw, no workspace.

**Criteria (§10.3), RGB555 at 24 bpp.** 1 met; 2 met (repaint 0.964 and 1.014, scroll 0.998); 3 met as stated (page 14
0.655 with complete separation, page 12 0.878); 4 met; **5 not met**: the identical-content control differs by 19 %
in first paint busy, 17 % in wall time and 7.5 % in decode, so first-paint differences of that size are within the
measurement's variability. The format is **not** classified as "balanced acceptable". The page 14 first-paint gain is the
stronger signal; the decode, heap, encoded-size and cached-repaint results are stable (ranges 0-4 %) and stand. Repaint
at 24 bpp is now at parity (D6.2 era: 1.44x).

### 10.5 C3 stage 1, Block B and the consolidated 24 bpp result [hw] (2026-12-14; accepted: `auto` = availability kept for RGB555 and PAL8; failed criteria and limitations as recorded)

**Block B: PAL8 with `-m 2` at 24 bpp.** Same machine, mode and client; identity after the stage unchanged (1024x768,
24 bpp, 65,020 KB). Every job logged the 2 MiB profile (`-m`, drawing-buffer cap 65,536 B) and HELLO PAL8 with the
stand-in palette, A 19,974,144, `max_images` 256, `max_message` 16,384. 12 jobs, all `RESULT: ok`, CRCs equal, heap and
GDI 0 at exit; 2 min 14 s. The six page-12 scroll marks satisfy the exception (first decodes of images 2 to 4, no
eviction). The availability heaps equal D6.2 §11.2's exactly (1,004,767 and 874,506 B).

| Cell | First paint busy, ms: reps (median) | Wall, ms | Decode, ms | Cached repaint, ms: reps (median) | Scroll, ms | Heap after first paint, B |
|---|---|---|---|---|---|---|
| page 12 availability | 950, 1044, 996 (996) | 1336 | 210.2 | 207.6, 201.4, 203.7 (203.7) | 45.3 | 1,004,767 |
| page 12 balanced | 751, 763, 762 (762) | 1089 | 60.7 | 242.1, 240.6, 242.9 (242.1) | 45.4 | 406,128 |
| page 14 availability | 812, 893, 824 (824) | 1218 | 231.4 | 180.1, 186.2, 178.5 (180.1) | 33.0 | 874,506 |
| page 14 balanced | 739, 759, 759 (759) | 1024 | 112.2 | 196.8, 202.5, 197.4 (197.4) | 34.1 | 430,223 |

Ratios balanced/availability (medians): page 12 first paint busy 0.765 (complete separation), wall 0.815, decode 0.289,
**cached repaint 1.189**, scroll 1.001, heap 0.404; page 14 0.921 (complete separation), 0.841, 0.485, 1.096, 1.036,
0.492. Relative ranges: first paint 2-10 %, decode up to 25 % (one repetition each), repaint, scroll and heap 0-4 %.
- Image budget (`imgstat`): U 325,204 to 190,805 B and 199,715 to 92,240 B; L 937,360 to 461,860 B and 627,628 to
  279,560 B; no eviction or refusal. Streams: encoded 323,476 to 189,077 B and 199,651 to 92,176 B, all DEFLATE;
  decoded totals 3,897,340 to 2,605,804 B and 627,564 to 279,496 B. Quality decisions: the same four reductions as
  Block A (same crops; factors and SSIM_y as in §10.4).
- Rendering path: balanced, software strips only (page 12: 28 draws at first paint, 340 after the timed part; page 14:
  14 and 187; many draws because the 2 MiB profile caps the drawing buffer at 65,536 B, about 21 rows of a 24-bit band),
  GDI instead 0, workspace ready, 11,264 B. In both blocks the balanced heap includes this workspace (the difference
  between the program-heap figure and D6.2's decode-time figure is exactly 11,264 B).

**Criteria (§10.3), PAL8 on a 24 bpp display.** 1 met; **2 not met** (page 12 cached repaint 1.189; page 14 1.096,
scroll 1.001 and 1.036); 3 met (page 12 0.765 with complete separation, page 14 0.921); 4 met; 5 not part of this
block (no page 01 PAL8 cell in the approved matrix; the Block A control applies to the method). Not classified as
"balanced acceptable". E5 reduced the PAL8 high-colour penalty (D6.2 §11.2 at 16 bpp, GDI: 2.14x and 1.61x) but did
not remove it at 24 bpp: availability draws PAL8 1:1 through GDI cheaply, while balanced stretches in many small bands.

**Consolidated 24 bpp verdict.**

| Session (representation, how obtained) | Software path | Repaint ratio p12 / p14 | First paint busy ratio p12 / p14 | Heap ratio | Criteria | Classification |
|---|---|---|---|---|---|---|
| RGB555, `auto` (the 24 bpp default, D-160) | yes, 0 GDI fallbacks | 0.964 / 1.014 | 0.878 / 0.655 | 0.40 / 0.51 | 1-4 met, 5 failed | not "balanced acceptable" (timing inconclusive at the measured variability) |
| PAL8, `-m 2` (small profile on a high-colour display) | yes, 0 GDI fallbacks | 1.189 / 1.096 | 0.765 / 0.921 | 0.40 / 0.49 | 2 failed | not "balanced acceptable" |

Both results support keeping `auto` = availability for RGB555 and PAL8. For RGB555 at 24 bpp the recurring cost that
motivated D6.2's choice is gone (repaint at parity), and memory and decode fall by half or more; that is
configuration-specific evidence for post-release policy work, not a basis for a default change, because an RGB555
session may also come from 15 or 32 bpp displays drawn through GDI, and the first-paint gain is not established beyond
the variability shown by the identical-content control.

**Measurement limitations.** Three repetitions per cell; first-paint busy and wall times vary by up to 20-30 % between
repetitions and by 17-19 % between identical streams (Block A control), so first-paint differences below about 20 % are
not resolved; repaint, scroll, heap and decode are stable to 0-4 %. One P233, one display driver (SiS), Windows 98
Lite, 64 MiB, 1024x768 with a 1024x700 window (D-167's ratios used 960x640). Two image pages and one control page; the
page-12 scroll figure includes first decodes under both policies. The PAL8 cells use the 2 MiB profile's drawing-buffer
cap, which is part of that configuration. Not a 486, Windows 95, 15 or 32 bpp result.

**16 bpp (stage 2) proposal.**
- Block C (RGB565 control, 12 jobs): necessary. It checks that `auto` = balanced for RGB565 is still justified on the
  current client (criterion 6).
- Block D (RGB555 fallback, 12 jobs for pages 12 and 14): necessary. The 16 bpp software path (5-6-5 band with the
  odd-column workaround) differs from the 24 bpp one, and D-167's 1.23x at 16 bpp sits above the 1.10 limit, so the
  result cannot be inferred from 24 bpp. Page 01 (6 jobs) is the second identical-content control; it is not needed
  for a verdict that may be decided by criterion 2, but it shows whether the first-paint variability repeats at 16 bpp.
- Block E (PAL8 `-m 2`, 12 jobs): necessary. 16 bpp is where D6.2 measured the PAL8 penalty that set `auto` to
  availability (§11.2), so it is the direct post-E5 test of the original reason.
- **Minimum sufficient matrix: 36 jobs** (C 12, D 12 without page 01, E 12). **Recommended: the approved 42** (with
  page 01 in D): stage 1 jobs took about 10 s each, so the difference is about one minute of machine time.
- One operator intervention: 1024x768 at 16 bpp (5-6-5). Identity and `MEMDIAG` before and after.

**Stage 2 approval (operator, 2026-12-14).** The recommended 42-job 16 bpp matrix is approved: Block C (RGB565 control,
12 jobs), Block D (RGB555 fallback with page 01, 18 jobs), Block E (PAL8 `-m 2`, 12 jobs), at 1024x768, 16 bpp
(5-6-5), set by the operator; criteria, exception and procedure as in §10.3 and its amendment.

### 10.6 C3 stage 2: 16 bpp [hw] (2026-12-14; accepted, D-184)

**Configuration.** The operator set 1024x768 at 16 bpp; `SYSINFO` before and after: 1024x768, 16 bits, 65,020 KB,
family 5 revision 0x0403, Windows 4.10.2222 A. Every Block C and D job verified the native 5-6-5 path (with the
odd-column workaround, as in D8.3), and logged its session: RGB565 `auto` (C), RGB555 with `PixelFormat=rgb555` (D),
PAL8 with the stand-in palette under `-m 2` (E). 42 jobs, all `RESULT: ok`, CRCs equal, heap and GDI 0 at exit; 6 min 24
s in all. The 18 page-12 scroll marks all satisfy the exception (first decodes of images 2 to 4, no eviction); no other
stop condition. The availability heaps equal D6.2's (1,647,814; 1,627,372; 1,422,782; 1,004,767; 874,506 B).

| Cell | First paint busy, ms: reps (median) | Wall, ms | Decode, ms | Cached repaint, ms: reps (median) | Scroll, ms | Heap, B |
|---|---|---|---|---|---|---|
| C RGB565 p12 availability | 970, 852, 1009 (970) | 1233 | 230.1 | 136.8, 144.7, 137.2 (137.2) | 36.2 | 1,647,814 |
| C RGB565 p12 balanced | 615, 749, 635 (635) | 1062 | 72.6 | 134.2, 131.0, 131.0 (131.0) | 36.6 | 669,016 |
| C RGB565 p14 availability | 810, 708, 767 (767) | 975 | 238.5 | 126.2, 129.2, 126.4 (126.4) | 17.8 | 1,422,782 |
| C RGB565 p14 balanced | 475, 554, 578 (554) | 827 | 119.1 | 119.8, 125.5, 125.6 (125.5) | 17.9 | 713,940 |
| D RGB555 p12 availability | 722, 861, 864 (861) | 1091 | 235.5 | 142.3, 142.9, 144.4 (142.9) | 36.7 | 1,627,372 |
| D RGB555 p12 balanced | 712, 624, 626 (626) | 967 | 73.0 | 171.6, 173.0, 179.2 (173.0) | 36.3 | 657,038 |
| D RGB555 p14 availability | 743, 617, 715 (715) | 841 | 237.4 | 127.2, 128.8, 129.5 (128.8) | 17.9 | 1,422,782 |
| D RGB555 p14 balanced | 444, 561, 635 (561) | 908 | 118.4 | 149.7, 146.6, 150.0 (149.7) | 17.9 | 725,204 |
| D RGB555 p01 availability (control) | 301, 410, 409 (409) | 801 | 30.2 | 113.4, 117.1, 109.9 (113.4) | 18.3 | 247,295 |
| D RGB555 p01 balanced (identical) | 415, 514, 407 (415) | 821 | 31.0 | 118.1, 112.4, 114.8 (114.8) | 18.2 | 247,291 |
| E PAL8 p12 availability | 692, 747, 773 (747) | 1135 | 209.3 | 136.9, 139.8, 136.3 (136.9) | 31.6 | 1,004,767 |
| E PAL8 p12 balanced | 595, 569, 592 (592) | 981 | 61.3 | 168.7, 172.9, 168.6 (168.7) | 31.5 | 406,128 |
| E PAL8 p14 availability | 726, 800, 719 (726) | 1016 | 232.4 | 125.9, 119.2, 125.5 (125.5) | 18.8 | 874,506 |
| E PAL8 p14 balanced | 556, 569, 552 (556) | 924 | 113.5 | 143.0, 139.6, 142.8 (142.8) | 19.2 | 430,223 |

Ratios balanced/availability (medians; "sep." = every balanced first-paint repetition below every availability one):

| Session | Page | First paint busy | Wall | Decode | Cached repaint | Scroll | Heap |
|---|---|---|---|---|---|---|---|
| RGB565 | 12 / 14 | 0.655 sep. / 0.722 sep. | 0.861 / 0.848 | 0.315 / 0.499 | 0.955 / 0.992 | 1.012 / 1.002 | 0.406 / 0.502 |
| RGB555 fallback | 12 / 14 | 0.727 sep. / 0.785 | 0.886 / 1.080 | 0.310 / 0.499 | **1.211 / 1.162** | 0.990 / 1.001 | 0.404 / 0.510 |
| RGB555 page 01 (identical) | 01 | 1.015 | 1.025 | 1.026 | 1.012 | 0.992 | 1.000 |
| PAL8 `-m 2` | 12 / 14 | 0.793 sep. / 0.766 sep. | 0.864 / 0.909 | 0.293 / 0.489 | **1.232 / 1.138** | 0.998 / 1.025 | 0.404 / 0.492 |

Relative ranges: first paint busy 3-34 % (page 01 26-27 %), wall up to 32 %; repaint, scroll (one 16 %), heap and decode
mostly 0-6 % (decode up to 40 % from one repetition per cell).
- Image budget and streams as at 24 bpp for the same representation: RGB565 encoded 256,490 to 228,676 B (page 12) and
  46,934 to 33,364 B (page 14), U 258,218 to 230,404 and 46,998 to 33,428 B; RGB555 and PAL8 as in §10.4 and §10.5. No
  eviction, refusal or memory failure in any job. Quality decisions as in §10.4 (same four reductions).
- Rendering path: RGB565, no software draw and no workspace in any cell (native GDI path); RGB555 balanced, software
  strips only (26 and 34 draws), PAL8 balanced, software strips only (219 and 139), GDI instead 0, workspace 11,264 B.

**Criteria (§10.3).**
- **RGB565 (control, criterion 6):** 2 met (repaint 0.955 and 0.992), 3 met (0.655 and 0.722, both separated), 4 met.
  `balanced` stays justified for RGB565, as D6.2 §11.1 found.
- **RGB555 fallback at 16 bpp:** 1 met; **2 not met** (repaint 1.211 and 1.162); 3 met (0.727 separated, 0.785); 4 met;
  5 met (page 01 within 0.95-1.05 on every metric). Not "balanced acceptable". E5 roughly halved the penalty (D6.2
  §11.1, GDI: 2.30x and 1.97x) but did not remove it on the 5-6-5 band.
- **PAL8 `-m 2` at 16 bpp:** 1 met; **2 not met** (1.232 and 1.138); 3 met (both separated); 4 met; 5 not part of the
  block. Not "balanced acceptable". The penalty fell from 2.14x and 1.61x (D6.2 §11.2) to 1.23x and 1.14x.

**First-paint variability at 16 bpp.** Within cells it is as large as at 24 bpp (ranges up to 34 %; the page 01 control's
availability repetitions 301 to 410 ms). The control's medians agree this time (1.015), where at 24 bpp they did not
(0.807): the same variability, with a different draw of three repetitions. First-paint differences below about 20 % are
therefore not resolved by this method at either depth; the larger separated gains (RGB565 p12 and p14, PAL8 at both
depths, RGB555 p12) exceed it.

### 10.7 Consolidated C3 result and proposed D8.6 closure (2026-12-14; accepted, §10.8, D-184)

| Negotiated representation (where it arises) | Measured on the P233 | Repaint ratio | Criteria | Recommended `auto` |
|---|---|---|---|---|
| RGB565 (verified native 5-6-5, 16 bpp) | 16 bpp | 0.96 / 0.99 | control met (2-4) | **balanced** (unchanged) |
| RGB555 (24 bpp default; 16 bpp fallback; 15 and 32 bpp) | 24 bpp: strips on a 24-bit band; 16 bpp fallback: strips on a 5-6-5 band | 24: 0.96 / 1.01; 16: 1.21 / 1.16 | 24: 5 failed; 16: 2 failed; 15/32 bpp (GDI) not measured | **availability** (unchanged) |
| PAL8 (8 bpp displays; small profile on any display) | small profile at 24 and 16 bpp | 24: 1.19 / 1.10; 16: 1.23 / 1.14 | 2 failed at both | **availability** (unchanged) |
| RGB888 | not offered by the production client (D-160) | - | not measurable | availability (unchanged; no evidence) |

- **E5 changed the trade materially but not decisively.** The recurring repaint penalty of balanced fell from 1.4-2.3x
  (D6.2) to 1.1-1.2x for the RGB555 fallback and PAL8 on high colour, and to parity for RGB555 on a 24-bit band.
- **Memory and decode benefits are large and consistent** in every representation: heap after first paint -49 to -60 %,
  decode -49 to -71 %, decoded image bytes -33 to -55 %, encoded -10 to -54 %, U and L lower; first paint shorter where
  measurable beyond the noise.
- **Configuration-specific evidence for post-release policy work:** balanced meets the repaint criterion for an RGB555
  session only when the client draws it into a 24-bit BGR band with the software stretch. The server cannot tell that
  session from the RGB555 fallback, which fails the criterion, or from 15 and 32 bpp displays drawn through GDI.
  Telling them apart would need renderer or display information in the session, which is out of scope (D-183).

**Proposed D8.6 closure verdict: keep.** No change to `--image-resize auto` (balanced for RGB565, availability for
PAL8, RGB555 and RGB888); no change to the cache policy or the fit prediction (C6, D-183). No production code changed in
D8.6.

**Limitations.** One P233 (Pentium MMX 233, 64 MiB, Windows 98 Lite, one SiS driver), 1024x768 with a 1024x700 window,
three repetitions per cell, two image pages and one control page from one capture; first paint resolved only above
about 20 %; the page-12 scroll figure includes first decodes under both policies; PAL8 measured only under the 2 MiB
profile on high-colour displays (8 bpp unchanged since D6.2 §10, where balanced was a gain); 15 and 32 bpp, a 486,
Windows 95 and 16 MiB machines not measured.

### 10.8 D8.6 closure (2026-12-14; accepted, D-184)

**Accepted: keep.** The production policies are unchanged:

| Policy | Value at closure | Evidence |
|---|---|---|
| `auto` for RGB565 | balanced | C3 control met at 16 bpp (§10.6), as in D6.2 §11.1 |
| `auto` for RGB555 | availability | criterion 5 failed at 24 bpp (§10.4); criterion 2 failed for the 16 bpp fallback (§10.6); 15 and 32 bpp not measured |
| `auto` for PAL8 | availability | criterion 2 failed under the small profile at 24 and 16 bpp (§10.5, §10.6) |
| `auto` for RGB888 | availability | not offered by the production client (D-160); no evidence |
| cache policy, planner | unchanged | C6 (§10.1, D-183) |
| fit prediction of the resize stage | unchanged | C6 (§10.1, D-183) |

No production code, default or protocol changed in D8.6.

**Evidence kept as recorded (§10.3 to §10.7).**
- Every repetition of the 72 jobs (30 at 24 bpp, 42 at 16 bpp), with no exclusion.
- The failed criteria, including the identical-content control: failed at 24 bpp (first paint 0.807, wall 0.826, decode
  1.075), met at 16 bpp (1.015).
- First-paint variability: differences below about 20 % are not resolved by this method at either depth.
- The page-12 first-decode exception (§10.3), within which every page-12 scroll mark fell.
- Negotiated representation and display format kept apart, and the rendering path verified per job (software strips
  on 5-6-5 and 24-bit bands; GDI for RGB565).
- The reductions under balanced in every representation: heap after first paint -49 to -60 %, decode -49 to -71 %,
  decoded image bytes -33 to -55 %, encoded -10 to -54 %.
- The limitations of §10.7.

**Reading.** The software stretch (D-167) materially improved the balanced trade-off, but not enough to change `auto`
in general: each representation whose rule would change still fails the repaint criterion in a rendering condition the
server cannot tell apart from one where it passes.

**Post-release.** The configuration-specific findings go to the existing post-release adaptive-quality work
(`docs/ROADMAP.md` checkpoint F, D-170) as evidence for investigating renderer-aware policy selection. Not authorized:
renderer-capability negotiation, protocol extensions, adaptive quality profiles, automatic hardware calibration, new
resizing or cache policies. C3 is not repeated or expanded.

## 11. D8.7 validation plan (approved 2026-12-14, D-185, §11.7; D closed, D-186, §11.8; C prepared, §11.9; C1 incomplete, §11.10; C2 incomplete, §11.11; C closed with limitations, D-188; B run, §11.12; B accepted with limitations, D-189, §11.13; A prepared, §11.14; G10 not accepted, §11.15, D-190; remediation C1 to C4, §11.16, D-191; R1 corrected, D9 design approved, §11.17, D-192; R1 accepted on host evidence, 0.5 draft revised, §11.18, D-193)

**Obligations recovered.**
- **G10** (D-172, §3, §6): the operator's acceptance after free exploratory browsing with the physical client, the
  production client and server at release defaults. Findings are classified as in §6, and every release-blocking defect
  gets a targeted regression validation. Automated evidence does not count toward G10, and the agent never declares it passed.
- **Manual display checks from D8.3** (D-176, §6.2), none of them passed yet: the 16-colour `TC16`, the start-up warning box, the
  "Unsupported display" indicator and its clearing, usability at 640x480, visual quality at indexed and direct colour,
  and window handling.
- **Client long session** (§4.4, §4.5; `docs/d/D7-CLOSURE.md` M1). A soak longer than G1's 104 documents (about 4 minutes),
  without repeating the workload matrix. It monitors swap growth, process commit, heap, GDI objects and recovery.
- **Server resources** (D-182, §9.12). Criteria 1 to 5 are re-evaluated under extended turnover in one server process.
  Criterion 4 (no materially unexplained cumulative growth) is open. 23 MiB of private growth is unexplained.
- **Session reference cycles** (§9.11, §9.12). A bounded source-level review. Any correction is reviewed separately.

**A finding that changes how §9.11 is read.** The server runs on CPython 3.14.4. Its collector thresholds are
(2000, 10, 0), and that third value of 0 matches 3.14's incremental collector. In that collector the old generation
is scanned in increments during the young collections, and an automatic generation-2 event does not occur. The first
step of D confirms this model against the official 3.14 documentation. If it holds, "no generation-2 collection" in
§9.11 is expected behaviour, not evidence that the collector was starved. The question becomes how long ended sessions
wait for the increments to reach them. C2 measures that. The records of §9.11 stay as written.

**Order: D, C, B, A.**
- D comes first. It is host-only and cheap, and it decides whether a correction should be proposed before the soak.
  That way C does not need to run twice.
- C is host-only and needs no operator.
- B is automated on the P233 in its current mode.
- A runs last, on the final candidate (D-172).
- A release-blocking defect found in A is corrected, then regression-tested. A sub-stage is re-run only if the
  correction touches what it measured.

### 11.1 D: session ownership review [code; host diagnostic optional]

- **Scope.** The session's lifetime in `server/swcore/session.py`, `server/browsing/worker.py`,
  `server/browsing/chromium.py` and the session handling in `server/browse.py`.
- **Ownership questions.** Which objects refer back to the session or worker. Candidates are:
  - bound methods registered as Playwright event handlers or thread targets;
  - closures;
  - stored exceptions and their tracebacks (frames);
  - planner and strategy back-references;
  - the per-session caches holding decoded payloads and encoded images.
- **Optional diagnostic.** One host single-session run, contained in the 2 GiB scope. After the session ends, a
  referrer walk (`gc.get_referrers`) from the ended session object, with no collection, confirms the cycles found by
  reading. Test code only.
- **Output.** For each cycle:
  - the exact chain, its ownership relations and the resources it retains;
  - whether it is ordinary cyclic garbage or an ownership defect (something that keeps state reachable or delays a
    large buffer avoidably);
  - where justified, a minimal natural correction (for example releasing a handler or a stored exception at session
    end), its expected benefit and its regression risks.
- **Not done.** No production change without separate approval. No general Python memory investigation. No forced
  collection, `malloc_trim`, allocator or collector tuning, or restarts.

### 11.2 C: server repeated-session soak [host]

**Workload.** The D8.5 burst, unchanged:
- configurations A to D with different negotiated limits, four concurrent sessions per burst, identical fixtures and
  scripts, 15 s idle between bursts, no refusal probe;
- the gallery served from files generated once and checked by hash (§9.11), which keeps the harness near 51 MiB
  instead of about 360 MiB;
- every burst compared with the isolated reference;
- one persistent server process, contained in its scope (`--session-bus remove`), at release defaults.

**C1, authoritative.** 30 bursts (120 sessions, about 35 minutes), then an idle observation with readings at 15 s,
60 s and 300 s. No observer.
- Recorded at each point: `smaps_rollup` (RSS, private anonymous, shared).
- Recorded per burst: aggregate peak (descriptor-local `memory.peak` reset), server peak, equivalence with the reference,
  containment, cleanup.

**C2, diagnostic.** The same 30 bursts with a light observer:
- automatic collections through `gc.callbacks` (generation, collected, duration), observation only;
- session-owned object counts (weak sets);
- `sys.getallocatedblocks()`;
- glibc `mallinfo2` (in use, free retained, arenas);
- `smaps_rollup`;
- no tracemalloc;
- one diagnostic full collection, only after the final idle reading, with readings before and after (the criterion-1
  method of §9.11).

C2 needs a small test-only change: a "light" observer level in `server/tests/obs_browse.py` with its own test. A
tracemalloc run follows only if C2 leaves growth unexplained, and only with separate approval.

C1 and C2 are never compared one for one. Every resource conclusion rests on C1.

**Expected consumption.**
- Burst aggregate peaks of 1.17 to 1.45 GiB with gallery files (§9.11). The server reached 531 MiB RSS after three
  bursts.
- If retention is bounded, peaks should stay near 1.5 GiB.
- If growth continues as it did in bursts 1 and 2 (160 to 200 MiB per burst), the stage stop fires within a few
  bursts. That outcome is itself the finding.

**Limits and abort conditions.** Most are already in `d85run.py`:
- a 2 GiB scope with `MemorySwapMax=0`, no ceiling increase;
- abort at 1.75 GiB in the scope, plus a stage stop at 1600 MiB (`--stop-cgroup-mib 1600`);
- host available memory below 4 GiB, or PSI some10 above 20 %;
- more than 40 owned processes per session;
- any owned process outside the scope;
- cleanup incomplete before a burst;
- any burst divergent from the reference, a stream problem or a client failure.
Before the start, at least 8 GiB must be available on the host. Loopback only, ports 8094 to 8097. Chromium is
sandboxed. Processes are stopped by pid.

**Criteria proposed (D-182 criteria 1 to 5 made concrete; margins for the operator to approve).**
1. **Release.** After every burst, every session's Chromium tree and threads have ended (C1, C2). After the final
   diagnostic collection, no session-owned object is alive (C2).
2. **No reachable session state.** After that collection, glibc heap in use is within 20 MiB of its start-up reading
   (C2). This stays a provisional diagnostic criterion.
3. **Characterized retention.** Post-collection memory above start-up is attributed by mechanism (glibc retained free
   heap and arenas, Python allocator), and the remainder is reported (C2).
4. **No materially unexplained cumulative growth.** A plateau test at the idle points: the maximum over bursts 21 to 30
   does not exceed the maximum over bursts 11 to 20 by more than:
   - 64 MiB of private anonymous memory (C1);
   - 16 MiB of glibc heap in use (C2);
   - zero live session objects, that is, never more than the bursts 11 to 20 maximum (C2).
   The retained free heap and the arena count are reported with their trend. Growth beyond the margins is a failure,
   not a pass with notes.
5. **Peaks.** Every burst's aggregate peak stays below the 1.75 GiB abort, with headroom against 2 GiB reported. The
   server process peak is recorded for deployment sizing (C1).

C2 also reports natural collector behaviour: the number and kind of collections, and how long ended sessions take to
be collected. Success is not decided by RSS alone or by one diagnostic collection.

### 11.3 B: client long-session soak [hw, P233, current mode]

**Configuration.**
- Client side: the P233 with 64 MiB at 1024x768 and 16 bpp, unchanged. The production executable `822b754d4ff68ea7`
  runs a test script with bounded logging (`-l`).
- Server side: the browsing server on the host at release defaults, with one session at a time. It is contained in the
  2 GiB scope and listens on the LAN only for this trusted-LAN test, as in D8.1 P2.

**Workload (about 60 minutes, about 50 cycles, about 400 documents, twice M1's 200).**
- Each cycle opens local fixture pages from the test page server (text, mixed images, the gallery).
- It includes Back twice, Forward once, one reload, scrolling through each page and one `paint`.
- `mem`, `gdi` and `imgstat` run at a fixed script point.
- Every fifth cycle visits the five D-007 reference sites once. That bounds external requests, and live content is not
  used for timing.
- Every fifth cycle also runs `disconnect` and a reconnect, giving about 10 new server sessions in all.
- `MEMDIAG` runs before and after.
- On the host, the server's memory is sampled over the run. That is supplementary single-session evidence for C, not
  part of its criteria.

**Criteria proposed.**
- `RESULT ok`. Heap and GDI 0 at exit.
- Process commit at the cycle point varies by at most 64 KiB after cycle 1 (G1).
- Live heap at the cycle point returns to its baseline within ±16 KiB (M1).
- GDI object count at the cycle point is constant.
- Median document time on fixture pages: the last third is at most 1.15x the first third (G1).
- The client's encoded total equals the server's on every document (G3).
- Every reconnect opens a new session without a spurious close (D8.2).
- No placeholder on fixture pages that an isolated visit does not show.
- Cumulative swap growth is recorded (D8.1 saw 968 KiB). It is flagged above 4 MiB.

**Limits.** This exceeds the default job limits of `docs/d/D-READINESS.md` §1.1, so it needs a separate authorization:
- one job, timeout 75 minutes;
- compact per-cycle output, under 32 KiB in total;
- a bounded log file;
- payload under 2 MiB;
- no screenshots.

**Abort conditions.** The first `FAIL` line, a `wait` timeout, a client exit, the runner timeout, any server-side scope
abort (as in C), or the operator stopping it. Nothing is retried automatically.

**Reused, not repeated.** G1 (8 bpp), the 50 reconnects of D8.2, the 32 MiB sessions of D8.4, and C3 at 16 and 24 bpp.

### 11.4 A: human visual and functional acceptance (G10) [operator, P233]

Every block uses the production client started by hand and the server at release defaults, contained, on the LAN for
the session. Logging is bounded. The operator's observations are the evidence.

On-screen pixels are evidenced only by what the operator sees. Where automated compares run at 8 or 16 bpp, they are
shadow compares, and they are reported separately. Screen read-back exists only at 24 bpp.

**A1, release default mode.**
- Free exploratory browsing on sites the operator chooses (no prescribed list), for as long as the operator judges
  representative. At least one hour of normal use is suggested.
- Observed:
  - text layout and readability;
  - image quality and position;
  - scrolling and repaint;
  - navigation, Back and Forward;
  - links, forms and the supported controls (address bar);
  - responsiveness;
  - visual anomalies;
  - expected placeholders and unsupported features.
- Also observed: window resizing, maximizing and restoring, and direct-colour visual quality.
- The server's memory is sampled for the length of the session.

**A2, 640x480 at 16 bpp, then at 8 bpp.** Usability of the navigation controls, the address bar, the menus (mouse and
Alt keys), the Connection dialog, the viewport, and scrolling with the bars and the keyboard. Indexed-colour quality
is compared with direct colour on the same pages.

**A3, 16 colours, last.**
- `TC16` through the runner (automated).
- The production client started by hand: the warning box and the indicator.
- The return to a supported mode, by reboot: the indicator clears.

**Evidence per block.** The mode from an `info` line, the client revision and executable hash, bounded logs, and the
operator's observations classified as in §6. URLs are recorded only where useful and not personal. No credentials. No
screenshots unless the operator approves them.

### 11.5 Operator interventions (manual; distinct from automated runner jobs)

| # | Before | Manual action by the operator | Automated around it |
|---|---|---|---|
| 1 | B | confirm the P233 at 64 MiB, 1024x768x16, runner up (no presence needed during B) | identity check, the B job |
| 2 | A1 | switch the shared monitor to the P233; start the production client by hand; browse; record observations | identity check and `info` line |
| 3 | A2 | set 640x480 at 16 bpp, then at 8 bpp (reboot only if the driver needs one); observe | identity and `info` per mode |
| 4 | A3 | reboot into the 16-colour mode; start the production client by hand; observe | `TC16` through the runner |
| 5 | end | reboot into the release default mode; confirm the indicator clears | final identity check |

In total: one monitor switch, three display-mode changes and two or three reboots. D and C need nothing from the
operator. No P3 validation is requested: no open criterion needs it.

**Decisions needed before execution.**
- The sub-stage order.
- For C: the light observer level (test code), the single end-of-run diagnostic collection in C2 only, and the
  criterion-4 margins.
- For B: the long job, the LAN listener for the test, and the limited reference-site visits.
- For A: which mode is the release default (1024x768 at 16 bpp, the current mode, needs no change; 24 bpp would add one
  change), the operator's schedule, and whether screenshots are allowed.
- For D: any correction found is approved separately, and the operator decides whether C runs on the corrected code.

### 11.6 Before release

**To be resolved in D8.7.** G10, the manual display checks of §6.2, the client long session, server criterion 4 (with
criteria 1, 2, 3 and 5 re-checked under the soak), and the session-cycle review.

**D8.8.** G9, the final checks of `docs/d/D7-CLOSURE.md` §10, run on the candidate accepted in D8.7: build and
instruction checks, library tests and sanitizers, vectors and the differential, `reuse lint`, a licence scan of changed
files, and the release packages.
- `reuse lint` did not run for the D8.7 commits from `6f25c2b` on: the tool is not installed on the development host,
  and installing it is left to D8.8 (D-188). D8.8 runs it over the whole candidate.

**Documented limitations, not blockers** (D-177, D-181, D-182, D-184, D-188):
- Configurations not physically validated: 16 MiB, Windows 95 and ME, a 486, non-MMX CPUs, 15 bpp and other drivers.
- Not shown: severe pressure states.
- The containment caveat for deployments (`docs/RUNNING.md` §5.8).
- The coverage of the C3 measurements.
- Server memory under session turnover (§11.10, §11.11):
  - C1 and C2 are incomplete stability campaigns, not passes.
  - The growth is collectible cyclic garbage and allocator-retained memory.
  - An idle server keeps its high-water mark, observed on CPython 3.14.4 and Playwright 1.65.3 only.
  - Long-term boundedness is not shown.

### 11.7 Operator approval of the plan (2026-12-14, D-185)

**Approved.** The order D, C, B, A, with these conditions.
- **D.** One bounded diagnostic host run, test-only, without triggering a collection. No production correction
  without separate approval.
- **Interpreter.** The exact version, build and collector are verified, and §9.11 is reread for that runtime.
  - No interpreter, dependency or system change without separate approval.
  - An interpreter change between runs is treated explicitly as an experimental variable.
- **C, after D is reviewed and any correction resolved.**
  - C1, authoritative: one persistent server; 30 bursts of four sessions (120 sessions); the D8.5 workload; the
    hash-checked gallery; natural collector behaviour; final idle readings at 15, 60 and 300 s; no instrumentation
    that materially changes the measurement.
  - C2, diagnostic: the light observer (test code). It covers automatic collections, live and ended session-object
    counts, session-owned resources, allocator memory in use and retained, private anonymous memory, and session and
    Chromium cleanup. No heavyweight tracing. One diagnostic full collection only after the final idle reading, with
    readings before and after.
  - C1 and C2 are kept apart.
- **C acceptance.** The maximum over bursts 21 to 30 is compared with the maximum over bursts 11 to 20.
  - C1 private memory: at most +64 MiB.
  - C2 glibc heap in use: at most +16 MiB.
  - C2 ended-session backlog: no growth. Counts are taken at equivalent post-burst points, and temporary collectible
    objects are distinguished from accumulating state.
  - After the final diagnostic collection, zero ended-session objects.
  - D-182 criteria 1 to 5 stay, with the provisional live-heap margin and the unexplained residual.
  - A pass shows bounded behaviour within the measured workload and duration, not the absence of leaks.
- **C safeguards.**
  - The 2 GiB scope without swap.
  - A **preventive stop** at 1600 MiB: no further burst is launched once it is reached.
  - An **emergency abort** at 1.75 GiB: the harness ends the clients at once.
  - At least 8 GiB available on the host before the start and 4 GiB during the run.
  - The PSI, process-count, containment and deadline safeguards stay.
  - An incomplete campaign caused by resource growth is a finding, not a pass. No automatic retry or limit increase.
- **B, after C is reviewed and the physical configuration confirmed.** One extended job on the P233 (pc1).
  - 64 MiB, 1024x768 at 16 bpp, about 60 minutes, a 75-minute timeout, about 400 documents and about 10 reconnections.
  - The payload and output limits of §11.3.
  - A contained server, exposed on the trusted LAN only and stopped after the job.
  - Latency is compared by equivalent workload and phase: reference-site navigation, local replay and reconnection
    timings are never pooled.
  - Unexpected growth or slowing is investigated before it is classified as a product defect.
  - No screenshots, no automatic retry, no P3 job.
- **A.** The preferred acceptance environment is the P233, 64 MiB, 1024x768 at 16 bpp, with normal production client
  and server settings.
  - This changes no product default and imposes no display mode.
  - G10 stays mandatory, and the operator alone decides acceptability.
  - The deferred manual checks of §6.2 are included.
  - Interventions are grouped so the shared monitor is not switched back and forth.
  - No DOS interaction.
- **Production restrictions.** No forced collection, collector or allocator tuning, `malloc_trim`, periodic restart,
  speculative ownership correction, protocol or policy change, adaptive quality, W9xRunner work, Ryzen use, system
  configuration change, or publication.

### 11.8 D results: session ownership review (2026-12-14; accepted and closed with no correction, D-186)

**Runtime, verified on the host.**
- The server runs on CPython 3.14.4: the Ubuntu package `3.14.4-1ubuntu0.2`, built with GCC 15.2, with the GIL, not a
  debug build. The package changelog since 3.14.4 lists security patches only, none to the collector.
- Thresholds: `gc.get_threshold()` = (2000, 10, 0).
- Playwright 1.65.3, greenlet 3.5.6.

**Collector model (official sources).**
- The 3.14 documentation and the 3.14.5 release announcement (10 May 2026) say that 3.14.0 to 3.14.4 shipped the
  incremental collector. 3.14.5 reverted to the 3.13 generational collector after reports of significant memory
  pressure in production.
- The `gc` documentation gives the 3.14.5 change notes: threshold2 restored, generation 1 reintroduced, and
  `gc.collect(1)` collecting the middle generation again.
- The 3.14.4 source (`Python/gc.c`, `InternalDocs/garbage_collector.md`):
  - every automatic collection is one **increment** (`_PyGC_Collect(tstate, 1, ...)`), reported to `gc.callbacks` as
    generation 1 and counted in `gc.get_stats()[1]`. Increments that return early (marking phase, no work due) call
    the callbacks without adding to the counter;
  - a **full collection (generation 2) never happens automatically**: only `gc.collect()` and interpreter shutdown run
    one;
  - each increment takes the whole young generation plus a slice of the old one of about 1 % of the heap, at most
    twice the young count, and the objects reachable from them not yet scanned in this pass;
  - survivors move to the old generation's "visited" space. An object that becomes garbage after surviving an
    increment is freed only when a later pass reaches it;
  - collections are triggered by allocation (net 2000 new tracked objects). An idle server allocates almost nothing
    and therefore does not advance the pass;
  - threshold1 (10) sets the old-generation slice; the third threshold is ignored.

**Diagnostic run (single session, test-only).**
- Setup: configuration A, isolated, gallery files, the 2 GiB scope, `d85run.py --diag-cycles`.
- The new test module `server/tests/cyclewalk.py` repeats the collector's reachability test in Python:
  - reference counts minus internal references give the roots;
  - everything reachable from a root is live, and the rest is cyclic garbage;
  - strongly connected components of the garbage are its cycles, and those that no other garbage refers to are
    retention roots.
- Automatic collection was suspended only during the walk (0.9 s). Collector counters were identical before and after
  it, nothing called `gc.collect()`, and the walk was checked first on synthetic cycles.
- Results:
  - session: 8 documents, 0 stream problems (not compared with a reference: not the run's purpose), 0 containment
    violations, cleanup complete;
  - collections: 8 counted increments (34 generation-1 callback events) during the 15 s session, none between its
    end and the walk (about 4 s later);
  - process: 74,653 tracked objects, of which 14,077 are cyclic garbage;
  - **every watched session-owned object is garbage, and none is reachable from a root.** The watched objects are the
    session, worker, Chromium wrapper, network guard and its server, planner, strategy, the three Playwright
    objects, the candidate store and 5 pages. No reachable session state was found (consistent with D-182 criterion 1);
  - the garbage's own Python-level size (shallow sizes and the untracked buffers it refers to) is 26.2 MiB:
    - 13.5 MiB of base64 screenshot strings, ten of 2.6 to 2.8 MiB, in CDP result dictionaries;
    - 10.4 MiB of PNG data, five buffers of 1.9 to 2.1 MiB, held by the local `png` of `bitmaps.grab` frames;
    - the rest is containers and frames.
  - native buffers that Python does not see (Pillow cores, glibc retention) are not in that figure. Server RSS was
    121 MiB against a 54 MiB baseline.

**Cycles identified.**

| | Cycle | Owner | Created | What it keeps alive |
|---|---|---|---|---|
| P1 | `capture_library_stack_trace` frame -> its locals `stack`, `parsed_frames` and `raw` -> list -> `[0]` = that same frame | Playwright 1.65.3 (`_impl/client_stack_trace.py`, called from `_wrap_api_call` on **every API call**) | per API call; 101 still uncollected at the walk. The walk found 111 retention roots, all reaching the session's objects; the 12 largest (the only ones itemised) are all P1 | The whole caller chain as frame objects, linked through `f_back` and through `__pw_caller_frame__` on the sync path. When each Splitweb frame returns, its final locals stay alive. Examples: `Worker.handle` (`cap`, `page`, `conv`, `b`), `navigate` (`self` = the Worker), `bitmaps.grab` (`png`, CDP results), `convert.to_page` (`page`). From `self` and `b`, the worker, Chromium wrapper, guard, store and session follow. |
| S1 | `Guard.srv` <-> `_Server.guard` (`browsing/netguard.py`) | Splitweb | once per session | `Guard.log` is the worker's log closure over the `BrowseSession`. The cycle alone keeps the session alive with its planner, strategy, last page, history and last sent objects (not the worker: `close()` sets `worker` to None) |
| S2 | `to_page.content_state` -> its closure cell -> itself (a recursive nested function, `browsing/convert.py`) | Splitweb | once per converted document | the closure: the `Converter` (and through it the candidate store, the Playwright page and CDP session) and the snapshot tables `parent`, `style_of`, `layout_of`, `lay` |

Other garbage: 17 Playwright exceptions (`Error`, `TargetClosedError`) from the browser's close, 6 asyncio tasks, and
small cycles of types and functions that do not concern the session.

**Classification.**
- **All three are ordinary collectible garbage.** Nothing keeps an ended session reachable. A full collection frees
  them all (D-182 criterion 1, §9.11).
- **P1 is the dominant mechanism, and it belongs to the dependency.** It reaches every session-owned object and holds
  every large buffer found (screenshots in base64 and PNG, converted pages, conversion state).
  - It forms during each API call. An increment is triggered by allocation, and most allocation happens while a
    Playwright call is in progress, decoding its response. So the cycle and the caller frames it holds are usually
    still in use during an increment and are moved to the old generation. Once garbage, they wait for the next pass.
  - This applies during a live session too, document by document, not only at its end.
  - Upstream `main` now starts the captured stack one frame higher, with a comment noting that a caller keeping the
    stack in a local forms this cycle. Whether release 1.66.0 (10 Dec 2026) contains that change, and whether it
    removes P1, is **not verified**.
- **S1 and S2 are avoidable Splitweb ownership cycles but not a demonstrated lifecycle defect.**
  - S1 is a back-reference needed only while the proxy runs.
  - S2 comes from writing a memoized recursive walk as a nested function.
  - Neither delays the large buffers: those are held only through P1's frames.
  - With P1 present, removing S1 and S2 would release nothing earlier. P1 reaches the same objects through other
    references (`self`, `b`, `conv` in retained frames).
- **Could natural session termination release the resources earlier?** Not by a minimal Splitweb change.
  - The retained frames hold direct references to the Chromium wrapper, the converter and the session's data, so
    clearing attributes at the end of the worker or guard would leave the buffers held.
  - Earlier release would need P1 gone: a dependency change, or a patch to the library, which the licensing and
    no-vendoring rules exclude without approval.

**Proposed correction.** None for D8.7, so C runs on the current code.
- Possible later items, each needing its own approval:
  - (a) Splitweb hygiene: break S1 in `Guard.stop()` and S2 by a non-closure memoized walk. Low risk. No measurable
    benefit while P1 exists.
  - (b) A controlled comparison with a later Playwright: a dependency change, with licence review, a Chromium build
    change and new containment and sandbox checks.
- Neither is a speculative correction applied now.

**§9.11 reread for this runtime.**
- "No generation-2 collection" in about 3.5 minutes is **expected** under 3.14.4. It is not starvation: automatic full
  collections do not exist there.
- The 131 generation-1 collections were increments, and the diagnostic `gc.collect()` was the only full pass.
- Ended sessions surviving across bursts, and idle time not changing the residual (§9.10), are consistent with this
  model:
  - P1 cycles and the frames they hold are moved to the old generation while in use;
  - they then wait for an incremental pass that advances only with allocation.
- The tracemalloc holders of §9.11 match what P1's frames hold: decoded protocol payloads, base64 data and image
  encoding state.
- **Not explained by the collector:**
  - glibc's retained free heap and its per-thread arenas (473 MiB after collection in §9.11);
  - the 23 MiB of unexplained private growth.
  The runtime model accounts for when the cyclic garbage is freed, not for what the allocator keeps afterwards.
- The D-182 limitation "the cycles not identified" is resolved for one session of configuration A. The other D-182
  limitations stand.

**Alternative interpreter.**
- Upstream, 3.14.5 and later maintenance releases are out (the documentation shows 3.14.11 and 3.14.12).
- On this host nothing else is available:
  - only the system 3.14.4 is installed;
  - the configured package sources offer no 3.13, 3.15 or later 3.14;
  - no uv, pyenv or conda.
- A controlled comparison would need operator approval to install an interpreter in a separate environment, and it
  would be a declared experimental variable.
- Generational behaviour on 3.14.5 or later is a prediction, not measured: the same cycles would be moved to older
  generations and collected at generation-1 or generation-2 collections.

**Consequences for C.**
- The approved C plan can proceed unchanged, on the current code and runtime. Its results describe CPython 3.14.4
  (incremental) with Playwright 1.65.3 and do not transfer to 3.14.5 or later. Both versions are recorded in the run
  records.
- In C2, collections are reported as increments (callback events and counted increments). The absence of a full
  collection is not a finding. The ended-session backlog is read as objects waiting for the incremental pass,
  measured at equivalent post-burst points.
- Optional, only with approval: the cycle walk once in C2 at the final idle reading, before the diagnostic
  collection. It is test-only, suspends automatic collection for a few seconds, and splits the retained garbage by
  cycle class (P1, S1, S2) before it is freed.
- Test-only harness preparation needed before C, none of it run yet:
  - `--bursts` is capped at 3;
  - the whole run has a 900 s deadline;
  - `--stop-cgroup-mib` currently lowers the emergency abort, so clients are ended mid-burst. The approved
    preventive stop instead stops launching bursts at 1600 MiB, while the 1.75 GiB abort stays;
  - the light observer level and the 15, 60 and 300 s idle readings are still to be written.

### 11.9 C preparation: server soak harness (2026-12-14; validated without Chromium; accepted)

**Stage D acceptance carried forward (D-186).** For C and B, these are kept apart:
- **collectible cyclic garbage**: objects that only a collection frees;
- **reachable retained session state**: objects that a live reference keeps;
- **delayed reclamation**: garbage, with its buffers, waiting for the collector;
- **allocator-retained free memory**: memory freed to glibc but not returned to the system;
- **operationally unacceptable growth**: growth beyond the C margins or the safeguards.

Finding no reachable session state in one diagnostic session does not show that memory stays bounded. P1 builds up
during active sessions as well as after they end.

**Dependency policy (D-186).**
- C runs on the current runtime: CPython 3.14.4 (incremental collector) and Playwright 1.65.3. Each run records the
  exact versions and build.
- Interpreter and Playwright comparisons are deferred if C meets its criteria.
- If C fails through cyclic-garbage accumulation or related growth, they may be reconsidered before release:
  - first, whether a later Playwright removes P1;
  - one variable at a time;
  - each with separate approval.
- S1 and S2 are not changed without evidence of a meaningful benefit.

**Tooling (test-only; no production change).**
- `server/tests/soak.py`: the fixed configuration and the pure decisions (deadline, safeguards, plateau test).
- `server/tests/obs_light.py`: the C2 light observer.
- `server/tests/d85run.py`:
  - `run --soak c1|c2`;
  - the per-burst work separated from the loop's decisions;
  - the final phase;
  - the run's runtime record;
  - `--preventive-stop-mib`, `--abort-cgroup-mib` and `--deadline-s`. The former `--stop-cgroup-mib`, which only
    lowered the abort, is removed.
- `server/tests/obs_browse.py`: the `D85_DIAG=light` mode.
- `server/tests/cyclewalk.py`: attribution by cycle class.
- Tests: `test_soak.py`, `test_obs_light.py`.
- D8.5 behaviour is unchanged: up to 3 bursts, the `--diag` and `--diag-cycles` modes.

**Execution (not run).** Both runs use the D8.5 isolated reference (`iso-4`, as §9.10 and §9.11). No production code
has changed since it was made.
- C1, authoritative: `systemd-run --user --scope -q -p MemoryMax=2G -p MemorySwapMax=0 timeout 3780
  .venv/bin/python -I server/tests/d85run.py run --mode concurrent --configs A,B,C,D --reference <iso-4 run>
  --gallery-files --soak c1 --out <c1 run>`.
- C2, diagnostic: the same command with `timeout 4380`, `--soak c2` and its own output directory.
- `--soak` fixes the configuration and refuses anything else:
  - 30 bursts of A, B, C and D (120 sessions), with 15 s idle between bursts;
  - the hash-checked gallery files;
  - `--session-bus remove` (the verified containment environment);
  - no refusal probe, variant, `--diag`, `--diag-cycles`, unbounded scope, or limit or deadline option.
- C1 starts the server without any `D85_DIAG` mode: a stray variable in the environment is removed. It has only the
  D8.5 per-document record lines that the equivalence check needs, as in §9.10. C2 adds the light observer.
- They run one after the other, never together. C2 does not start before C1 is reviewed.

**Overall deadline.**
- The deadline is an emergency abort measured from the harness start:
  - **3480 s (58 min) for C1**: 120 s start-up + 30 x 100 s per burst cycle + 360 s for the final readings;
  - **4080 s (68 min) for C2**: the same plus 600 s for the final diagnostic steps.
- The 100 s cycle budget is twice the 48-52 s measured in D8.5 (§9.10, §9.11); the margin allows for slowing under
  growth.
- A burst starts only if its cycle budget and the final phase still fit before the deadline. Otherwise the campaign
  ends incomplete, with the final readings taken.
- The outer `timeout` adds 300 s for stopping and cleanup checks (3780 s and 4380 s). On SIGTERM the harness stops
  what it started.
- Expected: about 26 minutes of bursts and 5 minutes of final readings (C1). C2 adds the walk and the collection.

**Stop and abort semantics** (`soak.Safeguards`, checked on every sample every 0.25 s, and on each burst's own
`memory.peak`).
- **Preventive stop, 1600 MiB in the scope.**
  - It latches on the first sample, or the first burst peak, at or above 1600 MiB, and nothing clears it.
  - No further burst starts. The burst in progress finishes while no emergency condition holds.
  - The 15, 60 and 300 s readings are still taken, and in C2 the final diagnostic steps too.
  - The run's exit status is 2: incomplete.
- **Emergency abort** (exit status 1). Its conditions:
  - scope above 1792 MiB (1.75 GiB);
  - host available memory below 4 GiB;
  - PSI some avg10 above 20 %;
  - more than 40 processes per session in the server tree;
  - an owned process outside the scope;
  - incomplete cleanup before a burst;
  - owned processes left after a burst's idle;
  - a divergent, failed or unreleased burst;
  - the overall deadline.
  It is checked during a burst too. The clients are ended at once, nothing else starts, and the final phase is not
  run.
- Both conditions latch. There is no automatic retry and no limit increase. A campaign cut short is a finding, not
  a pass.

**Light observer (C2 only).**
- At each reading it records:
  - process memory (`smaps_rollup`: RSS, anonymous, private, swap; OS threads);
  - glibc totals over every arena (`mallinfo2`: heap in use, free retained, mmapped, top releasable) and the arena
    count;
  - collector counters, events since the last reading (count by generation, objects collected, duration), the
    cumulative totals and the young count;
  - session-owned objects by kind, owned by running or ended sessions: session, worker, Chromium wrapper, guard and
    its server, planner, strategy, the three Playwright objects, store and pages;
  - ended-session objects still alive and the oldest one's age;
  - sessions freed since the last reading, with the delay from end to free;
  - Python threads by role (Chromium worker and watchdog threads show cleanup).
- Readings are taken at each burst's start, after its release and at its 15 s idle, then at 60 and 300 s after the
  last burst.
- **Ownership.**
  - Objects are named only by weak references in an id table. The table's callback removes the entry and records
    the free; it holds no reference to the object.
  - Recent collection events are bounded (20,000) and recent session frees too (4,096).
  - Tests show that registering changes no reference count and that a registered buffer is freed at once.
- **Overhead.**
  - About 0.3 ms and 1 KiB of log per reading on the host, rising with the arena count through `malloc_info`.
  - The table costs about 0.4 KiB per object still alive, and the event list at most about 2 MiB.
  - One callback per collection.
  - Weak-reference callbacks run when observed objects are freed, but they do not change what is collected.
  - The per-burst readings make small allocations and may themselves advance an increment. Collections during a
    reading are recorded.
- **Not measured.** Python-tracked live memory, because there is no tracemalloc:
  - `sys.getallocatedblocks()` is recorded as an indicator only (a block count, not bytes);
  - glibc's heap in use is an allocator figure that covers Python and native allocations, and is reported under its
    own name. It does not replace a tracemalloc figure.
  - D-182 criterion 2 (Python-tracked memory within 20 MiB of start-up after a collection) is therefore **not
    evaluated in C2**.
  - **Proposed verification, needing approval:** after C, one bounded tracemalloc run with the §9.11 method
    (tracemalloc from start-up, one frame, one collection after the last reading). Its burst count is for the
    operator to fix; §9.11 used three. Its figures are diagnostic only and never compared with C1.

**Final C2 order.** Each step runs once. The order is enforced by the harness and again by the observer, which refuses
anything out of order.
1. Natural-behaviour readings complete: the 300 s reading.
2. `final pre`: the pre-diagnostic reading.
3. `cyclewalk`: automatic collection suspended for the walk only, then restored. Its memory budget is 1600 - 100 MiB
   minus the scope's current use (about 260 bytes per tracked object). If the estimate exceeds the budget, the walk is
   skipped and the skip recorded. It reports:
   - the garbage and the cycles;
   - by class (P1, S1, S2, other): objects and bytes reached, and those reached only through that class;
   - its own duration, the RSS it added, and collector counters unchanged during it.
   It keeps no references afterwards.
4. `final-gc`: the only collection of the run, with its count and duration, then a reading and the surviving
   ended-session objects by kind (zero required). If a session survives, its referrer types are recorded.

The walk's results are kept separate from the natural-behaviour readings. No collection is forced during the bursts or
the idle interval.

**Criteria computed from the records** (D-185; in `summary.json`, `criteria`).
- **C1:** the private anonymous memory of the server process at each burst's 15 s idle point. The maximum over bursts
  21-30 may exceed the maximum over bursts 11-20 by at most 64 MiB.
- **C2, at the same points:**
  - glibc heap in use: at most +16 MiB;
  - ended-session objects alive: no growth;
  - free retained heap and arena count reported as trends;
  - private anonymous memory reported but never compared with C1;
  - zero surviving ended-session objects after the collection.
- **Both:** release after every burst, and peaks below the abort with the headroom to 2 GiB.
- A window with any missing burst cannot be evaluated, and is never a pass. D-182 criteria 1 to 5 stand as accepted,
  including the provisional live-heap margin and the unexplained residual.
- A pass shows bounded behaviour within this workload and duration. It does not show the absence of leaks.

**Resource preflight.** The harness refuses to start unless:
- it runs in a scope with `memory.max` at most 2 GiB and `memory.swap.max` 0;
- at least 8 GiB is available on the host;
- PSI some avg10 is at most 5 %;
- ports 8094 and 8097 are free.
During the run, the emergency conditions above apply. Chromium is sandboxed and every process is stopped by pid.

**Validation (no Chromium).**
- 40 tests pass, run with `-W error::ResourceWarning`: `test_soak` 19, `test_obs_light` 8, `test_cyclewalk` 2,
  `test_d85` 11.
- Simulated campaigns with a fake clock and fake bursts:
  - C2 runs 30 bursts and the final order exactly once;
  - C1 runs with no diagnostic request, and no control file is written.
- Negative controls:
  - the preventive stop latches from a sample (burst 12) and from a burst peak (burst 7): no further burst, no client
    ended, final readings taken, criteria not evaluable;
  - an emergency abort at 1800 MiB during burst 5: clients ended in the burst, nothing after it;
  - an abort after a preventive stop;
  - the deadline before a burst and during the run;
  - incomplete cleanup before burst 3;
  - a containment violation;
  - `--soak` with each forbidden option, more than 3 bursts without `--soak`, 31 bursts, and a preventive stop not
    below the abort;
  - a stray `D85_DIAG` that must not reach C1;
  - observer ownership and buffer release;
  - no collection outside the final step;
  - out-of-order and repeated final steps;
  - a walk over its budget;
  - walk then collection: the walk frees nothing, keeps nothing, and leaves the collector state as it was;
  - the class attribution of synthetic P1, S1 and S2 cycles;
  - criteria plateau pass and fail.
- `D85_DIAG=light` was imported in the server's interpreter and answered one control line.
- **Not exercised:** the real per-burst path after its reorganisation, and the observer with real sessions. Their first
  real run is C1 (no observer), then C2. An observer failure is logged and never reaches a session, and a final step
  without an answer marks the campaign incomplete.

### 11.10 C1: authoritative server soak (2026-12-14; incomplete: preventive stop after burst 8; evidence accepted, stability verdict not accepted, D-187)

**Run.**
- `d85run.py --soak c1` exactly as in §11.9, inside the 2 GiB scope without swap.
- Runtime recorded: CPython 3.14.4 (Ubuntu `3.14.4-1ubuntu0.2`, GCC 15.2, GIL), thresholds (2000, 10, 0), Playwright
  1.65.3, greenlet 3.5.6, Pillow 13.0.0, numpy 2.5.5, Chromium headless shell revision 1255.
- No diagnostic instrumentation in the server, no collection forced, no dependency or production change.
- Preflight: 8.57 GiB available on the host, PSI 0, ports free.
- The first real burst served as the integration check of the reorganized burst path. It was functionally exact,
  contained and cleaned up before burst 2 started.

**Outcome.**
- **The preventive stop latched at 349 s, during burst 8**: a sample of the scope at 1623 MiB.
  - Burst 8 finished. No emergency condition arose.
  - Burst 9 was not started, and the final readings were taken.
  - Exit status 2: incomplete.
- **8 of 30 bursts ran (32 of 120 sessions).** The campaign is incomplete, which is a finding and not a pass.
  Criterion 4 cannot be evaluated: no burst of either window (11-20, 21-30) exists.
- The run took 679 s against the 3480 s deadline. No emergency abort occurred and no limit changed.

**Functional results, containment and cleanup.**
- Every burst:
  - 4 sessions, with documents per configuration A 8, B 3, C 8, D 3;
  - 0 stream problems and client exit 0;
  - equivalence with `iso-4` at 0 differences (A and C 1540 fields each, B and D 482);
  - every Chromium tree and driver released;
  - no owned process left after the idle.
- 32 "Chromium closed" lines, none with processes still alive, and no internal error.
- Containment: 0 violations over 457 owned processes, with scan gaps up to 0.155 s.
- No leftovers after the stop. The scope's `memory.events` show 0 `high`, `max` and OOM events.
- Document times do not degrade:
  - longest document per burst: 14.4 to 15.6 s (configuration C, PAL8 without JPEG);
  - longest for the other configurations: 1.6 to 3.7 s;
  - burst duration: 33 to 34 s;
  - all four sessions busy together: 4.4 to 6.5 s.

**Memory progression (MiB).**
- Server process figures are from `smaps_rollup`, taken at the burst's start, after release, and at the 15 s idle
  point.
- "Peak" is the burst's own `memory.peak` in the scope; the sampled maximum is in brackets.
- "Transient" is the peak less the scope's use before the burst.
- Host available memory and PSI are the extremes during the burst.

| burst | scope before | peak | transient | server anon after release | server anon at 15 s idle | change | server RSS at 15 s | host min avail | PSI max |
|---|---|---|---|---|---|---|---|---|---|
| start | 71 | | | | 33 (before burst 1) | | 54 | | |
| 1 | 71 | 1064 (1051) | 993 | 218 | 219 | +186 | 242 | 7705 | 0 |
| 2 | 268 | 1319 (1310) | 1051 | 424 | 423 | +204 | 446 | 7471 | 0 |
| 3 | 472 | 1476 (1425) | 1004 | 489 | 450 | +27 | 473 | 7363 | 0 |
| 4 | 500 | 1406 (1379) | 906 | 558 | 558 | +108 | 581 | 7426 | 0 |
| 5 | 612 | 1579 (1531) | 967 | 606 | 606 | +48 | 629 | 7327 | 0 |
| 6 | 660 | 1495 (1487) | 835 | 648 | 648 | +42 | 671 | 7315 | 0 |
| 7 | 703 | 1577 (1556) | 874 | 728 | 728 | +80 | 751 | 7252 | 0 |
| 8 | 784 | 1641 (1623) | 857 | 714 | 714 | -14 | 737 | 7248 | 0 |

- Server peak during a burst rose from 269 to 778 MiB.
- Final idle readings after burst 8's release:

| | 15 s | 60 s | 300 s |
|---|---|---|---|
| server anon | 714 | 714 | 715 |
| server RSS | 737 | 737 | 738 |
| scope | 773 | 772 | 771 |

  The harness plus the page server held 58 MiB.

**Reading.** These are process and scope figures only. C1 has no allocator or collector instrumentation, so no
collection is inferred from them.
- **Where the growth is.** The transient load per burst (four Chromium trees, the drivers, conversion) stays between
  835 and 1051 MiB with no trend. The growth is in the server process's own private anonymous memory between bursts:
  from 33 MiB to 714 MiB after 32 sessions. That, not the bursts, brought the peak to the stop.
- **Initial growth.** +186 and +204 MiB in bursts 1 and 2, as in §9.10 (244 and 429 MiB RSS, here 242 and 446). §9.11
  saw this phase together with the arenas reaching 41 at burst 1. In C1 that is consistent but not measured.
- **Apparent stabilization: not observed.** After burst 2 the increments are smaller but irregular: +27, +108, +48,
  +42, +80, -14. From burst 3 to burst 8 the server grew by 264 MiB, about 53 MiB per burst on average.
- **Reductions.**
  - Burst 3: -39 MiB of anonymous memory between release and its 15 s reading.
  - Burst 8: 14 MiB below burst 7.
  Memory was returned to the system at these points. The mechanism is not identified from these figures.
- **Continuing cumulative growth: yes**, within 8 bursts. The 300 s idle returned nothing (714 -> 715 MiB).
- **Not established:** whether the growth would level off later, and how it divides between the backlog of ended
  sessions waiting for the incremental collector (P1, delayed reclamation), glibc's retained free heap, and anything
  reachable. C1 cannot tell these apart by design.

**Criteria (D-185, unchanged).**
- 4, private anonymous memory, bursts 21-30 against 11-20: **not evaluable** (8 bursts). Not a pass.
- Release after every burst: met for the 8 bursts.
- 5, peaks: 1641 MiB at most, below the 1792 MiB abort, with 407 MiB headroom to 2 GiB. The preventive stop was
  reached. The server process alone peaked at 778 MiB.
- D-182 criteria 1 to 3 are not assessed by C1, by design. The 20 MiB Python live-heap criterion remains unmeasured.

**Operational consequence.**
- Under the approved envelope (2 GiB, preventive stop 1600 MiB), one persistent server running repeated bursts of four
  concurrent sessions reaches the preventive stop after about 32 sessions in this workload.
- With the transient load near 0.85 to 1.05 GiB, a further burst fits under 1600 MiB only while the server's own
  memory, plus the harness and page server, stays below about 600 to 700 MiB. After burst 8 it was 714 MiB plus about
  58 MiB.
- This is a finding about the server's memory under turnover in this configuration. It is not a functional defect:
  every document was exact.

**C2 under its current design.**
- C2 is still justified, as the diagnostic that C1 by design cannot be. Its light observer separates:
  - glibc heap in use from free retained memory;
  - the ended-session backlog and its time to collection;
  - the automatic collections;
  - after the final walk and collection, the garbage by cycle class (P1, S1, S2) and the live state.
  That is the evidence D-186 asks for before any dependency comparison.
- Its mechanics need no change:
  - the preventive stop leaves its final readings, walk and collection in place;
  - the walk's budget would be about 1500 MiB less the scope's use, about 700 MiB at the C1 stopping point.
- Expected: it will also stop near burst 7 or 8, and its criterion-4 windows will not be evaluable. Its value is the
  attribution of the growth up to that point, not an acceptance verdict.

### 11.11 C2: diagnostic server soak (2026-12-14; incomplete: preventive stop after burst 5 of 8; C accepted and closed with limitations, D-188)

**Operator direction before the run (D-187).**
- The C1 evidence is accepted (§11.10): function, containment and cleanup over 32 sessions. Its stability verdict is
  not: criterion 4 was not evaluated, and the growth showed no stabilization.
- C2 runs at most **8 bursts** instead of 30. This is the only harness change, and it is test-only.
- Unchanged: the workload, the `iso-4` reference, the runtime, the light observer, the 4080 s deadline, the safeguards
  (1600 MiB preventive stop, 1792 MiB abort, 2 GiB scope, no swap) and the final order (15/60/300 s readings, cycle
  walk with its budget, the single collection).
- Release scope: trusted-LAN retrocomputing, not high-density multi-tenant operation. The incomplete 30-burst criterion
  is not by itself release-blocking.

**Harness change.**
- `soak.SOAKS` gives each soak its burst count: C1 30, C2 8. `--soak c2` accepts only 8 bursts.
- The deadline is still computed for 30 bursts, so it stays 3480 s for C1 and 4080 s for C2.
- 41 tests pass with `-W error::ResourceWarning`. The one new test covers a preventive stop in C2's last burst: no
  further burst, and the final steps run once, in order.

**Run.**
- Same command as §11.9, with `--soak c2`. Runtime as in C1: CPython 3.14.4 (`3.14.4-1ubuntu0.2`, thresholds
  (2000, 10, 0)), Playwright 1.65.3, Chromium headless shell revision 1255.
- Preflight: 8.48 GiB available on the host, PSI 0.
- The first burst also checked the observer with real sessions. Its records were complete at every point, it took
  2 to 11 ms per reading, and no collection ran during a reading.
- **The preventive stop latched from burst 5's own `memory.peak`: 1611 MiB** (sampled maximum 1559 MiB).
  - Burst 5 finished, and burst 6 was not started.
  - The 15, 60 and 300 s readings, the walk and the collection followed once, in order.
  - No emergency abort. The run took 536 s against 4080 s. Exit status 2: incomplete.
- C2 stopped three bursts earlier than C1. Each burst's peak depends on the transient load and the server's state
  before it, and C2 also carries its observer. C1 and C2 are not compared one for one (§11.2).

**Functional results, containment and cleanup** (5 bursts, 20 sessions).
- Every burst:
  - equivalence with `iso-4` at 0 differences;
  - client exit 0 and every Chromium tree released;
  - no owned process left after the idle.
- 20 "Chromium closed" lines, no process left alive, and no internal error.
- Containment: 0 violations over 292 owned processes. Scope `memory.events`: 0. No leftovers.
- Host: at least 7161 MiB available, PSI 0. Longest document 14.3 to 15.5 s (configuration C), as in C1.

**Server process at the 15 s idle points and the final steps (MiB).**
- "From system" is the glibc arena heap (`mallinfo2`: `arena`); it splits into "in use" and "free retained".
- "Outside" is private anonymous memory minus the arena heap: Python's object-allocator arenas, thread stacks and
  other mappings. The light observer does not separate them.
- "Ended alive" counts ended sessions whose session object is still alive.

| point | private anon | from system | in use | free retained | outside | arenas | ended / ended alive |
|---|---|---|---|---|---|---|---|
| start (burst 1 before) | 34 | 12 | 10 | 1 | 22 | 3 | 0 / 0 |
| burst 1 | 221 | 189 | 18 | 171 | 32 | 37 | 4 / 4 |
| burst 2 | 378 | 338 | 98 | 240 | 40 | 37 | 8 / 8 |
| burst 3 | 461 | 412 | 52 | 360 | 49 | 37 | 12 / 10 |
| burst 4 | 603 | 554 | 71 | 483 | 49 | 37 | 16 / 14 |
| burst 5 | 656 | 606 | 39 | 568 | 50 | 37 | 20 / 18 |
| final 60 s, 300 s, pre | 658 | 606 | 39 | 568 | 52 | 37 | 20 / 18 |
| after the walk | 711 | 650 | 39 | 611 | 61 | 37 | 20 / 18 |
| after the collection | 481 | 421 | 12 | 409 | 60 | 37 | 20 / 0 |

`sys.getallocatedblocks()`, an indicator only: 0.22 M at start, 0.41 to 0.53 M at the idle points, 0.26 M after
the collection. OS threads: 9 at start and at every idle point.

**Natural collection behaviour.**
- 164 automatic collections, all incremental (generation 1 in the callback): 23 at start-up and 27 to 30 per burst.
  - 210,454 objects collected, 258 ms in total; the longest pause was 69 ms.
  - None ran during any idle interval: neither the 15 s between bursts nor the 300 s after the last burst. An idle
    server allocates too little to start an increment.
  - No automatic full collection, as D-186 expected for 3.14's incremental collector.
- **Ended-session backlog.**
  - Of 20 ended sessions, 2 were freed naturally, both in burst 3 and 4.0 s after they ended.
  - The rest built up: 4, 8, 10, 14, 18 ended sessions alive at the 15 s points, about 3.5 per burst.
  - The oldest had waited 521 s at the pre-diagnostic reading. The 300 s idle freed none.
- **The single diagnostic collection** collected 53,449 objects in 66 ms and freed all 18 sessions, 302 to 523 s
  after they ended (median 419 s).
  - **No session-owned object of any kind survived** (criterion 1, C2 part: met).
  - glibc heap in use fell from 39 to 12 MiB, against 10 MiB at start-up. This is an allocator figure for Python
    and native allocations together. It is not D-182 criterion 2.

**Memory attribution** (the pre-diagnostic point: 658 MiB private anonymous memory, +624 MiB over start-up).

| mechanism | MiB | share | evidence |
|---|---|---|---|
| allocator-retained free memory (glibc, 37 arenas) | +567 | 91 % | free retained 1 -> 568, rising every burst; arena count fixed at 37 from burst 1 |
| — of which pinned by uncollected garbage | 185 | | the arena heap returned to the system after the collection (606 -> 421) |
| — of which retained after the collection | 409 | | free memory inside the arenas that glibc did not return |
| delayed reclamation (heap in use held by ended sessions' cyclic garbage) | +27 | 4 % | freed by the collection (39 -> 12) |
| heap in use above start-up after the collection | +2 | <1 % | 12 against 10 |
| outside the glibc arenas | +30 | 5 % | not separated by the light observer; +38 after the walk and collection, about 9 of it added by the walk |
| reachable session state | 0 | | no session object survived the collection |

**Reading.**
- The growth is mostly memory that glibc keeps after the objects in it are freed. Heap in use stays between 18 and
  98 MiB at the idle points and shows no trend. Free retained memory rises every burst.
- Delayed reclamation affects memory beyond its own size. About 27 MiB of garbage left in use held the tops of the arena
  heaps, so the free memory below them could not be returned. Collecting it returned 185 MiB (229 MiB including the
  walk's own 44 MiB).
- After the collection, 409 MiB stays free inside the arenas without being returned. This is allocator retention
  and fragmentation.
- The process stays at its high-water mark while idle. Nothing is collected without allocation, so nothing is
  returned to the system.

**Cycle attribution** (the walk; diagnostic only, kept apart from the natural readings).
- Budget 787 MiB. It covered 114,763 tracked objects in 1.4 s, with automatic collection suspended for the walk.
  - 0 collections during the walk, and the collector state was restored afterwards.
  - The walk added 52 MiB RSS, about 44 MiB of it in the arena heap. Both were mostly returned after the collection
    (the last two table rows).
- Garbage: 38.4 MiB by object size, a lower bound; 23.3 MiB of it is `bytes`.
  - 443 cyclic components and 192 retention roots; 178 roots reach session objects.

| class | cycles | sessions reached | bytes reached | bytes reached only through it | sole holder |
|---|---|---|---|---|---|
| S1 (guard and its server) | 18 | 18 (guard, server, planner, session, strategy) | 22.5 MiB | 4.0 MiB | the session core of 10 sessions |
| S2 (`to_page` closure) | 18 | 10-11 (store, strategy, Playwright browser and context) | 15.5 MiB | 2.2 MiB | the store of 9 sessions |
| P1 (Playwright per-call stack capture) | 9 | 1 | 5.9 MiB | 4.9 MiB | 1 browser and worker |
| other (398 cycles, 14,426 objects: Playwright's internal object graph, frames) | 398 | Playwright objects of 17-18 sessions, the session core of 7 | 18.1 MiB | 4.9 MiB | Playwright objects of 17 sessions |

- Each ended session is held by more than one independent class. Breaking any one class (S1 or S2) would not by itself
  have freed the sessions, which is consistent with D-186's decision to leave S1 and S2 unchanged.
- In D, which looked at one session shortly after it ended, P1 dominated (§11.8). Here the sessions had ended 300 to
  520 s earlier, and P1 held only one of them. The increments that ran during later bursts had reached most P1
  frame cycles. S1, S2 and Playwright's own object cycles held the rest.
- The walk classed one Playwright browser and one context as live. The path ran from a Playwright `Frame` that the
  walk treats as a root, because it is referenced from outside the tracked graph. The collection freed both, so they
  were not reachable session state. This is a limitation of the walk, recorded as such.

**Criteria (D-182, D-185).**
- 1, release: met. Every burst's Chromium trees and threads ended, and no session object survived the collection.
- 2, Python-tracked live heap within 20 MiB: **not measured**, because there is no tracemalloc. The glibc heap in use
  after the collection (+2 MiB) is reported under its own name and does not substitute for it.
- 3, characterized retention: allocator retention, delayed reclamation and its pinning effect are attributed. 30 to
  38 MiB outside the glibc arenas remain unseparated.
- 4, plateau: **not evaluable** (5 bursts). Over C2's own points, heap in use shows no trend, the ended backlog
  rises by about 3.5 sessions per burst, and free retained memory rises by 69 to 123 MiB per burst.
- 5, peaks: 1611 MiB at most, below the 1792 MiB abort, with 437 MiB headroom to 2 GiB. Server peak 707 MiB.

**Concrete ownership or resource leak: none found.**
- No session object, thread, process or cgroup member outlived the collection or the cleanup checks.
- Heap in use returned to within 2 MiB of start-up.
- Separately, an operational property: reclamation depends on allocation. An idle server never collects its ended
  sessions or returns their memory. Memory therefore stays at the high-water mark of the preceding turnover.
  - This is not an ownership defect: the objects are unreachable garbage.
  - It is a deployment limitation.

**Remaining limitations.**
- Long-term boundedness is not established. C1 ran 8 of 30 bursts and C2 5 of 8, and criterion 4 could be evaluated
  in neither.
- Under continuous turnover of four concurrent sessions, the server's private memory grew from 33 to 714 MiB over 32
  sessions (C1). The 1600 MiB envelope (server, four Chromium trees, harness) was reached after 20 to 32 sessions in
  this workload.
- 409 MiB of free memory stayed in glibc after the collection, and the arena count fixed at 37 in the first burst.
  Whether that figure levels off under longer turnover is not measured.
- D-182 criterion 2 stays unmeasured. 30 to 38 MiB outside the glibc arenas stay unseparated.
- One runtime only (CPython 3.14.4, Playwright 1.65.3) and one host. The figures do not show the absence of leaks
  outside this workload.

**Recommendation (for the operator; awaiting review).**
- **Close C with documented limitations.** The growth is predominantly allocator-retained memory (91 %), plus cyclic
  garbage whose reclamation is delayed and which pins part of that memory. No session state stays reachable, and no
  concrete ownership or resource leak was found.
- Under the release scope of D-187 (trusted-LAN retrocomputing, a few clients), the incomplete 30-burst criterion is
  not release-blocking.
- The release notes should state:
  - the high-water behaviour;
  - the server memory to expect under turnover;
  - that idle time returns nothing;
  - that long-term boundedness is not claimed.
- Memory optimization is deferred until after release (D-187). Options, none of them proposed or authorized now:
  - a collection when a session ends or when idle;
  - limiting the glibc arena count;
  - a Playwright comparison for P1 and its object cycles;
  - breaking S1 and S2.
- B (client long-session soak) does not depend on this outcome and needs its own authorization.

### 11.12 B: client long-session soak (2026-12-14; run on the P233; accepted with limitations, D-189, §11.13)

**Operator direction (D-188).**
- C accepted and closed with limitations (§11.6).
- B authorized as approved:
  - one job on the P233 at 64 MiB, 1024x768 and 16 bpp;
  - about 60 minutes with a 75-minute timeout, about 400 documents and 10 reconnects;
  - the workload, safeguards, criteria, payload and output limits of §11.3.

**Adaptation forced by the client (D-188).**
- The candidate client reads at most 16,383 bytes of test script; more is silently truncated. §11.3's workload needs
  21.9 KB even in compact form, and changing the buffer would change the candidate executable.
- Operator choice: keep G3 on every document. Scrolling is reduced to the gallery and the first mixed-images page of
  each cycle.
- To fit, fixture addresses are typed without a scheme (`127.1:8097/<alias>`), and the script uses LF line endings.
  - The server's typed-address resolution (D-085) tries HTTPS, then loads `http://127.0.0.1:8097/...`.
  - The four aliases are served by the test page server: text, mixed images, gallery set 1, boxes.
- MEMDIAG before and after is not run: each would be a further physical job. The client's own counters (`mem`,
  `memctrl`, swap included) are used instead.

**Run.**
- **Identity, checked before submission and in the job:**
  - runner alive and idle; P233 answering;
  - Windows 4.10.2222, 65,020 KiB physical memory, 1024x768 at 16 bpp;
  - executable `822b754d4ff68ea7`.
- **Server.** The browsing server at release defaults plus the test origin `127.0.0.1:8097`.
  - It listens on the trusted-LAN address only, port 8094. The page server listens on loopback only.
  - It runs in a 2 GiB scope without swap and without a session-bus address. Containment was checked every 0.1 s.
  - Host safeguards as in C. It was stopped by pid after the job.
- **Negotiated session:** production initial window (viewport 612x366, not maximized), RGB565, image budget
  14,321,920, document budget 838,860.
- **Workload:**
  - 46 cycles: text, mixed images (`d1a`), gallery set 1, Back twice, Forward, reload, boxes;
  - after each document, its wait and `imgstat`;
  - timed scrolls with repaint (`scrolltime`): 3 x 600 rows on the first mixed-images page, 7 x 700 on the gallery;
  - at the cycle point: `paint`, `mem`, `memctrl`, then 15 s idle;
  - reference sites after cycles 10, 20, 30 and 40 (4 rounds, 20 visits);
  - disconnect and reconnect after cycles 5, 9, 14, 18, 23, 28, 32, 37, 41 and 46, then one document in the eleventh
    session.
- **Size:**
  - script 15,948 bytes, payload under 0.5 MiB;
  - log 492,244 bytes (6,541 lines), written in 32 KiB blocks;
  - no screenshots.
- **Job:** 1,208 s (20.1 min), exit 0. The runner was idle afterwards. No host abort.

**Results.**
- `RESULT: ok (0 errors, 0 checks skipped)`, no `FAIL` line.
- At exit: heap 0 and GDI objects 0 (peak 68, created 367).
- **Documents:** 389 (369 fixture, 20 site).
  - **G3: all 389 paired with the server's documents, 0 encoded-total differences**, no unpaired session and no
    fragment answers.
- **Reconnects: 10 of 10.**
  - The server saw 11 sessions. Each closed as "connection closed by the client": 10 from `disconnect`, 1 at exit.
  - Client: 10 closes "by the test script", `netstate idle` 10/10 and `ready` 11/11.
  - Messages of earlier attempts ignored: 0, none with a reused handle. Retirement slots waiting: 0. Attempts
    refused: 0.
  - No spurious close.
- **Placeholders on fixture pages:** none in cycle 1 and none later.
- **Document time** (fixture pages, a session's first document excluded; median, first third of cycles against the
  last third):
  - 1,078 against 1,081 ms, ratio 1.003;
  - by slot, 0.993 to 1.021.
- **Not pooled with fixture pages:**
  - a session's first document: 1.08 to 1.22 s, no trend;
  - per scroll: mixed images 44.2 against 44.2 ms, gallery 44.7 against 44.6 ms;
  - sites: Wikipedia 3.4-5.5 s, Hacker News 2.3-3.8 s, GitHub 3.2-3.7 s, g1 6.7-8.8 s, Discourse 4.5-5.2 s.
- **Responsiveness:** longest input call 78.6 ms; longest message-loop gap 293 ms over 17,958 probes.
- **Data:** 5.55 MB received.

**Cycle-point memory.** Measured after the boxes page, `paint`, `mem` and `memctrl`. Equivalent states are
compared, as the plan requires.

| state | cycles | live program heap | process commit | GDI objects | decoded copies (library) |
|---|---|---|---|---|---|
| baseline | 36 (1-10, 15-20, 24-30, 33-40, 42-46) | 4,279,090-4,279,179 B (spread 89 B) | 6,456 KiB (spread 0) | 20 | 21 (4,260,136-4,260,240 B charged) |
| after a site round, same session | 10 (11-14, 21-23, 31-32, 41) | 4,588,092-4,591,410 B (spread 3.3 KB) | 6,752-6,760 KiB (spread 8) | 68 | 37-38 (4,570,960-4,574,320 B) |

- The second state occurs in exactly the cycles between a site round and the next reconnect, 10 of 10, and never
  otherwise. It is constant within itself, and it ends at every reconnect.
- The site pages' decoded images (16-17 copies, about 310 KB) stay in the session's image store, within its
  14.3 MB budget, until the session ends. GDI objects rise by 48 with them, and both return to baseline together.
- Neither state grows. This is per-session retention of what the session displayed, released with the session. It is
  not a leak.
- Literal reading over every cycle (states mixed): commit spread 304 KiB, heap deviation 312 KB, GDI {20, 68}. These
  exceed the margins only because the cycle point after a site round is not an equivalent state.
- Within each state, the G1 and M1 criteria are met:
  - commit at most 8 KiB, against a 64 KiB margin;
  - heap within 89 B and 3.3 KB of the state's value, against ±16 KiB;
  - GDI constant.
- After the last session (text page shown, before exit): heap 125,098 B, commit 2,396 KiB (2,192 at start),
  GDI 14 (4 at start). At exit: 0 and 0.

**Swap and the memory controller.**
- Swap: 2,260 KiB at the controller's first reading, 2,848 KiB at cycle 1, 2,900 KiB from cycle 11, 2,896 KiB at the
  end.
  - Growth: +636 KiB from the first reading and +48 KiB after cycle 1, flat from cycle 11.
  - This is below the 4 MiB flag. D8.1 recorded 968 KiB.
- The controller stayed NORMAL at every cycle point.
- The system's "available physical" reading (16 to 264 KiB) reflects Windows 98's cache use. It is not a pressure
  signal.

**Host side (supplementary to C; not its criteria).**
- Scope peak 937 MiB (sampled maximum 893). Host available memory at least 7,665 MiB, PSI 0. The server tree reached
  at most 11 processes. Scope `memory.events`: 0.
- Containment: 0 violations over 606 owned processes in 10,780 scans.
  - The longest scan gap was 2.6 s against the 0.1 s interval, while the harness was busy.
  - 6 short-lived processes ended before their cgroup was read.
- Cleanup: nothing left after the stop. Server exit 0.
- Server private anonymous memory at each session's end, one session at a time (MiB): 69, 84, 144, 167, 174, 173, 177,
  178, 178, 178, 178. The start-up figure was 33 and the maximum 186.
  - It levelled off from the eighth session in this sequential workload.
  - This does not generalize to the concurrent turnover of C or to other runtimes.
- Harness artefacts, with no effect on the job:
  - The port check after the stop ran while the harness's own page-server socket was still open. The ports were free
    once the harness exited.
  - Two evaluator parsing errors were corrected, and the evaluation was re-run from the same records.

**External failures, not product defects.**
- meta.discourse.org answered HTTP 403 on 3 of its 4 visits. The server classed it as "upstream error, HTTP 403: the
  site's own page is shown" and delivered that page as the document: paired, exact, no client failure. The first visit
  returned the content.
- Wikipedia redirected to `/wiki/I486`, as in D8.1.
- No verification was bypassed.

**Criteria (§11.3).**

| criterion | result |
|---|---|
| `RESULT ok`, heap and GDI 0 at exit | met |
| commit within 64 KiB after cycle 1 | met within each equivalent state (0 and 8 KiB); 304 KiB across the two states, explained above |
| live heap within ±16 KiB | met within each state (89 B, 3.3 KB); across states 312 KB, explained |
| GDI constant at the cycle point | constant within each state (20, 68) |
| document time, last third at most 1.15x the first | met: 1.003 |
| G3 on every document | met: 389 of 389 |
| every reconnect a new session, no spurious close | met: 10 of 10 |
| no extra placeholder on fixture pages | met |
| swap growth recorded, flagged above 4 MiB | +636 KiB, not flagged |

**Limitations.**
- The job ran 20 minutes, not about 60:
  - documents took about 1.1 s on the P233;
  - the 15 s idle per cycle had been set conservatively against the client watchdog before that speed was known;
  - no further job was run.
- The document count (389) is as planned. Time-dependent effects beyond 20 minutes are not observed.
- Scrolling covers the gallery and the first mixed-images page only (D-188). Four site rounds instead of about ten.
- One job:
  - P233, Windows 98 Lite, 64 MiB, 16 bpp only;
  - the production initial window, not maximized;
  - no MEMDIAG.
- The "first `FAIL`" abort can only be applied after the run, because the client continues after a failure. None
  occurred.

**Recommendation (for the operator).** Accept B with these limitations. No client defect or leak was found. The one
deviation from the literal criteria is a second equivalent state, set by the reference-site rounds: stable, and
released at every reconnect. A follows, operator only.

### 11.13 Operator acceptance of B (2026-12-16, D-189)

**Accepted with limitations.**
- Accepted: the 389-document client soak, G3 exact on every document, 10 of 10 reconnects, stable memory and document
  time within each equivalent state, and complete cleanup (heap and GDI 0 at exit, nothing left on the host).
- Limitations kept on record:
  - the run lasted 20 minutes, not about 60;
  - scrolling covered the gallery and the first mixed-images page of each cycle only, and four site rounds ran
    instead of about ten;
  - MEMDIAG was not run;
  - the literal all-cycle margins are exceeded (commit 304 KiB, heap 312 KB, GDI {20, 68}). They stay recorded as
    literal exceedances, explained by the second equivalent state that follows a site round (§11.12).
- No repeat campaign.

**Test-tool limitation: script truncation.**
- In test mode (`-t`) the candidate client reads at most 16,383 bytes of script into a fixed 16,384-byte buffer. A
  longer script is truncated without a warning, and the commands past the limit never run.
- This limits the test tooling only. An ordinary session reads no script.
- The candidate is not changed for it. A test script is sized below the limit before submission (B's tool checks
  this). The limit is documented with `-t` in `docs/CLIENT-CONFIGURATION.md` §1.

### 11.14 A: preparation and operator procedure (2026-12-16; awaiting the operator)

**Configuration.**
- **P233:** 64 MiB, Windows 98 Lite. A starts in the current mode, 1024x768 at 16 bpp. Each display change is the
  operator's.
- **Client:** the candidate executable `822b754d4ff68ea7`, unchanged. It runs from a local folder on the P233, with
  production settings:
  - `SPLITWEB.INI` holds only `[network]`: `transport=plaintext`, the host's LAN address and port 8094;
  - no `[images]` override and no home page;
  - it is started by hand with `-l` (bounded logging), through a shortcut whose working folder is the client's
    folder. There is no DOS interaction.
  - `SPLITWEB.LOG` is recreated at every start, so each block's log is renamed before the next start.
- **Server:** `server/browse.py` at release defaults, with only `--plaintext`, `--host <host LAN address>` and
  `--port 8094`. It listens on the trusted LAN only, for the length of A.
  - It runs in a 2 GiB scope without swap and without a session-bus address, so Chromium stays in the scope. This is
    the test environment of §9.6, not a product setting.
  - Every 5 s it samples scope memory, server anonymous memory, process count, host available memory and PSI. It
    scans containment every 0.5 s.
  - The safeguards of B stop the server at once. The client then shows the disconnection, and nothing is retried.
  - One server serves every block and is stopped at the end.
- **Host dry run of the server wrapper, with no client** (2026-12-16): sandbox verified, listening on the LAN
  address, 79 containment scans with no violation, nothing left after the stop, port free.
- **Automated around the blocks:**
  - per block, a runner identity check (status, ping and a short `info` job in local fixture mode);
  - `TC16` in A3.
  - No accepted automated test is repeated: TC, TL, TR, TM, REF, G1 to G5, C and B all stand.

**Blocks (grouped: one monitor switch, three display changes, two or three reboots).**

| block | mode | operator | automated |
|---|---|---|---|
| A1 | 1024x768, 16 bpp (current) | G10 free browsing (at least one hour of normal use suggested), extended navigation, window resizing, maximizing and restoring, direct-colour quality | identity, server sampling |
| A2a | 640x480, 16 bpp (resolution change only) | usability at 640x480: navigation buttons, address bar, menus (mouse and Alt keys), Settings, Connection dialog, viewport, scrolling with the bars and the keyboard; pick 3 or 4 pages for the colour comparison | identity |
| A2b | 640x480, 256 colours (reboot only if the driver asks) | the same pages in indexed colour, compared with A2a; a short usability recheck | identity |
| A3 | 16 colours (reboot) | client by hand: the warning box and its text, the "Unsupported display" indicator, one or two pages; then close the client | `TC16` first, with no manual client open |
| end | back to 1024x768, 16 bpp | if Windows applies the change without a restart, the client stays open: the indicator clears and the status strip says "The display mode meets Splitweb's requirements again."; otherwise, after the reboot: no warning box and no indicator at start | final identity |

**Expected warning box text (16 colours):** "This display mode is not supported. It shows fewer than 256 colours (4 bits
per pixel), so pages may display incorrect colours. In Control Panel, Display, Settings, choose 256 colours or more."

**Representative websites (suggestions only; G10 browsing is free).** No logins, credentials or personal accounts.
- The D-007 reference sites: `en.wikipedia.org/wiki/Intel_80486`, `news.ycombinator.com`, `github.com/torvalds/linux`,
  `g1.globo.com`, `meta.discourse.org` (it answered HTTP 403 to most automated visits in B).
- Text and long pages: `en.wikipedia.org/wiki/Special:Random`, `docs.python.org/3/tutorial/`, `www.gutenberg.org`.
- Light news: `text.npr.org`, `lite.cnn.com`.
- Images: `apod.nasa.gov` (one large photograph), `xkcd.com`, `commons.wikimedia.org`.
- Modern layout: `www.bbc.com/news`, `developer.mozilla.org`.
- Characters outside windows-1252: `ja.wikipedia.org`.

**Expected limitations (not findings unless worse than described).**
- Pages are captured once after loading. Only links and the address bar respond. Buttons, menus, search boxes, forms,
  logins and consent banners do nothing, and there are no downloads.
- Not drawn: CSS background images, gradients, rounded corners and shadows. Frames are absent (embedded video, maps,
  many advertisements). Fixed or sticky headers do not stay on screen.
- No text selection or copy in the page. No `:hover` effects: the link under the pointer is shown in the status strip.
- Back and Forward load the page again from the server. Live content may differ. A link to `#section` stays at the
  top of the page.
- Resizing lays the page out again at the new width, as a new document.
- Characters outside windows-1252 appear as close equivalents, small bitmaps, or `?`.
- Load times on the P233 are several seconds for real sites (B: 2.3 to 8.8 s). A page still loading at 30 s is shown
  as it is. At 60 s the error document "The page took too long to process" appears.
- Images over the client's limits show placeholders. Some sites refuse automated browsers (HTTP 403 or a challenge):
  their own page is shown, and nothing is bypassed.
- After a disconnection the last page stays shown, and the next navigation opens a new session with an empty history.
- At 256 colours the colours are approximated with the halftone palette. At 16 colours, wrong colours are expected:
  that is what the warning says.
- Server memory grows with sessions and is kept while idle (§11.6). Its long-term boundedness is not shown.

**Findings checklist (per block; the operator notes the block, the page, what was done, what was seen and whether it
repeats).**
- [ ] Text: layout and readability
- [ ] Images: present, quality and position; unexpected placeholders
- [ ] Scrolling: bars, keyboard, wheel if present; repaint artefacts or clipping
- [ ] Navigation: links, Back, Forward, Reload (F5), Stop (Esc), address bar (Alt+D or F6), rapid navigation
- [ ] Responsiveness while loading and scrolling
- [ ] Window: resize, maximize, restore; controls and menus fit; Alt keys
- [ ] Colour quality: 16 bpp in A1 and A2a, 256 colours in A2b, on the same pages
- [ ] 640x480 usability (A2)
- [ ] 16 colours: warning box text, indicator, client usable, clean exit (A3)
- [ ] Indicator clearing on the return (end)
- [ ] Connection: interruptions and recovery
- [ ] Extended use: anything that worsens over time (slowness, artefacts, failures)
- [ ] Anything else noticed

**Classification (§6),** proposed by the lead from the operator's report and confirmed by the operator:
release-blocking defect; non-blocking defect; known architectural limitation; unsupported website capability;
post-release improvement. Findings are classified before any correction is proposed. Only a concrete
release-blocking defect justifies a further pre-release change, and it gets a targeted regression validation.

**Evidence per block.** The mode from the `info` line, the executable hash, the client log (`-l`), the server log
and samples, and the operator's notes. URLs only where useful and not personal. No screenshots unless the operator
approves them. The logs stay local.

**Acceptance.** G10 needs the operator's explicit acceptance. The lead does not declare it passed.

### 11.15 A1 findings: G10 not accepted (2026-12-16, D-190)

**Operator decision.** G10 is not accepted. D8.8 and the release are on hold, and A2 and A3 are not run. The
operator asked for each finding to be traced on the host and classified before any correction, and for a
reassessment of page interaction.

**A1 session.**
- P233 at 1024x768, 16 bpp; candidate `822b754d4ff68ea7`; the window was maximized (viewport 1004x634).
- One session, 23 documents, 20 minutes.
- Server: no safeguard stop, 0 containment violations, scope peak 1,079 MiB, nothing left after the stop.
- The runner was not running when A1 started (its status read `stale`); the operator started it afterwards.
- The client log is pending from the operator.

**Host reproduction.** Loopback only, release defaults, the session's viewport and HELLO values. Diagnostics ran
outside the production code. Live sites change between loads; each result describes one load.

| id | observed | root cause (host evidence) | class | proposed severity |
|---|---|---|---|---|
| A1-01, A1-02 | g1 articles: large grey image areas, captions present | Images not loaded at capture time. Eight feed images get their source from the site's script only when scrolled into view: the crop is the site's grey placeholder (203, 203, 203). Five native `loading="lazy"` thumbnails were never fetched (black crops). The server registered every image: no placeholder, nothing dropped, image budget 2 % used. | defect, server (image acquisition) | release-blocking |
| A1-03 | Wikipedia Goldbach: comet graph missing, letter image shown | Native lazy loading: Chromium fetched only the images within its load distance of the viewport (y = 257 to about 3,250); the comet at y = 4,082 was not loaded, and its crop is blank. The capture does not scroll. | the same defect | release-blocking |
| A1-04 | Wikipedia list of unsolved problems: 60 s deadline passed | Convert stage, `Page.captureScreenshot` with `captureBeyondViewport`. On this page (39,686 px tall, 13,641 elements) one 200x100 capture took 154 s. Scrolling the band into view and capturing without that parameter took 31-244 ms. The deadline, watchdog and error document worked as designed. A second click at 35 s abandoned and restarted the request, as designed. | defect, server (capture method) | release-blocking |
| A1-05 | YouTube: internal error | The capture's font-mapping script calls `el.style.setProperty` on every element, in the page's own JavaScript world. YouTube's `yt-attributed-string` element overrides `style` and returns a Symbol, and the exception aborts the whole capture. In an isolated world (`Page.createIsolatedWorld`), no element shows this. | defect, server (capture robustness against page-controlled properties) | release-blocking |
| A1-06 | ManualsLib: security verification without usable interaction | HTTP 403 with a Cloudflare managed challenge. Its script host resolves only to IPv6, and the server host has no IPv6 route, so the challenge cannot run there at all. Where it can run, it needs interaction inside a frame, and frames are not shown. | website-side; environment; architectural limitation | not blocking |
| A1-07 | Google: "unusual traffic" | Google's bot detection (`/sorry/`) refuses the honestly identified headless client (D-007). Solving it needs interaction inside a frame. | website-side; architectural limitation | not blocking |

**Further observations (not reported by the operator).**
- **X1.** The Mathematics page is cut off at the client's document budget (838,860 cost units; 27,206 of about
  32,600 px).
  - The client says so only in the transient "Done" status: "(shortened by the server to fit this client)". The
    next status message replaces it, and nothing lasting shows it.
  - Corrected 2026-12-16 (§11.16): the original text said the client gave no sign at all. Also,
  19 of its 23 images were not loaded at capture time (the A1-03 cause).
  - The budget is a known limit (§9.8).
  - The missing indication is a client usability defect, not blocking.
- **X2.** A typed address was joined to the end of the previous long URL (`www.duckduckgo.comeGK7...`). Focusing
  the address bar with the mouse does not select its text; only Alt+D and F6 do. This is a probable usability
  defect, not blocking, and the operator is to confirm what was done.
- **X3.** `server/tests/compare.py` fails with `'Session' object has no attribute 'policy'`. This is a test-tool
  defect.

**Not a common cause.** A1-01 to A1-03 share image acquisition (lazy loading). A1-04 (capture method) and A1-05
(script robustness) are separate. A1-06 and A1-07 are refusals by the sites.

**Proposed corrections (not implemented; for the operator's review).**
- **C1, lazy images.**
  - Before the capture, mark lazy images eager and wait for them, for at most 3 s.
  - If image boxes are still unloaded, make one bounded scroll pass: steps of one viewport height, limited to the
    page height measured before the pass (so an endless feed is not followed), at most 3 s; then return to the top
    and wait again, for at most 3 s.
  - An image still unloaded at capture is sent as a placeholder, not as a crop of the site's empty box.
  - Host trial: g1 unloaded images 13 → 1 (+2 s); Goldbach 1 → 0 (+34 ms); Mathematics 19 → 0 (+289 ms).
- **C2, capture method.**
  - Scroll each band into the viewport and capture it without `captureBeyondViewport`. Bands are at most one
    viewport high.
  - Fixed and sticky elements are excluded from the crops.
  - Each call has a time bound.
- **C3, capture scripts.**
  - Read `style` through the native accessor of the HTML, SVG or MathML element prototype. Guard each element, so
    that a failure skips that element only.
  - Then move the capture scripts into an isolated world.
- **C4, client (not blocking).**
  - A status message when a document is TRUNCATED.
  - Select the address bar's text when it gets the focus.
- **X3.** Repair `compare.py`.

**Regression tests proposed.** Local test pages, no live sites in automated tests.
- C1:
  - native lazy images 5,000 px and more below the fold;
  - images whose source is set by an `IntersectionObserver`;
  - a page that appends content on every scroll (the bound holds);
  - each image's crop is checked to be non-uniform and to match the source pixels.
- C2:
  - the gallery and mask scenes give the same pixels as the current method;
  - a page with a fixed header and a sticky header shows no header inside image crops;
  - bands taller than the viewport;
  - a tall page with many elements completes within its time bound.
- C3: elements whose `style` getter returns a Symbol, `null` or `undefined`, and a form with an input named `style`.
  The page converts, and there is no internal error.
- C4: host tests of the status text and the selection.
- After the corrections, the A1 addresses are rechecked on the host, then on the P233 by the operator.

**Interaction reassessment.** It is reported to the operator separately, as a proposal. It is not decided here.

### 11.16 G10 remediation: C1 to C4 and X3 (2026-12-16, D-191)

**Operator decision.**
- The A1 classifications are accepted. A1-01 to A1-05 are release-blocking defects.
- C1 to C4 and the X3 repair are authorized.
- G10 stays open and the release stays on hold.
- Page interaction (I1 to I3) becomes milestone D9, before final acceptance. Its design is in
  `docs/d/D9-INTERACTION.md`, for review.
- No physical jobs in this step.

**Corrections implemented** (server `browsing/convert.py`, `browsing/bitmaps.py`, `browsing/worker.py`; client
`src/uitext.c`, `src/addrsel.c`, `src/main.c`, `src/doc.c`; `server/tests/compare.py`):
- **C1, lazy images.** Before the snapshot:
  - `loading="lazy"` images are made eager and waited for, at most 3 s.
  - If an image box of at least 32x32 px is still unloaded, or holds a placeholder (at most 2 px natural size, or a
    `data:` source), one scroll pass is made. It moves one viewport height per step, for at most 60 steps and 3 s,
    and stops at the page height measured when it started, so a feed that grows as it is scrolled is not followed.
    The scroll position is then restored.
  - The images are made eager again and waited for, at most 3 s.
  - The total is at most 9 s, and less when the request's 60 s deadline is nearer: 20 s are kept for the rest of
    the request. The 60 s deadline is unchanged.
  - An `<img>` still unloaded at the snapshot is marked. Its box becomes an `UNAVAILABLE` placeholder instead of a
    crop.
- **C2, viewport capture.**
  - Image boxes are captured in tiles of at most one viewport. Each tile is scrolled into the viewport and captured
    without `captureBeyondViewport`.
  - A fixed or sticky element is made transparent (inline `opacity: 0 !important`) while a tile is captured, if it
    did not cover that area at the snapshot's scroll position. Its previous inline value is then restored.
  - Each tile checks the request deadline (3 s margin). A tile slower than 5 s stops further capturing; boxes
    already complete keep their pixels.
  - Scroll position and overlays are restored in every case.
  - The former method stays as a per-tile fallback where the page cannot scroll to a box.
- **C3, page-controlled properties.**
  - The capture scripts read and write `style` through the native getters of the `HTMLElement`, `SVGElement` and
    `MathMLElement` prototypes, and the native `setAttribute` and `setProperty`.
  - Each element is guarded on its own: its failures are counted (`read_failed`, `style_failed`) and skip that
    element only.
- **C4, client.**
  - The connection indicator adds "page shortened" ("Page shortened" alone) while the document shown is TRUNCATED
    or incomplete.
  - The address bar selects all of its text when it receives the focus: from the keyboard, as before, and from the
    click that gives the focus, unless that click drags a selection. Clicks in a bar that already has the focus
    are not changed.
  - The decisions are a portable module, `src/addrsel.c`, tested on the host.
- **X3.** `compare.py` sets the session's encoding policy.

**Found by the recheck and corrected in this step: A1-05's second cause.**
- Once the capture no longer failed, YouTube converted to an empty document: 0 objects, 134 clipped out.
- Its `body` is 0 px high with `overflow: auto scroll`, and its content is in a block child.
- By CSS overflow viewport propagation (CSS Overflow 3 §3.3), the body's overflow belongs to the viewport when the
  root's is `visible`, and the body's used value is `visible`. The converter applied it as a clip of height 0.
- The root element, and the body when the root's overflow is `visible`, now never clip.
- Regression test: `viewport-overflow.html`. It fails without the correction.

**Host regression.**

| suite | result |
|---|---|
| `server/tests/test_g10.py` (11 tests, local pages) | OK. Covered: native lazy images far below the fold; `IntersectionObserver` images, one starting with a placeholder; an image without a source; an image that loads after the time given (placeholder; acquisition within its bound); an endless feed (not followed); scroll restored; viewport method identical to the former method in every image key (fidelity page, gallery set 1); fixed and sticky elements absent from crops and their style restored; capture stopped by the deadline and by a slow call, completed rows kept; a 4,000-row page; `style` getters returning a Symbol, `null`, `undefined`, and a form input named `style`; viewport overflow; the compare tool's session |
| full server suite | 274 of 275 OK in the first run. The failure was `test_consistency`, whose page moved its layout only on a viewport resize, which the former method caused. The page now also moves on its first scroll, with its image below the first screen: the D-118 recapture is exercised again and passes. Rerun after the YouTube correction: 276 of 276 OK. |
| client `make check` | OK: `uitext` 128 checks (truncation indicator combinations), `test_addrsel` 10 checks (focus by click, by keyboard, dragged selection, clicks while focused, focus lost), 486/387 instruction allow-list, imports. |

**Candidate.** `client-win32/build/turbo-mmx/SPLITWEB.EXE` changes from `822b754d4ff68ea7` to `dec0466940e18519`
(SHA-256 prefix), 477,696 bytes. It has not been run on hardware.

**Real sites, host recheck** (loopback, release defaults, check.py at the A1 HELLO values: 1004x634, RGB565, image
budget 19,974,144, document budget 838,860; one load per address; live sites change between loads):

| address (A1 finding) | A1 | recheck |
|---|---|---|
| g1 home (A1-01) | grey and black image areas | 8 images made eager; 0 unloaded at capture; 53 bitmaps; 11.9 s |
| g1 article, RS (A1-02) | grey image areas | 8 made eager, scroll pass 26 steps 2.3 s; 0 unloaded; 22.9 s (A1: 8.7 s) |
| g1 article, RJ (A1-02) | grey image areas | scroll pass 35 steps 3.1 s; 0 unloaded; 15 bottom images `UNAVAILABLE` (below); 29.5 s (A1: 10.4 s) |
| Goldbach's conjecture (A1-03) | comet graph blank | 0 unloaded; 4.4 s |
| Mathematics (X1) | 19 of 23 images unloaded; TRUNCATED | 0 unloaded; TRUNCATED at the same budget (27,206 px); 10.2 s |
| List of unsolved problems (A1-04) | 60 s deadline passed | document sent in 14.2 s: 34 tiles in 3.2 s, TRUNCATED at the document budget |
| YouTube (A1-05) | internal error | home page shown (masthead, guide, prompt; 11 bitmaps) after the overflow correction |
| ManualsLib (A1-06) | challenge | the challenge page again (a site refusal) |
| Google search (A1-07) | `/sorry/` | `/sorry/` again (a site refusal) |
| Google home, DuckDuckGo, Wikipedia portal, Desargues, the comet file page, Uncle Petros, `wikipedia.org/math` (the site's 404 page), `en.wikipedia.org/wiki/math` (redirected to Mathematics) | shown | shown, 0 unloaded at capture |

- check.py found 0 protocol problems on all 17 addresses.
- No capture stopped, no capture failure, nothing dropped, and every page well within the 60 s deadline.
- Scope peak 1,407 MiB, all 17 addresses in one server.

**Remaining missing images, explained.**
- **15 images at the bottom of the RJ g1 article.**
  - The bounded scroll pass let the site load its own sections below the article: the page grew from 15,608 px in
    A1 to 21,461 px, and the bitmaps from 27 to 365, 329 of them glyphs.
  - The last 15 image boxes passed the per-document capture limit (8 Mpx, D-137 U6 C3). They are sent as
    `UNAVAILABLE` placeholders: explicit, not a blank crop.
  - This is a known bound, not a C1 defect.
- **TRUNCATED pages** (Mathematics, the unsolved list). Nothing below the document budget's cut is sent. This is a
  known bound (§9.8), now shown by the indicator.
- **Frames.** g1 pages have 30 to 56 frames (advertising, embeds). Their content is not shown, an architectural
  limitation.
- **Lazy-loading leftovers.** None at capture on the 17 addresses.

**Residual found by the recheck: R1, the site reacts to the capture's scrolling.**
- The viewport method scrolls the page, and sites react to scrolling: sticky headers appear, feed and
  `IntersectionObserver` sections load. The former method did not scroll.
- The D-118 layout check then captures again:
  - in A1, 1 of 19 documents was captured again and none still changed;
  - in the recheck, 8 of 17 were captured again and 4 still changed after the second capture (DuckDuckGo, g1 home,
    the RS article, the unsolved list). For those 4 the server logs "its bitmaps may not match its text".
- One-time reactions (Wikipedia's sticky-header icons) settle on the second capture. Continuous ones (feeds) do not.
- The recapture also accounts for much of the longer g1 times above.
- Freezing page scripts during the tiles was probed on a local page:
  - `Emulation.setScriptExecutionDisabled` is stable in `browser_protocol.json`;
  - without it, the page's scroll handler and observer fired and the page grew;
  - with it, the capture's own frame-synchronized scroll wait never completed.
  - A freeze therefore needs a scroll and wait done outside page scripts. It is not implemented.
- Classification proposed: a fidelity defect introduced by C2 on pages that react to scrolling, to be corrected
  before the repeat of G10. Its extent on screen (how many crops actually differ) has not been measured.

**C3, isolated-world evaluation** (local pages, the capture scripts run unchanged in the main world and in a world
from `Page.createIsolatedWorld` through `Runtime.evaluate`):
- Without page tampering, the outputs are identical on the hostile, lazy, overlay, fidelity and tall pages (timings
  aside).
- With tampering (`querySelectorAll`, `getBoundingClientRect`, `getComputedStyle` and `setAttribute` replaced on
  the prototypes, `complete` redefined):
  - the main world returns empty results **silently**: no fonts mapped, no lazy images found, no overlays found;
  - the isolated world is unaffected.
- Creating the world costs 2 to 26 ms per document.
- Needed: one world per document, recreated after each navigation. Argument passing moves from Playwright's
  `evaluate` to JSON in the expression, at 25 call sites.
- Conclusion: it can be introduced safely. Proposed for the operator's approval, at the latest at the start of
  D9, where interaction makes it necessary (`docs/d/D9-INTERACTION.md` §4.6).

**X2, more evidence (operator action still unconfirmed).**
- The appended text, `eGK7iidk…F644b`, is the end of the Google `/sorry/` address shown just before.
- The start of that long address was replaced by the typed one, and the end, beyond the field's visible width,
  remained. The next attempt left one character (`…duckduckgo.come`).
- This is consistent with a selection covering only part of the text. The operator's exact action is not assumed.
- With C4, a click that gives the bar the focus selects the whole address.

**Status.**
- G10 open; release on hold.
- Next steps:
  - the operator reviews these results, R1 and the D9 design;
  - R1 is corrected or accepted;
  - D9 is implemented after approval;
  - G10 is repeated (A1 to A3) with the new candidate.

### 11.17 R1 corrected; capture scripts in an isolated world; D9 design approved with corrections (2026-12-16, D-192)

**Operator direction.**
- The C1 to C4 and X3 host results are accepted provisionally. Physical validation stays pending.
- G10 and the release stay on hold.
- A1.LOG and the exact X2 operator action are still awaited; no cause is assumed for X2.
- Authorized: correct R1; adopt isolated-world execution for the capture scripts; separate lazy-image acquisition from
  the consistent capture; bound every capture call; restore the page's state on every exit; never combine
  inconsistent geometry and bitmaps.
- The D9 decisions are approved with specification corrections; protocol 0.5 is drafted and stops for review.
- No physical jobs.

**Freeze probes (local pages, host).** Two ways to stop the page during the capture were probed, and both were
rejected:
- **`Emulation.setScriptExecutionDisabled`** (stable).
  - While it is on, the capture works: evaluation in both worlds, a synchronous `scrollTo`, layout metrics and
    screenshot pixels all match.
  - After it is turned off, the page's self-rescheduling `requestAnimationFrame` loops and `setTimeout` chains never
    run again.
  - Scroll, IntersectionObserver and MutationObserver deliveries made during the freeze are lost.
  - The page is left broken.
- **`Page.setWebLifecycleState` frozen** (experimental). It had no effect on a visible page: timers and observers
  kept running.
- **Capturing outside the viewport without `captureBeyondViewport`** (a clip alone, or a device-metrics override)
  returns white: the area is not rasterized.

**Correction: verify, do not freeze** (D-192 items 2 to 6).
- **Owners.** Each bitmap names its owner, the snapshot node whose box it crops. Owners are resolved from the
  snapshot's backend node ids into the capture's isolated world.
- **Check.** Each tile's owners are measured just before and just after the screenshot.
- **Which reference holds.** The question was how often an owner's live box equals its snapshot box at the
  snapshot's scroll. Measured on the fidelity, overlay, Goldbach and g1 home pages:
  - text nodes and replaced elements: 100 %;
  - other elements: 88 % to 97 % (pseudo-elements and off-screen boxes).
  - When an owner of the latter kind differs from its snapshot box, it is checked against its live box measured at
    the start of the capture, and only if the page's layout key is unchanged since the snapshot.
- **Relocation.** A moved owner is captured again where it stands only if it kept its size and was seen at one
  position only, and all owners of the bitmap moved by the same offset. It is checked there before and after its tile.
- **Fallback.** Otherwise there is one recapture, then an `UNAVAILABLE` placeholder.
- **Bounds.** `captureBeyondViewport` is gone from production. A box the page cannot be scrolled to is a placeholder.
  Every step checks the request deadline.
- **Acquisition first.** C1 runs once per load, then the layout is settled (at most 1 s) before the snapshot. A
  recapture does not acquire again.
- **Isolated world.** All capture scripts, and the worker's settle after a viewport change, run there.
- **Found by the suite and corrected.**
  - A CDP-session command to a renderer that the watchdog has ended never receives an answer. Playwright fails only
    its own calls in that case.
  - A tab whose renderer ended is now closed at once, which ends such commands with an error.
  - Without this, the deadline test sent no document at all for a page whose script never yields.

**Host regression.**

| suite | result |
|---|---|
| `server/tests/test_g10.py` (18 tests; 7 new) | OK. New, all on local pages: <br>• a scroll-reactive page with a fixed bar and a sticky line; blocks inserted on the first scroll and when an image comes into view; no crop of the wrong place, all six images correct in the second capture, overlay styles restored; <br>• a page that keeps moving every 200 ms: every crop sent is the image itself, the others are placeholders; <br>• a growing feed: all owners verified; <br>• prototype tampering: the scripts' results are unaffected (isolated world); <br>• a failure injected in a tile: scroll, styles and the world's state restored; <br>• a box the page can no longer be scrolled to: a placeholder; <br>• a title bar 4.4 px shorter while scrolled: every image relocated, pixel-exact, no placeholder. <br>None of these tests calls `captureBeyondViewport`. |
| mutation checks | Verification disabled: the reactive and moving tests fail. Relocation disabled: the relocation test fails. |
| full server suite | 283 of 283 OK. An earlier run found the deadline regression above, and a test still asserting the removed whole-document layout check (now asserting owner verification). |
| client | no client change in this step |

**Real sites, host recheck** (the 17 A1 addresses, loopback, release defaults, check.py at the A1 HELLO values; live
sites change between loads; seconds per address, from request to end of document):

| address | D-191 recheck | R1 without relocation | R1 final | final: placeholders and verification |
|---|---|---|---|---|
| Google home, Google search (`/sorry/`), Wikipedia portal, `wikipedia.org/math`, comet file page, YouTube, ManualsLib | 1.6 to 4.4 | 1.5 to 6.2 | 1.4 to 4.3 | none |
| DuckDuckGo | 5.0 | 5.3 | 5.3 | 8 `UNAVAILABLE`: owners still moving after the recapture |
| g1 home | 12.4 | 13.8 (45 placeholders) | 11.3 | 1 placeholder (page shrank while scrolled); 6 relocated |
| g1 article, RS | 23.5 | 19.3 (9) | 20.8 | none; one recapture |
| g1 article, RJ | 30.2 | 17.9 (23) | 21.0 | 7 `UNAVAILABLE`: images still unloaded at capture (C1 bound, not R1); one recapture |
| `en.wikipedia.org/wiki/math`, Mathematics | 10.8, 10.7 | 17.1, 10.6 (32 each) | 8.4, 8.4 | none; 66 relocated each |
| Goldbach's conjecture | 5.0 | 4.9 (13) | 6.2 | none; 31 relocated |
| Desargues, Uncle Petros | 2.1, 2.5 | 2.7, 2.6 (5, 3) | 2.5, 2.4 | none; 5 and 11 relocated |
| List of unsolved problems | 14.9 | 15.9 (324) | 22.3 | none; one recapture, then 442 relocated, 85 tiles |

- check.py found 0 protocol problems on all 17 addresses in both runs. No deadline passed, no watchdog action, no
  internal error.
- Recaptures:
  - D-191: 8 of 17, of which 4 still changing;
  - R1 final: 5 of 17, of which 1 still changing (DuckDuckGo). Its moving bitmaps are placeholders, not crops of
    another layout.
- Total for the 17 addresses: 138.3 s (D-191) and 129.7 s (final).
- The unsolved list is slower: 14.9 s became 22.3 s, from one recapture and a relocation pass over 442 formulas. It
  is still within the 60 s deadline.
- Scope peak 1,328 MiB.
- **Cause of the relocations.** Wikipedia's page title bar is 44 px high at the top of the page and 39.6 px while it
  is scrolled. Everything below it stands 4.4 px higher in every scrolled tile, in every capture alike.
  - Without relocation this turned up to 324 bitmaps per page into placeholders.
  - With the D-191 method they had been crops 4.4 px off.

**D9.** The eight decisions of `docs/d/D9-INTERACTION.md` §8 are approved with the review's corrections, recorded
there. `docs/d/D9-PROTOCOL-0.5.md` is the normative draft, with 12 draft vectors in `protocol/vectors-0.5/` (all
assembled and checked with `vecasm --check`; expected results in `EXPECTED.md`). Not implemented: it stops for
protocol review.

**Status.**
- G10 open; release on hold.
- Physical validation of C1 to C4 and R1 pending: the candidate executable is unchanged since §11.16, as this step
  changed the server only.
- Still awaited from the operator: A1.LOG and the exact X2 action.
- Next: protocol review of the 0.5 draft, then the D9 implementation, then G10 again (A1 to A3).

### 11.18 R1 accepted on host evidence; protocol 0.5 draft revised before freezing (2026-12-16, D-193)

- **Accepted:** R1 and isolated-world execution, on the host evidence of §11.17.
  - Physical validation stays pending until D9 is complete.
  - G10 stays open and the release on hold.
- **Kept as documented limitations** (§11.17):
  - bitmaps still moving after the recapture are placeholders (DuckDuckGo: 8);
  - boxes the page can no longer be scrolled to are placeholders (g1 home: 1);
  - images still unloaded at capture are placeholders (C1 bound; g1 RJ article: 7);
  - the relocation pass costs time on long pages (the unsolved list: 22.3 s).
  - No further capture optimization or real-site campaign is made now.
- **Protocol 0.5.** The draft and its vectors were reviewed before freezing, on bounded pending interactions,
  sequencing and completion, races, text-entry invalidation, encoding and confidentiality, client memory, and the
  feature disabled. The findings and corrections are in `docs/d/D9-PROTOCOL-0.5.md` ("Review before freezing") and
  D-193.
- **Draft vectors.** There are now 15.
  - All pass `vecasm --check` (assembly validity).
  - Their document costs and object counts were recomputed from the assembled bytes.
  - Decoder conformance is not verified: no 0.5 decoder exists. `protocol/vectors-0.5/EXPECTED.md` states this.
- **Pending from the operator:** review of the revised draft and of `EXPECTED.md`; A1.LOG; the exact X2 action.
- **Not done:** no implementation, no physical job, no production change.

### 11.19 G10 browsing accepted with limitations (2026-12-18, D-208)

**Operator decision.** G10 browsing is accepted with the documented limitations below. It was accepted after the
resumed sessions of `docs/d/D9-INTERACTION.md` §10.1, the last on 2026-12-18. That session used the opt-in headed
backend (D-206), the Pentium MMX 233 at 1024x768, 16 bpp, and the executable measured for D-203 (SHA-256 prefix
`1fccf1327f74b617`). Sites: CNN, DuckDuckGo, Google and G1. No Chromium optimization and no further real-site
campaign takes place before the release.

**Session evidence (server log and resource samples; the operator's observations are the acceptance).**
- 1 session, 17 documents, 10 interactions:
  - results: NAVIGATED 5, REFRESHED 4; the last one was abandoned when the client closed, as specified;
  - no internal error;
  - the D-207 recovery was not needed;
  - no containment violation;
  - nothing left after the stop.
- Interaction order checked in the log:
  - each request names the latest revision;
  - revisions only increase (2 to 17);
  - each result carries the revision of its own document;
  - late recaptures come only after results, and a request cancels a pending one.
- G1: normal browsing (operator). The missing advertisements were received positively by the operator; why each one
  was missing was not examined.

**Limitations (accepted, not blockers).**
1. **Resource peak after CNN's cookie consent (headed backend).** Accepting the consent banner made CNN reload. Within
   about 6 s:
   - renderer processes rose from 3 or 4 to 55, and all processes from 17 to 77;
   - the session's scope rose from 1.13 to 2.06 GiB, with a peak of 2.15 GiB.

   It then stayed at about 44 renderers and 2.0 to 2.15 GiB while on CNN, and fell on leaving the site (8 to 12
   renderers on G1). The memory controller never throttled the scope. The rise is consistent with the third-party
   frames that a consented page loads: the renderer count follows site-isolated frames, and the network guard logged
   advertising and user-sync hosts at the same time. This is a correlation, not a proof. The growth is not classified
   as a leak: it reached a stable plateau and was released. The first resumed session's stop at a 2 GiB test limit is
   consistent with the same action. Headed sessions therefore run in a 3 GiB test scope after a host memory check;
   that scope is a test environment, not a product requirement. Lifecycle management is a post-release direction
   (`docs/ROADMAP.md` section G).
2. **CAPTCHA and bot verification.** Search submission works on DuckDuckGo and Google, but their verification controls
   are neither shown nor operable.
   - Frame content is not shown at all: the server converts only the main document, and an iframe's box arrives as
     an empty area, at most with its border, with no bitmap. *Corrected 2026-12-18: the original text said iframes
     were non-interactive bitmap fallbacks, which the server never implemented (`docs/ROADMAP.md` section H).*
   - Frame interaction and CAPTCHA-specific mechanisms are excluded (D-191, D-193).
   - Identity stays honest (D-007), and nothing tries to pass a challenge.

   Google answered the search with its verification page, captured with no control and no bitmap at both captures, 2 s
   apart. Frame content is never converted, so a widget inside a frame is blank whether or not it had loaded.
   *Corrected 2026-12-18: the original sentence assumed an iframe bitmap fallback that does not exist.*
   DuckDuckGo answered with a small page of 11 controls; whether it was its challenge page, and where the controls
   were, cannot be told from the server log.
3. **Navigation latency on heavy pages.** From receipt of the request to its result:
   - CNN consent reload: 42.6 s. About 28 s of it was waiting for the new load and network idle while third-party
     connections timed out or were refused by the guard; then a capture, and a second capture because the layout
     changed.
   - CNN article: 11.0 s.
   - G1 article: 25.1 s; G1 refreshes after clicks: 5.7 to 11.3 s.
   - Searches: 1.7 s (DuckDuckGo) and 2.5 s (Google).

   The operator perceived about 15 s for the consent action; the difference from the server's measurement is not
   explained.
4. **Earlier limitations stand.** Those of D9 (`docs/d/D9-INTERACTION.md` §9), D-206 (no universal website
   compatibility; deployment under SSH or a service manager not verified) and D-207 (a replacement with none of its
   three signs is not detected).

**Not covered by this acceptance.** The manual display checks of §6.2 (§11.20, item M) and D8.8.

### 11.20 D8.8 final validation plan (prepared 2026-12-18; awaiting the operator's approval)

**Candidate.**
- **Client:** the executable measured on the Pentium MMX 233 for D-203 (`1fccf1327f74b617`, source revision
  `d229243`, package `d22924394a9d`). Since that revision, nothing under `client-win32` has changed except the host
  tool `tests/realsite.py`, and nothing under `libsplitweb`, `protocol`, `refclient` or `third_party` has changed.
  D8.8 does not rebuild it for release unless a check fails. A toolchain change means a new build and a new physical
  validation (`docs/RELEASING.md` §1).
- **Server:** `main` at the commit that closes D8.8. The default backend is the headless shell; the headed backend
  stays opt-in (D-206).

**M. Deferred manual display checks (D8.3, D-176; §6.2, blocks A2a, A2b and A3 of §11.14).** These were not run
in D8.7. G10's acceptance covers browsing in the release default mode (1024x768, 16 bpp), the maximized window
and direct-colour quality as seen there. Still open:
- **A2a, 640x480 at 16 bpp:** usability of the navigation controls, address bar, menus (mouse and Alt keys),
  Settings, the Connection dialog, the viewport, and scrolling with the bars and the keyboard.
- **A2b, 640x480 at 256 colours:** indexed-colour quality compared with A2a on the same pages, and a short usability
  recheck.
- **A3, 16 colours:**
  - `TC16` through the runner: classification, indicator, drawing, scrolling and open/release cycles, with heap and
    GDI checked at exit;
  - the production client started by hand: the start-up warning box and its text, and the "Unsupported display"
    indicator.
- **End:** the return to 1024x768, 16 bpp. The indicator clears, with the status message, or after the reboot.
- **Window handling:** manual resizing, and restoring from maximized. A1 records the maximized window only.

The display-mode changes and reboots are the operator's. The runner jobs (identity checks and `TC16`) need the
operator's authorization for the physical session. The operator may instead accept any item as an untested limitation
for the release.

**H. Host checks on the candidate (`docs/d/D7-CLOSURE.md` §10; `docs/RELEASING.md`).** Each runs one at a time, in a
2 GiB scope where it is memory-heavy, with its peak RSS recorded.
1. **Client** (`client-win32`): `make check` for `turbo-mmx`, `turbo` and `ijg`:
   - imports against the Windows 95 list;
   - the 486/387 instruction baseline (D-064);
   - the embedded notices (`tests/check_exe.py`).

   The candidate executable is checked as well as any rebuild.
2. **libsplitweb:** tests, the ASan/UBSan build, the protocol vectors and the differential, all with 0 failures.
3. **Server:**
   - the full suite on the default backend;
   - the headed suites (`SPLITWEB_TEST_BROWSER=headed`, and the real-Xvfb tests with `SPLITWEB_TEST_REAL_XVFB=1`);
   - `check_sandbox` on both backends.
4. **Protocol:** the vectors and `vecasm` checks, and the reference client against the vectors.
5. **Licensing:**
   - `reuse lint` over the whole candidate. It has not run since `6f25c2b`. Installing `reuse` locally needs the
     operator's approval (D-188).
   - A licence scan of the source files changed since the D7 review's scan.
   - `THIRD_PARTY.md` checked against the link map and the package contents.
6. **Release procedure:** the `docs/RELEASING.md` checklist:
   - toolchain identity and provenance level;
   - link evidence (the map and its time stamp);
   - the embedded notices and Help, About;
   - package contents with SHA-256 sums;
   - a sanitized example configuration with no home page.
7. **Privacy and leak scan:** the tracked tree, the package and the release notes. No paths, user names, addresses,
   host names or share names.
8. **Release notes (draft only):**
   - protocol 0.5 compatibility;
   - supported hardware and the configurations not physically validated (§11.6);
   - the accepted limitations of §11.13, §11.19 and D-188;
   - the containment caveat for deployments (`docs/RUNNING.md` §5.8);
   - the opt-in headed backend and its requirements (§5.9 there).

**Out of scope.** No Chromium memory optimization, soak campaign or real-site campaign (§11.19). Nothing is published,
tagged or pushed, and no remote, release or pull request is created, without the operator's explicit authorization.

**Output.** A D8.8 report in this document, with each check's result, its peak resources, and the package hashes.
Then the operator's decision on the release.

**Decisions needed from the operator.**
1. Whether block M runs before the release, and when; or which items are accepted as untested limitations.
2. Approval to install `reuse` locally for H5.
3. Whether the release packages include the default backend only, or document the headed backend as an option.

### 11.21 D8.8 results (2026-12-18; host results accepted; block M passed; preview package made)

**Candidate (D-209).** The executable measured on the Pentium MMX 233 is the release executable, unchanged and not
rebuilt:
- SHA-256 `1fccf1327f74b617045eb03361bc955313196857005234023f19e5216e737068`, 501,760 bytes;
- PE time stamp 2026-12-16 21:17:51 UTC;
- source revision `d229243`, `JPEG=turbo-mmx`.

Its build record is kept read-only outside Git: the executable, the original link map (same time stamp), the 84
objects, the package built from it, banners, check output and `SHA256SUMS`. The release commit is recorded
separately. It differs from `d229243` only outside the client.

**Host checks (accepted by the operator).**

| Check | Result |
|---|---|
| H0 candidate | Only `client-win32/tests/realsite.py` changed in the client, library, protocol, reference-client and `third_party` trees since `d229243`. The candidate package's files match their sums, except the G10 copy's LAN INI, which is not shipped. |
| H1 client | `make check` passed for `turbo-mmx`, `turbo` and `ijg` (peak RSS 409 to 424 MB). `check_exe.py` passed on the candidate with its original map: all 113,243 instructions on the 486/387 allow-list, MMX regions and notices correct. |
| H1b reproduction | A rebuild of `d229243` with the same toolchain gave the same size, and only the 3 bytes at offsets 0x78 to 0x7A (the PE TimeDateStamp) differ. The PE checksum is 0 in both. The map differs only in its creation and link-time lines. The build is reproducible apart from linker time stamps. |
| Toolchain | Archive SHA-256 verified; the 7 installed files used are byte-identical to it. Provenance level: dated-release match. |
| H2 libsplitweb (`turbo-mmx`) | Tests 368,595 passed and 0 failed, and the same under ASan/UBSan (peak 796 MB). The differential gave 14,472 equal outputs out of 14,472. These counts are above D7's because of protocol 0.5 (D-194). |
| H3 server | Default backend: 390 OK, 6 skipped. Headed backend: 390 OK. Headed with real Xvfb: 390 OK, 0 skipped. `check_sandbox` passed on both backends. Nothing was left after the runs. |
| H4 protocol | `vecasm --check`: 96 vectors, 0 stale. The reference client matches all 96, and its 99 unit tests pass. |
| H5 licensing | `reuse lint` compliant, 907/907 (REUSE 6.3.0 in a separate local tools environment). ScanCode on the 133 files changed since `6ee7c29` and on the package found only the known notice strings. `check_package.py` passed, rejecting 16 of 16 defective copies. `THIRD_PARTY.md` runtime module count corrected to 109. |
| H6 release checklist | Satisfied, with these open items: the release notes (draft `docs/RELEASE-NOTES-0.5-A.md`); the independent backup on another device (`docs/RELEASING.md` §7), deferred by the operator, with the verified local build record kept; and `make -C third_party verify`, run on 2026-12-18: all vendored files match their upstream and configuration hashes. |
| H7 privacy | The tracked tree and the package are clean. The candidate's LAN INI is excluded from the release, which ships the sanitized `client-win32/release/SPLITWEB.INI`. The one `scene.invalid` string in the executable is the accepted exception of D-209 and `docs/RELEASING.md` §9. |

**Block M (deferred manual display checks).** On the P233 with the candidate executable and local fixtures only (no
server, no real sites):
- **1024x768, 16 bpp:** identity check ok.
- **640x480, 16 bpp (A2a):** identity check ok. The operator found the menus (mouse and Alt keys), Settings, the
  Connection dialog, scrolling on `tall`, and the pages `text`, `images-rgb565`, `images-pal8`, `codecs` and
  `workload.invalid/sites8` working and fast. The window, 640x452, fits the work area. Client log: RESULT ok, memory
  controller NORMAL.
- **640x480, 256 colours (A2b):** identity check ok. Identity palette from the halftone palette, all 256 colours
  exact. The operator found everything working on the same pages, colours included. Client log: RESULT ok.
- **16 colours:** `TC16` passed physically for the first time:
  - the real mode is classified 640x480 at 4 bits per pixel, outside the scope;
  - the warning text is exact, and the indicator stays visible throughout;
  - the five simulated modes are classified as expected;
  - drawing, scrolling and 10 open/release cycles ran with no heap or GDI growth;
  - at exit, heap 0 and GDI 0.
- **16 colours, client started by hand, and the return to 1024x768:** the operator reports that the remaining
  manual checks passed: the warning box and the "Unsupported display" indicator, pages at 16 colours, the return to
  1024x768 at 16 bpp, and the window resize and restore.
- **Final identity check:** not run on 2026-12-18; the runner was stale after the step 3 reboot, and no job was sent.
  No client log of the steps run by hand reached the host. Both gaps are accepted and stated in the release notes
  (D-210).

The executable's source tree is identical to `d229243` in the client, libsplitweb, the protocol and `third_party`.
It was linked 9 seconds after `24762d3`, which has the same tree there; the commits from `24762d3` to `d229243`
added documentation only, and the candidate package was made at `d229243`. The H1b rebuild of `d229243` matches it
apart from the time stamp. The check for uncommitted changes in `make release` ran when the package was made, not
when the executable was linked.

**Public preview package (D-210).** Made at `44677d5` with `mkpkg.py --source-rev d22924394a9d` from the measured
executable and its original map, not rebuilt: `splitweb-0.5-A-win9x.zip`, 275,075 bytes, SHA-256
`edf5ed156fe8630568177922cd3b663878efefd359d2bbbdde494b5da930f25b`. Final checks:
- `check_exe.py` passed on the executable with its original map;
- `check_package.py` passed on the zip, 10 files, rejecting 16 of 16 defective copies;
- `SHA256SUMS.TXT` verified; made a second time, the zip was byte-identical;
- against the tested package, only `README.TXT`, `NOTICE.TXT` (title), `BUILD.TXT` and `SHA256SUMS.TXT` differ;
- ScanCode on the package: 0 errors; MIT, Watcom-1.0, IJG and Zlib where expected, as for the candidate;
- `reuse lint` compliant, 908/908;
- privacy: no local path, user name, host name or private address in any file; the one `scene.invalid` string is
  the D-209 exception, in the executable only. The zip has no extra fields.

The package and the scan are kept read-only with the build record.
