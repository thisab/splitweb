# Open-source reuse before custom MMX work (research, 2026-12-11)

Status: **bounded desk research; strategy accepted 2026-12-11 (§0).** Nothing is vendored, built, integrated or replaced.
No dependency, decoder, compiler setting or minimum CPU changes. Direction: D-139 (Pentium MMX
as primary performance target, 486DX/x87 baseline unchanged, reuse before custom code), D-141
(fidelity philosophy).

Labels: **[V]** verified from the cited upstream page or from this repository; **[I]** inference
or general knowledge not verified here; **[?]** open question.

Upstream pages read on 2026-12-11 (libjpeg-turbo `main` and `2.1.x` branches; no source was
downloaded or built):

- https://libjpeg-turbo.org/About/SIMDCoverage (page dated 2026-02-03)
- https://libjpeg-turbo.org/About/Jpeg-9
- https://github.com/libjpeg-turbo/libjpeg-turbo: `ChangeLog.md` (read back to 2.0.6), `BUILDING.md`,
  `LICENSE.md`, `simd/jsimd.c` (partly), `simd/i386/` (listing), `simd/i386/jsimdcpu.asm`,
  `simd/i386/jidctint-mmx.asm`, `simd/nasm/jsimdext.inc`, and the `2.1.x` listing of `simd/i386/`
- https://github.com/ebiggers/libdeflate (README)

## 0. Integration strategy (accepted direction, 2026-12-11)

Objective: minimize custom code and long-term maintenance, not the number of dependencies.
Preferred order, for every candidate below:

1. **Direct use of an existing library**, preferably linked statically, through its public API.
2. **Minimal build and portability adaptations** (a build description for OpenWatcom, a
   configuration header, a small maintained patch series kept separate from upstream files).
3. **Selective reuse of existing optimized modules** (for example individual assembly files),
   only where direct use does not fit.
4. **Substantial forks** only when justified and recorded as a decision.
5. **Custom implementations** as a last resort.

Supply rules:
- Prefer externally obtained, **version-pinned** sources with **recorded hashes** (the existing
  `third_party/*/PROVENANCE` and `UPSTREAM.sha256` pattern), reproducible builds, and small
  patches applied at build time, over importing or porting whole source trees. Copying source
  into the repository stays subject to D-037 (an accepted licence is not by itself permission to
  incorporate code).
- **Build portability** (can the project's toolchain compile and link it for Win32 on Windows
  95/98: C dialect, build system, assembler, object format, calling convention, run-time
  library, Win32 API use) is assessed separately from **algorithm portability** (does the code
  path run on the target CPU: instruction sets, CPU detection, MMX/x87 state, alignment,
  memory use). A candidate can pass one and fail the other.
- Project-owned code stays MIT-licensed; third-party code keeps its own licence and notices,
  listed in `THIRD_PARTY.md` in the same commit that adds it.

## 1. The current decoder (this repository) [V]

- IJG libjpeg 9f decompressor subset, vendored unchanged (`third_party/libjpeg/`), driven by
  `libsplitweb/src/sw_jpeg.c` through the classic API only: `jpeg_create_decompress`,
  `jpeg_set_marker_processor`, `jpeg_read_header`, `jpeg_start_decompress`,
  `jpeg_read_scanlines` (one row at a time), `jpeg_finish_decompress`, `jpeg_destroy_decompress`,
  with its own source manager, error manager (longjmp recovery) and memory back end
  (`sw_jmem.c`, charged to the decoder workspace W).
- Configuration: `dct_method = JDCT_ISLOW`; other options at libjpeg 9f defaults, including
  `do_fancy_upsampling = TRUE`. With that default, libjpeg 9f upsamples subsampled chroma
  **inside the IDCT**: `jdmaster.c` (around lines 116–140) doubles the chroma DCT size, so 4:2:0
  chroma is decoded with the 16 × 16 scaled integer IDCT (`jpeg_idct_16x16`, `jidctint.c`) and
  4:2:2 with 16 × 8, followed by a 1:1 "upsampler". Luma uses `jpeg_idct_islow`; colour
  conversion is the fixed-point `ycc_rgb_convert` (`jdcolor.c`). All integer. This mechanism
  plausibly explains why 4:2:0 decoded more slowly than 4:4:4 on the P233 (D-DECODER-BENCHMARK
  §5); it is read from the source, not profiled.
- The float IDCT (`jidctflt.c`), the fast IDCT, merged upsampling (not selected once chroma is
  scaled) and the colour quantizers (`jquant1.c`, `jquant2.c`) are compiled and linked but not
  selected (§5).
- Colour output: libjpeg produces RGB rows; the §4.7 conversion to RGB555 or PAL8 is libsplitweb's
  own (`sw_codec.c`), PAL8 through a per-decode lazily filled 32 KiB table.
