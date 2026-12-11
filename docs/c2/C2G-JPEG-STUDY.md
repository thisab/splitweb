# C2g g6: JPEG fidelity study on photographs

D-145 (2026-12-11): this study is a documented experimental reference, not a conformance requirement.

Status: study run 2026-12-11 (host only), **accepted 2026-12-11** (`7f925e2`, `b59f441`). It
characterizes fidelity; it changes no codec policy, threshold, resource cap, decoder or protocol
text. The criteria in §7 **remain provisional proposals**: none is normative, and the questions in
§7 stay open until a recorded decision. Plan: `C2G-SERVER-MIGRATION.md` §8,
U10, U11 (accepted 2026-12-10); record: §18 of the same file.

## 1. Scope and separation from checkpoint D

The study measures how much the JPEG path degrades photographs, stage by stage, on the host.
It does not measure or decide: client CPU consumption, effective LAN throughput, RAW versus
DEFLATE versus JPEG selection, adaptive image resolution, cache pressure and repeated decoding,
interactive responsiveness, or physical RGB555 and PAL8 decoder performance. Those stay in the
checkpoint D investigation (`docs/d/D-PLANNING-NOTES.md` §3, §5–§7), under the CPU-first
principle and the LAN assumption recorded there (§6.1, §6.3). A smaller JPEG is **not** by that
fact preferable for the legacy client; encoded sizes below are reported as fidelity context only.
Host decode times are reference measurements and are never used to estimate Pentium times.

## 2. Corpus and provenance

32 photographs from Wikimedia Commons, four in each of the eight classes of U10. Each file page
was read through the Commons API and carries an explicit CC0 template (`cc-zero`, also as
`self|cc-zero` or the alias `self|cczero`) or a `PD-` template (`PD-USGov-NASA`,
`PD-USGov-NASA-AP`, `PD-USGov-Congress`, `PD-USGov-NPS`, `PD-USGov-BLM`). The fetch script refuses a
file without one. No class has more than two files from one source.

- List: `libsplitweb/tests/jpeg_corpus/corpus.tsv` (id, class, file, attribution note).
- Reproducibility manifest: `libsplitweb/tests/jpeg_corpus/MANIFEST.tsv` (file page URL, original
  URL, Artist field, licence template, dimensions, MIME type, bytes, SHA-256, retrieval date).
- Fetch: `make -C libsplitweb jpeg-corpus-fetch` downloads into `libsplitweb/build/jpeg-corpus/`
  (ignored) and verifies every SHA-256; originals are kept unchanged and never committed.
- 24 of 32 originals meet the preferred 4096 × 3072 (independently of orientation: long side
  ≥ 4096 and short side ≥ 3072); all meet the minimum 2048 × 1536; none is upscaled.

Attribution details that come from somewhere other than the Artist field are in the attribution
note column: #02 (Artist: United States Senate; the description credits Rebecca Hammel), #24
(Artist field empty; the Library of Congress description and the file title name John A. Bryan as
photographer), #14, #04 (description credits). #17's basis was read from the page's licence
section (`{{PD-USGov-NASA-AP|mission=ISS052|roll=E|frame=007857}}`), not only from a category.

**Substitutions after download and visual inspection.** The accepted crop recipe takes centred
crops, so an image is suitable only if its centre shows the class content. Inspection of every
image with its crop boxes drawn replaced nine of the conditionally accepted list (revision 3):

| Slot | Replaced | Reason | Replacement (licence) |
|---|---|---|---|
| 01 faces | Alan Bean portrait | face outside all but the largest crop (spacesuit in the crops) | Jonny Kim official portrait (PD-USGov-NASA) |
| 03 faces | Jessica Watkins, blue flight suit | full-length; the crops show only the suit | Mae Jemison, 1987 portrait (PD-USGov-NASA) |
| 07 foliage | Long-billed curlew | smooth blurred background, little foliage | Fern fronds in autumn, Charlesbourg (CC0) |
| 08 foliage | Elk, White Horse Hill | the animal's smooth coat fills the centre | Green leaves, Kew Gardens (CC0) |
| 10 sky | Sunrise over Mud Hen Lake | crops mostly a wooded hill and its reflection | Sunset over Gåseberg 3 (CC0) |
| 16 colour edges | Château Frontenac | muted stone, snow and sky; not saturated | Green-winged macaw, Osan Bird Park (CC0) |
| 26 signs | Golden Computer Arcade sign | crops mostly the facade; the sign at the edge | Gambling sign, Fremont Street (CC0) |
| 29 objects | Tiffany tall clock | the object fills the frame; no plain background | *Martes martes* skull on black (CC0) |
| 32 objects | Shoe trees | a repeated pattern; no plain background | *Plectranthus* in a pot on white (CC0) |

