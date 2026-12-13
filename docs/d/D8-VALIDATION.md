# D8: integrated validation and release readiness

Status: **D8.1 initial stage executed (2026-12-13): G1, G3, G4, G5 met; G2 not met (operator acknowledgement needed for
the heavier pressure job); stopped for review.** Baseline `55717c1` (D7 accepted and closed; decisions through D-170).
D8.2 and later stages have not begun. Plan origin: `docs/d/D7-CLOSURE.md` §8.2, reconciled here with the operator's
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
| D8.7 final checks (new) | §10 of the closure | executable, protocol, memory-safety and licensing checks on the final candidate |

## 2. Release gates and hardware dependencies

| Gate | Stage | Needs | Available now |
|---|---|---|---|
| G1 long-session stability | D8.1 | P233, notebook | yes |
| G2 repeated pressure and recovery | D8.1 | P233 | yes |
| G3 integrated client/server accounting | D8.1 | notebook (planner), P233 (client) | yes |
| G4 mixed codecs engaging the planner pressure rule | D8.1 | notebook, P233 | yes |
| G5 image-heavy reference pages | D8.1 | P233, notebook with Chromium and Internet access | yes |
| G6 connection lifecycle (stale `FD_CLOSE`, handle reuse) | D8.2 | notebook model; P233 | yes |
| G7 minimum resolution; unsupported-mode detection and reporting | D8.3 | P233, **operator display changes** (800x600, 640x480; a 16-colour mode for the detection check if the driver offers one) | on request |
| G8 concurrent-session isolation, gallery workload | D8.5 | notebook | yes |
| G9 final executable, protocol, memory-safety, licensing checks | D8.7 | notebook | yes |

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
16/32 MiB: V measured, IMAGES.md 4.7 updated from measurement, A > 0 at 16 MiB with DEFLATE and JPEG.

**D8.5**: ≥ 4 concurrent sessions with different negotiated limits: each session's U, ids and frees match a
single-session run of the same script; no cross-session image or state; per-session memory released after
termination; peak server RSS recorded; the gallery workload completes within the server's limits.

**D8.6**: a recorded keep/change proposal with measurements; no default changes without approval.

**D8.7**: as `docs/d/D7-CLOSURE.md` §10, on the final candidate.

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
| G2 repeated pressure and recovery | **not met**: 1 genuine cycle of 3 required; host controller tests unchanged (D7.1) | p1, p1a |
| G3 integrated accounting | **met**: 206 / 206 documents (p1, p2) | p1, p2 |
| G4 pressure rule, mixed codecs | **met**: host 2,366 documents; device 25 | H, p1 |
| G5 reference sites | **met** at 8 bpp, default profile | p2 |

Not covered by this stage: 16 and 24 bpp (the display is at 8 bpp; the operator sets modes), sessions longer than
about 4 minutes, real low-memory systems (D8.4).

**Missing evidence for G2.** Genuine device pressure needs `mempress grow 32` (or larger) to approach the VCache
minimum; D7.1 classed that load as needing an operator warning first. Proposal for the next step: one P233 job of
≥ 3 cycles of `mempress grow 32` / release with ≥ 30 s idle after each release, stop conditions as in D7.1 (swap growth
after release, no recovery within 120 s, any FAIL), after the operator acknowledges the load.