- Measured cost on the Pentium MMX 233: `docs/d/D-DECODER-BENCHMARK.md`.

## 2. libjpeg-turbo

### 2.1 What is verified

- **MMX coverage, decompression (i386)** [V, SIMDCoverage]: YCbCr→RGB, h2v1/h2v2 fancy upsampling,
  h2v1/h2v2 merged upsampling, h2v1/h2v2 plain upsampling, accurate integer IDCT (islow), fast
  integer IDCT (ifast), and the 2×2 and 4×4 reduced IDCTs have MMX implementations. Every one also
  has an SSE2 version; the float IDCT has SSE and 3DNow! versions (not MMX). The 6×6 and 12×12
  scaled IDCTs have no x86 SIMD.
- **MMX code is still present** [V]: `simd/i386/` on `main` and on `2.1.x` contains
  `jidctint-mmx.asm`, `jidctfst-mmx.asm`, `jidctred-mmx.asm`, `jdcolor-mmx.asm`, `jdsample-mmx.asm`,
  `jdmerge-mmx.asm`. No removal of MMX or 3DNow! appears in the ChangeLog entries read (3.2 back to
  2.0.6); 3.1.90 removed MIPS DSPr2 only.
- **MMX routines are MMX-only** [V, `jidctint-mmx.asm` on `main`]: MMX integer instructions only
  (no `cmov`, no XMM/SSE), arguments read from the stack, and `emms` before returning.
- **Run-time selection** [V, `jsimdcpu.asm`, `simd/jsimd.c` on `main`]: CPUID presence is tested
  through the EFLAGS ID bit first (no CPUID → no SIMD); MMX is leaf 1 EDX bit 23; CMOV is not
  tested. The dispatcher prefers AVX2, then SSE2 (with an alignment check), then MMX; the MMX
  branch has no other condition. Environment variables `JSIMD_FORCEMMX`, `JSIMD_FORCESSE`,
  `JSIMD_FORCESSE2`, `JSIMD_FORCE3DNOW`, `JSIMD_FORCENONE` restrict the choice.
- **Assembler and object formats** [V]: NASM ≥ 2.13 or Yasm ≥ 1.2.0; `jsimdext.inc` supports
  `-fwin32` (COFF), `-fobj -DOBJ32` (described as for Borland C++ Win32), ELF, a.out and Mach-O.
  Build system CMake ≥ 3.15; documented compilers are MSVC 2005+, GCC 4.1+ or Clang. OpenWatcom
  is not mentioned anywhere read.
- **API** [V]: the libjpeg v6b API/ABI by default, v7/v8 emulation on request; libjpeg-turbo does
  not emulate the v9 API/ABI and does not adopt SmartScale. `jpeg_memory_mgr` (with
  `max_memory_to_use`) is still part of the API.
- **Licences** [V, `LICENSE.md`]: IJG licence (libjpeg API library and inherited code), Modified
  (3-clause) BSD (TurboJPEG API, build and test system), zlib licence (the SIMD source code). All
  are accepted by the project's licence policy (AGENTS.md, "Licensing").

### 2.2 What is not verified

- Windows 95/98: no statement on any page read [?]. Modern upstream binaries are not assumed to
  run on Windows 9x; only a build from source with the project's toolchain could establish it.
- OpenWatcom interoperability [?]: the `OBJ32` OMF output and the cdecl stack convention of the
  routines suggest that `wlink` could link NASM objects called through `__cdecl` prototypes (the
  project compiles with the register convention `-4r`) [I]. Not tried.
- Whether the C part of a current release compiles with OpenWatcom (C89/C99 features, CMake
  generator) [?]. Historical versions (1.x, C89-era) are more likely to [I].
- Whether `jsimdcpu.asm`'s detection and the routines execute correctly on a real Pentium MMX
  (P55C) [?]: the instruction sets match [I]; only a physical run establishes it.
- Upstream maintenance of the i386 MMX paths: present but presumably rarely exercised, since every
  SSE2-capable CPU uses SSE2 [I].
- `jmemsys`-style back-end replacement (our `sw_jmem.c` approach) and error-manager recovery in
  libjpeg-turbo [?]: the interfaces exist in v6b [I]; bounded allocation and W accounting must be
  re-established and tested.

### 2.3 Consequences for fidelity and testing [I]

- libjpeg-turbo implements libjpeg v6b's separate fancy upsampling [I]; libjpeg 9f decodes
  subsampled chroma with a scaled IDCT (§1) [V]. Decoded pixels of 4:2:0
  and 4:2:2 images would therefore change, and so would every recorded output hash. This is
  acceptable under D-141 but needs new references and a fidelity comparison (g6 metrics).
