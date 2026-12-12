# D4 original-MMX libjpeg-turbo integration

D4 adds a third JPEG build selection, `JPEG=turbo-mmx`: the libjpeg-turbo 3.2.1 decoder of D3
with its original-MMX i386 routines, chosen at run time when the processor reports MMX, and the
scalar code otherwise (D-149). `JPEG=ijg` (IJG 9f, the default until D5) and `JPEG=turbo` (D3
scalar) are unchanged; each build links exactly one JPEG decoder. Host integration and
validation were completed on 2026-12-11; physical validation on the Pentium MMX 233 is
recorded below. D4 was accepted on 2026-12-12 on its implementation, host validation, ISA audit,
scalar/MMX equivalence and isolated P233 benchmarks; its measurements predate the MMX call
counting (`c340855`) and the COUNT=0 performance build (`8fffbbc`). One gap remains: MMX decoding inside the production
client on hardware is not shown, because both smoke jobs found too little available memory for
any image budget.

## Selected routines

The upstream decoder calls its SIMD hooks (`jsimd_set_*`, `jsimd_*`) from `jdcolor.c`,
`jdsample.c`, `jdmerge.c` and `jddctmgr.c` when `WITH_SIMD` is defined. D4 vendors, unchanged,
the six i386 MMX entry files that implement the decompression hooks and the files they include:

| Object | Routines (entry points) | Reached with the adapter's settings |
|---|---|---|
| `jdcolor-mmx` | YCbCr to RGB (`jsimd_ycc_rgb_convert_mmx`) | yes: every colour stream |
| `jdsample-mmx` | h2v1 and h2v2 fancy upsampling; h2v1 and h2v2 plain upsampling | fancy: yes (4:2:2, 4:2:0); plain: no |
| `jidctint-mmx` | accurate integer IDCT (`jsimd_idct_islow_mmx`) | yes: every stream |
| `jdmerge-mmx` | h2v1 and h2v2 merged upsampling with colour conversion | no (fancy upsampling is on) |
| `jidctfst-mmx` | fast integer IDCT (`jsimd_idct_ifast_mmx`) | no (`JDCT_ISLOW`) |
| `jidctred-mmx` | 2x2 and 4x4 reduced IDCTs | no (scale 1:1) |

The adapter (`src/sw_jpeg.c`) sets `JDCT_ISLOW`, RGB output, scale 1:1 and the library's
default fancy upsampling, as in D3. A greyscale stream is therefore accelerated only in its
IDCT; its grey-to-RGB expansion stays scalar. The merged, plain-upsampling, fast-IDCT and
reduced-IDCT routines are linked and audited but not selected by these settings. They stay
linked so that D5 can evaluate merged or non-fancy upsampling and a faster IDCT (deferred,
below) without a new audit. They account for about 7.5 KiB of the 15,104 bytes of MMX code.

The upstream dispatcher `simd/jsimd.c` and CPU detection `simd/i386/jsimdcpu.asm` are not
used: they select SSE, SSE2, AVX2 and 3DNow! code, and the detection executes `XGETBV`.
Splitweb supplies its own (`libsplitweb/src/sw_jsimd.c`, `src/sw_cpu.c`), which can answer
only "MMX" or "none". The SSE, SSE2, AVX2 and 3DNow! files, the encoder routines and the
RGB565 output path are not vendored. No other SIMD architecture is implemented.

## Build and provenance

- **Sources.** 16 upstream files are added to `third_party/libjpeg-turbo` (`UPSTREAM.sha256`,
  107 entries; `PROVENANCE`): the six entry files and two included fragments
  (`jdcolext-mmx.asm`, `jdmrgext-mmx.asm`), four NASM include files (`simd/nasm/`), the C
  declarations (`simd/jsimd.h`, `jsimddct.h`, `jsimdconst.h`) and `src/jchuff.h`, which
  `jsimd.h` includes. They come from the signed 3.2.1 release archive used in D3 and are
  byte-identical to it. The SIMD source is under the Zlib license (`LICENSE.md`).
