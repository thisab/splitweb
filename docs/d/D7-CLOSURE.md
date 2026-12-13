# D7 closure: consolidated correctness, integration and readiness review

Status: **review complete (2026-12-13); no blocking defect found; D7 accepted and closed by the operator (2026-12-13).**
D8 has not begun. This document consolidates D7. The detailed record stays in `docs/d/D7-INVESTIGATION.md`
(E1-E6), `docs/d/D7.1-MEMORY-CONTROLLER.md`, D-158 and D-163 to D-168. The closure decisions are D-169 (closure,
test correction, measurement validity, display classes) and D-170 (checkpoint F direction).

Evidence tags: **[hw]** Pentium MMX 233, 64 MB, Windows 98 Lite (4.10.2222 A), 1024x768, one display driver;
**[host]** notebook build, test or simulation; **[code]** read from the sources; **[model]** arithmetic on recorded
values. Nothing here is a 486, Windows 95, 16/32 MiB, other-driver, 15 or 32 bpp result.

## 1. Accepted changes

| Item | Decision | Commits | Production effect |
|---|---|---|---|
| D7.1 memory-pressure controller | D-158 | (2026-12-12) | capacity target separated from paging evidence; idle sampling |
| E2 on-demand diagnostic workspace; verifier corrections | D-163 | `c759ddd` `2158e34` `42f9286` | `dibcheck`/`dibmap` storage committed only while they run; jump tables before their jump, sweep restart per module |
| 1a test-mode, log and diagnostic statics on use | D-164 | `9689b8e` | image 901,120 → 741,376 B; log buffer committed when `-l` opens it |
| E1 receive loop | D-165 | `4ba9f1c` `c9c399b` | none: loop retained, moved unchanged into `rxloop.c`; counters only under `perf` |
| E3 codec thresholds | none (unchanged) | - | none: `k=2`, PAL8 `k=4` kept |
| E4 8-bit-only libjpeg-turbo link | D-166 | `871d7b3` | `turbo`/`turbo-mmx` -110,592 B file and image; 19 initialisers fail with `JERR_NOT_COMPILED` |
| E6 RAW ownership and accounting | none (unchanged) | `876d0d9` (test) | none |
| E5 software stretch | D-167 | `a114345` `224f87a` | stretched RGB555, and PAL8 on 16/24 bpp bands, in strips; 11,264 B workspace on use |
| Display support classes | D-168, refined by D-169 | `fc4e580` | documentation only |
| Review correction: TR palette expectation | D-169 | `6ee7c29` | test script only |

## 2. Cross-component review

Reviewed [code] against the recorded decisions: the hard limits negotiated in HELLO, server L2 residency, client L1
residency, RAW ownership, adaptive resolution, candidate-store ownership, D7.1 detection and recovery, decoder
workspace, the E2/1a diagnostic blocks, the E5 workspace, renderer initialisation and display changes, reception,
session end and reconnection. An independent reviewer read the E5 production diff separately (§3).

