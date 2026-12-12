# Checkpoint D: readiness and execution plan (planning, revised 2026-12-11)

**D0 is closed (D-145). D1, D-146, D2, D3 (D-148) and D4 (D-149) are accepted (D-146 placeholder rendering physically verified in D3 Job 3; MMX decoding inside the production client on hardware remains unshown because two smoke jobs found too little available memory for images). D5 decoder evaluation and configuration are accepted (D-151, D-152: `JPEG=turbo-mmx`, `s2` default, `-4r` baseline). D5.1 is complete and stopped for architectural review (2026-12-12): the authorised P233 VCache reclamation experiment (`job 20261212-070956-083cd965`) and hybrid memory-budget proposal (Strategy E, `docs/d/D5-WIN9X-MEMORY.md` §11–§12; not implemented) are complete, and client `s2` decoder integration (`fa03dba`) with the `JPEG=turbo-mmx` candidate is host-validated (`JPEG=ijg` remains the default build until physical production-client verification). D6–D8 are pending.**

**Remaining / next tasks:**
1. D5.1 architectural review: review and decide on the recommended hybrid Win9x memory-budget
   policy (Strategy E, `docs/d/D5-WIN9X-MEMORY.md` §12; no policy change implemented yet) and
   authorise the next checkpoint (memory-policy implementation and/or physical production-client
   validation of the `JPEG=turbo-mmx` `s2` candidate before switching the default build from
   `JPEG=ijg`).

Objectives (D-139, D-145): client responsiveness, computational speed and low memory use first;
additional visual fidelity is secondary while meaningful visual information stays usable.
Sources: ROADMAP "D: integration, host validation and preparation of physical tests";
`docs/d/D-PLANNING-NOTES.md` §5–§8; `docs/d/D-DECODER-BENCHMARK.md`; `docs/d/D-UPSTREAM-REUSE.md`;
`docs/d/D-JPEG-FIDELITY-REVIEW.md`; read-only inspections of 2026-12-11 (palette ownership, decoder
build, ISA checker), cited by file below.

## 1. Stages

Each stage is independently reviewable and ends with host tests passing and a local commit.
Physical jobs follow the policy in "Physical jobs" (§1.1).

### 1.0 Engineering priorities

- Prioritize responsiveness, computational speed and low memory consumption.
- Target Pentium, Pentium MMX, Pentium II, Celeron, K6, K6-2 and K6-III (including Plus variants),
  while preserving the current 486DX/x87 compatibility baseline.
- Prefer integer algorithms benefiting both scalar and future MMX paths.
- Prefer visual approximations whenever they meaningfully improve performance or memory consumption
  while preserving legibility and functional correctness.
- P1 (Pentium MMX 233 MHz) should provide good usability, with approximately fourfold slower
  machines remaining reasonably usable.
- Performance targets are flexible engineering references, not rigid acceptance gates.
- Prefer direct integration of existing open-source libraries over custom implementations in future
  stages.

| Stage | Content | Changes pixels? | Depends on |
|---|---|---|---|
| **D0** | Normative JPEG review closed: D-145, `PROTOCOL.md` §4.6.4 | no | — (done) |
| **D1** | Baseline of the current implementation: functional validation of the production browsing server with the 0.4 client (navigation, images, placeholders, reports and reconnect, PAL8 presentation by decoded-buffer hashes), and minimal useful instrumentation (decode time and maximum synchronous decode per paint, receive bytes and time, a probe that captures decoding paints; buffered, log-only) | no | — (accepted; editorial corrections done) |
| **D2** | Eliminate redundant PAL8 colour mapping (§2) | no (exact) | D1 baseline (accepted 2026-12-11; `docs/d/D2-PAL8-MAPPING.md`) |
| **D3** | libjpeg-turbo 3.2.1, direct and scalar, as a build-time alternative to IJG 9f (§3) | yes (new configuration) | D0–D2 (accepted, including P233 physical validation) |
| **D4** | libjpeg-turbo MMX: CPU detection and dispatch, ISA verification (§4), compatibility validation | yes (new configuration `JPEG=turbo-mmx`) | D3 (implementation, host validation and isolated P233 benchmark accepted; awaiting final acceptance; D-149) |
| **D5** | Compare decoder configurations: library, IDCT, upsampling, output format; fidelity, speed, memory | yes | D3, D4 |
| **D6** | Server-side greyscale selection (exact achromatic detection) and adaptive resizing | resizing yes | D5 (decoder chosen); kept out of decoder benchmarks |
| **D7** | Network and receive-side CPU measurements; codec selection; decode-cost-aware cache management | no | D5, D6 |
| **D8** | Final integrated physical validation (rendering, responsiveness, memory, the C2f carry-overs) | — | D1–D7 |