- **Configuration.** `config/jconfigint.h` defines `WITH_SIMD` and `SIMD_ARCHITECTURE I386`
  only when `SW_JPEG_MMX` is defined and only for the 8-bit wrappers, as upstream's CMake
  scopes it. `config/jconfig.h` refuses `WITH_SIMD` without `SW_JPEG_MMX`. Preprocessing all 53
  translation units of the `JPEG=turbo` build gives byte-identical output before and after
  the change. In `JPEG=turbo-mmx` 11 units change: the 8-bit wrappers that hold the hooks, plus
  `jdapimin.c` (`simd_support` initialised), `jmemmgr.c` (`ALIGN_SIZE` 32) and `jpeg_nbits.c`,
  which becomes empty on i386 and is left out of that build (OpenWatcom rejects an empty unit).
  `CONFIG.sha256` holds the new hashes; `make -C third_party verify` checks both manifests.
- **Assembler.** NASM 3.02 (BSD-2-Clause; libjpeg-turbo needs 2.13 or later), built from the
  source archive (SHA-256 in `THIRD_PARTY.md`; upstream publishes no checksum or signature, and
  the archive's `git.id` matches the upstream tag). The make rule refuses any other version.
  Flags: `-fwin32 -DWIN32` (COFF) with the upstream include paths.
- **Object format.** COFF and OMF were both assembled and linked with `wlink` (`system nt`
  and `system linux`). OMF rounds the routines' 32-byte section alignment up to 256 bytes;
  COFF keeps 32 and is used. In the link the code forms its own CODE segment `.text` and the
  constant tables a DATA segment `.rdata` in DGROUP, next to the compiler's `_TEXT` and `CONST`.
- **Commands.** With the pinned OpenWatcom and NASM on `PATH`:

```sh
make -C third_party verify
make -C libsplitweb JPEG=turbo-mmx test clang sanitize differential watcom
make -C libsplitweb JPEG=turbo-mmx owlinux-qemu owlinux-trace   # OpenWatcom Linux build, QEMU
make -C client-win32 JPEG=turbo-mmx check
```

## Calling convention and ABI

The routines are `cdecl` (`jsimdext.inc` with `WIN32`): arguments on the stack, caller
cleanup, result in `EAX`, `EBX`, `ESI`, `EDI` and `EBP` preserved, a leading underscore on
every symbol. OpenWatcom's default for C is its register convention (`-4r`), so the
declarations in `sw_jsimd.c` carry `__cdecl` explicitly; no compiler-wide convention changes.
The disassembly of each routine was checked: prologue, `EBP`-relative arguments, saved
registers restored, stack realigned to 8 bytes within the routine and restored, `EMMS` before
the epilogue, no undefined external symbols. The wrappers pass the same arguments as
upstream's `jsimd.c` (output width for plain, merged and colour routines, the downsampled width
for fancy upsampling, `compptr->dct_table` for the IDCTs). Run-time checks: exact output for
every fixture in both modes, a colour-conversion test over widths 1 to 70 against libjpeg's
fixed-point formula with a guard that nothing is written past the row, and x87 arithmetic after
every MMX decode (below).

## CPU detection and dispatch

- `sw_cpu_mmx()` (`src/sw_cpu.c`, 68 bytes of OpenWatcom inline assembly) toggles EFLAGS bit 21
  (ID) and restores EFLAGS; only if the bit changes does it execute `CPUID` leaf 0, and only if
  the highest leaf is 1 or more, leaf 1; it returns `EDX` bit 23. Elsewhere (GCC, Clang,
  16-bit) it returns 0. No vendor or model heuristic is used.
