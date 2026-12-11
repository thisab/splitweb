# Controlled decoder benchmark on the Pentium MMX 233 (2026-12-11)

Status: **accepted 2026-12-11** (independent review confirmed the 192 cases and the main
findings; corrections of the same day applied). This report proposes nothing normative. The codec
selection policy, the JPEG defaults, the resource limits and the protocol are unchanged. The
criteria of the g6 study (`docs/c2/C2G-JPEG-STUDY.md`) remain provisional.

The benchmark design, its selection and its host validation are in `docs/d/D-PLANNING-NOTES.md` §8.
Material:

- Tool: `libsplitweb/tests/sw_bench.c`, built from commit 9232b83.
- Inputs: `libsplitweb/tests/bench/gen_bench.py`; the case list is `tests/bench/cases.tsv`.
- Raw result: `libsplitweb/tests/bench/results/p233-20261211/BENCH.TXT`.
- Analysis: `tests/bench/analyze.py` produces the TSV tables in the same directory.
  `tests/bench/colours.py` counts the distinct RGB555 colours of each JPEG stream (`colours.tsv`).
  `tests/bench/pal8_model.py` fits the PAL8 cost model of §7 from the full-precision times.

To reproduce the analysis, run these from `libsplitweb`:

```
python3 tests/bench/analyze.py tests/bench/results/p233-20261211/BENCH.TXT OUT
python3 tests/bench/colours.py build/sw_jpegdec BENCH.DAT OUT/colours.tsv
python3 tests/bench/pal8_model.py tests/bench/results/p233-20261211/BENCH.TXT OUT/colours.tsv
```

The TSV tables print times with 4 significant figures. Figures quoted here to more digits, and
the model of §7, come from the full-precision values in `BENCH.TXT`.

Both scripts use only the Python standard library. The second also needs `BENCH.DAT` (from
`gen_bench.py`) and the host decoder (`make build/sw_jpegdec`).

Labels used below:

- **[M]**: measured on the Pentium MMX 233.
- **[E]**: estimate derived from a measurement, such as cycles at the nominal clock or a fitted
  model.
- **[H]**: hypothesis, not tested in isolation.

**Ratios: grouped and individual.** A ratio in a table "per size" or "per group" is the median
over the images of that group. Individual streams spread around it. Where the individual range
matters it is given separately.

**Comparison bases for JPEG.** Three are distinct and are not interchangeable:

- *equal quality parameter*: the same IJG quality number (q(S)) for each subsampling;
- *similar encoded size*: the quality chosen so that the stream size is nearest the 4:2:0 stream;
- *equivalent visual fidelity*: not established by this benchmark. Neither equal q nor equal size
  gives equal perceptual quality (the g6 study measures fidelity; its criteria are provisional).

The benchmark establishes computational differences only.

Nothing here applies to a 486, to Windows 95, or to low-memory machines. The P233 numbers are not
scaled to the 486 baseline.

## 1. Run

- **One W9xRunner job.** Command: `SW_BENCH.EXE -n 5 -o BENCH.TXT BENCH.DAT`. Only the executable
  and `BENCH.DAT` were transferred, and only `BENCH.TXT` was collected. Timeout 1200 s.
- **Job outcome.** State completed, exit code 0. Execution took 208.3 s; the tool's own elapsed
  time is 206.5 s. The estimate in §8 was 7–9.5 minutes, so it was about twice too pessimistic. No
  retry was made, and none was needed.
- **Files.**

  | file | bytes | SHA-256 |
  |---|---|---|
  | `SW_BENCH.EXE` | 218 112 | ae7cc0da…79e9 |
  | `BENCH.DAT` | 3 964 249 | 04bae656…5a9b |

  The executable was built from 9232b83. OpenWatcom builds differ from each other only in the PE
  link timestamp, so another build from the same source has a different hash.
- **Identity, from the header [M].**
  - Physical memory 65 020 KiB, which matches the P233.
  - Available memory 14 184 KiB at start.
  - Timer: QueryPerformanceCounter at 1 193 180 Hz, a resolution of about 0.84 µs.
  - The header reports Windows "4.10 build 16384". The tool takes the build from `GetVersion()`,
    whose high word holds no build number on Windows 9x. The field is meaningless there; 4.10 is
    the version. This is a limitation of the test tool and does not affect any timing.
  - The display mode was not read and not touched; the run involves no drawing.
