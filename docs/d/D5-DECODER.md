# D5: JPEG decoder configurations and the recommended default

Status: evaluation complete on the host and on the Pentium MMX 233 (2026-12-12); **the
recommended configuration in §7 is accepted (D-152).** Client integration of the `s2` default
and `[images]` decoder settings is implemented and host-validated in D5.1 (`fa03dba`), and
validated in the production client on the P233 in D5.2 (§8). **Since D5 closure (2026-12-12,
D-154), `JPEG=turbo-mmx` is the default build (`f07d253`); `JPEG=turbo` and `JPEG=ijg` remain
explicit alternatives (§10).** Every production-client timing here was measured at 8 bpp (PAL8);
see §10.2 before comparing with direct-colour modes.
Labels: **[hw]** measured on the P233, **[host]** measured on the development host, **[calc]**
calculated, **[hyp]** not yet shown. The Windows 9x memory investigation and D5.1 VCache
experiment are separate (`docs/d/D5-WIN9X-MEMORY.md`).

## 1. What was compared

- Libraries: IJG 9f (scalar, the default), libjpeg-turbo 3.2.1 scalar (`JPEG=turbo`, D-148) and
  libjpeg-turbo with its original-MMX routines chosen at run time (`JPEG=turbo-mmx`, D-149).