Rules:
- No extensive scalar tuning before D4: MMX paths may change the relative costs of the JPEG
  configurations. D3 validates the scalar integration only; D5 compares configurations once MMX
  is available.
- Adaptive resizing (D6) is never combined with decoder benchmarks (D3–D5): the benchmarks use
  identical, fixed-size inputs.
- Redundant work is removed (D2) before anything is accelerated; libraries are integrated (D3,
  D4) before any project-owned optimized routine, which comes only after D5 for a measured
  bottleneck no library covers.

### 1.1 Physical jobs (policy of 2026-12-11)

Physical hardware is used routinely whenever practical and inexpensive. Lightweight physical jobs
within an authorized checkpoint do not need individual approval, subject to these limits:
- verify target identity and availability;
- use only the documented W9xRunner CLI;
- one active job at a time;
- expected duration up to 60 s per job, timeout up to 120 s;
- up to three jobs per checkpoint;
- at most 2 MiB of newly transferred payload per job;
- at most 32 KiB of diagnostic output per job;
- prefer in-memory processing and minimal disk writes;
- no automatic retries after unexpected failures;
- no screenshots, storage-intensive workloads or configuration changes.

Jobs exceeding these limits need separate authorization. This supersedes the earlier rule that
every physical job needed its own authorization.

## 2. PAL8 colour mapping (D2)

**Today.** `sw_conv` (`libsplitweb/src/sw_codec.h`) holds a 32 768-byte index table and a
4 096-byte validity bitset, opened per JPEG decode from the decoder workspace W
(`sw_codec.c` `sw_conv_open`), filled lazily by `sw_conv_row`, freed at the end of every decode;
nothing persists (C2D §2.4). W is capped at `ws_max` (384 KiB with JPEG, 48 KiB without;
`client-win32/src/caps.h`). The session palette is the client's `PALETTE` TLV, copied at
session start (`sw_session_init`) and fixed for the session (§6.5 of PROTOCOL: no
renegotiation); the Win32 client declares either the system halftone (identity) palette, which
depends on the machine and display mode, or the built-in stand-in palette, which is fixed per
build. A display change re-realizes the drawing palette but does not change the session palette.
Exact equivalence is tested: `test_codec.c` compares all 32 768 keys with a brute-force search
(e(v) rule, lowest index on a tie).

**Alternatives, in order.**
1. **Complete precomputed table, per session.** The palette is fixed for a session, so a table
   computed once (32 768 searches) at the first PAL8 JPEG decode, or at session start, is valid
   for the whole session. When the palette is the built-in stand-in, the table can also be
   precomputed at build time (fixed palette). Owner: the session (libsplitweb), next to its
   palette copy; identity: the session's palette (no comparison needed within a session);
   lifetime: allocated at first use, freed at `sw_session_release`; no invalidation inside a
   session; a reconnect builds a new session and a new table.
2. **Persistent lazy table** (same owner and lifetime, filled on demand) if the one-time cost of
   the complete table (about 32 768 × the per-colour search, to be measured on the P233) is a
   latency problem at the first decode.
3. Other approaches only with measurements.

**Memory accounting.** The table becomes persistent memory: 32 KiB (complete) or 36 KiB (lazy
with the bitset), charged as a fixed term of the session's metadata, next to the palette copy
in `caps_meta_bytes`, only for PAL8 sessions with JPEG, and no longer in W. It is never hidden
outside the accounting. W_max may shrink by the same amount, to be decided with the
measurements. **Equivalence:** identical indices for every key (the existing all-keys test,
applied to the persistent table), so no decoded pixel changes.