- **Scope of the timings.** Each case gets one verifying decode (counted allocator, SHA-256 of the
  unpadded rows) and then 5 timed decodes, 1152 decode operations in all.
  - Only decoding is timed: the input is in memory before timing starts.
  - The per-decode workspace allocation and release is included.
  - RAW is timed as the row copy into a stride-padded buffer.

## 2. Validation of the 192 cases [M]

`validation.tsv`:

| check | result |
|---|---|
| cases in the file / expected | 192 / 192 |
| SHA-256 equal to the host reference | 192 |
| decoder status non-zero | 0 |
| allocator errors | 0 |
| cases with bytes live after the decode | 0 |
| allocations equal to frees | every case |
| failures reported by the tool | 0 (exit code 0) |

The timed repetitions were also checked by the tool: no live bytes and no allocator error.

The Pentium build of the decoder therefore produces byte-identical output to the host build for:

- every JPEG stream, in both RGB555 and PAL8;
- every DEFLATE stream;
- every RAW copy.

## 3. Decode times

Medians of the 5 timed decodes; min and max are taken over the images of each group. The µs/px
figures are **[M]**. The cycles/px figures are **[E]**: µs/px × 233. The processor's real clock and
its RDTSC count were not read, because the 486 baseline excludes RDTSC.

| codec | fmt | 180 × 180 ms (min / med / max) | 360 × 360 ms | 640 × 480 ms | µs/px med (640 × 480) | cycles/px [E] |
|---|---|---|---|---|---|---|
| RAW | RGB555 | 1.25 / 1.25 / 1.27 | 5.06 / 5.09 / 5.17 | 13.5 / 14.0 / 14.6 | 0.045 | 11 |
| RAW | PAL8 | 0.64 / 0.64 / 0.65 | 2.51 / 2.52 / 2.52 | 6.10 / 6.22 / 6.77 | 0.020 | 5 |
| DEFLATE | RGB555 | 17.9 / 22.6 / 27.3 | 64.7 / 75.2 / 91.6 | 144 / 167 / 197 | 0.54 | 127 |
| DEFLATE | PAL8 | 8.3 / 12.0 / 14.4 | 31.4 / 40.3 / 50.3 | 67 / 82 / 100 | 0.27 | 63 |
| JPEG 4:2:0 | RGB555 | 39.7 / 44.1 / 46.8 | 151 / 159 / 171 | 333 / 351 / 370 | 1.14 | 266 |
| JPEG 4:2:0 | PAL8 | 47.0 / 78.3 / 132 | 164 / 245 / 309 | 359 / 477 / 712 | 1.55 | 362 |
| JPEG 4:4:4 (equal q) | RGB555 | 31.1 / 39.0 / 44.0 | 119 / 134 / 151 | 251 / 288 / 309 | 0.94 | 218 |
| JPEG 4:2:2 (equal q) | RGB555 | 34.1 / 39.4 / 42.7 | 132 / 142 / 154 | 293 / 316 / 335 | 1.03 | 240 |
| JPEG greyscale (#23) | RGB555 | 19.8 | 65.9 | 138 | 0.45 | 104 |
| JPEG greyscale (#23) | PAL8 | 22.6 | 69.8 | 144 | 0.47 | 109 |

The 4:2:0 rows cover all five images; the #23 values there are its colour 4:2:0 stream. The 4:4:4
and 4:2:2 rows cover the four colour images.

Measured observations:

- **Fixed per-decode cost [M].** The per-pixel time falls as the image grows, for example JPEG
  4:2:0 RGB555 goes from 1.32 to 1.12 µs/px. Each decode carries a fixed cost: setup, Huffman
  tables, and workspace allocation and release.
- **Slowest single decode [M].** #27 (sign), 640 × 480, JPEG 4:2:0 to PAL8: 712 ms.
- **Slowest RGB555 decode [M].** 370 ms for 4:2:0. The worst DEFLATE decode is 197 ms.

## 4. RAW, DEFLATE and JPEG by size, content and format [M]

`codecs.tsv` and `codecs_by_image.tsv` hold the full data. Ratios of median times, per image:

- **DEFLATE against RAW.**
  - DEFLATE costs 10–22 times the RAW copy, in RGB555 and in PAL8 alike.
  - Its µs/px depends on content. In RGB555 at 640 × 480 it ranges from 0.47 (#23 greyscale) to
    0.64 (#07 fine texture). Images that compress worse take longer.
- **JPEG 4:2:0 against DEFLATE, same output format.**
  - RGB555: 1.7–2.2 times DEFLATE for the colour images. For the greyscale image the greyscale
    JPEG costs about the same as DEFLATE (0.96–1.06).
  - PAL8: 5.8–9.2 times DEFLATE for the colour images, because PAL8 DEFLATE is cheap (one byte
    per pixel) while PAL8 JPEG carries the conversion (§7). For the greyscale image the greyscale
    JPEG costs 1.6 times DEFLATE.
- **Content.**
  - In RGB555, fine texture (#07) and lettering (#27) are the slowest images for both DEFLATE and
    JPEG. **[H]** Likely causes are more non-zero coefficients and poorer DEFLATE matches.
  - The PAL8 JPEG times vary far more between images than the RGB555 ones. At 180 × 180 they span
    a factor of 2.5 (1.66–4.09 µs/px), against a factor of 1.2 in RGB555.
- **Format.**
  - RAW and DEFLATE PAL8 take about half the time of RGB555, roughly in proportion to the bytes
    produced.
  - JPEG PAL8 takes longer than JPEG RGB555 for the same stream (§7).

## 5. Chroma subsampling: 4:4:4, 4:2:2 and 4:2:0 [M]

`subsampling.tsv` gives the four colour images, time and size ratios against the 4:2:0 stream of
the same image and size. q(S) is 85, 70 and 30 at 180, 360 and 640 px. The "similar size" streams
use the quality whose encoded size is nearest the 4:2:0 stream; for 4:4:4 at 640 × 480 that is
q 17–24.

| comparison against 4:2:0 | RGB555 time ratio (median per size) | PAL8 time ratio | size ratio |
|---|---|---|---|
| 4:4:4, equal quality | 0.81–0.87 | 0.87–0.89 | 1.20–1.22 |
| 4:2:2, equal quality | 0.89–0.90 | 0.92–0.94 | 1.07–1.08 |
| 4:4:4, similar size | 0.78–0.82 | 0.87–0.88 | 1.00 |
| 4:2:2, similar size | 0.88–0.89 | 0.92–0.94 | 0.99–1.02 |

- **Measured.** With this decoder on this machine, 4:2:0 was slower than the compared
  4:4:4 or 4:2:2 stream in 95 of the 96 individual comparisons (4 colour images × 3 sizes × 2 formats ×
  4 comparisons), and in every grouped median.
  - **Exception:** #07 (fern), 180 × 180, PAL8, equal quality: 4:4:4 took 99.566 ms against
    98.139 ms for 4:2:0 (ratio 1.015). The PAL8 time depends on the number of distinct colours
    (§7), and here the 4:4:4 stream decodes to more of them (950 against 888).
  - Individual ratios range from 0.72 to 1.015; the table above gives group medians.
  - 4:4:4 at a similar size decodes about 20 % faster than 4:2:0 in RGB555.
  - The workspace is also smaller with 4:4:4: 35 536 against 50 896 bytes at 640 × 480 (§8).
- **Hypothesis [H].** The decoder sets only the DCT method (`JDCT_ISLOW`) and keeps IJG libjpeg
  9f's default fancy upsampling. Reconstructing 4:2:0 chroma through it may cost more than the
  chroma blocks that 4:2:0 saves. This was not isolated: there is no profile and no build with a
  different upsampling. Mechanism, from the source (audit of 2026-12-11,
  `docs/d/D-UPSTREAM-REUSE.md` §1): with fancy upsampling, libjpeg 9f doubles the DCT size of
  subsampled chroma, so 4:2:0 chroma blocks go through the 16 × 16 scaled integer IDCT
  (`jpeg_idct_16x16`) and 4:2:2 through 16 × 8, instead of an 8 × 8 IDCT followed by a separate
  upsampler. The conclusion applies to this decoder only (D notes §6.5).
- **Not measured here.** Fidelity at these settings is the g6 study's subject. 4:4:4 at a similar
  size uses a much lower quality parameter, so its artefacts differ: a faster stream of similar
  size is not a stream of equal visual quality.

## 6. Greyscale against colour JPEG, achromatic source (#23) [M]

`grey.tsv`. Image #23 is greyscale; both streams are at q(S).

| size | grey / 4:2:0 time, RGB555 | PAL8 | grey / 4:2:0 bytes | W grey / W 4:2:0 (RGB555) |
|---|---|---|---|---|
| 180 × 180 | 0.45 | 0.48 | 0.95 | 20 048 / 27 888 |
| 360 × 360 | 0.42 | 0.43 | 0.96 | 21 992 / 36 872 |
| 640 × 480 | 0.39 | 0.40 | 0.95 | 25 072 / 50 896 |

For an achromatic image, the greyscale stream:

- decodes in 39–48 % of the colour 4:2:0 time;
- is about 5 % smaller;
- needs half the workspace at 640 × 480;
- adds almost nothing in PAL8: 4.9–14 % over RGB555, because it has only 32 distinct colours
  (§7).

**Identical output [M].** For this achromatic source, the greyscale stream and the colour 4:2:0
stream decode to byte-identical images: the full SHA-256 of the decoded rows is the same for both,
at all three sizes and in both formats (`cases.tsv` of `tests/bench`; first bytes a73afe6f,
663db86c, 05c45607 in RGB555 and 337d8991, 76fb7f34, 608f3842 in PAL8). The colour stream's chroma
carries nothing that survives decoding here; it costs 2.1–2.6 times the decode time and 5 % more
bytes. This holds for the tested source and encoder settings; it is not a general property of
achromatic content (a source with slight chroma, or another encoder, may differ).

## 7. RGB555 against PAL8 on identical JPEG streams [M], [E]

`formats.tsv` and `colours.tsv`.

Each PAL8 case decodes the very same bytes as its RGB555 case. The difference therefore covers the
**whole output path**: the colour conversion and row writing for each format, PAL8's per-decode
conversion-table allocation, and the lazy filling of that table. It is not a measurement of the
PAL8 quantization alone.

- **Ratio [M].** Individual streams: PAL8/RGB555 time ratios range from 1.025 (#23 colour 4:2:0,
  640 × 480) to 2.902 (#27 4:2:2 similar size, 180 × 180) over the 66 paired streams. Group
  medians, per size and subsampling:

  | size | ratio |
  |---|---|
  | 180 × 180 | 1.8–2.2 |
  | 360 × 360 | 1.5–1.8 |
  | 640 × 480 | 1.3–1.7 |

  The greyscale stream is 1.05–1.14.
- **Absolute cost [M].** The extra time per stream ranges from 2.8 ms (#23 greyscale, 180 × 180)
  to 341 ms.
- **Workspace [M].** PAL8 needs 36 880 bytes more per decode, the same for every case. The table
  and its fill bitmap account for 32 768 + 4 096 bytes; the rest is allocator charge overhead.
- **Dependence on colours.**
  - The table holds one byte per RGB555 value. A value is filled on first use, by a nearest-colour
    search over the 256 palette entries (`sw_pal8_nearest`).
  - The number of searches in a decode equals the number of distinct RGB555 values in the decoded
    image. `colours.py` counts that number on the host, using the host build of the same decoder,
    which §2 shows to be byte-identical. The count ranges from 32 (greyscale) to 5 624.
- **Model [E]** (`pal8_model.py`; ordinary least squares over the 66 streams, full-precision
  medians):

  delta_us = −1380 + 59.46 × distinct_rgb555_colours + 0.0443 × pixels

  | variable | meaning | unit | measured range |
  |---|---|---|---|
  | delta_us | median PAL8 time − median RGB555 time, same stream | µs | 2 798 – 341 098 |
  | distinct_rgb555_colours | distinct RGB555 values of the decoded image | count | 32 – 5 624 |
  | pixels | width × height | count | 32 400 – 307 200 |

  R² 0.9992; rms residual 2.5 ms; largest residual 7.5 ms. The simple correlation between the
  distinct colours and delta_us is r = 0.99856 (pixels alone: 0.65; colours and pixels are
  themselves correlated, r = 0.62). At the nominal clock the colour term is about 13 900 cycles
  per colour, about 54 per palette entry examined, and the pixel term about 10 cycles **[E]**.
  - *Interpretation.* The structure of the code predicts a per-colour cost (one full search of
    the palette per new colour) and a per-pixel cost (the table lookup and row write). The fit is
    consistent with that, but a correlation over 66 streams is not independent proof of the cause.
    The intercept is negative and has no physical meaning; it is an artefact of the fit.
  - *Limits.* Valid only inside the measured ranges, on this P233, with the 256-entry stand-in
    palette, IJG libjpeg 9f as configured, warm caches and one run. Not to be extrapolated to
    larger images, more colours, other palettes or sizes, or other processors.
- **Observation [M].** Small, colourful images pay the most per pixel. Examples:
  - 180 × 180 #27 4:2:0 has 1 438 distinct colours and a PAL8 cost of 4.09 µs/px, against
    1.44 µs/px in RGB555.
  - 640 × 480 #16 4:2:0 has 3 706 distinct colours and an extra 235 ms.

  The table is rebuilt for every decode, so the cost recurs with each image.
- **Hypothesis [H].** A table that persisted across decodes would turn most of this cost into a
  one-time cost per palette. Recorded as an investigation candidate (D notes §6.4), not proposed.

## 8. Encoded size, decoded size, workspace and computation [M]

At 640 × 480 RGB555 the decoded image is 614 400 bytes; in PAL8 it is 307 200 bytes.

| codec | encoded bytes, colour images, RGB555 | W charged (RGB555 / PAL8) | time, RGB555 (PAL8) |
|---|---|---|---|
| RAW | 614 400 (PAL8 307 200) | 0 / 0 | 14 ms (6 ms) |
| DEFLATE | 179 299 – 336 654 (PAL8 44 650 – 141 056) | 39 904 / 39 904 | 144–197 ms (67–100 ms) |
| JPEG 4:2:0 q 30 | 13 929 – 45 370 | 50 896 / 87 776 | 333–370 ms (359–712 ms) |
| JPEG 4:4:4 similar size | 13 850 – 45 170 | 35 536 / 72 416 | 239–299 ms (341–632 ms) |
| JPEG greyscale (#23) | 27 744 | 25 072 / 61 952 | 138 ms (144 ms) |

- **Workspace [M].** W is the peak of the decoder's transient workspace, as charged by the client's
  rule (granule 8, overhead 8). It excludes the destination image and is released at the end of
  each decode. It is not the process's total memory: that also holds the encoded copies (L2), the
  decoded copies (L1), the document, the program, the runtime heap and GDI objects (in this tool:
  the 4 MB input and two image buffers).
  - DEFLATE: a constant 39 904 bytes (the inflate window and state).
  - JPEG: grows with the image width and the subsampling, 23–51 KB in RGB555; PAL8 adds
    36 880 bytes.
  - The largest W in the run is 87 776 bytes (about 85.7 KiB): JPEG 4:2:0 to PAL8 at 640 × 480.
- **Trade-off [M].** Each step down in encoded size costs CPU time:
  - RAW → DEFLATE: 10–22 times the time. The encoded size falls to 29–55 % for the colour
    images and to 22 % for the greyscale image (RGB555).
  - DEFLATE → JPEG 4:2:0: about 2 times the time in RGB555 and 6–9 times in PAL8, with the
    encoded size reduced roughly by another factor of 5–13.
  - The decoded size is the same whatever the codec.
- **Residency [E].** Three kinds of memory are distinct (`docs/IMAGES.md`):
  - *encoded residency* (L2): the image as received, kept while the image is registered. For RAW
    this is the pixels themselves (L2 cost = decoded size).
  - *decoded residency* (L1): for DEFLATE and JPEG only, the decoded copy made for painting,
    evictable under the LRU policy. RAW has no separate L1 copy.
  - *transient decoder workspace* (W): only during a decode.

  A DEFLATE or JPEG image with its L1 copy resident holds both: at 640 × 480 RGB555,
  614 400 bytes decoded plus 14–337 KB encoded, that is 628–951 KB, **more than the RAW
  representation** (614 400 bytes). Compression saves memory only while the L1 copy is absent.
  After L1 eviction the image costs its encoded size, and painting it again costs a decode:
  0.07–0.2 s for DEFLATE, 0.24–0.71 s for JPEG (this run, by format and colours). RAW has no
  eviction to undergo; its 14 ms row copy is the cost of producing a padded copy in this tool, not
  an L1 reconstruction penalty.

## 9. Variability, outliers and methodological limits

- **Spread [M].** `variability.tsv`, defined as (max − min) / median over the 5 timed decodes:

  | measure | value |
  |---|---|
  | median over all cases | 1.5 % |
  | p90 over all cases | 10 % |
  | maximum | 19.5 % |
  | median − min, as a share of the median | 0.4 % (median case) |

  The 21 cases above 10 % are 20 RAW copies and 1 greyscale JPEG.
  - RAW copies last 0.6–15 ms. One interrupt or one cache refill is a large share of so short an
    interval.
  - JPEG cases: median spread 1.4 %, p90 4 %, maximum 14.5 %.
  - DEFLATE cases: median 1.6 %, maximum 7.5 %.

  The medians are stable. The ordering of codecs and subsamplings does not depend on which
  repetition is used.
- **Limitations.**
  - One run on one machine, with 5 repetitions per case.
  - Warm caches: each stream is decoded 6 times in a row. This favours the small images, whose
    data stays in the 16 KB L1 cache.
  - Windows 98 background activity was not controlled. Available memory was 14 MB at the start.
  - The timer resolution is 0.84 µs, which is negligible here.
  - Cycles are estimates at the nominal clock.
  - The PAL8 palette is the stand-in layout. Another palette has a different nearest-colour
    distribution, but the same number of searches.
  - The images are 5 of the g6 corpus, at three sizes. Encoder settings are as in the server.
  - The decoder runs with workspace charged as in the client, but outside the client: there is no
    window, message loop or GDI work. The times are decode cost, not user-visible latency.
- **Not established.** Windows 95, 486-class behaviour, low-memory behaviour and
  rendering/blitting cost. The P233 has a Pentium pipeline and a 16 KB L1 cache. The 486 lacks
  these, and its x87 timings, memory bandwidth and cache differ. Ratios between codecs may not
  carry over either.

## 10. Implications for codec selection and cache management (for review; nothing adopted)

These are inputs to the deferred investigation (`D-PLANNING-NOTES.md` §6.2–§6.3), under the
principle that client CPU and responsiveness come before bandwidth.

1. **[M] RAW is the CPU floor**, at 5–11 cycles/px [E] for the row copy. RAW needs no decode and no
   L1 copy. On a LAN it remains the cheapest form whenever memory allows it.
2. **[M] DEFLATE costs 0.07–0.2 s for 640 × 480.** It is the cheapest lossless reduction of resident
   size and the only one tested. **[H]** It suits entries that must stay lossless, where memory
   pressure makes RAW's size unacceptable.
3. **[M] JPEG costs about twice DEFLATE in RGB555 and 6–9 times in PAL8**, up to 0.71 s for one
   640 × 480 image. **[H]** On this machine JPEG suits residency under memory pressure (the
   smallest encoded copy) rather than first display, especially in PAL8.
4. **[M] Among the subsamplings, 4:2:0 was the slowest to decode in 95 of 96 comparisons, and
   4:4:4 at a similar size was about 20 % faster in RGB555 (group medians).** **[H]** If the server ever prefers client CPU over the g6
   fidelity balance, 4:4:4 or 4:2:2 at the 4:2:0 size is a candidate. It needs the g6 fidelity
   evidence at those qualities, and possibly a decoder upsampling option; both are open.
5. **[M] A greyscale stream for an achromatic image** cuts JPEG decode time by more than half and
   the workspace by half, with byte-identical output for the tested source. **[H]** Detecting achromatic content on the server and sending greyscale
   JPEG would be a low-risk CPU saving; it is not proposed here.
6. **[M], [E] PAL8 JPEG cost follows the number of distinct colours**, at about 60 µs each,
   recurring with every decode. **[H]** This bears on cache management:
   - re-decoding a PAL8 JPEG after its decoded copy has been evicted is expensive;
   - a conversion table kept across decodes, about 32 KiB plus a 4 KiB validity bitmap for one
     palette, is an investigation candidate (D notes §6.4). It is a client implementation
     question, not a protocol one.
7. **[M] The workspace is small next to the decoded images**: at most 87 776 bytes (85.7 KiB),
   against 307 200–614 400 bytes for the decoded image. **[E]** In residency decisions the encoded
   and decoded copies dominate; the transient workspace is secondary but must still fit at the
   moment of decoding.

Further measurements needed before any decision: 486-class hardware; the latency observed in
the real client (decode plus paint, responsiveness); PAL8 physical fidelity (§7 of the planning
notes); and the investigation candidates of D notes §6.4.