- libsplitweb keeps no global or static mutable state, so the choice is made per decode: the
  adapter calls `sw_jsimd_select` after `jpeg_create_decompress`, which sets the decompressor's
  `simd_support` to `JSIMD_MMX` or `JSIMD_NONE`. Each `jsimd_set_*` hook answers `JSIMD_MMX` only
  when that is set and its own conditions hold (8-bit samples, RGB output order for the colour
  and merged routines, the IDCT's table layout); every other case falls back to upstream's
  scalar code. The cost is two `CPUID` executions per JPEG decode.
- **Forcing scalar.** `sw_decode_req.simd` and `sw_session_params.simd` take `SW_SIMD_AUTO` (0,
  the default) or `SW_SIMD_OFF`; any other value is a parameter error. `sw_decode_result.simd`
  reports whether the MMX routines were enabled, and `sw_simd_caps()` whether they are built in
  and the CPU reports MMX. The client reads `[images] JpegMmx = 0` to force scalar, and logs the
  capability and the choice once per session (MMX builds only). These are local settings, not
  protocol: nothing on the wire changes.

## Instruction-set verification

- **Objects.** `client-win32/tests/audit_mmx.py` decodes every assembled object before the link:
  5,073 instructions in 29 functions, 2,906 of them MMX, 34 distinct MMX mnemonics, all in the
  original MMX set; the rest are 386 integer instructions and 585 single-byte `NOP` paddings. No
  x87, `CPUID`, MMX extension (`pshufw`, `pavgb`, `pmovmskb`, `movntq`...), SSE, SSE2, 3DNow!,
  multi-byte `NOP` or `CMOV`. Every `RET` reached after MMX code follows an `EMMS` (linear scan
  from each code symbol).
- **Executable.** `check_exe.py --jpeg turbo-mmx` uses the verbose map to declare dispatched
  regions: the `.text` contributions of the six MMX objects (486 integer plus original MMX) and
  the `_TEXT` contribution of `sw_cpu.obj` (486/387 plus `CPUID`). Everything else stays on the
  486/387 list, so MMX or `CPUID` anywhere else fails, as do the MMX objects in any other build.
  The EMMS scan is repeated on the linked code. Result: 6 contributions, 15,104 bytes, 5,073
  instructions, 2,906 MMX, 29 functions, 2 `CPUID` (both in `sw_cpu.obj`), 57 of 57 reviewed
  OpenWatcom ambiguities; the decoder notice must match the selection.
- **Checker changes.** The MMX list and region rules are in `isa486.py` with 17 unit tests
  (original MMX accepted in a region; MMX extensions, SSE, 3DNow!, x87, `CPUID` and `CMOV`
  rejected there; region boundaries). Two gaps were fixed: `objdump` prints the P6 multi-byte
  `NOP` (`0F 1F`) as `nop` with an operand, which is now reported as beyond the 486 set; and a
  module name of 16 or more characters, which the map prints on a line of its own, was not
  attributed to its segment rows. Neither changed the result of the existing builds.
- **Static, not dynamic.** The checks show which instructions the executable can contain and
  where; that the MMX regions are reached only after `CPUID` reports MMX rests on the dispatch
  code and the tests below.

## Reachability, fallback and x87 state

- **Host (GCC, Clang, sanitizers, s390x).** The MMX selection compiles with the hooks but no
  assembly (`SW_JSIMD_ASM` is 0): every decode reports scalar, and the outputs equal the
  `JPEG=turbo` hashes.
- **OpenWatcom Linux build on this host (MMX processor).** `make owlinux` builds the library
  tests with the Win32 compiler flags and the MMX objects for Linux. The JPEG tests run twice,
  `SW_SIMD_AUTO` (MMX used) and `SW_SIMD_OFF`: every fixture's output hash equals the scalar
  turbo hash in both modes, alternating modes in one process six times leaves the x87 stack
  usable (`149.25` recomputed after each), invalid modes are refused, and allocation failure
  is injected at every point in both modes.
- **Emulation (QEMU user mode, i386).** `make owlinux-qemu` runs the same tests under the `486`,
  `pentium`, `pentium2` and `pentium3` models; `make owlinux-trace` runs `tests/jsimd_probe.c`
  (three AUTO decodes: 4:2:0, greyscale, 4:4:4) under `qemu-i386 -d in_asm` and classifies every
  translated instruction with `tests/qemu_trace_isa.py`:

  | Model | ID / CPUID | Dispatch | Translated code |
  |---|---|---|---|
  | `486` | ID toggles; leaf 1, EDX `00000009` (no MMX) | scalar | 9,209 instructions, no MMX, nothing beyond 486/387 except 5 `CPUID` |
  | `pentium` | leaf 1, EDX `008003bd` (MMX) | MMX | 1,129 MMX instructions in 19 blocks, 3 `EMMS` |
  | `pentium2`, `pentium3` | leaves 2, 3 (MMX) | MMX | as `pentium` |
  | `pentium2`, forced `SW_SIMD_OFF` | | scalar | no MMX |

  All give the same output hashes. Limits: QEMU executes MMX instructions whatever the model,
  so a wrong dispatch would not fault; its `486` model has a toggling ID bit, so the branch for a
  processor without `CPUID` (early 486) is verified by inspection only; and emulation is never
  evidence for real hardware. No non-MMX processor (486, Pentium without MMX, Cyrix 6x86 or
  Pentium Pro) has run this build.

## Memory and size

- **Workspace.** `WITH_SIMD` raises the memory manager's `ALIGN_SIZE` from the default to 32,
  so pool allocations are padded more. Measured on the fixtures: host peak `W` 178,358 B against
  178,062 B for scalar turbo, one more allocation point (29 injected failures against 28); the
  routines allocate nothing themselves, their temporaries are on the stack. The SIMD alignment is
  applied by the memory manager inside its pools, so `sw_jmem.c`'s allocator needs no change.
  `W_max` stays 384 KiB. The P233 peaks are below.
- **Executable** (Win32 client, `client-win32/build/<selection>/splitweb.map`):

  | Segment | `JPEG=turbo` | `JPEG=turbo-mmx` | Change |
  |---|---:|---:|---:|
  | `_TEXT` (compiled code) | 395,231 | 397,231 | +2,000 (dispatcher, CPU check, client log) |
  | `.text` (MMX code) | 0 | 15,104 | +15,104 |
  | `CONST2` (tables) | 118,312 | 53,076 | −65,236 |
  | `.rdata` (MMX constants) | 0 | 448 | +448 |
  | `CONST`, `_DATA`, `_BSS` | 29,902 / 944 / 245,973 | unchanged | 0 |
  | `SPLITWEB.EXE` file | 566,784 | 519,680 | −47,104 |

  The file shrinks because `jpeg_nbits.c` and its 64 KiB `jpeg_nbits_table`, an encoder table
  that the scalar turbo build links but the decoder never reads, are left out of the MMX build.
  Without that effect MMX adds about 17.5 KiB (code and constants). Removing the table from the
  scalar build is a footprint optimisation and is deferred (below). Heap residency and Windows
  98 page residency of the image are not measured by these figures.

## Validation (host)

All on 2026-12-11, with the D4 changes applied to `c8050cb`:

| Check | `ijg` | `turbo` | `turbo-mmx` |
|---|---|---|---|
| `make test`, `clang`, `sanitize`, `s390x-run` (libsplitweb) | 264,393 passed, 0 failed | 264,419 / 0 | 264,843 / 0 |
| `make differential` | 12,663 inputs equal | same | same |
| `make watcom` (Win32 and 16-bit) | builds, no warnings | same | same |
| `make owlinux` (OpenWatcom Linux, MMX processor) | | | 264,726 / 0, MMX used |
| `make owlinux-qemu` (`486`; `pentium`, `pentium2`, `pentium3`) | | | 264,723 / 0 (the MMX conversion test is skipped without MMX); 264,726 / 0 each |
| `make -C client-win32 check` | ok, 57/57 ambiguities | ok, 57/57 | ok, 57/57, MMX and `CPUID` regions as above |
| `make -C client-win32 fixturecheck` | | | 412,637 checks, 0 failures |
| `make -C third_party verify check` | ok | ok | ok |

- JPEG regression: `turbo-mmx` uses the `turbo` hashes, exact in both modes; E_max 0 against
  them. Allocation failure injected at every point: 29 points against 28 for scalar turbo (one
  more allocation from the larger alignment), every one recovered with nothing left allocated.
- After the call counting (`c340855`): `make test` ijg 264,447, turbo 264,473, turbo-mmx 264,951
  passed, 0 failed; turbo-mmx `sanitize` 264,951 / 0 and `differential` 12,663 equal; `owlinux`
  264,834 / 0 (MMX calls counted); `owlinux-trace` (`486`, `pentium`) ok; `watcom` builds; client
  `check` for turbo and turbo-mmx ok (57/57), `fixturecheck` 412,637 / 0; the client stays 519,680 B.
- Reproducibility: two clean builds of the `turbo-mmx` client are byte-identical once the PE
  time stamp is zeroed (519,680 bytes).
- `make d4-bench-owl` (the benchmark below, natively on the development host with MMX): all 12
  streams exact in both modes in RGB555, PAL8 static and PAL8 lazy; host times not used.

## Physical validation on Pentium MMX 233 (2026-12-11)

Target: the primary performance reference, Pentium MMX 233 (family 5 model 4), 65,020 KiB,
Windows 98 Lite 4.10.2222 A, 1024x768 at 8 bits per pixel (palette device), performance counter
1,193,180 Hz. Identity from the runner instance and the client's `info` output; the client and
the benchmark both reported "CPU MMX yes". W9xRunner CLI only, one job at a time, 120 s timeout,
no screenshot. All three authorised jobs used; the third was a user-authorised repeat of the
smoke test, not an automatic retry:

| Job | Content | Payload | Exec | Result |
|---|---|---|---|---|
| `20261211-221614-27b1bb32` | `turbo-mmx` client, browsing-server smoke (D3 script) | 520,488 B | 5.4 s | exit 0, `RESULT: ok`, heap and GDI live 0; **no image decoded** (below) |
| `20261211-221718-afd6c5af` | `D3_TURBO.EXE` (D3 scalar build) then `D4_MMX.EXE` | 1,099,718 B | 44.6 s | exit 0; `mismatches=0 failures=0` in both |
| `20261211-231122-ffd22b7c` | the smoke test repeated, client with MMX call counting (`c340855`) | 520,488 B | 5.0 s | exit 0, `RESULT: ok`, heap and GDI live 0; **no image decoded** again (below) |

### Paired benchmark (job `20261211-221718-afd6c5af`)

`D4_MMX.EXE` (`libsplitweb/tests/sw_d4_bench.c`, `make JPEG=turbo-mmx d4-bench-w32`) decodes the 12
D3 streams with the MMX routines forced off and in the automatic mode, interleaved, and checks
every verified decode against the libjpeg-turbo scalar hash. All 64 verified decodes were exact
and reported MMX exactly in the automatic mode. Times in ms; RGB555 is the median of 4 per mode,
the D3 builds' figures the median of 3. The IJG column is from D3 job `20261211-205051-9d33101f`
(same machine, an earlier job: indicative only).

| Stream | IJG 9f (D3) | turbo scalar build | `turbo-mmx` forced scalar | `turbo-mmx` MMX | MMX vs forced scalar | MMX vs IJG |
|---|---:|---:|---:|---:|---:|---:|
| s_180_420 | 41.3 | 32.4 | 32.8 | 14.7 | 2.24× | 2.81× |
| s_180_422 | 37.0 | 33.9 | 34.9 | 15.4 | 2.27× | 2.41× |
| s_180_444 | 36.7 | 36.9 | 37.1 | 17.0 | 2.19× | 2.16× |
| s_180_grey | 18.9 | 20.5 | 20.0 | 12.4 | 1.61× | 1.52× |
| m_360_420 | 151.6 | 113.4 | 115.8 | 47.5 | 2.44× | 3.19× |
| m_360_422 | 132.5 | 152.5 (one slow rep) | 118.6 | 50.3 | 2.36× | 2.63× |
| m_360_444 | 123.2 | 121.7 | 122.4 | 55.9 | 2.19× | 2.20× |
| m_360_grey | 62.4 | 65.1 | 65.7 | 40.4 | 1.63× | 1.54× |
| l_640_420 | 331.9 | 245.8 | 244.8 | 99.6 | 2.46× | 3.33× |
| l_640_422 | 293.9 | 246.9 | 254.8 | 107.9 | 2.36× | 2.72× |
| l_640_444 | 255.4 | 260.7 | 261.2 | 121.9 | 2.14× | 2.09× |
| l_640_grey | 139.2 | 146.6 | 144.2 | 88.9 | 1.62× | 1.57× |
| sum of 12 | | | 1,452.3 | 671.9 | 2.16× | |

- **PAL8 with the stand-in palette's static LUT** (minimum of 2): 2.27–2.63× for colour, 1.70–1.72×
  for greyscale, 2.30× over the 12 (1,420.9 → 618.6 ms); 640x480 4:2:0 239.9 → 91.3 ms.
- **PAL8 with the dynamic palette's lazy map** (fresh map per mode, cold then warm decode): at
  640x480 4:2:0 cold 341.2 → 189.9 ms, warm 269.3 → 118.7 ms. The lazy fill costs about 71–72 ms
  in both modes; it is not decoder work, and with MMX it is now about 37% of a first decode of that
  image. Map storage 36,872 B, as in D2.
- **Forced scalar in the MMX build** is within −2.4% to +3.2% of the D3 scalar build on 11 streams
  (the 12th's D3-build median includes a slow repetition), with no consistent direction: no
  measurable cost of `WITH_SIMD` on the scalar path at this precision.
- **Greyscale**: only the IDCT runs in MMX, so the gain is smaller (1.61–1.63×), but the D3
  regression against IJG (scalar turbo 4.7–9.9% slower) becomes a 1.52–1.57× gain.
- **Workspace**: `W` peaks are equal in both modes and 0–1,200 B above the D3 scalar build
  (alignment 32): at most 43,904 B (640x480 4:2:0), against `W_max` 393,216 B.
- **Run**: `D4_MMX.EXE` took 26.9 s of the job; output buffered, written once (`D4BENCH.TXT`).

### Production smoke test (job `20261211-221614-27b1bb32`)

The client, `JPEG=turbo-mmx` (519,680 B), ran the D3 smoke script through the browsing server
(real Chromium, sandboxed) and the recording relay, in explicit plaintext on the development LAN.
It started, logged `images: JPEG MMX routines built in; CPU MMX yes; [images] JpegMmx auto: MMX`,
browsed the five pages, went Back and exited cleanly (heap and GDI objects live 0, committed
private memory 2,188 → 2,384 KiB). It decoded no image: the machine reported 7,454,720 bytes of
available physical memory (8,851,456 in D3 job 3), and the image budget of IMAGES.md §4 (`V − O −
H`, with O and H unchanged from D3) was negative, so the client chose tier 0 ("insufficient memory
for images") and every image became a server placeholder, as designed. The MMX decode path was
therefore not exercised in the production client on hardware; its decoder code is the one the
benchmark ran. The available memory is the machine's state, not changed by the agent.

**Authorised repeat (job `20261211-231122-ffd22b7c`).** After the instrumentation below, the same
script ran once more, as authorised for an operator-restored memory state, with the image budgets,
guards and `W_max` unchanged. The machine reported 7,303,168 bytes available (7,324 KiB at start,
6,960 KiB at end): `A` 0 (tier 0), `W_max` 49,152, 0 decodes, and the new summary line read
`perf: JPEG MMX routines ran in 0 of 0 decodes, 0 calls`. The client started, detected and
selected MMX, browsed, went Back and exited cleanly (heap and GDI objects live 0; committed
private 2,188 → 2,384 KiB). As instructed, the work stopped there; no further retry is
authorised. Not shown on hardware therefore: MMX execution inside the production client,
decoded-buffer CRCs against the scalar turbo reference, image rendering and cached repaint with
MMX-decoded copies, and client-side decoder timings and workspace. The prepared check for a later
run is `tests/d1_verify.py` with the scalar `libsplitweb/build/turbo/sw_jpegdec` on the relay
recordings, plus the `mmx N` field of each `crc:` line.

### Evidence that MMX code ran (instrumentation, `c340855`)

Selection alone (`sw_decode_result.simd`) shows that the MMX routines were enabled. Each MMX wrapper
in `sw_jsimd.c` now also counts its call for the decode in progress; the decode reports the count in
`sw_decode_result.simd_calls`, the image store adds `simd_decodes`, `simd_calls` and
`last_simd_calls` to its statistics, and in `JPEG=turbo-mmx` builds the client appends `mmx N` to
each decoded copy's `crc:` line and logs `perf: JPEG MMX routines ran in N of M decodes, C calls`.
The codec tests require calls exactly when MMX is enabled. Under QEMU the probe reported 168, 15 and
62 calls for the 64x48 4:2:0, 33x17 greyscale (15 IDCT blocks) and 33x17 4:4:4 (45 IDCT blocks and
17 colour rows) fixtures with the `pentium` model, and 0 with `486`. The cost is one call and an
increment per IDCT block or row (about 7,200 blocks for a 640x480 4:2:0 image); the benchmark
above was measured before this change.

## Deferred (not implemented in D4)

Tracked separately, each with its own evidence before any change:
- the first-use cost of the PAL8 lazy map (D2), separated from decoder time below;
- the ~920 ms client-context excess observed in D3 (`docs/d/D3-LIBJPEG-TURBO.md`);
- the scalar libjpeg-turbo greyscale regression against IJG 9f and its cache-footprint
  hypothesis (D3);
- a faster integer IDCT, and merged or non-fancy upsampling (MMX routines linked, not selected);
- adaptive server-side image resizing;
- exact nearest-colour search optimisations and static LUTs for common palettes;
- memory residency and binary footprint. A future footprint optimisation for the scalar
  `JPEG=turbo` build: it links `jpeg_nbits.c` and its 64 KiB `jpeg_nbits_table` (CONST2
  0x10000), an encoder table the decoder never reads; leaving it out would remove about 64 KiB
  from that build, as `JPEG=turbo-mmx` already shows (−65,236 B of CONST2);
- no project RGB555 or PAL8 SIMD conversion: `sw_conv_row` stays scalar C.