| Interaction | Finding |
|---|---|
| E5 workspace vs negotiated limits | Taken from the program heap after V (`dwAvailPhys`) is read at session start, released at session end (`doc_release`), on a display change and at exit. It is not image memory (outside A, U, L, W). The fixed term O of the budget (IMAGES.md 4.5) reserves 256 KiB of slack beyond the document budget, band, frames, fonts and GDI; 11,264 B is 4.3 % of it. Since D6.2, E2, 1a and E4 removed 258,048 + 159,744 + 110,592 B of image, and E5 adds 8,192 B of image (the test-command text of `6ee7c29` another 4,096 B). **Covered; A, R, max_encoded, max_decoded and the hard invariants are unchanged.** |
| E5 vs D7.1 controller | The workspace allocator counts `heap_live`/`heap_fail` but does not call `mc_on_alloc_fail` (the library allocator does). A failed 11 KiB request therefore does not escalate the controller; the session falls back to GDI and the next image allocation that fails reports pressure. Consistent with D-167 (outside the controller); theoretical only. |
| E5 vs decoder workspace | Decoding happens in the paint pre-pass; the strip workspace is acquired in the draw that follows. The two can coexist; W is bounded by W_max in the budget, the workspace by O. The perf decode-heap delta brackets the decode only and is not affected. |
| E5 vs RAW, L1, L2, candidate store | The strip path reads the pixels the store hands to the paint (`sw_paint_get`) and never retains, copies or frees them; no ownership changes. E6 (90 host runs) found no RAW accounting defect; RAW stays pinned in L2 and outside the L1 LRU. |
| E5 vs display changes | `draw_display_changed` → `draw_free` (workspace released, `ss_band = 0`) → `draw_init` (5-6-5 checks, then `ss_check` on the new band) → full invalidation. A failed re-initialisation leaves `ss_band = 0`, so every draw uses GDI. |
| E5 vs session end / reconnection | `doc_release` frees the session, its report queue and fonts, then the workspace (state back to "none"); the next session tries once. The `cycle` test requires `heap_live` 0 after release and passes at 8, 16 and 24 bpp [hw]. |
| Visible width vs workspace columns | `clip_of` intersects every clip with the current band, so a draw's visible width never exceeds `G.band_w`, the column count the workspace was sized for. Path selection within a session depends only on the image, its destination size (≤ 32,767) and the display. |
| E2/1a diagnostic blocks | `VirtualAlloc` blocks outside the heap and the controller, reachable only from test-script commands; failure fails the command. `dibcheck`/`dibmap` force GDI during their run. |
| E1 receive slice | Behaviour-identical refactor; host model of Windows Sockets 1.1 notification: 0 stalls, wrong reads or premature ends over 196 schedules per stream and rule; negative controls detected. |
| Reception vs paint | Messages are never handled during a paint (IMAGES.md 4.4); workspace acquisition happens inside the paint and cannot interleave with a registration or free. |
| Stale `FD_CLOSE` | E1's observation stands: a stale `FD_CLOSE` after socket-handle reuse could mark a new connection's peer as closed. Low likelihood, unchanged connection architecture; carried to D8 (§8, M4). |

**Confirmed defects in production code: none.** The one confirmed defect of the review is in a test precondition
(§4.1).

## 3. Software stretch (final committed implementation)

Verified [code, host, hw] on `a114345` + `224f87a`:
- **Eligibility** comes from the band's actual representation at drawing setup: a 16-bit 5-6-5 DIB section with the
  native path verified (D6.1), or a 24-bit BGR DIB section, and `ss_check` passed on that band. Other cases use
  GDI: 15- and 32-bit bands, compatible bitmaps (8 bpp), an unverified 5-6-5 band, a failed or unrun check.
- **Masks, RGB888, 1:1 draws and native RGB565 stay on GDI.** The 1:1 branch precedes the strip branch in `blit_dib`.
  `ss_kind` accepts only RGB555 (16-bit) and PAL8 with the colour table. Masks are composed by the separate mask path.
  RGB888 is never offered by the client; its exclusion is host-tested.
- **Conversions.** 5-5-5 → 5-6-5 with green replication; 5-bit → 8-bit by the replication table (c/31 intensity);
  bit 15 ignored; PAL8 through a 256-entry table rebuilt when the session palette's serial or the kind changes.
- **Packed 24-bit builders.** Four pixels as three little-endian 32-bit words (byte order checked by hand and by the
  host test for every 16-bit value and palette index at each position of rows of 1 to 8 pixels); the byte tail
  covers n mod 4; the PAL8 table's top byte is 0, so the shifted words never carry stray bits.
- **Alignment and aliasing.** The heap block, the column map and the strip start at multiples of 4; strip rows are
  DWORD-padded; the duplicate-row `memcpy` copies between distinct rows of the strip.
- **Arithmetic.** `(2d + 1) sn ≤ 65,533 x 32,767 = 2,147,319,811 < 2^31`; the incremental column map needs one
  correction per step; the strip holds at least one 24-bit row of the band, so `srows ≥ 1` for every visible width.
  2,684,715,011 offsets agree with 64-bit arithmetic [host].
- **Clip-independent sampling, bands and partial repaints.** Offsets are taken inside the image's whole destination;
  scroll-walk and partial-repaint compares are identical at 16 and 24 bpp [hw].