**Decisions (user, 2026-12-11).**
- A build-time precomputed 32 KiB table for the fixed (stand-in) palette is preferred.
- For machine-dependent palettes (the system halftone palette), complete per-session
  construction and the persistent lazy table are compared, on initialization latency,
  persistent memory and workspace.
- Pixel output stays exact.
- W_max stays unchanged until measurements justify a revision.

**Status (accepted 2026-12-11; `docs/d/D2-PAL8-MAPPING.md`, D-147).**
Selected strategy (`SW_PAL8_MAP_AUTO`):
- **Build-time precomputed 32 KiB LUT** for the fixed stand-in palette, selected only on an exact
  768-byte match (33,536 B static read-only executable data linked into `SPLITWEB.EXE` even when
  a dynamic palette is active; 0 B persistent heap, 0 B workspace, 0.034 ms init [hw]).
- **Persistent lazy 36 KiB table** (32 KiB table + 4 KiB bitset) for machine-dependent palettes
  (e.g. Windows 98 system halftone palette): allocated on first PAL8 JPEG decode, freed at
  `sw_session_release`, with 36,872 B explicitly charged in `caps_meta_bytes` only for PAL8+JPEG
  sessions (outside `W`). The dynamic path reads the static palette for the identity check and
  skips lookups in the static LUT. Win98 demand paging and physical residency were unmeasured.
  Complete per-session construction costs 1,854 ms upfront on the P233 and delays the first
  decode.
- **Measured P233 [hw] results** (exact pixel output and tie-breaking preserved, 0 CRC mismatches;
  `W_max` unchanged at 384 KiB; host-verified across 2, 4 and 8 MiB / 16–64 MiB profiles and
  147 Chromium-sandboxed server tests):
  - Controlled 6-decode session (`PAL8_D2.EXE`):
    - Synthetic halftone palette (strictly paired): baseline 6,584 ms → persistent lazy 2,644 ms (**2.49×**;
      cold 2nd image 1,373 ms → 439 ms [3.13×], warm repeat 1,318 ms → 345 ms [3.82×]), complete
      per-session 3,256 ms (**2.02×**, 1,854 ms upfront init). Workspace `W` peak dropped
      85,984 B → 49,112 B (−36,872 B).
    - Stand-in palette (strictly paired): persistent lazy 2,641 ms → build-time static LUT
      1,393 ms (**1.90×** over 6 decodes). Cold step 0 went from 1,321 ms persistent lazy to
      312 ms static (**4.24×**). The 4.73× figure compares static stand-in with the per-decode
      synthetic halftone baseline across palettes.
  - End-to-end `D1.TXT` (paired 8-bpp Win98 halftone identity palette): total JPEG 4,944 ms →
    4,070 ms; `d1b` `image 6` 2,277 ms → 1,386 ms (−891 ms); longest paint 2,307 ms → 1,417 ms;
    `W` peak 85,992 B → 49,112 B; 8/8 CRCs equal. `D1T.TXT`: exit 0, verified
    `"decode failed or copy not allocated"` log fix.

## 3. libjpeg-turbo integration (D3) and evaluation

- **Build-time alternative.** IJG 9f and libjpeg-turbo stay separate configurations behind
  `sw_jpeg.c`, chosen at build time; no executable links both. The integration is direct use of
  the library with minimal portability patches, not imported routines (D-UPSTREAM-REUSE §0).
- **Build and allocator.** `third_party/codecs.mk` supplies the source lists to both builds.
  Manifests cover the upstream subset and the project-owned configuration headers. The adapter
  uses 9f's `color_transform` field conditionally. Both builds share the bounded reader,
  allocator and `longjmp` recovery. The turbo build uses the scalar v6b API, including the
  upstream controller wrappers linked to satisfy its internal precision references.
- **Regression references.** Per configuration: the 18 JPEG output hashes of `test_codec.c` and
  the benchmark hashes regenerated by an explicit script and reviewed (D-145); 9f's references
  are kept.
