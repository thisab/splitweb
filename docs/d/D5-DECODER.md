# D5: JPEG decoder configurations and the recommended default

Status: evaluation complete on the host and on the Pentium MMX 233 (2026-12-12). **The
recommendation in §7 is for review; IJG 9f stays the production default until it is accepted.**
Labels: **[hw]** measured on the P233, **[host]** measured on the development host, **[calc]**
calculated, **[hyp]** not yet shown. The Windows 9x memory investigation is separate
(`docs/d/D5-WIN9X-MEMORY.md`).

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

P233, D3 benchmark streams, medians of three, paired order (BENCHMARKS "D5 decoder settings").
Largest 4:2:0 stream (640×420), RGB555, ms:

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

Greyscale (640×420): turbo scalar 144.6 → 143.0 ms with s1, MMX 89.0 → 82.9 ms; IJG 139.2 ms,
so turbo scalar is about 4% slower than IJG on greyscale (D3 finding, unchanged).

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
−0.15 and −0.04 dB; turbo s3 −0.37 and −0.08 dB. At s2 the two libraries give identical pixels
on 64 of 94 crops in RGB555 and 80 of 94 in PAL8, and never differ by more than 0.001 dB; at s0
they are identical on only 6 crops (up to 0.31 dB apart), and at s3 on none (their fast IDCTs
differ). Greyscale, turbo s1 against s0:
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

- Charged decoder workspace (P233, diagnostic build, identical for scalar and MMX) **[hw]**:
  s1 changes nothing; s2/s3 reduce it for subsampled streams, 640×420 4:2:0 43,904 → 39,368 B
  (−10%), 360×360 34,360 → 31,552 B.
- Host fixture workspace peak (D3 record) **[host]**: IJG 233,928 B, libjpeg-turbo 178,062 B.
- Client executable, OpenWatcom, 2026-12-12 tree **[host]**: IJG 371,200 B; turbo scalar
  566,272 B; turbo-mmx 520,192 B (it drops the scalar build's unused 64 KiB encoder table;
  removing that table from the scalar build is a recorded footprint opportunity). The settings
  are run-time flags: every routine they select is already linked and audited (D4), so no
  setting changes the executable.
- turbo-mmx against IJG: +148,992 B of executable, −55,866 B of fixture workspace.

## 6. Compiler options [hw]

`-4r` and `-5r` builds of the same benchmark ran in one paired job (`20261212-051520-e30dcc01`):
RGB555 totals within 0.4% (scalar 1,455,841 vs 1,456,909 µs; MMX 674,568 vs 671,676 µs),
mismatches 0. Host sizes of the performance benchmark: `-4r` 393,216 B, `-5r` 394,240 B,
`-3r`/`-6r` 391,168 B, `-ox -ot` 413,184 B, `-ox -oh -ol+` 393,728 B. `-4r` stays the baseline
(D-151); other options remain deferred until a measurement justifies them.

## 7. Recommendation (for review; not applied)

1. **Build: `JPEG=turbo-mmx`** as the single production decoder. One executable serves every
   target: the original-MMX routines on MMX processors (Pentium MMX, Pentium II/III, Celeron,
   K6 family) and libjpeg-turbo's scalar code on the 486 and the original Pentium, with
   identical output. It is 1.9× (scalar, s2) to 3.7× (MMX, s2) faster than IJG on the largest
   4:2:0 stream, smaller than the scalar turbo build, and uses less workspace than IJG. Cost:
   about 146 KiB more executable than IJG.
2. **Setting: s2 (no fancy upsampling; merged upsampling for 4:2:0) by default.** It gives
   nearly all of the gain available without MMX (−26% to −29%) and −10% to −12% with MMX, and
   10% less workspace. It leaves luma untouched (luma SSIM unchanged), and in the visual
   comparisons it was indistinguishable from s0 except for slightly more stair-stepping on
   saturated diagonals. The cost is −0.29 dB mean (−0.15 dB against today's IJG default),
   −1.0 dB worst, concentrated on saturated chroma edges in small images. Greyscale images are
   unaffected.
3. **Fast IDCT (s1) not by default.** Without MMX it gains only 1–2%, so the slowest machines,
   which need speed most, gain nothing. Its fidelity cost falls on luma, at lettering and strong
   edges (worst SSIM −0.022 RGB555, −0.036 PAL8; greyscale −1.6 dB worst). With MMX it gains a
   further ~8% (s3: −18% to −20% against s0). It could be offered as an opt-in client setting,
   to be decided separately.
4. Implementation, after acceptance and in its own checkpoint: a client setting that maps to
   `jpeg_opts` (default s2), the default build switched to `turbo-mmx`, a decision record, and
   physical verification (§8).

Calculated estimate **[calc]**: a machine about four times slower than the P233 without MMX
would take about 0.7 s for the 640×420 4:2:0 stream with s2, against about 1.3 s with IJG today.
No such machine has been measured.

## 8. Not yet shown

- **MMX decoding inside the production client on hardware**: both D4 smoke jobs and the D5
  memory job found too little reported available memory for any image budget (tier 0; the cause
  is in D5-WIN9X-MEMORY.md). It needs a separately authorised job, and images will only be
  decoded when V allows a budget under the unchanged policy.
- No non-MMX processor, Windows 95, 16 or 32 MiB machine has run any libjpeg-turbo build.
- The settings' effect on client-context paint time (the ~920 ms excess of D3 remains
  unexplained and separate).
- Fidelity was measured with the stand-in palette for PAL8; site palettes may differ.