- **Workspace and fallback.** One lazy block per session; failure leaves the session on GDI with no further attempt;
  released at session end, display change and exit; heap balance 0 after injected-failure cycles [hw].
- **Odd-column workaround (D6.1)** remains on the GDI RGB565 stretch branch; at 16 bpp it is engaged and the strip
  check passes with it [hw].

Host [this review]: `make check` for `turbo-mmx`, `turbo`, `ijg`: `test_sstretch` 1,141,512 checks, 0 failures
(ASan/UBSan). No additional physical E5 run was needed.

Independent read of the diff (code reviewer, separate from the implementer): no confirmed defect. Minor points, none
changed because none affects correctness or the accepted measurements:
- a failed 1,128-byte allocation of the start-up check (`ss_check`) disables strips until the next display change,
  logged as "could not run" (consistent with D-167: a failed check keeps GDI); test-injected failures queued with
  `stretch ... fail N` are also consumed by a display change's check;
- software PAL8 draws still copy the palette into the GDI header first and are counted in `pal8_colour_draws`;
- the first stretched draw of a session includes the workspace allocation in its `perf` time;
- strip row padding (0-3 bytes) is never written; `SetDIBitsToDevice` ignores it;
- the host test does not check one `malloc` result.

## 4. Test and measurement integrity

### 4.1 TR palette expectation (corrected)

`TR.TXT` asserted `palette expect off`, a direct-colour precondition: on a palette display the identity palette is
active by design, so the assertion could never hold at 8 bpp. `6ee7c29` adds `palette expect display`: on a
direct-colour display it requires no palette (the old check, unchanged), on a palette display an active palette.
Neither class skips the check. P233 at 8 bpp, executable `6ee7c29` [hw]: **RESULT ok, 0 errors, 0 skipped**; the
palette line reads "a palette display (8 bits), so an active palette"; every compare, status, cycle and expect line
equals the earlier 8 bpp run; heap and GDI 0 at exit. The 16 and 24 bpp branch is the earlier assertion, which
passed there (`e5p` TR-16/TR-24).

### 4.2 Replay streams prepared for another palette

The 8 bpp campaign `out-pal8_e5F8` (pages 12 and 14) and its captures replayed PAL8 streams built for the `-m 2`
profile on a 16 bpp display, whose DEFLATE indices refer to the stand-in palette. At 8 bpp the client declares its
identity palette, so the session uses the index table (`DIB_PAL_COLORS`), as a live 8 bpp session does [code, log].
- **Timing: valid as reported.** The bytes, decode work, decoded sizes, pixel counts and GDI call sequence do not
  depend on what colour an index shows. The reported figures (pages 12/14 at 70.8 → 68.4 and 73.5 → 67.0 ms) are a
  both-phases-GDI control whose difference is phase order. They are not presented as production 8 bpp page timings
  for a server quantizing to the halftone palette.
- **Path selection: valid.** `ss_band` is 0 on a palette display regardless of the stream ("software stretch not used
  (a palette display)", workspace 0, 0 soft draws).
- **Format and codec selection: not derived from these streams.** The server's choices were fixed when the streams
  were built; both phases replay the same bytes; no 8 bpp format-selection conclusion was drawn.
- **Visual: invalid** for DEFLATE images (wrong colours). JPEG PAL8 images are mapped to the session palette on the
  client and show correct colours. The 8 bpp `hc14` BMP captures were deleted for this reason.

No measurement is withdrawn; none needs repeating. The same reasoning applies to D6.2's 8 bpp replay timings.

### 4.3 `wshot` at 8 bpp

The 8 bpp readback converts the band through the screen DC's default palette (72 colours for 99 indices in the local
check), so it is not a faithful capture. No acceptance evidence relies on 8 bpp captures: the 8 bpp correctness
evidence is raw-index `compare`, `TP` and the PAL8 `dibcheck`. Deferred: it must be corrected before indexed-colour
captures serve as visual-quality references (checkpoint F prerequisite).

### 4.4 Other disclosed limitations, rechecked

Forced-scalar P233 runs are labelled scalar-code results, not 486 results. `balanced`/`speed` figures are explicit
server modes, not the automatic defaults. First paint carries no E5 claim. E4 codec times are within noise
(MMX +16 ± 1,136 µs per image, scalar -408 ± 1,632) and are not claimed. Commit savings are `VirtualQuery` counts on
Windows 98, not physical-memory savings (Windows 98 reports almost no free physical memory because of its cache).