- **Comparison (D3 scalar, then D4 MMX, then D5 configurations):** decode speed and maximum
  synchronous decode latency; peak and persistent memory; intermediate buffers; allocator
  behaviour (calls, sizes, W peak); executable size and working set; functional correctness
  (vectors, negative fixtures, failure rules); practical visual fidelity (D-145 measures,
  legibility fixtures); Windows 9x and Pentium MMX compatibility.
- Replacing 9f is decided from these results, not before.
- **Implementation and evidence.** `docs/d/D3-LIBJPEG-TURBO.md` records the selection of 3.2.1,
  the bounded 8-point integration review, host validation, and P233 physical validation (paired
  AB/BA scalar benchmark + production browsing-server smoke test + D-146 physical check). On
  the P233, scalar turbo 3.2.1 was 1.27–1.34× faster on 4:2:0, 1.09–1.19× faster on 4:2:2,
  near parity on 4:4:4 (0.97–1.00×), and 4.7–9.9% slower on greyscale (0.91–0.96×), with lower
  peak workspace `W` on 4:2:0 (−7.6 KiB at 640×480) and +195,584 B linked executable size
  (Win98 image-page residency unmeasured). IJG 9f remains the default until D5 compares all
  configurations.

## 4. Original-MMX integration and ISA verification (D4, implementation, host validation and isolated P233 benchmark accepted; awaiting final acceptance)

**D4 status (2026-12-11, D-149, `docs/d/D4-MMX.md`).** Items 1–6 are implemented: dispatched
regions in `check_exe.py` (`--jpeg turbo-mmx`: the six MMX objects' `.text`, original MMX only;
`CPUID` only in `sw_cpu.obj`; `EMMS` before every `RET` after MMX code), the object audit
`audit_mmx.py`, a project dispatcher choosing MMX per decode after the ID-bit test, `CPUID` leaf 0
and the leaf 1 MMX bit, and a forced scalar mode (`SW_SIMD_OFF`, client `[images] JpegMmx = 0`).
Item 5's reachability is covered by exact scalar/MMX equality in both modes, OpenWatcom Linux runs
on the host and QEMU traces of the `486`, `pentium`, `pentium2` and `pentium3` models (emulation:
the `486` model translated no MMX instruction); the client's test mode was not given a separate
forced-486 path, because the forced scalar setting reaches the same code. Item 7: P233 results
are in `docs/d/D4-MMX.md`; no non-MMX processor has run the build. The text below is the plan as
written before D4.

**Today.** `client-win32/tests/check_exe.py` with `tests/isa486.py` implements items 1 and 2
below (done in D1): it reads the CODE segments from the linker map (`splitweb.map`), disassembles
them with `objdump`, checks every decoded instruction against a 486/387 allow-list, and reports
any disallowed instruction with its address and symbol. Indexed jump tables and NUL-ended text
after unconditional transfers are skipped. D3 requires ambiguous instructions to match the
reviewed OpenWatcom archive member, segment-relative offset, mnemonic and bytes. The list has
57 sites, including runtime instructions and artifacts of the linear sweep. This check provides
static evidence. Running on a real 486 remains a separate compatibility check
(`docs/clients/win32.md`, "Instruction-set check"). Items 3–7 were addressed in D4 (status above).

**Proposal.**
1. **Allow-list for the baseline.** Replace the deny-list with an allow-list of the 486 integer
   and 387 instruction sets: any mnemonic not on it fails. This closes the gaps without changing
   what the current executable may contain.
2. **Attribution.** Read the linker map (`splitweb.map`) to map addresses to modules and
   symbols, so a failure names its function, and so instruction classes can be allowed per
   address range.
3. **Dispatched regions.** A declared list of the modules (for example libjpeg-turbo's MMX
   objects) allowed to contain MMX, and only the original MMX set (no MMX extensions, SSE,
   CMOV or later). Outside them, the 486/387 allow-list applies unchanged.
4. **Detection path.** One CPU-detection routine: EFLAGS bit 21 toggle (ID) before `CPUID`, then
   the MMX bit (EDX bit 23) of leaf 1; `CPUID` permitted only there, behind the ID test. The
   checker verifies `cpuid` occurs only in that routine.
