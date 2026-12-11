# D3 scalar libjpeg-turbo integration

Host integration and validation were completed and accepted on 2026-12-11 (`6b19bee`);
paired physical validation on the Pentium MMX 233 reference machine was completed on
2026-12-11 for final D3 acceptance. IJG 9f remains the default until D5 evaluates all
configurations. The alternate build uses the libjpeg API from libjpeg-turbo 3.2.1 with
SIMD disabled. D4 and D5 remain pending.

## Build and provenance

The [official 3.2.1 release](https://github.com/libjpeg-turbo/libjpeg-turbo/releases/tag/3.2.1)
compiled and linked in a scratch OpenWatcom v2 trial. The release archive SHA-256 and
[detached signature](https://libjpeg-turbo.org/Downloads/DigitalSignatures) were verified.
`third_party/libjpeg-turbo/PROVENANCE` records the digest, signing fingerprint, license scope
and subset. `make -C third_party verify` checks both selections' sources and configuration.

The two makefiles use `third_party/codecs.mk` and link explicit object lists. Select
`JPEG=ijg` or `JPEG=turbo`. The turbo selection writes below `build/turbo` by default and
below `B/turbo` when a build directory is supplied. For example:

```sh
make -C third_party verify
make -C libsplitweb JPEG=turbo test clang sanitize differential
make -C client-win32 JPEG=turbo check fixturecheck
```

The Win32 check uses the pinned OpenWatcom on `PATH` with `WATCOM` configured as for IJG.
Project C uses the existing C89 flags. The upstream subset compiles in the tested modes of
OpenWatcom, GCC and Clang. It uses compiler facilities beyond ISO C89, including `long long`
in crop/skip checks and `stdint.h` in the allocator. The local configuration avoids unused
environment hooks and adapts inlining to OpenWatcom. Upstream sources are byte-identical.

The public `JSAMPLE` API is 8-bit. In 3.2.1 the shared controllers still reference internal
12-bit and 16-bit implementations. Linking the upstream precision wrappers satisfied those
references without private error stubs. This increases the executable size, as does the
upstream 64 KiB bit-count table selected by this OpenWatcom build. The release also contains
original i386 MMX sources. D4 will audit the selected assembly, assembler and calling convention.

## Decoder boundary

The protocol session's structure walker still rejects non-SOF0 input, unsupported precision
and multiple scans. Both adapters also check geometry, 8-bit precision and baseline DCT
scan parameters after `jpeg_read_header`, before `jpeg_start_decompress`. The standalone
decode API applies the adapter checks. Full wire-profile validation remains the session
walker's responsibility. The adapter skips APPn and COM and sets the JPEG colour space
explicitly. The IJG build also sets `color_transform = JCT_NONE` using its additional field.

`sw_jmem.c` uses the selected allocator ABI. Turbo's availability callback uses `size_t`.
All requests still go through the existing workspace account, with backing store disabled.
Allocation failure and JPEG errors unwind through `longjmp` and release pools and partial
copies. Both decoders supply an RGB scanline to `sw_conv_row`. Destination format conversion,
padding, the PAL8 tie-break and the 384 KiB workspace limit use the existing project rules.

## Validation and limits

Both Win32 builds passed the Windows 95 import and scalar 486/387 instruction checks. Both
matched the 57 reviewed ambiguous OpenWatcom locations. The checker caught two additional
sites when the link moved a project logging table. Storing the labels as fixed-width strings
removed the pointer table from CODE. The static check still uses a linear sweep.

- GCC, Clang, ASan/UBSan/LeakSanitizer and emulated big-endian s390x passed 264,321 checks
  for IJG and 264,347 for turbo. The JPEG suite exercised 25 fixtures, four output formats,
  split reads and injected memory failures. IJG retained its four existing, narrowly scoped
  signed-shift sanitizer exclusions. Turbo needed no exclusions.
- Both codec selections passed 12,663 decoder and 12,663 session differential inputs. The
  shared reference client passed 95 tests, all 81 vectors checked, and the server passed
  147 tests with Chromium sandboxing verified.
- Both Win32 host suites passed under sanitizers, including 218 capability checks and 412,637
  fixture checks per backend. The OpenWatcom library built both 32-bit configurations and
  the existing codec-free 16-bit small, compact and large targets. The scratch turbo package
  included both upstream notices and verified against its checksum manifest.

| Measure | IJG 9f | libjpeg-turbo 3.2.1 |
|---|---:|---:|
| OpenWatcom `SPLITWEB.EXE`, bytes | 370,176 | 565,760 |
| Host JPEG fixture workspace peak, bytes | 233,928 | 178,062 |
| Host profile 4 combined JPEG pressure peak, bytes | 2,935,184 | 2,936,768 |
| Host profile 4 headroom excluding the 16 KiB slack, bytes | 714,640 | 713,056 |

The pressure test holds a PAL8 map, encoded images, decoded copies and two documents while
decoding JPEG. It checks space for the full 384 KiB workspace reserve against the session
limit excluding the 16 KiB slack. Allocator peaks are charged bytes from host tests. Executable
size measures the linked file. Win98 page faults, working set, legacy performance and physical
execution remain unmeasured for D3.

Two independent OpenWatcom builds of each configuration match byte-for-byte after normalizing
the PE timestamp. The 18 JPEG fixture hashes for turbo are in
`libsplitweb/tests/jpeg_turbo_hashes.h` and can be regenerated with
`libsplitweb/tests/gen_jpeg_hashes.py` and the selected `sw_jpegdec`. The IJG reference is
preserved. Both 192-case benchmark streams use identical encoded bytes and all 60 lossless
case hashes agree. Turbo's reviewed case table is `libsplitweb/tests/bench/cases-turbo.tsv`.
See `docs/BENCHMARKS.md` for the benchmark stream hashes.

## Integration review

Bounded inspection of the accepted D3 integration (`6b19bee`) verified all eight criteria:

1. **12-bit and 16-bit upstream references.** `third_party/libjpeg-turbo/src/jdmaster.c`
   and `jdapistd.c` reference internal 12-bit and 16-bit entry points (`j12*`, `j16*`,
   `process_data_{12,16}`) unconditionally. `third_party/codecs.mk` resolves them by compiling
   and linking the upstream precision wrappers (16 `*-12.c` and 7 `*-16.c` files under
   `src/wrapper/`), with zero private stubs and zero upstream patches. Runtime 8-bit guards
   in `sw_jpeg.c` and `sw_image.c` reject non-8-bit inputs before decompression starts.
2. **Unused decoder code and executable size.** `third_party/libjpeg-turbo/config/jconfig.h`
   leaves optional `jmorecfg.h` decoder features enabled (`DCT_IFAST`, `DCT_FLOAT`,
   `D_MULTISCAN`, `D_PROGRESSIVE`, `D_LOSSLESS`, `IDCT_SCALING`, `UPSAMPLE_MERGING`,
   `QUANT_1PASS`, `QUANT_2PASS`; arithmetic decoding is not linked), and OpenWatcom selects
   the 64 KiB `jpeg_nbits_table` (`src/jpeg_nbits.c`). In host GCC x86-64 objects
   (`libsplitweb/build/turbo/tp/gcc/`), `jpeg_nbits.o` (65,568 B), the 12-bit wrappers
   (89,530 B), the 16-bit wrappers (21,771 B), and unused 8-bit/common decoder modules
   (`jidctflt/fst/red`, `jquant1/2`, `jdmerge`, `jdphuff`, `jdlhuff`, `jdlossls`,
   `jddiffct`: 41,434 B) total ~218 KiB, consistent with the OpenWatcom `SPLITWEB.EXE`
   growth of +195,584 B (370,176 B IJG vs 565,760 B turbo; the paired benchmark executables
   `D3_IJG.EXE` 245,248 B vs `D3_TURBO.EXE` 440,832 B show the identical +195,584 B delta).
   Size optimization is intentionally deferred until after D4/D5 evaluation.
3. **Configuration-header reproducibility and hash coverage.** `third_party/libjpeg-turbo/UPSTREAM.sha256`
   covers all 91 vendored upstream files, and `CONFIG.sha256` covers both locally authored
   headers (`config/jconfig.h` and `config/jconfigint.h`). `make -C third_party verify`
   checks both manifests. (Note: `third_party/Makefile check` compiles only `zlib` and IJG
   `libjpeg`; `libjpeg-turbo` compilation is exercised by `libsplitweb` and `client-win32`
   under `JPEG=turbo`.)
4. **384 KiB workspace limit (`W_max`).** `CAPS_WS_JPEG` (`client-win32/src/caps.h`) remains
   393,216 B. `sw_jmem.c` adapts `jpeg_mem_available` to `size_t` under
   `LIBJPEG_TURBO_VERSION_NUMBER` with backing store disabled, and all allocations remain
   bounded by the workspace account.
5. **Static executable size vs resident memory.** Linked PE sizes are 370,176 B (IJG) and
   565,760 B (turbo, `splitweb.map`: CODE 396,010 B, `CONST`+`CONST2` 148,114 B including
   both the 32 KiB D2 stand-in LUT and turbo's 64 KiB `jpeg_nbits_table`, `_BSS` 245,973 B).
   `VirtualQuery` committed private pages in the live Win98 smoke run were 2,236 KiB at start
   and 2,940 KiB at end, which does not measure Win98 demand-paged image residency or page
   faults; image-page residency and paging behaviour remain unmeasured.
6. **Reviewed 57-site ISA ambiguity allow-list.** `client-win32/tests/watcom_isa_ambiguities.txt`
   pins all 57 `clib3r.lib` locations by `(archive, member, segment, offset, mnemonic, bytes)`,
   enforced identically by `check_exe.py` for both `JPEG=ijg` and `JPEG=turbo`.
7. **Single JPEG backend per configuration.** `third_party/codecs.mk` accepts only `JPEG=ijg`
   (default) or `JPEG=turbo` (error otherwise), builds turbo into a separate `build/turbo`
   tree, and `check_exe.py --jpeg $(JPEG)` verifies the turbo notice is present iff
   `JPEG=turbo`.
8. **Zero upstream modifications and zero SIMD.** `UPSTREAM.sha256` verifies byte-identical
   upstream sources; `simd/` is not vendored; `config/jconfig.h` fails compilation with
   `#error` if `WITH_SIMD` or `WITH_SIMDE` is defined; no assembly or SIMD objects are built.

## Physical validation on Pentium MMX 233 (2026-12-11)

Measured on the Pentium MMX 233 reference machine (64 MB RAM, `phys_kib=65020`, Windows 98
Lite 4.10.2222 A, 1024×768 at 8 bpp palette device, QPC 1,193,180 Hz) under the lightweight
W9xRunner policy (`docs/d/D-READINESS.md` §1.1): three sequential jobs, all exit 0, zero
retries, zero screenshots, no hardware or OS changes. None of these runs establishes 486DX,
Windows 95, 16-bit display, AMD K6-family, Pentium III or low-memory (16/32 MiB) behaviour.

### Paired scalar decoder benchmark (AB and BA interleaved)

Harness: `libsplitweb/tests/sw_d3_bench.c` (`D3_IJG.EXE` 245,248 B, `D3_TURBO.EXE` 440,832 B),
launched back-to-back by `libsplitweb/tests/d3_pair.c` (`D3_PAIR.EXE` 33,792 B) on identical
input `D3BENCH.DAT` (231,878 B; generated by `libsplitweb/tests/bench/gen_d3_bench.py` from
g6 corpus images `#02` colour face and `#23` greyscale at 180×180 q85, 360×360 q70, 640×480
q50 across 4:2:0, 4:2:2, 4:4:4 and greyscale, plus a 360×360 PAL8 DEFLATE control). Total
payload: 951,750 B per job. Output: 5,596–5,597 B collected report (~11.2 KiB including
stdout).

- **Job 1 (AB: IJG → Turbo):** `20261211-205051-9d33101f`, exit 0, exec 36,779 ms,
  `mismatches=0 failures=0` for both backends.
- **Job 2 (BA: Turbo → IJG):** `20261211-205222-546adc1d`, exit 0, exec 36,772 ms,
  `mismatches=0 failures=0` for both backends.
- **DEFLATE control (360×360 PAL8, lossless exact match):** IJG binary 41.64 ms (AB 41.43,
  BA 41.86) vs turbo binary 41.88 ms (AB 41.47, BA 42.29), peak `W` 39,904 B in both,
  confirming negligible run-order drift.
- **Output determinism:** 100% of per-backend SHA-256 checks passed on hardware. Between
  backends, all 4:4:4 and greyscale outputs are bit-identical (`diff=0`), while 4:2:0 and
  4:2:2 differ as expected under D-145 (chroma upsampling rounding).

Mean of AB and BA runs on P233 (3-rep median per run for RGB555; 2-rep min per run for PAL8
static stand-in LUT; Win32 charge model granule 8 + overhead 8):

| Stream | RGB555 IJG (ms) | RGB555 Turbo (ms) | RGB555 ratio | PAL8 static IJG (ms) | PAL8 static Turbo (ms) | PAL8 static ratio | `W` peak IJG (B) | `W` peak Turbo (B) | `W` delta (B) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `s_180_420` | 41.40 | 32.67 | **1.27×** | 41.04 | 31.84 | **1.29×** | 27,888 | 26,736 | −1,152 |
| `s_180_422` | 36.98 | 33.86 | **1.09×** | 36.68 | 33.44 | **1.10×** | 23,344 | 23,664 | +320 |
| `s_180_444` | 36.28 | 36.98 | 0.98× | 35.63 | 36.60 | 0.97× | 23,216 | 24,752 | +1,536 |
| `s_180_grey` | 18.92 | 20.49 | 0.92× | 17.54 | 19.28 | 0.91× | 20,048 | 21,448 | +1,400 |
| `m_360_420` | 151.33 | 114.17 | **1.33×** | 148.36 | 112.08 | **1.32×** | 36,872 | 33,416 | −3,456 |
| `m_360_422` | 132.40 | 116.12 | **1.14×** | 130.87 | 114.54 | **1.14×** | 28,104 | 27,496 | −608 |
| `m_360_444` | 120.80 | 121.32 | 1.00× | 117.26 | 120.13 | 0.98× | 27,976 | 29,512 | +1,536 |
| `m_360_grey` | 62.46 | 67.23 | 0.93× | 58.13 | 60.85 | 0.96× | 21,992 | 23,392 | +1,400 |
| `l_640_420` | 332.37 | 247.32 | **1.34×** | 326.87 | 243.08 | **1.34×** | 50,896 | 43,344 | −7,552 |
| `l_640_422` | 294.40 | 247.54 | **1.19×** | 292.21 | 246.14 | **1.19×** | 35,536 | 33,104 | −2,432 |
| `l_640_444` | 255.87 | 262.80 | 0.97× | 253.29 | 257.55 | 0.98× | 35,536 | 36,880 | +1,344 |
| `l_640_grey` | 138.92 | 147.60 | 0.94× | 129.33 | 137.73 | 0.94× | 25,072 | 26,408 | +1,336 |

**Separating JPEG decoding from D2 PAL8 colour mapping:**
- Static stand-in LUT (`SW_PAL8_MAP_AUTO`, exact 768-byte match): init 36–38 µs, 0 B
  persistent heap (33,536 B static executable data).
- Dynamic synthetic halftone palette (`pal8_lazy_isolated`, persistent heap 36,872 B charged,
  exact cold==warm equivalence `eq=1` on every stream; mean of AB and BA):

| Stream | IJG init (µs) | IJG cold (ms) | IJG warm (ms) | IJG fill delta (ms) | Turbo init (µs) | Turbo cold (ms) | Turbo warm (ms) | Turbo fill delta (ms) | Warm ratio |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `s_180_420` | 455 | 78.27 | 43.89 | 34.38 | 527 | 68.26 | 34.90 | 33.36 | **1.26×** |
| `m_360_420` | 666 | 223.27 | 159.47 | 63.80 | 326 | 182.77 | 123.52 | 59.25 | **1.29×** |
| `l_640_420` | 322 | 430.24 | 354.95 | 75.29 | 332 | 345.80 | 272.74 | 73.05 | **1.30×** |
| `l_640_grey` | 328 | 159.19 | 155.74 | 3.46 | 375 | 167.72 | 165.97 | 1.75 | 0.94× |

- **4-image cumulative dynamic lazy session** (`s_180_420` → `m_360_420` → `l_640_420` →
  `l_640_grey`, `persist_ch=36,872 B`, all `hash_ok=1`): IJG 797.08 ms (AB 797.42, BA 796.74)
  vs Turbo 677.95 ms (AB 678.01, BA 677.89) — **1.18×** (−14.9%), with `W` peak 50,896 B vs
  43,344 B.
- **Summary of scalar P233 findings:** On chroma-subsampled colour JPEGs (4:2:0 and 4:2:2),
  scalar libjpeg-turbo 3.2.1 is **1.27–1.34× faster** (4:2:0) and **1.09–1.19× faster**
  (4:2:2), and uses up to 7.6 KiB less peak workspace `W`. On 4:4:4 it is near parity
  (0.97–1.00×), and on greyscale it is **4.7–9.9% slower** (0.91–0.96×; observed result on
  P233, not a proven microarchitectural root cause). D2 first-use lazy-fill cost is nearly
  identical between decoders (~73–75 ms on `l_640_420`), cleanly separated from decoder time.

### Production browsing-server smoke test and D-146 physical verification

- **Job 3:** `20261211-205429-62d6e443`, `client-win32/build/turbo/SPLITWEB.EXE` (565,760 B,
  SHA-256 `dbb2914a31973ce05300bd3b9be02b55519d3c6bcb88971267b98e7142ca0319`) + `D1.INI` +
  `D3SMOKE.TXT` (total payload 566,568 B), exit 0, exec 13,912 ms, `SPLITWEB.LOG` 13,875 B,
  `RESULT: ok (0 errors, 0 checks skipped)`.
- **Server & verification:** `server/browse.py --plaintext` with Chromium sandbox enabled,
  recording relay `d1_proxy.py`, and `pagesrv.py` serving `d1a.html`, `d1b.html`, Back to
  `d1a.html`, and `image-at-fold.html` at 640×400 viewport on the 8-bpp `CreateHalftonePalette`
  identity palette. `d1_verify.py` against `libsplitweb/build/turbo/sw_jpegdec`: **5 of 5
  decoded-buffer CRCs equal, 0 not** (2 DEFLATE 320×200 + 3 JPEG 600×450 decodes).
- **Live client timings and memory:**
  - DEFLATE 320×200 PAL8: 29–36 ms (2 decodes, `perf` total 59.3 ms, max 30.2 ms).
  - JPEG 600×450 PAL8 on dynamic Win98 halftone identity palette: `image 5` cold first decode
    1,307 ms (`perf` 1,291.9 ms), `image 6` second decode 406 ms, `image 5` on Back (warm)
    321 ms. The warm decode aligns with the ~1.3× 4:2:0 scalar speedup; the cold first decode
    still shows both the D2 first-use lazy-fill cost and the separate unexplained ~920 ms
    client-context excess previously observed with IJG 9f, confirming that excess is not
    IJG-specific.
  - Cached repaints: 24.1–27.7 ms.
  - Peak decoder workspace `W`: **42,136 B** (well below `W_max` 393,216 B; −7.2 KiB vs D2
    IJG `D1.TXT`'s 49,112 B).
  - Peak library memory: 661,520 B (limit 3,359,008 B); program heap live 0 B and GDI objects
    live 0 (peak 8) at exit; `VirtualQuery` committed private 2,236 KiB → 2,940 KiB (excludes
    Win98 demand-paged PE image residency and page faults).
- **D-146 physical verification:** On `image-at-fold.html` (600×450 image at `y=360` in a
  640×400 viewport, exceeding half the document area), the server emitted `UNAVAILABLE`
  (reason 3) and the Win32 client logged `placeholder server:Image unavailable` with
  `perf: placeholders drawn, local/server by reason 1-4: 0/0 0/0 0/4 0/0`. This physically
  verifies the D-146 half-page capture guard placeholder rendering on P233/Win98 Lite.

### Additional observations carried into D4/D5

- Keep greyscale and 4:4:4 streams in the D4/D5 comparison matrix to verify whether MMX IDCT
  eliminates the 4.7–9.9% scalar greyscale slowdown observed on P233.
- Keep `SPLITWEB.EXE` size (+195,584 B from 12/16-bit wrappers, unused scalar modes and the
  64 KiB `jpeg_nbits_table`) and unmeasured Win98 image-page residency/paging as open
  evaluation items for D5 before deciding whether to replace IJG 9f as default.
- Keep first-decode PAL8 lazy-mapping latency on machine-dependent palettes and the
  unexplained ~920 ms client-context excess tracked as separate issues outside D3/D4 decoder
  attribution.