## 5. Legacy executable and decoder

[host, this review; `6ee7c29`]

| Check | `turbo-mmx` | `turbo` | `ijg` |
|---|---|---|---|
| 486/387 allow-list (MMX only inside CPUID-gated regions, EMMS before RET) | ok | ok | ok |
| reviewed ambiguous sites | 54/54 | 54/54 | 54/54 |
| jump tables confirmed by an indexing jump (relocation-based) | 11/11 | 11/11 | 10/10 |
| imports GDI32 / KERNEL32 / USER32 (unchanged since `8c1d921`) | 37 / 58 / 79 | 37 / 58 / 79 | 37 / 58 / 79 |
| `make release` (clean revision, link-map check, package selftest) | ok, 16/16 rejected | ok, 16/16 | ok, 17/17 |

- The release check rejects a `turbo` map without `sw_jprec.obj` or with any `-12`/`-16`/`jdlossls-8`/`jddiffct-8`
  object (D-166), so the package follows the actual link. The package's executable is the one run on the P233 here
  (sha256 prefix `68d543a464a22c17`).
- `test_jpeg_precision` (both SIMD modes) calls the 19 initialisers directly and requires code 48 with no state
  change; silent-return and wrong-code stubs fail the suite.
- Remaining verifier limits (D-163): data that is neither a jump table nor a text run is trusted to `objdump`'s
  linear sweep; tables reached only through a load are found only from the decoding. No exception was added.
- Upgrade contract: any libjpeg-turbo version change revalidates `sw_jprec.c` (the six points in
  `third_party/libjpeg-turbo/PROVENANCE`).

**Sizes (`turbo-mmx`).** File and image (SizeOfImage) are exact; commit is `VirtualQuery` on the P233; physical
residency is not measured on Windows 98.

| Stage | File, B | Image, B | Commit at start [hw] |
|---|---:|---:|---|
| before D7 (D6.2 closure) | - | 1,159,168 | 2,560 KiB (network test session) |
| E2 | - | 901,120 | 2,308 KiB |
| 1a, then E1 (file +1,536) | 564,736 | 741,376 | 2,280 KiB in test mode; ordinary session 2,152 KiB (exact subtraction of the 96 + 32 KiB test blocks) |
| E4 | 454,144 | 630,784 | 2,172 KiB test mode; ordinary 2,044 KiB (derived) |
| E5 (`224f87a`) | 463,360 | 638,976 | fixture `TR` start 904 KiB at 8/16/24 bpp (a different harness: no network buffers) |
| `6ee7c29` | 463,872 | 643,072 | fixture `TR` start 908 KiB at 8 bpp |

Heap in a session that stretches an eligible image: +11,264 B (1,024-pixel band). `turbo` 510,464 / 684,032 B;
`ijg` 425,984 / 602,112 B (file / image, `6ee7c29`).

## 6. Consolidated performance [hw unless noted]

| Change | Measured effect | Scope |
|---|---|---|
| D7.1 | no false pressure step in 17 jobs at 16 bpp; unattended recovery after genuine swap growth | controller behaviour, not speed |
| E1 | would-block `recv` 14.4 → 2.8 ms per 259 KB page in the experimental rule; busy time -7.2 ± 34.3 ms (unresolved) | **no end-to-end gain; production loop unchanged** |
| E3 | JPEG +2 % (MMX) and +41 % (scalar code) slower for `L/J` 1-2 | thresholds unchanged |
| E4 | codec time within noise; decoded CRCs equal (56/56, 14/14) | footprint only |
| E5, cached full repaint, GDI → software | 16 bpp RGB555 1.60-2.23x, PAL8 1.58/1.65x; 24 bpp RGB555 1.44-1.83x, PAL8 1.51/1.52x | **isolated repaint operation** of pages with stretched images; band blit (78 ms at 16 bpp, 117-128 ms at 24 bpp) unchanged; first paint not claimed |
| E5, image draw only | 2.4-4.2x | isolated draw |
| E5, controls | native RGB565 1.01/1.03x, 1:1 1.00x, 8 bpp 1.04/1.10x (both GDI, phase order) | no regression |
| E5 with explicit `balanced` | 16 bpp 2.13x → 1.23x, 24 bpp 1.44x → 1.02x of `availability` repaint | **explicit server modes, not the automatic defaults**; D8 policy input |