5. **Reachability.** Every MMX region is reached only through a dispatch pointer set by the
   detection result; verified by code review and by a host test that forces the generic path
   and checks identical output (scalar reference), plus a 486-path run (`MMX absent` forced) in
   the client's test mode.
6. **EMMS.** Every MMX region returns through `EMMS` before any x87 use; the checker verifies
   each MMX function contains `emms` on its exit paths (or at its single return), and the
   OpenWatcom run-time x87 use (FPU probe, `-fpc` helpers, `_fpreset`) is audited
   (D-UPSTREAM-REUSE §5).
7. **Hardware.** Physical validation on the P233 (MMX present) and, when available, a
   non-MMX machine or the forced generic path; a 486 run remains the only proof for the 486.

### 4.1 Build and integration prerequisites

- Audit all selected assembly sources and their included macros and generated objects for
  original MMX. Apply the 486DX/x87 baseline to the generic path. Preserve scalar integer
  execution and make MMX optional across all target families, with neither additional ISA
  extensions nor processor-specific implementations required.
- Pin the NASM version and record the assembler inputs and flags. Run bounded OMF and COFF
  link trials with OpenWatcom. Verify the actual object format, symbol decoration, argument
  passing, return values, stack cleanup and register preservation at C/assembly boundaries.
- Use a project-owned MMX-or-C dispatcher if upstream cannot supply an appropriate MMX-only
  build. Test the EFLAGS ID-bit guard on the 486-compatible path and validate x87 state with
  x87 operations after MMX execution, including the cleanup paths covered by item 6.
- Verify SIMD pool alignment with the actual allocator. Account for padding, intermediate
  buffers, allocation failures and peak workspace under the existing resource limits.
- For equivalent decoder configurations, compare exact scalar and MMX output including
  RGB555 and PAL8 conversion and padding. Independent IDCT or upsampling choices retain
  their own fidelity and regression references.
- Carry forward D3 physical observations into D4/D5 evaluation: include greyscale and 4:4:4
  streams explicitly (scalar turbo was 4.7–9.9% slower than IJG 9f on P233 greyscale and near
  parity on 4:4:4), evaluate linked executable size (+195,584 B) and unmeasured Win98
  image-page residency/paging before choosing a default, and keep first-decode PAL8 lazy-fill
  cost and the unexplained ~920 ms client-context excess tracked separately from decoder
  performance.

## 5. Open questions

1. PAL8: **resolved in D2** (`docs/d/D2-PAL8-MAPPING.md`). Selected `SW_PAL8_MAP_AUTO`:
   build-time 32 KiB LUT on exact 768-byte stand-in match, else persistent lazy 36 KiB table
   (36,872 B in `caps_meta_bytes` for PAL8+JPEG sessions); complete per-session rejected as default
   (1,854 ms upfront init on P233); `W_max` unchanged at 384 KiB.
   **Separate future opportunity.** The first PAL8 JPEG on a machine-dependent palette
   still pays for every distinct colour's first nearest-colour search. On the controlled
   synthetic halftone fixture, cold step 0 took 1,327 ms with persistent lazy mapping
   versus 1,339 ms with the per-decode baseline. Investigate exact common-palette LUTs with
   byte-for-byte identity checks, pruned nearest-colour searches, or incremental idle-time
   filling in a later approved checkpoint. Preserve the lowest-index tie-break, palette
   lifetime, memory accounting and input/paint responsiveness. See the D2 report §2.
2. libjpeg-turbo: D3 pins 3.2.1, verifies the OpenWatcom scalar build on host, and completes
   paired P233 physical validation (`docs/d/D3-LIBJPEG-TURBO.md`: 1.27–1.34× on 4:2:0,
   1.09–1.19× on 4:2:2, 0.97–1.00× on 4:4:4, 0.91–0.96× on greyscale; 5/5 browsing-server
   smoke CRCs equal). D4 adds the original-MMX routines (`docs/d/D4-MMX.md`: 2.14–2.46× over
   forced scalar on colour, 1.61–1.63× on greyscale on the P233, exact output). Win98 image-page
   residency/faults, MMX decoding in the production client on hardware (both D4 smoke jobs had no
   image budget) and full cross-configuration comparison (D5) remain open; do not extrapolate
   P233 timings to other processor families.