#30 (revision 3: a mantle clock under the Public Domain Mark) was replaced before download by
"Two red bell peppers 2017 A" (CC0), as approved. Kept with a note: #25 and #26 are stored rotated
(EXIF orientation is not applied; the measures do not depend on it); #31 stands against a
fairly uniform wood panel; #23 and #24 are greyscale TIFFs (achromatic).

## 3. Method

As accepted (§8, U10, U11), host only, deterministic:

- **Preparation.** The original's stored pixels (no EXIF rotation, no ICC conversion). 8-bit RGB as
  is; 8-bit greyscale TIFFs reduced as L and replicated to R = G = B (lossless for luminance).
  `Image.reduce(4)` (4 × 4 box average) against the block artifacts of JPEG sources. Centred crops
  of 180², 360², 512², 724² and 1024 × 768 (768 × 1024 for portrait images); a crop larger than
  the reduced image is skipped. The prepared crop is the lossless **reference at the same
  dimensions** for every measure: the study measures degradation added by preparation-free
  recoding, not fidelity to an unavailable uncompressed camera original.
- **Encoder.** The server's `encode_jpeg` (Pillow 13.0.0, libjpeg-turbo 3.2.0; baseline, no
  optimization). q ∈ {85, 70, 50, 30, 20, 18, 15} × {4:4:4, 4:2:2, 4:2:0, greyscale}; greyscale
  is measured against the greyscale (L) of the reference.
- **Decoders.** The libsplitweb adapter (libjpeg 9f) through the `sw_jpegdec` test tool, in
  RGB888, RGB555 and PAL8 (the tool now writes RGB555 and PAL8 rows and takes a palette file); and
  Pillow (libjpeg-turbo) as reference decoder.
- **PAL8 palette.** The reference client's stand-in palette (`refclient/splitweb/palette.py`:
  20 static colours, 6 × 6 × 6 cube, 20 greys), the layout of a typical 256-colour desktop
  palette. A physical halftone palette differs in detail.
- **Measures.** PSNR per channel and over RGB; SSIM on BT.601 luma (U11: 11 × 11 Gaussian,
  σ 1.5, K1 0.01, K2 0.03, L 255, valid region; self-tests: SSIM(x, x) = 1, symmetry, agreement
  with a per-window implementation within 1e-9); |error| mean, 99th and 99.9th percentile and
  maximum; encoded bytes, bits per pixel, ratio to RAW and to DEFLATE level 6 (L) of the same
  format; the §4.6.4 inter-decoder measures; the charged workspace W (granule 8, overhead 8).