No whole-page load-time improvement is claimed for D7.

## 7. Validation coverage

| Area | Validated | Not validated |
|---|---|---|
| Processor | Pentium MMX 233 (MMX and forced-scalar code) | 486, non-MMX Pentium, K6, P3 runs since D5 |
| Windows | 98 Lite 4.10.2222 A | 95, ME, 98 SE |
| Memory | 64 MB physical; bounded pressure jobs | real 16/32 MiB systems (V values in IMAGES.md 4.7 assumed) |
| Display | 1024x768 at 8, 16 (5-6-5) and 24 bpp, one driver | 15/32 bpp, other drivers, other resolutions |
| Workloads | fixture scenes, replayed D6 photograph pages, synthetic receive schedules | long sessions, real image-heavy sites end to end under pressure, server concurrency |

## 8. Outstanding release gates and D8 plan

### 8.1 Gates before checkpoint E

- **LIC-1 legal review** (checkpoint E): outstanding, preserved; REUSE clean (779/779), scoped ScanCode of the E5 files
  found no third-party licence or copyright text, provenance unchanged since E4.
- **D8 mandatory stages M1-M7** below.
- **Release notes**: the four display classes (D-169) and every untested configuration.
- Binary distribution remains prohibited until checkpoint E.

### 8.2 D8 validation plan (prioritised; not begun)

"Gate" items must pass, or their configuration must be declared untested in the release notes by an explicit
operator decision. "Coverage" items broaden evidence and do not block. Each stage reuses existing scripts (`TR`, `TM`,
`TP`, `TB8`, `E5F` and the D6/D7 replay, receive and mixed-workload campaigns) and avoids a Cartesian product: one baseline
matrix on the P233, then one delta per new dimension.

| # | Stage | Kind | Where | Acceptance criteria |
|---|---|---|---|---|
| M1 | Long-session navigation and repeated pressure/recovery | gate | P233 [hw] | ≥ 200 navigations over the reference sites and fixtures in one session; heap and GDI 0 at exit; `heap_live` returns to the per-page baseline ± 16 KiB; ≥ 3 induced pressure cycles each reaching `RECOVERING` → `NORMAL` unattended; no crash, no placeholder an isolated visit does not show (else open the cache-aware fit item) |
| M2 | Integrated client/server accounting with a byte-limited mixed RAW/DEFLATE/JPEG workload that engages the planner pressure rule | gate | host model + P233 | the pressure rule fires (logged) in host and device runs; client U/L equal the server's mirror at every document end; 0 accounting audit failures; hard invariants (U ≤ A − max(R, D)) hold at every step |
| M3 | Image-heavy pages and reference sites end to end (browsing server) at each available depth | gate | P233 [hw] | each D-007 site loads, scrolls and navigates; decoded CRCs equal for replayed pages; repaint and first paint recorded against D6/D7 medians (no regression beyond the measured spread) |
| M4 | Stale `FD_CLOSE` and socket-handle reuse | gate | host model (`test_rxloop` extension) + P233 reconnection cycles | the host model reproduces or excludes the case; if reproduced, a correction with a negative control; ≥ 50 reconnects on the P233 with no spurious peer close |
| M5 | Display: minimum resolution and unsupported-mode reporting | gate | P233 [hw], operator sets modes | 800x600 and 640x480 at 8 and 16 bpp: TR/TM pass and the reference pages are usable (address bar, scrolling, no layout overlap); decision on start-up detection of < 256 colours with a tested message or a recorded reason not to |
| M6 | Windows 95 | gate | operator-provided Windows 95 installation [hw]; emulation for a functional pre-check only | start, imports, TR/TM/TP at the available depth, one network session with images, `netrx short` short run; RESULT ok, heap/GDI 0 |
| M7 | Low memory, 16 and 32 MiB | gate | operator-provided reduced RAM [hw] | V measured and IMAGES.md 4.7 updated from measurement; A > 0 at 16 MiB with DEFLATE and JPEG; M1's pressure subset passes; no swap-file growth beyond the controller's thresholds without a recorded escalation |
| C1 | Scalar processor and the 486 baseline | gate if a 486 is available, else coverage | operator-provided 486DX or non-MMX Pentium [hw]; QEMU `-cpu 486` for an instruction-level functional check only | scalar path selected by CPUID; no illegal instruction; CRCs equal; timings recorded without targets; absent hardware, the release notes state the 486 untested |
| C2 | Additional drivers, 15 and 32 bpp | coverage | P3 933 (other card) or another machine [hw] | E5 eligibility logged; TR/TM pass; strip check result recorded; 15/32 bpp stay on GDI unless validated |
| C3 | D6.2 automatic policy reassessment with the E5 renderer | coverage, decision | host + P233 | a recorded decision (keep or change `auto`) on measured first paint, repaint and memory; no change without it |
| C4 | Server concurrency, image-heavy workloads, the rejected-candidate gallery, SSIM temporary allocations | coverage | notebook host (Ryzen unavailable) | peak RSS per concurrent session recorded; SSIM full-size copies bounded; gallery workload completes within the server's limits |
| C5 | `netrx short` on older hardware | coverage | with M6/C1 hardware | 0 stalls; counters recorded |
| C6 | Cache-aware availability prediction | only if M1 shows placeholders an isolated visit does not | host | as in D7 §3 |