- The servers encode with Pillow's bundled libjpeg-turbo; the existing tolerance test compares
  libsplitweb with Pillow's decoder. A libjpeg-turbo-based client decoder would bring client and
  reference closer [I].
- The benchmark finding that 4:2:0 decodes more slowly than 4:4:4 (D-DECODER-BENCHMARK §5) is
  specific to the current decoder and is not assumed to hold for an accelerated one.

## 3. Options for JPEG acceleration (comparison, no decision)

Under §0, **direct integration of libjpeg-turbo as a library behind the existing decoder
interface** (`sw_jpeg.c`: classic API, own source manager, error manager and memory back end) is
evaluated first; extracting individual MMX routines (option C) is considered only if direct use
fails on build portability, algorithm portability, memory accounting or licence grounds.

| Option | Gains | Costs and risks |
|---|---|---|
| A. Replace libjpeg 9f with a current libjpeg-turbo (C and i386 SIMD) | MMX IDCT, colour conversion, upsampling in one maintained package; upstream fixes | CMake/NASM build alongside OpenWatcom; C dialect; Windows 9x unknown; API v6b vs our v9 use (small surface, §1); new output hashes; larger vendored tree; re-validation of bounded memory and error recovery |
| B. Adapt a historical libjpeg-turbo (for example a 1.x or 2.1.x release) | older code base closer to C89 | unmaintained branch, missed security fixes, the same validation work |
| C. Selective reuse: keep the current decoder (or the libjpeg-turbo C core) and link only selected MMX modules (`jidctint-mmx.asm`, `jdcolor-mmx.asm`, `jdsample-mmx.asm`) behind our own dispatch | smallest change; scalar path stays the reference and the 486 path; zlib-licensed modules | the modules expect libjpeg-turbo's data layouts and constants (v6b structures, its upsampling); integration with libjpeg 9f internals is not direct [I]; NASM becomes a build dependency |
| D. Custom MMX code | exact fit to our pipeline (for example IDCT straight to RGB555) | most effort and risk; justified only where A–C do not fit |

Prerequisite for all of them (D-139): remove redundant work first — the per-decode PAL8 table,
repeated decodes after eviction, decoding more pixels than are displayed (adaptive resizing,
IMAGES.md §13) — and measure again.

## 4. Other components

- **DEFLATE.** Current: zlib 1.3.2 inflate (streaming, bounded window, 39 904 bytes of workspace
  charged). libdeflate [V, README]: MIT licence, whole-buffer decompression only ("no support for
  streaming"), C11-oriented (GCC 4.9+, Clang 3.9+, recent MSVC), run-time CPU dispatch; decompressor
  memory use not stated. Whole-buffer operation fits our complete-before-decode model [I], but the
  compiler requirement and the 9x target are open [?]. zlib's own `contrib/` (for example `puff`,
  `inflate86` historical assembly) is a further candidate [I, not read].
- **Palette mapping.** Ours: exact nearest colour per RGB555 value, filled lazily per decode
  (`sw_pal8_nearest`). Already in the tree: libjpeg's `jquant2.c` (Spencer Thomas's inverse
  colour map, filled lazily per histogram cell) [V: compiled, unused]. Its cell precision is 5:6:5
  bits and its default includes dithering, so its output differs from §4.7's [I]; its memory is a
  65 536-cell histogram [I]. Simplest candidates remain the persistent or precomputed 32 KiB table
  (D notes §6.4, items 1–2), which keep the output identical.