- **Stages kept apart** (per crop and setting): JPEG encoding loss (Pillow decode vs reference);
  the adapter's loss (its RGB888 vs reference); decoder differences (adapter vs Pillow); the
  **RGB555 floor** (the exact RGB555 of the reference vs the reference: format only); the
  **PAL8 floor** (the server's nearest-palette mapping of the reference, i.e. what RAW and DEFLATE
  show, vs the reference); the adapter's §4.7 output against the floor of its format; and end to
  end (the adapter's RGB555 or PAL8 colours vs the reference). Chroma subsampling effects come from
  4:2:2 and 4:2:0 against 4:4:4 at equal quality. Quantization by the output format is not
  attributed to JPEG.
- **Policy setting.** For each crop, the accepted policy's choice: q(S) of the format's decoded
  size, 4:2:0 (greyscale for achromatic crops).
- **Consistency check.** In every row, the adapter's RGB555 and PAL8 outputs equal §4.7 applied to
  its own RGB888 output: 0 differing pixels in 4172 rows.
- **Run.** `make -C libsplitweb jpeg-corpus-study` (study.py, then summarize.py); 4 worker
  processes for the measures, a separate sequential pass for host timing (5 decodes per timing).

**Sample counts per scenario** (`results/counts.tsv`): 180² 32, 360² 32, 512² 31, 724² 30,
1024 × 768 24 crops; 11 skipped (too small after reduction). 149 crops × 28 settings = 4172 rows.

## 4. Results

Committed compact results: `libsplitweb/tests/jpeg_corpus/results/` (`policy.tsv`: every crop at
the policy setting in both formats; `settings.tsv`: corpus distribution per setting;
`classes.tsv`, `subsampling.tsv`, `decoders.tsv`, `stages.tsv`, `timing.tsv`, `crops.tsv` with a
hash of each prepared reference, `skipped.tsv`). The full per-row table (`results.tsv`, 4172 rows)
is regenerated by the run and not committed.

### 4.1 Loss by stage at the policy setting (medians over 149 crops)

| Format | PSNR JPEG (Pillow) | PSNR adapter | PSNR format floor | PSNR end to end | SSIM JPEG | SSIM floor | SSIM end to end |
|---|---|---|---|---|---|---|---|
| RGB555 | 33.30 | 33.10 | 38.25 | 31.83 | 0.943 | 0.979 | 0.925 |
| PAL8 | 34.19 | 33.92 | 26.71 | 25.51 | 0.954 | 0.888 | 0.837 |

In RGB555 the JPEG loss dominates the format's own quantization (33 dB against a 38 dB floor). In
PAL8 the palette quantization dominates (floor 26.7 dB): JPEG lowers the end-to-end PSNR by about
1.2 dB beyond what RAW or DEFLATE in PAL8 would show, and 31 % of pixels map to a different index
than the RAW path (mean colour distance 10.9). The PAL8 rows are hypothetical for most crops: under
the existing rule (L ≤ 4 J) DEFLATE is preferred for 96.6 % of the policy crops in PAL8, against
2 % in RGB555 (L ≤ 2 J).

### 4.2 By crop size at the policy setting (medians)

| Format | Size | n | q | Bytes | bpp | JPEG/RAW | JPEG/L | PSNR JPEG | SSIM JPEG | PSNR e2e | SSIM e2e |
|---|---|---|---|---|---|---|---|---|---|---|---|
| RGB555 | 180² | 32 | 85 | 7016 | 1.73 | 0.108 | 0.312 | 36.59 | 0.975 | 33.92 | 0.952 |
| RGB555 | 360² | 32 | 70 | 15565 | 0.96 | 0.060 | 0.188 | 34.15 | 0.957 | 32.59 | 0.939 |
| RGB555 | 512² | 31 | 50 | 20813 | 0.64 | 0.040 | 0.136 | 33.09 | 0.939 | 31.54 | 0.921 |
| RGB555 | 724² | 30 | 30 | 27384 | 0.42 | 0.026 | 0.101 | 32.07 | 0.918 | 30.85 | 0.899 |
| RGB555 | 1024 × 768 | 24 | 18 | 29241 | 0.30 | 0.019 | 0.067 | 29.97 | 0.887 | 29.27 | 0.871 |
| PAL8 | 180² | 32 | 85 | 7016 | 1.73 | 0.217 | 1.106 | 36.59 | 0.975 | 25.23 | 0.843 |
| PAL8 | 360² | 32 | 70 | 15565 | 0.96 | 0.120 | 0.664 | 34.15 | 0.957 | 25.31 | 0.828 |
| PAL8 | 512² | 31 | 70 | 28452 | 0.87 | 0.108 | 0.611 | 34.68 | 0.955 | 25.83 | 0.843 |
| PAL8 | 724² | 30 | 50 | 36952 | 0.56 | 0.070 | 0.437 | 33.55 | 0.941 | 26.12 | 0.835 |
| PAL8 | 1024 × 768 | 24 | 30 | 40424 | 0.41 | 0.051 | 0.291 | 31.64 | 0.920 | 25.93 | 0.815 |

The quality tiers trade about 6.6 dB of JPEG PSNR and 0.09 of SSIM from the smallest to the largest
size in RGB555 (q 85 → 18).

### 4.3 Per class at the RGB555 policy setting

| Class | n | PSNR JPEG median | min | SSIM JPEG median | min | PSNR e2e median | min |
|---|---|---|---|---|---|---|---|
| architecture | 20 | 32.92 | 27.33 | 0.928 | 0.842 | 31.76 | 26.83 |
| colour edges | 17 | 33.46 | 25.03 | 0.962 | 0.869 | 31.54 | 24.66 |
| faces | 20 | 33.48 | 29.80 | 0.934 | 0.891 | 32.18 | 29.19 |
| foliage | 20 | 31.93 | 28.47 | 0.921 | 0.865 | 30.76 | 27.85 |
| low light | 19 | 32.61 | 27.82 | 0.919 | 0.725 | 31.20 | 27.21 |
| objects | 20 | 35.18 | 32.08 | 0.956 | 0.898 | 33.38 | 30.72 |
| signs | 15 | 31.87 | 24.31 | 0.966 | 0.852 | 30.86 | 24.03 |
| sky | 18 | 35.99 | 31.74 | 0.960 | 0.879 | 33.92 | 30.75 |

PAL8 per class, per image and per setting: `results/classes.tsv`, `policy.tsv`, `settings.tsv`.

### 4.4 Outliers and disproportionately affected content

- **Lowest SSIM:** #18 (Milky Way, low light) at every size from 360² up (0.725 at 1024 × 768,
  q 18): sensor noise and stars are smoothed away; PSNR stays near 29–31 dB, so SSIM is the measure
  that shows it.