**Hardware and operator actions actually required.** The P233 is available: depth and resolution changes by the
operator (M3, M5). Windows 95 (M6), reduced RAM (M7) and any 486 or non-MMX machine (C1) are not available today;
each needs the operator to provide the machine or configuration, and W9xRunner support on Windows 95 must be confirmed.
The P3 933 needs powering on and offers a second driver (C2). No system setting is changed by an agent. Emulation
(QEMU, 86Box as an external tool only) may pre-check Windows 95 start-up and the 486 instruction set; it is never
performance or compatibility evidence on its own.

## 9. Checkpoint F (post-release; recorded, not begun)

ROADMAP records the approved direction (D-170): adaptive image quality and hardware calibration after release.
Classic is the initial default; medium, high and auto are future options; the quality preference does not depend
on installed RAM; memory stays automatically managed; auto uses a short, transparent, persistent local performance
calibration; quality policy, measured performance profile and memory controller stay separate. The local visual
reference (kept in local records, third-party photographs, never committed) is preliminary reference
material, not a characterisation of the dominant source of degradation. Prerequisite: a faithful 8 bpp capture.

## 10. Regression and licensing [this review]

- Client `make check` + instruction checks: `turbo-mmx`, `turbo`, `ijg` ok (peak RSS 332 MiB, 2 GiB scope).
- libsplitweb (`turbo-mmx`): test 265,456 / 0, ASan/UBSan 265,456 / 0; 81 vectors (63 s2c applicable, 18 c2s);
  differential 12,864 x 2, 0 mismatches (peak 885 MiB). Other configurations: unchanged library code since the E4
  matrix (H85: `turbo` 264,806, `ijg` 264,704), reused.
- Server, protocol and refclient unchanged since D6.2's closure; their results are reused.
- `make release` for all three configurations from `6ee7c29` (§5); packages local, not distributed.
- `reuse lint` clean; ScanCode (single process, 1.41 GiB peak) on `sstretch.c`, `sstretch.h`, `test_sstretch.c`,
  `draw.c`: no licence or copyright detection.

## 11. Commits

D7 (local, unpushed beyond `8c1d921`): `4ba9f1c` `9a4fed1` `6292907` `c759ddd` `2158e34` `42f9286` `fffc8fb` `9689b8e`
`dbe5239` `c9c399b` `e6416f2` `af3f499` `871d7b3` `f51d63d` `876d0d9` `5675c98` `0349a91` `0abacb3` `8c1d921`
`a114345` `224f87a` `fc4e580`; this review: `6ee7c29` (test correction) and the documentation commit that adds this
report.

## 12. Recommendation

No blocking defect remains. Close D7 with the accepted production defaults unchanged, and approve the D8 plan of §8.2.