3. ISA: item 1 (allow-list) and the address attribution of item 2 are done (2026-12-11,
   `docs/clients/win32.md`, "Instruction-set check"); items 3–7 were addressed in D4 (§4).
4. D1 instrumentation scope: resolved (`docs/d/D1-BASELINE.md` §1). Active only with the log open;
   about 0.4 KiB of counters and a 1 KiB CRC table; a summary of about 3.8 KB per run; at most
   200 CRC lines.
5. Open points from `docs/d/D1-BASELINE.md` §4:
   - Updated in D2 and D3 (`docs/d/D2-PAL8-MAPPING.md` §4, `docs/d/D3-LIBJPEG-TURBO.md`): in
     isolated `PAL8_D2.EXE` on the P233, `d1_seed5` decoded in 1,313–1,318 ms (±3 ms, fresh or
     +640 KiB heap) with no 2.27 s anomaly; in end-to-end `D1.TXT` (IJG 9f), `d1b` `image 6`
     dropped from 2,277 ms to 1,386 ms (−891 ms) and longest paint from 2,307 ms to 1,417 ms
     under persistent lazy mapping. The ~920–935 ms excess in session 1 was **observed** as an
     approximately constant additive offset independent of the PAL8 reduction and was also
     observed on `image 5` cold first decode (1,307 ms vs 321 ms warm on Back) in the D3 turbo
     smoke run, confirming it is not IJG-specific; its root cause remains unexplained (tracked
     separately outside D2/D3 scope).
   - Resolved on host in D-146 (`851e262`, accepted 2026-12-11) and **physically verified on
     P233/Win98 Lite** in D3 Job 3 (`20261211-205429-62d6e443`): `image-at-fold.html` logged
     `placeholder server:Image unavailable` (`perf` server reason 3 = 4, 0 errors).

## 6. Consolidated processor, MMX, performance and benchmarking strategy

Documentation of approved engineering strategy (consolidated 2026-12-11). Authoritative references are
distinguished from engineering hypotheses: **[ref]** = verified processor datasheet or
optimization manual; **[H]** = engineering hypothesis, unverified until measured on hardware.

### 6.1 Compatibility baseline vs primary performance targets

- **Minimum compatibility baseline (unchanged, D-064):** 486DX with x87 FPU (no MMX, CMOV,
  CPUID assumption, or SSE). Compatibility is enforced statically (`make check` allow-list) and
  never broken by performance optimizations; MMX is never required to run the client.
- **Primary performance targets:** original Pentium (including non-MMX P5/P54C), Pentium MMX
  (P55C), Pentium II, Celeron, and AMD K6, K6-2, K6-III, K6-2+ and K6-III+. Pentium III and
  later processors naturally benefit from these optimizations.
- **Distribution model:** prefer one generic scalar integer implementation plus optional runtime-
  dispatched original MMX acceleration in a single Win32 executable. Avoid processor-specific
  binaries and additional ISA-specific implementations unless measured benefits justify their
  maintenance cost.

### 6.2 Microarchitecture considerations

- **Intel Pentium (P5/P54C) and Pentium MMX (P55C) [ref, Intel datasheets]:** in-order 2-way
  superscalar (U/V pipes). P54C has 8 KiB L1I + 8 KiB L1D (2-way) and no MMX; P55C doubles L1
  to 16 KiB L1I + 16 KiB L1D (4-way, 32-byte lines) and adds the 57 original MMX instructions.
  On P55C, MMX ALU instructions can dual-issue across U/V pipes (1-cycle latency/throughput),
  while the MMX multiplier (3-cycle latency, 1/clock throughput), shifter/pack/unpack, and memory
  accesses are constrained to one per pair; MMX registers `MM0`–`MM7` alias the x87 stack and
  require `EMMS` before x87 use.