- Settings (`sw_decode_req.jpeg_opts`, `6061325`): **s0** accurate integer IDCT and fancy
  upsampling (the default); **s1** fast integer IDCT; **s2** no fancy upsampling (for 4:2:0 and
  4:2:2 the library's merged upsampling and colour conversion); **s3** both. 4:4:4 and greyscale
  have only s0 and s1 (no chroma upsampling). The floating-point IDCT and other SIMD sets are
  excluded (D-145, D4).
- Output formats RGB555 and PAL8 (stand-in palette), evaluated separately.
- Subsamplings: 4:2:0 and greyscale are what the server sends (`server/swcore/imgenc.py`:
  4:2:0, or greyscale when R = G = B); 4:2:2 and 4:4:4 were measured for completeness.
- Routines actually selected, verified by the diagnostic MMX call counting (`simd_routines`),
  on the host (owlinux, MMX executed) and on the P233 **[hw, host]**: 4:2:0 s0 colour conversion,
  fancy h2v2 upsampling and islow IDCT (`091`); s1 the same with ifast (`111`); s2 merged h2v2
  and islow (`0c0`); s3 merged h2v2 and ifast (`140`).

## 2. Scalar/MMX equivalence

For every setting, MMX output equals scalar output bit for bit: `test_jpeg_opts` on eight
fixtures (owlinux run with MMX executed, 264,838 checks passed, 2026-12-12) **[host]**, and the
diagnostic benchmark on all 12 D3 streams × applicable settings on the P233 (mismatches 0, job
`20261212-050041-bd81bd95`) **[hw]**. Per-library hashes are recorded for each setting. The
choice of setting is therefore independent of the processor: one setting gives the same pixels
on every machine.

## 3. Decoding speed [hw]

P233, D3 benchmark streams (`D3BENCH.DAT`), medians of three, paired order (BENCHMARKS "D5
decoder settings"). Largest 4:2:0 stream (`l_640_420`, **640×480**; `_420` denotes 4:2:0
subsampling), RGB555, ms:

| Decoder | s0 | s1 | s2 | s3 |
|---|---:|---:|---:|---:|
| IJG 9f (D3/D4 record) | 331.9 | | | |
| turbo scalar | 246.2 | 241.0 | 175.0 | 168.8 |
| turbo MMX | 100.2 | 93.0 | 89.0 | 82.2 |

Total over the six 4:2:0 and 4:2:2 streams, change against s0:

| Output | Path | s1 | s2 | s3 |
|---|---|---:|---:|---:|
| RGB555 | scalar | −1.7% | −26.4% | −28.2% |
| RGB555 | MMX | −8.0% | −10.3% | −18.2% |
| PAL8 | scalar | −1.9% | −27.5% | −29.1% |
| PAL8 | MMX | −8.6% | −11.9% | −19.9% |

Greyscale (`l_640_grey`, **640×480**): turbo scalar 144.6 → 143.0 ms with s1, MMX 89.0 → 82.9 ms;
IJG 139.2 ms, so turbo scalar is about 4% slower than IJG on greyscale (D3 finding, unchanged).

Reading: on processors without MMX (486, Pentium, the slowest targets) almost all of the
available gain comes from s2; the fast IDCT gives 1–2%. With MMX the two gains are similar in
size (8–10% each).

## 4. Visual fidelity

### 4.1 Corpus [host]

`libsplitweb/tests/jpeg_corpus/d5_fidelity.py`: the 32 photographs of the g6 corpus (reduced 4×,
centred crops 180, 360 and 724 px; two 724 px crops do not fit their images: 94 crops), encoded
by the server's encoder at its quality for each output format, decoded by both libraries at
every applicable setting. 6,768 decodes; sequential run of 852 s, peak 388 MB resident, in a
2 GiB memory scope; no failures. Measures: PSNR and luma SSIM against the lossless reference.
No threshold is applied (D-145).

4:2:0, change against libjpeg-turbo s0 (mean / worst over 94 crops):

| Output | Setting | ΔPSNR dB | ΔSSIM (luma) |
|---|---|---:|---:|
| RGB555 | turbo s1 | −0.24 / −1.00 | −0.0012 / −0.0216 |
| RGB555 | turbo s2 | −0.29 / −1.01 | −0.0000 / −0.0022 |
| RGB555 | turbo s3 | −0.52 / −1.41 | −0.0013 / −0.0216 |
| PAL8 | turbo s1 | −0.04 / −0.38 | −0.0017 / −0.0356 |
| PAL8 | turbo s2 | −0.07 / −0.45 | −0.0011 / −0.0050 |
| PAL8 | turbo s3 | −0.11 / −0.50 | −0.0027 / −0.0379 |

Against IJG s0 (the current default): turbo s0 +0.14 dB (RGB555) and +0.03 dB (PAL8); turbo s2
−0.15 and −0.04 dB; turbo s3 −0.37 and −0.08 dB. Distinguishing **exact bit-for-bit pixel
equality** (identical SHA-256) from **near-equivalence** between IJG 9f and libjpeg-turbo at the
same setting (94 crops):
- **4:2:0 at s2:** bit-identical on 64/94 crops in RGB555, 80/94 in PAL8 and 52/94 in RGB888;
  the remaining 30/94 (RGB555), 14/94 (PAL8) and 42/94 (RGB888) crops are **near-equivalent**,
  not pixel-identical, differing by at most 0.0009 dB (RGB555), 0.0004 dB (PAL8) and 0.0005 dB
  (RGB888) in `|ΔPSNR|`.
- **4:2:0 at s0:** bit-identical on only 6/94 crops; 88/94 differ (up to 0.307 dB RGB555,
  0.135 dB PAL8, 0.441 dB RGB888).
- **4:2:0 at s1 and s3:** bit-identical on 0/94 crops (all 94 differ because the two libraries'
  fast IDCT implementations differ; up to 0.98–1.02 dB RGB555 and 2.01–2.03 dB PAL8).
- **Greyscale at s0:** bit-identical on 94/94 crops across RGB555, PAL8 and RGB888 (`|ΔPSNR|`
  0.0000 dB). **Greyscale at s1:** 0/94 bit-identical (up to 1.54 dB RGB555, 0.65 dB PAL8).
Within libjpeg-turbo itself, scalar and MMX remain 100% bit-identical at every setting (§2).
Greyscale, turbo s1 against s0:
−0.18 dB mean, −1.61 dB worst (RGB555); −0.19 / −0.67 dB (PAL8); IJG's fast IDCT changes
greyscale by only −0.02 dB mean. By crop size (4:2:0, RGB555, s3): −0.69 dB at 180 px,
−0.52 at 360, −0.33 at 724: small images lose most.

Where the worst cases are:
- fast IDCT (s1, s3): signs with lettering (corpus 26, a neon sign; 25, a painted sign) and a
  low-light aurora (17): luma detail at strong edges;
- no fancy upsampling (s2): saturated red/green and red/yellow edges (06, a red flower on
  leaves; 14, a daylily), mainly at 180 px.
PAL8 differences are smaller in PSNR because the palette's own error dominates; the fast IDCT's
luma SSIM change is larger in PAL8 (worst −0.036) because small luma changes move pixels across
palette boundaries.

### 4.2 Visual comparisons [host]

`libsplitweb/tests/jpeg_corpus/d5_visual.py` renders 4× enlargements of synthetic web-like
content (saturated colour edges with coloured text, page text at 10–15 px including light text
on a banner, gradients, icon-sized images, a thumbnail) and of the corpus worst cases above, for
IJG s0 and turbo s0–s3 in both formats (sheets in `libsplitweb/build/d5-visual/`, not tracked).
Observations at 4× zoom:
- **Text in images** (synthetic page text, corpus 26 and 25): legible and essentially identical
  in every configuration; PSNR within 0.2 dB on the synthetic text.
- **Chroma edges**: the 4:2:0 encoding itself desaturates red-on-blue text in every
  configuration. s2/s3 keep saturated edges slightly sharper than fancy upsampling (higher
  PSNR on that case: 24.6 against 22.8 dB in RGB555) and show slightly more stair-stepping on a
  saturated diagonal. IJG s0 shows striped artefacts in a flat red block that libjpeg-turbo
  does not.
- **Gradients**: smooth in RGB555 in every configuration; in PAL8 the stand-in palette's banding
  is identical across settings and dominates.
- **Small images**: icons and a thumbnail remain recognisable; s1 adds faint ringing on an icon
  edge.
- **Photographs** (the worst corpus crops): no difference visible at 4× in RGB555; in PAL8 the
  palette's posterisation dominates every setting equally.
Meaningful image content stayed understandable in every case for every setting.

## 5. Workspace and footprint

Workspace comparisons are kept strictly within equivalent workloads, settings and accounting
models:

- **P233 `D3BENCH.DAT` (`granule=8, overhead=8`, OpenWatcom Win32, RGB555; identical for scalar
  and MMX in `turbo-mmx`) [hw]:**

  | Stream (`w×h`) | IJG `s0` (B) | `turbo` `s0` (B) | `turbo-mmx` `s0` (B) | `turbo-mmx` `s2` (B) | `turbo-mmx` `s2` vs IJG `s0` |
  |---|---:|---:|---:|---:|---:|
  | `l_640_420` (640×480) | 50,896 | 43,344 | 43,904 | 39,368 | −11,528 (−22.7%) |
  | `l_640_422` (640×480) | 35,536 | 33,104 | 33,664 | 32,272 | −3,264 (−9.2%) |
  | `m_360_420` (360×360) | 36,872 | 33,416 | 34,360 | 31,552 | −5,320 (−14.4%) |
  | `m_360_422` (360×360) | 28,104 | 27,496 | 28,216 | 27,336 | −768 (−2.7%) |

  `s1` leaves `W` unchanged; `s2`/`s3` reduce `W` on subsampled streams (640×480 4:2:0: 43,904 →
  39,368 B, −10.3%). `turbo-mmx` `s0` is 0–1,200 B above scalar `turbo` `s0` because `WITH_SIMD`
  raises `ALIGN_SIZE` to 32.
- **Host codec fixture suite (`test_codec.c`, peak on `j420_4096x8` 4096×8 RGB888, 64-bit GCC,
  `granule=1, overhead=0`, `s0`) [host]:** IJG 233,928 B; `turbo` 178,062 B (−55,866 B vs IJG);
  `turbo-mmx` 178,358 B (−55,570 B vs IJG, +296 B vs scalar `turbo`). On 32-bit OpenWatcom Linux
  (`owl/sw_test`, same workload and `granule=1, overhead=0`, `s0`), `turbo-mmx` peaks at
  171,639 B. (With `s2` on `j420_4096x8` via `sw_jpegdec`, 64-bit `granule=8, overhead=8`:
  IJG 148,008 B vs `turbo` 143,096 B.)
- **Client executable (`SPLITWEB.EXE`, OpenWatcom `-4r`) [host]:**
  - D5 tree (before D5.1 settings integration): IJG 371,200 B; `turbo` scalar 566,272 B;
    `turbo-mmx` 520,192 B (+148,992 B vs IJG; −46,080 B vs `turbo` scalar because `turbo-mmx`
    omits the unused 64 KiB `jpeg_nbits_table` encoder table).
  - D5.1 tree (with `sw_session_params.jpeg_opts` and `[images]` decoder settings, `fa03dba`):
    IJG 372,736 B; `turbo-mmx` 521,728 B (+148,992 B vs IJG). Every routine selectable by
    `jpeg_opts` was already linked and audited in D4; only the small INI parser/logging helpers
    were added. Reproducible across clean builds once the PE timestamp is zeroed.
- **Persistent memory and profile headroom (`test_caps` pressure test, `granule=8, overhead=8`,
  `s2` default) [host]:** `turbo-mmx` keeps 717,856 B of headroom (+ 16,384 B slack) in the
  profile 4 pressure test (2 documents + PAL8 map + JPEG, `W_max` 384 KiB), against 714,968 B
  for IJG. Win98 executable page residency remains unmeasured.

## 6. Compiler options [hw]

`-4r` and `-5r` builds of the same benchmark ran in one paired job (`20261212-051520-e30dcc01`):
RGB555 totals within 0.4% (scalar 1,455,841 vs 1,456,909 µs; MMX 674,568 vs 671,676 µs),
mismatches 0. Host sizes of the performance benchmark: `-4r` 393,216 B, `-5r` 394,240 B,
`-3r`/`-6r` 391,168 B, `-ox -ot` 413,184 B, `-ox -oh -ol+` 393,728 B. `-4r` stays the baseline
(D-151); other options remain deferred until a measurement justifies them.

## 7. Accepted production configuration and D5.1 integration (D-152)

Accepted on 2026-12-12 as the intended production decoder configuration (D-152):

1. **Build: `JPEG=turbo-mmx`** as the single production decoder. One executable serves every
   target: the original-MMX routines on MMX processors (Pentium MMX, Pentium II/III, Celeron,
   K6 family) and libjpeg-turbo's scalar code on the 486 and the original Pentium, with
   bit-identical output, `-4r` OpenWatcom baseline (D-151) and full 486DX/x87 compatibility. It
   is 1.9× (scalar, s2) to 3.7× (MMX, s2) faster than IJG on the largest 4:2:0 stream (640×480),
   smaller than the scalar turbo build, and uses less workspace than IJG (−22.7% on 640×480
   4:2:0 on the P233; −55,570 B on the 64-bit host fixture peak at s0). Cost: about 146 KiB
   more executable than IJG.
2. **Setting: s2 (accurate integer IDCT, no fancy upsampling / merged upsampling for 4:2:0 and
   4:2:2) by default.** It gives nearly all of the gain available without MMX (−26% to −29%)
   and −10% to −12% with MMX, and 10% less workspace. It leaves luma untouched (luma SSIM
   unchanged), and in the visual comparisons it was indistinguishable from s0 except for
   slightly more stair-stepping on saturated diagonals. The cost is −0.29 dB mean (−0.15 dB
   against today's IJG default), −1.0 dB worst, concentrated on saturated chroma edges in small
   images. Greyscale images are unaffected.
3. **Fast IDCT (s1) optional, not default.** Without MMX it gains only 1–2%, so the slowest
   machines, which need speed most, gain almost nothing. Its fidelity cost falls on luma, at
   lettering and strong edges (worst SSIM −0.022 RGB555, −0.036 PAL8; greyscale −1.6 dB worst).
   With MMX it gains a further ~8% (s3: −18% to −20% against s0). Available as an opt-in
   client INI setting (`[images] JpegIdct = fast`).
4. **D5.1 client integration (`fa03dba`, host-validated; build default still `JPEG=ijg`):**
   - `libsplitweb`: `sw_session_params.jpeg_opts` (validated in `sw_session_init`, forwarded to
     `sw_image_decode` in `sw_store.c` and `sw_session.c`; library default remains `0` for
     backward compatibility with existing callers and tests).
   - `client-win32`: documented `[images]` INI settings (`docs/RUNNING.md`, `docs/clients/win32.md`)
     parsed and validated by `caps_parse_jpeg_idct`, `caps_parse_jpeg_upsampling`,
     `caps_parse_jpeg_mmx`:
     - `JpegIdct`: `accurate` (default; also `islow`/`slow`/`default`) or `fast` (`ifast`);
     - `JpegUpsampling`: `merged` (default; also `no-fancy`/`nofancy`/`fast`/`0`/`default`) or
       `fancy` (`1`);
     - `JpegMmx`: `auto` (default; also `1`/`yes`/`on`/`default`) or `0` (`off`/`no`/`scalar`).
     - Invalid values fall back predictably to their defaults (`accurate`, `merged`, `auto` →
       `s2` + automatic MMX) and log a warning; active options are logged once per session.
   - `JPEG=turbo-mmx` production candidate (`529,920 B` with D5.2 Strategy E memory controller,
     vs `380,416 B` for `JPEG=ijg`) passed full bounded host validation and six physical P233
     production-client jobs (§8). It became the default build at D5 closure (§10, D-154).

Calculated estimate **[calc]**: a machine about four times slower than the P233 without MMX
would take about 0.7 s for the 640×480 4:2:0 stream with s2, against about 1.3 s with IJG today.
No such machine has been measured.

## 8. D5.2 production-client physical validation on P233 (2026-12-12) `[hw]`

With Strategy E (`docs/d/D5-WIN9X-MEMORY.md` §13–§14) restoring a positive image budget on the
Pentium MMX 233 (`phys_kib=65020`, Windows 98 Lite 4.10.2222 A, 1024×768 8 bpp halftone identity
palette), six sequential W9xRunner jobs ran `client-win32/build/turbo-mmx/SPLITWEB.EXE` (`529,920 B`,
`-4r`, 3 static DLLs + dynamic `ADVAPI32.DLL`, 124,569 decoded instructions audited clean) against
sandboxed Chromium `server/browse.py` + `d1_proxy.py` + `pagesrv.py` (`d1a.html`, `d1b.html`, Back,
reconnect). Every job exited `0` (`RESULT: ok`, 0 errors, `heap live 0`, `GDI live 0`), and
`d1_verify.py` verified **30 of 30 decoded-buffer CRCs equal** against host `sw_jpegdec`.

| Job | Settings (`[images]`) | `image 5` cold (600×450 PAL8) | `image 6` (600×450 PAL8) | `image 5` warm re-decode | MMX calls / JPEG | `d1_verify` CRCs |
|---|---|---:|---:|---:|---:|---|
| `j1` (`20261212-093229-7a87a8b0`) | default (`s2`, auto MMX) | 1,095.6 ms (sess 2: 1,102.4 ms) | 1,162.0 ms* | — | 6,704 | 5/5 equal (`--jpeg-opts 2`) |
| `j2a` (`20261212-093402-e9c50972`) | `JpegMmx=0` (`s2`, scalar) | 1,214.3 ms | 326.4 ms | — | **0** | 4/4 equal (`--jpeg-opts 2`) |
| `j2b` (`20261212-093838-f9d7e09c`) | default (`s2`, auto MMX) | 1,110.3 ms | 1,249.9 ms* | — | 6,704 | 4/4 equal (`--jpeg-opts 2`) |
| `j2c` (`20261212-094151-f0f17d0c`) | `JpegIdct=fast` (`s3`, auto MMX) | 1,092.1 ms | 1,075.9 ms* | — | 6,704 | 4/4 equal (`--jpeg-opts 3`) |
| `j2d` (`20261212-094426-50a505c5`) | default (`s2`, auto MMX, `A=450 KiB`) | 1,097.0 ms (`1,114 ms` prep) | **229 ms** prep | **134 ms** prep (~116 ms dec) | 6,704 | 7/7 equal (`--jpeg-opts 2`) |
| `j3` (`20261212-094622-a9e70490`) | default (`s2`, auto MMX, pressure) | 1,097.4 ms (`1,115 ms` prep) | 1,114 ms* prep | **129 ms** prep (post-evict) | 6,704 | 6/6 equal (`--jpeg-opts 2`) |

**Key physical findings:**
- **Production MMX execution confirmed:** `JPEG options: idct=accurate upsampling=merged (jpeg_opts=2)`,
  `CPU MMX yes; JpegMmx auto: MMX`, `6,704` MMX routine calls per 600×450 JPEG decode, peak
  decoder workspace `39,904 B` (matching DEFLATE's `39,904 B` and well below `W_max = 393,216 B`).
- **Exact hardware scalar/MMX equivalence:** Forced scalar (`j2a`, `JpegMmx=0`, 0 MMX calls) and
  MMX (`j1`/`j2b`/`j2d`/`j3`, 6,704 MMX calls) produced bit-for-bit identical decoded-buffer CRCs
  on the P233 (`image 5 = 5520aed5`, `image 6 = 1d984c66`), matching host `sw_jpegdec -j 2`.
- **Optional fast IDCT verified end-to-end:** `j2c` (`JpegIdct=fast`, `jpeg_opts=3`) ran 6,704 MMX
  calls and matched host `sw_jpegdec -j 3` (`dcb30361`, `fa8d50a4`, 4/4 equal).
- **Warm MMX `s2` speed in production client:** Re-decoding evicted `image 5` (0 new PAL8 LUT
  entries) took **129–134 ms** prepare (~116 ms decode) — **2.4× faster** than D3 scalar `s0`
  (`321 ms`) and consistent with standalone `SW_BENCH` expectations.
- **Cold PAL8 cost and open `image 6` variance (`*`):** Host inspection of the identical 87,457 B
  recorded server stream (`0a112bec6c0fb3fd`) showed that `image 5` (`pagesrv.py /photo?seed=3`)
  contains **16,904 distinct 15-bit RGB colours** (52% of the 32,768-entry PAL8 cube), whereas
  `image 6` (`seed=5`) adds only **1,635 new colours**. At ~58 µs per `sw_pal8_nearest` search on
  the P233, those 16,904 lazy LUT misses account for ~980 ms on `image 5` (explaining the bulk of
  the cold first-decode cost seen in D2/D3). However, while `image 6` decoded in **229 ms** under
  MMX in `j2d` (1.48× faster than scalar `j2a`'s `326.4 ms` / `340 ms` prepare), `image 6` took
  **1,076–1,250 ms** in `j1`/`j2b`/`j2c`/`j3` when decoded without an intervening eviction/DEFLATE.
  The cause of that ~900 ms client-context variance on `image 6` is not established and remains
  tracked in the open client-context timing investigation (§9).

## 9. Not yet shown

- **Non-MMX processors, Windows 95, and 16/32 MiB machines:** No non-MMX CPU, Windows 95 system,
  or low-memory (16/32 MiB) machine has run any libjpeg-turbo build. The scalar path ran on the
  P233 only with MMX disabled by setting (`j2a`); that is not a non-MMX processor.
- **Direct-colour display modes:** every production-client timing is from 8 bpp (§10.2).
- **Client-context timing variance:** The unexplained ~900 ms excess observed on `image 6` in
  `j1`/`j2b`/`j2c`/`j3` (versus `229 ms` in `j2d` and `326 ms` in scalar `j2a`), along with the
  first-use dynamic PAL8 LUT fill cost on high-colour-count pages, remains open for investigation.
- **Executable-page residency and unused decoder data:** Win98 demand-paged residency of the larger
  `JPEG=turbo-mmx` executable (`529,920 B` vs `380,416 B` for IJG) and removal of unused 12/16-bit
  wrappers remain unmeasured/deferred.
- **Actual on-screen visual validation:** Decoded-buffer CRCs are 100% verified, but PAL8 fidelity
  was evaluated with the stand-in palette and on-screen visual inspection on hardware has not been
  performed.
- **Default build switch:** done at D5 closure (§10); no new physical job was needed.

## 10. D5 closure: default build and display colour-depth context (2026-12-12)

### 10.1 Default build (D-154)

`third_party/codecs.mk` has `JPEG ?= turbo-mmx` (`f07d253`): libjpeg-turbo 3.2.1, `s2` (accurate
integer IDCT, merged non-fancy upsampling), automatic original-MMX selection with the scalar
fallback, optional fast IDCT (`JpegIdct=fast`), OpenWatcom `-4r`, 486DX/x87 baseline. The default
client builds in `client-win32/build/turbo-mmx` (non-IJG configurations keep separate object
directories). `JPEG=turbo` builds in `build/turbo` and `JPEG=ijg` in `build/`; all three pass
`make check`, and the third-party notices are checked by `check_exe.py`. Host validation after the
switch, the default executable's hash and reproducibility: `docs/d/D5-WIN9X-MEMORY.md` §15.4. The
six D5.2 jobs ran this configuration and were not repeated for the switch.

### 10.2 Evidence classes and the display mode

All P233 production-client experiments of D2–D5.2 ran Windows 98 at 1024×768 with **256 colours
(8 bpp)**, a palette device whose PAL8 palette is chosen by the system (the halftone identity
palette observed there). The figures in this document fall into four classes, which must not be
mixed:

| Class | What it measures | Examples | Applies to |
|---|---|---|---|
| Physical production-client PAL8 `[hw]` | whole client: receive, decode, RGB→PAL8 through the session's lazy LUT, copies, GDI | §8 (`j1`–`j3`) | 8 bpp displays with that system palette |
| Isolated RGB555 decoder benchmark `[hw]` | decoder plus RGB555 packing, no client, no GDI | §3, `SW_BENCH`, D3/D4 benches | decoder cost on any display mode |
| Static stand-in palette benchmark `[hw]`/`[host]` | decoder plus PAL8 mapping through the precomputed stand-in LUT (no searches) | D2, §3 PAL8 columns | PAL8 cost with a fully prepared LUT |
| Dynamic system-palette PAL8 `[hw]` | first-use nearest-colour searches for each new 15-bit colour | §8 cold `image 5` (about 980 ms for 16,904 new colours) | first use per session at 8 bpp |

On the same 600×450 stream, warm MMX `s2` decoding took about 116 ms and the cold dynamic PAL8
fill about 980 ms. Palette mapping can therefore dominate JPEG decoding at 8 bpp. None of the
production timings apply to 15/16/24/32 bpp displays: there the client uses RGB555 or direct-colour
copies with no palette search, and the GDI driver path differs. An 8 versus 16 bpp physical
comparison is planned (`docs/d/D-PLANNING-NOTES.md` §6.9).

### 10.3 The `image 6` timing excess: what the logs do and do not show

The ~920 ms excess on `image 6` remains **unexplained**. Facts from the existing logs and code:

- In every job, `image 6` is decoded after `image 5` in the same session, and the persistent PAL8
  LUT lives for the whole session (`sw_pal8_map_prepare` returns early once it is prepared). So
  `image 6` always met a LUT already warm with `image 5`'s colours. The excess is close in size
  to a cold fill (≈ 980 ms), but a LUT reset between the two images is ruled out by the code. [host]
- Outcome by job: scalar `s2` with `A` = 19 MiB (`j2a`): 340 ms decode, no excess. MMX `s2` with
  `A` = 19 MiB (`j1`, `j2b`, `j2c` (`s3`), `j3`): 1,090–1,264 ms, excess. MMX `s2` with `A` = 450 KiB
  (`j2d`, where `image 5`'s copy had been evicted before `image 6`): 229 ms, no excess. [hw]
- With a single job per combination, MMX and budget size are confounded with job-to-job variance.
  Similar excesses were seen before MMX was integrated, so MMX is **not** identified as the cause.
- The client logs no per-decode count of new LUT entries and no split between libjpeg scanline
  time, RGB→PAL8 conversion, copy creation and first page touches. Those are the first
  instruments for the investigation (`docs/d/D-PLANNING-NOTES.md` §6.9).