- **Pixman** (pixel conversion, composition, blending, mask processing). [V, pixman.org]: MIT
  licence; runs on Linux, BSDs, macOS and Windows. The project's GitLab host answered automated
  requests with a bot challenge, which is not bypassed.
  **[V, source] (2026-12-11):** the `pixman/pixman-mmx.c` examined (the Fuchsia mirror of
  upstream master, `fuchsia.googlesource.com/third_party/pixman`, branch `upstream/master`) uses
  `PMULHUW`, `PSHUFW` and `PMOVMSKB`, which belong to the MMX extensions (the integer SSE subset,
  also AMD's MMXEXT) and are not available on the original Pentium MMX. That MMX implementation
  therefore requires extensions beyond original MMX; on a Pentium MMX only Pixman's generic C
  paths would run. The finding applies to the source examined; it is not generalised to every
  historical Pixman version.
  Still unverified: the build system (meson [I]), C dialect, OpenWatcom, Windows 9x, and the
  indexed 8-bit formats (which [I] use a caller-supplied table from 15-bit colour to index,
  close to our PAL8 table).
  **Priority:** lower than libjpeg-turbo for P1. Kept as a future candidate where measured
  pixel-processing bottlenecks justify an investigation; no further upstream research is
  authorized now.
- Project-owned scalar code stays the reference for conversion and composition.

## 4a. Candidate matrix and redistribution obligations

Build portability (B) and algorithm portability on a Pentium MMX (A) are judged separately.
"?" = not verified.

| Candidate | Role | Integration order (§0) | B: OpenWatcom/Win9x | A: Pentium MMX | Licence and obligations |
|---|---|---|---|---|---|
| IJG libjpeg 9f (current) | JPEG decode | in use: vendored unchanged subset, pinned hash | [V] builds, runs on Win98 | [V] scalar, runs (P233) | IJG: keep README/notice unaltered in source distributions; document changes; binary distribution: documentation states "based in part on the work of the Independent JPEG Group" (already in Help, About and release notes) |
| libjpeg-turbo | JPEG decode with MMX | 1: library behind `sw_jpeg.c`; 3: selected MMX modules only if 1 fails | ? (CMake 3.15+, NASM 2.13+, documented compilers MSVC/GCC/Clang; NASM `-fobj` OMF and `-fwin32` COFF outputs exist) | [V] MMX-only routines with `emms`, CPUID gated by EFLAGS ID, no CMOV test; [?] on real hardware | IJG licence for the libjpeg API library (same obligations as above: README unaltered in source distributions, changes documented, IJG acknowledgement in binary documentation); Modified BSD-3 for TurboJPEG API and build system (keep notice; no endorsement); zlib licence for the SIMD sources (keep notice in source; mark altered versions). Static linking: no additional obligation beyond the notices [I] |
| zlib 1.3.2 (current) | DEFLATE | in use: vendored unchanged subset, pinned hash | [V] | [V] scalar | zlib licence: do not misrepresent origin; mark altered source versions; keep the notice in source distributions; acknowledgement in binaries appreciated, not required [V, LICENSE] |
| libdeflate | DEFLATE, whole buffer | 1 if adopted | ? (C11-oriented: GCC 4.9+, Clang 3.9+, recent MSVC) | ? (run-time dispatch; generic path assumed [I]) | MIT: include the copyright and permission notice in all copies or substantial portions (source and binary documentation) [V, COPYING] |
| Pixman | conversion, composition, masks | 1 if adopted; P1 priority below libjpeg-turbo | ? | [V, source] the examined MMX code needs MMX extensions (`PMULHUW`, `PSHUFW`, `PMOVMSKB`): generic C paths only (§4) | MIT [V, pixman.org]; per-file notices unverified (COPYING not read) |
| libjpeg `jquant2.c` (in tree) | palette mapping | already linked, unused | [V] | [V] scalar | IJG, as libjpeg 9f |

All candidates' licences are compatible with the project's policy and with keeping
project-owned code MIT. Binary release notes and Help, About must carry every required notice;
`THIRD_PARTY.md` records version, licence, use and category per component (AGENTS.md,
"Licensing").

## 5. Floating point in the current client (audit 2026-12-11) [V unless marked]

- Project-owned production code (`libsplitweb/src`, `include`, `client-win32/src`) uses no
  floating point.
- Every OpenWatcom build uses `-fpc`: floating point becomes calls to run-time helpers, never
  inline x87. The only such calls in linked production code come from `jidctflt.c` and the
  `JDCT_FLOAT` table of `jddctmgr.c`, which the configured decoder does not reach (`dct_method =
  JDCT_ISLOW`) [I: source reading, not traced].
- The executable contains x87 instructions only in the OpenWatcom run-time library (floating-
  point helpers, the FPU probe and `_fpreset`). Whether they execute at start-up, and whether the
  program would run without an FPU, is not verified; the baseline assumes an x87 (D-064).
- `check_exe.py` forbids MMX, SSE, CMOV, CPUID, RDTSC and P6 x87 additions (`fcomi`, `fcmov`), and
  allows the base x87 set; it does not flag helper calls. An MMX path would need a dispatch-aware
  exception in that check (a separate decision).
- Floating point is used in test and diagnostic tools only (`sw_bench.c`, `sw_jpegdec.c`,
  `test_codec.c`, the Python analyses).

## 6. Open questions for a later, separately authorized step

1. Can libjpeg-turbo's i386 MMX objects be assembled (NASM, `-fobj` or `-fwin32`) and linked with
   OpenWatcom, and called with `__cdecl`, in a host-only experiment?
2. Do the resulting objects pass `check_exe.py` with MMX allowed only behind run-time dispatch,
   while the generic path stays 486/387?
3. What are the decode-time gains on the Pentium MMX 233 for islow IDCT, colour conversion and
   upsampling, measured with the existing benchmark tool, and what fidelity change results?
4. Option A versus C: size of the integration, licence notices, maintenance.