- **AMD K6, K6-2, K6-III, K6-2+ and K6-III+ [ref, AMD #20695, #21828, #21918, #21924]:**
  decoupled RISC86 superscalar out-of-order core with 64 KiB L1 (32 KiB L1I + 32 KiB L1D), dual
  integer ALUs, register renaming, speculative execution, and two-level branch prediction. K6 and K6-2
  use external motherboard L2 (66–100 MHz); **K6-III** and **K6-III+** integrate **256 KiB** full-speed
  on-die L2 (4-way), and **K6-2+** integrates **128 KiB** full-speed on-die L2.
- **K6-2 and K6-III multimedia execution [ref].** The register X and Y pipelines each have a
  dedicated symmetric MMX ALU for add/subtract, logical and pack/unpack operations. Two independent
  MMX ALU operations can execute per clock. Both pipelines share the MMX shifter, the
  MMX/3DNow! multiplier and the 3DNow! ALU. Use `EMMS` before returning to x87. The execution-unit
  layout and pairing details for the original K6 remain unverified.
  [AMD Code Optimization, #21924D/0, printed pp. 13–16](https://www.ardent-tool.com/CPU/docs/AMD/K6/21924d.pdf#page=23).
- **Engineering hypotheses and evaluation guidance [H]:**
  - Pentium MMX is expected to benefit substantially from suitable packed-integer operations
    (measured in D4 for libjpeg-turbo's routines: 2.14–2.46× on colour JPEG decoding,
    1.61–1.63× on greyscale, on the P233; `docs/d/D4-MMX.md`).
  - AMD K6-family scalar integer performance may be relatively stronger for some workloads,
    potentially reducing the relative benefit of MMX compared with Pentium MMX (experimental
    question; unmeasured).
  - Do not assume K6, K6-2 and K6-III have identical MMX throughput, latency or scheduling
    characteristics.
  - Account for the on-die full-speed L2 cache of K6-III, K6-2+ and K6-III+ when evaluating
    memory-intensive algorithms and lookup tables (e.g. 32–36 KiB LUT residency vs external L2).
  - Always evaluate cache capacity, memory latency, instruction pairing, branch behaviour,
    integer throughput and MMX execution resources; never extrapolate performance from clock
    frequency alone.

### 6.3 MMX implementation strategy

- **Target ISA:** original MMX (57 instructions) only, for broad coverage across target families.
  Defer SSE, SSE2, 3DNow! and processor-specific optimizations unless benchmarks demonstrate
  sufficient benefit.
- **Optional dispatch and 486-safe detection:** keep MMX optional behind runtime CPU detection
  (EFLAGS bit 21 ID toggle before `CPUID`, then leaf 1 EDX bit 23) with a full scalar fallback.
- **Isolation, state safety and ISA enforcement:** isolate MMX routines from the generic path;
  enforce `EMMS` on every MMX exit path (paired with an audit of OpenWatcom runtime x87 use,
  `docs/d/D-UPSTREAM-REUSE.md` §5); verify statically (§4) that no SSE, SSE-derived integer MMX
  extensions (e.g. `pshufw`, `pmulhuw`, `pavgb`, `pmaxsw`, `pminub`, `psadbw`, `pmovmskb`) or
  3DNow! enter the original MMX path.
- **Implementation order:** existing tested library implementations → portable intrinsics where
  supported → custom assembly only where justified. Preserve OpenWatcom and Windows 95/98/ME
  compatibility.

### 6.4 Library reuse and known limitations

Approved sequence:
1. **D3:** integrate libjpeg-turbo scalar as a build-time alternative to IJG libjpeg 9f.
2. **D4:** evaluate and integrate its original MMX implementation, subject to compatibility
   verification.
3. **D5:** compare decoder configurations using measured speed, memory consumption and visual
   fidelity.

Integration rules (`docs/d/D-UPSTREAM-REUSE.md` §0): prefer direct static integration with
pinned versions, verified hashes, reproducible builds and minimal patches; use selective source
reuse only when direct integration is impractical; custom implementations and maintained forks
are last resorts.

Known limitations to carry into D3–D5:
- libjpeg-turbo's MMX routines must be verified against the original MMX ISA and the actual
  OpenWatcom/Win32 build environment.
- Its MMX JPEG acceleration does not automatically provide optimized direct RGB555 or PAL8
  output.
- Previously inspected Pixman MMX code includes instructions outside original MMX (`pmulhuw`,
  `pshufw`, `pmovmskb`); it is not automatically suitable for the Pentium MMX target.
- Do not implement custom MMX conversion routines until measurements identify remaining
  relevant bottlenecks.
- Evaluate alternative DEFLATE implementations only when justified by measured costs and
  integration constraints.

### 6.5 Performance and usability objectives

- **Reference usability:** P1 (Pentium MMX 233 MHz) should provide good practical browsing
  usability; machines approximately fourfold slower should remain reasonably usable even if
  noticeably slower (early Pentium 60/66/100 MHz systems are relevant examples, without equating
  clock frequency directly with application performance).
- **Indicative P233 engineering targets** *(flexible engineering references, not contractual
  requirements, protocol guarantees or rigid acceptance gates; reasonable deviations are
  acceptable)*:

| Operation | Indicative P233 latency reference |
|---|---|
| Cached repaint | 30–75 ms |
| Small image decode | 50–100 ms |
| Medium image decode | 100–200 ms |
| Large image decode | 200–350 ms |
| Typical continuous UI stall | Preferably below 250–350 ms |
| Typical local page processing | Approximately 500 ms |

- Evaluate cumulative page processing, multiple image decodes per paint, first-page latency,
  cold and warm caches, scrolling responsiveness and user-perceived stalls.
- Explicitly consider **16, 32 and 64 MiB** memory profiles alongside low-memory (8 MiB / 2 MiB
  profile) accounting.

### 6.6 Visual approximation policy

- Prioritize responsiveness, computational efficiency and low memory consumption over
  unnecessary numerical or visual precision (D-139, D-141, D-145).
- Prefer visual approximations whenever they produce meaningful practical gains while preserving:
  - text legibility and meaningful image content;
  - functional controls, document geometry, interaction and scrolling;
  - mandatory protocol semantics and resource guarantees;
  - exactness for lossless operations (RAW, DEFLATE) and behaviour-preserving optimizations
    such as D2.
- Allow JPEG decoder approximations (IDCT, chroma upsampling, reduced-resolution decoding),
  adaptive server-side resizing and other visual trade-offs in their authorized checkpoints
  (D5, D6).
- Never reintroduce a universal numerical JPEG fidelity requirement; use deterministic
  regression tests per decoder configuration, with PSNR, SSIM and visual comparisons as
  engineering evidence rather than universal acceptance thresholds.

### 6.7 Benchmarking strategy and D5 prerequisites (pending)

- Measure scalar and MMX paths independently on the same hardware using identical JPEG streams
  and equivalent decoder settings. Measure RGB555 and PAL8 separately. Keep the palette fixed
  within each comparison and record the first-use PAL8 mapping work separately.
- Compare fancy and merged upsampling on eligible inputs. Record each configuration's IDCT,
  upsampling and output path, and record which comparisons are exact and which deliberately
  change JPEG pixels. Use integer IDCT configurations for primary legacy performance work.
- Separate JPEG decoding, colour conversion, lookup-table costs, memory allocation, network
  receiving and painting where practical.
- Interleave comparison runs to reduce ordering effects. Define and record cold and warm
  execution, initialization latency, cumulative session cost and code-page fault measurements
  where observable. Identify unmeasured faults and residency explicitly. Report transient
  workspace, persistent private heap, static executable data and measured image-page residency
  separately.
- Before D5 physical execution, map the comparison matrix, payloads, runtime and diagnostic
  output to the approved physical-job budget (§1.1). Prioritize paired runs within it and
  obtain separate authorization for work that exceeds it.
- Preserve reproducibility and correctness checks (decoded-buffer hashes/CRCs, allocator
  accounting).
- Use the P233 as the primary physical reference; evaluate Pentium III and AMD K6-family
  hardware when available and authorized.
- Clearly distinguish physically measured results, architectural expectations and untested
  hypotheses; never claim a speedup on a processor family that has not been measured.