- **Lowest PSNR:** #27 (Lyon Creek sign, 724², q 30: 24.3 dB) and #15 (umbrellas, 1024 × 768, q 18:
  25.0 dB): fine high-contrast detail (text, foliage behind it; many saturated edges) at low q.
- **Chroma subsampling** affects colour edges and signs most: at the policy setting, 4:2:0 against
  4:4:4 lowers the worse of the red and blue PSNRs by a median of 2.3 dB (colour edges) and 2.0 dB
  (signs), up to 7.5 dB for one signs crop (#26, neon), against 1.0–1.6 dB for the other classes.
- Sky and objects are the least affected classes; foliage and low light have the lowest medians.

### 4.5 Chroma subsampling (colour crops; medians, `results/subsampling.tsv`)

| q | 4:2:2 size vs 4:4:4 | 4:2:0 size vs 4:4:4 | ΔPSNR 4:2:0 | worse of R/B ΔPSNR 4:2:0 (median / min) | ΔSSIM 4:2:0 |
|---|---|---|---|---|---|
| 85 | 0.872 | 0.794 | −1.57 | −2.23 / −7.49 | −0.00004 |
| 70 | 0.874 | 0.809 | −1.26 | −1.88 / −5.17 | −0.00003 |
| 50 | 0.875 | 0.807 | −1.04 | −1.54 / −4.23 | −0.00005 |
| 30 | 0.871 | 0.802 | −0.84 | −1.29 / −3.68 | −0.00005 |
| 18 | 0.857 | 0.791 | −0.63 | −0.98 / −2.91 | −0.00006 |

4:2:0 saves about 20 % of the bytes at equal quality and costs 0.6–1.6 dB of RGB PSNR, more in the
red and blue channels. **Luma SSIM is nearly blind to chroma subsampling** (ΔSSIM ≈ −5 × 10⁻⁵):
any chroma criterion must use per-channel PSNR (or a chroma measure), not luma SSIM.

### 4.6 Decoder differences (adapter minus Pillow, both against the reference; 1043 rows each)

| Subsampling | ΔPSNR median (min / max) | ΔSSIM min | E_max (max) | E_p999 (max) | E_p999 > 8 | E_mean (max) |
|---|---|---|---|---|---|---|
| 4:4:4 | 0.000 (−0.004 / +0.000) | −0.00002 | 1 | 1 | 0 % | 0.05 |
| 4:2:2 | −0.094 (−0.272 / +0.474) | −0.00098 | 101 | 25 | 42.4 % | 1.27 |
| 4:2:0 | −0.177 (−0.454 / +0.397) | −0.00117 | 101 | 28 | 59.1 % | 1.45 |
| greyscale | 0 | 0 | 0 | 0 | 0 % | 0 |

The decoders agree within one level in 4:4:4 and exactly in greyscale. With subsampled chroma they
use different upsampling (libjpeg 9f's against libjpeg-turbo's fancy upsampling); measured against
the reference, the adapter is a median 0.18 dB lower in 4:2:0 and at most 0.45 dB lower, while the
inter-decoder §4.6.4 targets (E_p999 ≤ 8, E_mean ≤ 1.0) are exceeded in 59 % and 1 % of 4:2:0
rows. The subsampled mismatch stays documented as outstanding, as the plan requires; it is not
reported as met.

### 4.7 Host decode cost and workspace (reference only; medians, `results/timing.tsv`)

At the policy setting (4:2:0), the adapter decodes in 7.2–11.8 ms per megapixel to RGB888 and
7.7–12.1 ms to RGB555 on the host; PAL8 costs 9.9–21.6 ms (the table lookup per pixel, and a fixed
cost that dominates small images). Pillow decodes in 4.9–8.6 ms per megapixel. Charged workspace W:
RGB555 35–77 KB, PAL8 72–114 KB (1024 × 768, 4:2:0: 77 320 and 114 200 bytes). These are host
figures on a modern CPU; Pentium 233 costs belong to checkpoint D.

## 5. Complementary evidence

The C2d synthetic, text, UI and flat-colour study (`tests/jpeg_study.py`, `make jpeg-study`) and the
tolerance study (`make tolerance`) are unchanged and remain complementary: they cover screenshot
content, where JPEG is a poorer choice than DEFLATE, which photographs do not represent.

## 6. Limitations

- Host only; one encoder (Pillow/libjpeg-turbo) and two decoders; no physical display or GDI path.
- The PAL8 palette is the stand-in layout, not a measured halftone palette; no dithering (§4.7).
- Sources are mostly camera JPEGs: the 4× reduction removes most of their block artifacts but not
  all source processing (sharpening, noise reduction).
- Centred crops sample the centre of each image only; faces crops at 180² show mainly skin and
  clothing near the face.
- PSNR and luma SSIM only; no perceptual chroma measure. SSIM is reported on luma as U11 specifies.
- Two achromatic images (#23, #24) make the greyscale timing and PAL8 greyscale rows small samples.
- The corpus is 32 images; class medians rest on 15–20 crops each.

## 7. Proposed conclusions and criteria (provisional; not normative)

Open normative questions, kept open after acceptance of the study: the decoder conformance
criterion (item 1) and its δ values; the status of the §4.6.4 inter-decoder bounds for subsampled
chroma (item 2; the subsampled mismatch remains outstanding); whether any fidelity floor (item 4)
becomes normative or a selection input; and the policy observations of item 3. Physical decoder
performance is measured separately (`docs/d/D-PLANNING-NOTES.md` §8).

1. **Decoder conformance against the reference image** (proposed form of criterion 1 of §8): for
   each corpus image and setting, the receiver's decoding PSNR within **δ_P = 0.5 dB** and luma SSIM
   within **δ_S = 0.002** of the reference decoder's, both against the prepared reference. The
   adapter meets it in every row (worst −0.454 dB, −0.0012). The inter-decoder measures stay
   diagnostics where chroma is subsampled.
2. **§4.6.4 inter-decoder bounds:** they could remain normative for 4:4:4 and greyscale, where the
   adapter meets them with large margin (E_p999 ≤ 1, E_mean ≤ 0.05); for subsampled chroma they are
   exceeded by a conforming decoder with a different upsampler and would need either the criterion
   above or a separate decision. No bound is changed by this study.
3. **Observations on the accepted policy, for separate decisions only** (no change made):
   - 4:2:0 at q 85 for small images costs a median 2.2 dB (up to 7.5 dB) in red/blue for 20 % fewer
     bytes; colour edges and signs carry most of that cost.
   - The low step (q 18 at 1024 × 768) gives the lowest fidelity of the policy (median 30.0 dB,
     SSIM 0.887; low light down to 0.725).
   - In PAL8, palette quantization (≈ 26.7 dB) dominates; JPEG adds about 1.2 dB, and the existing
     rule already prefers DEFLATE for 97 % of these crops.
   - Whether any of this justifies a different representation for the legacy client depends on
     client CPU, memory and responsiveness, which are checkpoint D questions (CPU-first principle).
4. **Possible fidelity acceptance criteria** (form and candidate values for review): at the policy
   setting, per crop, end-to-end RGB555 PSNR ≥ 24 dB and end-to-end luma SSIM ≥ 0.69 (the observed
   minima are 24.0 dB and 0.694; JPEG-only SSIM minimum 0.725); per class, median JPEG PSNR ≥ 30 dB; and for chroma, a worse-of-R/B PSNR loss
   of 4:2:0 against 4:4:4 not above a value to be chosen (median 2.3 dB in the most affected class).
   These describe the current policy's measured envelope; adopting any of them as normative, or as
   a selection input, is a separate decision.
