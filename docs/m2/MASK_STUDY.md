# Study 3.4a: mask extraction and Win32 mask rendering

Status: **feasibility study, 2026-12-07.** 3.4a accepted. 3.4a.2 (repeat on the
Pentium 233, the primary performance reference; §6) awaits review.
- Nothing is integrated into the client or the server.
- The protocol is unchanged.
- Code: `spikes/m2/maskbench/`. Decision record: D-099.

## 1. Question

Checkpoint 3.3's cost study (PHASE3_PLAN §4.5) showed that most formula and icon
bitmaps are single-coloured. As 1-bpp or 2-bpp masks they would need 7–13 % of
RGB555's storage. Before a mask representation is specified, this study checks three
things:
- whether masks can be extracted from Chromium **without its background baked in**;
- what drawing them costs on the Windows 95 GDI, and how faithful they are over other
  backgrounds;
- which representation suits future clients.

## 2. Extraction: genuine coverage, not inference

**Two sources of coverage:**
- **Inferred:** from the flattened screenshot, as checkpoint 3.1 crops it. Coverage is
  the projection of each pixel on the line from a guessed background (the most common
  border colour) to the farthest colour. It is an approximation:
  - Chromium paints text on an opaque page with subpixel (LCD) antialiasing, whose
    colour fringes are not a coverage;
  - a non-flat background (gradient, pattern, image) cannot be separated from the ink.
- **Genuine:** the element painted alone over a transparent background. Every other
  element is hidden with `visibility`, which does not change layout (checked: no box
  moved). The page's own backgrounds are made transparent, and
  `Emulation.setDefaultBackgroundColorOverride` (browser_protocol.json; one optional
  `DOM.RGBA` parameter, not experimental) sets a transparent default.
  `Page.captureScreenshot` then returns a PNG with Chromium's own alpha. Chromium uses
  grayscale antialiasing over transparency, so the alpha is a true coverage.

**One failure of the visibility isolation.** Wikipedia's MathML painted nothing in the
isolated capture, although its computed visibility was `visible`. The cause was not
traced. The extractor therefore checks each item:
- if the item paints nothing when isolated, it falls back to a capture with only the
  backgrounds removed;
- that fallback can include overlapping neighbours;
- an item that paints nothing in either capture is reported as hidden.

**Results** (single colour: 95 % of covered pixels within 24 units of one colour):

| Source | Items painted | Single-colour (genuine) | Inferred two-colour | Single-colour, not inferred | Inferred, not single-colour |
|---|---|---|---|---|---|
| fixture (12 items) | 12 | 9 | 7 | 3 | 1 |
| vitalik article (first 60 svg/img/math) | 60 | 56 | 58 | 0 | 2 (coverage error up to 0.95) |
| Wikipedia, Schönhage–Strassen (first 60) | 59 (52 by the fallback) | 55 | 12 | 44 | 1 (error 0.48) |

- **Inference is unreliable.**
  - It misses most single-coloured text-like content: LCD fringes on large formula
    glyphs on the fixture, and on Wikipedia's small MathML.
  - It accepts some multi-coloured images, with coverage errors up to 0.95.
  - It fails on any non-flat background (the fixture's gradient item).
- **Genuine extraction is reliable,** with the fallback check above. The colour and
  single-colour test come from the genuine pixels.
- **Cost of genuine extraction:** two more screenshots of the bands that hold masks,
  and a style change on the live page after the snapshot. The style change is undone
  afterwards, as band capture already requires the page to stay as it was laid out.

**Conclusion:** masks come only from genuine coverage. Coverage inferred from
flattened screenshots must not be used for a mask format.

## 3. Rendering on the Pentium III

**Setup:**
- `MASKBENCH.EXE` (OpenWatcom, `-4r -fpc`). The import check passed against the
  Windows 95 list, and the instruction check found nothing beyond the 486 and 387 sets.
- Two runs through W9xRunner: Pentium III 933 MHz, Windows 98 SE, display at **32 bits
  per pixel**. 12 items of the fixture. The two runs agree within 1–2 %, except one
  isolated outlier.

**Methods:**
- `rgb`: the client's RGB555 opaque bitmap, `SetDIBitsToDevice`.
- `m1`: 1-bpp mask, `StretchDIBits` of a 1-bpp DIB with ROP 0xE20746 (DSPDxax: the
  brush where the mask is set, the destination elsewhere).
- `m1c`: the same mask held as a monochrome bitmap and drawn with `BitBlt`.
- `m2d`: a 2-bpp mask dithered to 1 bit.
- `m2`, `m4`: 2- and 4-bpp software composition through a 304x16 32-bit DIB section:
  copy in, compose, copy back.
- `m2b`: 2-bpp composed directly into a band that is itself a 32-bit DIB section.

**Scrolling** (the whole 640x2473 page of 104 placed items drawn in 16-row bands, as
after a scroll; µs per band):

| Empty band | rgb | m1 | m1c | m2d | m2 | m2b | m4 | rgb into a DIB-section band |
|---|---|---|---|---|---|---|---|---|
| 16 | 198 | 134 | 134 | 133 | 184 | 144 | 287 | 202 |

A full 400-row viewport (25 bands) takes:

| rgb | m1 | m2b | m2 | m4 |
|---|---|---|---|---|
| 5.0 ms | 3.4 ms | 3.6 ms | 4.6 ms | 7.2 ms |

Item content is about 92 % of band time.

**Isolated draws** (µs per draw, run 1):

| Item | rgb | m1 | m2 | m4 |
|---|---|---|---|---|
| 304x115 line diagram | 1 022 | 511 | 1 111 | 1 788 |
| 215x44 formula | 274 | 155 | 319 | 502 |
| 20x21 icon | 28 | 37 | 29 | 38 |

- **1-bpp masks** draw in about half the time of RGB555 for large items: GDI moves 1
  bit instead of 16 per pixel. For small icons the per-call cost dominates.
- **2-bpp composition** into a DIB-section band (`m2b`) is close to 1-bpp: there are no
  copies, and the band's final blit converts it to the screen format, as for a
  compatible bitmap (the empty band costs the same, 16 µs, in both).
- **Copying in and out** (`m2`) adds about 30 % over `m2b`.
- **4-bpp** costs about twice `m2b`.

**Fidelity** (sheets read back from the hardware). Each mask method's output was
**identical** to its Python simulation in all 60 cells, so the GDI operations do
exactly what was intended. RGB555 differs by up to 7 only in the expansion of 5-bit
channels.

Error against the exact composition of Chromium's genuine pixels, for the
single-coloured items (mean of the largest channel error, 0–255 / share above 48):

| Method | white | cream | dark | gradient | stripes |
|---|---|---|---|---|---|
| rgb (opaque) | 7.4 / 6.7 % | 36.6 / 6.3 % | 206.2 / 97.7 % | 48.5 / 49.0 % | 158.1 / 95.3 % |
| m1 | 4.9 / 5.8 % | 4.9 / 5.8 % | 1.2 / 0.1 % | 4.8 / 5.7 % | 3.5 / 2.3 % |
| m2d | 9.0 / 6.8 % | 9.1 / 6.8 % | 2.2 / 0.9 % | 8.8 / 6.7 % | 6.5 / 4.9 % |
| m2 / m2b | 1.7 / 0 % | 1.7 / 0 % | 0.4 / 0 % | 1.7 / 0 % | 1.2 / 0 % |
| m4 | 0.4 / 0 % | 0.4 / 0 % | 0.1 / 0 % | 0.4 / 0 % | 0.3 / 0 % |

- **Opaque bitmaps** are only right over the background they were captured on. Even
  there they differ by 7.4 from the genuine pixels, because of LCD antialiasing in the
  flattened capture.
- **Masks** are equally faithful over every background.
- **2-bpp** has no pixel off by more than 48.
- **Dithering 2 bits to 1** is worse than thresholding at this scale.
- **Multi-coloured items** (the flag, the chart) are not masks. They stay RGB555 opaque
  bitmaps.

**Memory and GDI resources** (12 items):
- **Pixel storage:** RGB555 196 616 B; 1-bpp 12 940 B (6.6 %); 2-bpp 24 960 B
  (12.7 %); 4-bpp 49 560 B (25 %).
- **Temporary memory:**
  - `m2` needs a work area of the widest item × 16 rows × 32 bits (19 KB);
  - `m2b` needs the band as a 32-bit DIB section: 40 KB at 640 px, instead of a
    compatible bitmap at the screen's depth.
- **GDI objects:**
  - `m1`, `m2` and `m2b` need none per mask;
  - `m1c` holds one bitmap per mask. On Windows 9x, GDI handles share a small 16-bit
    heap, so holding one per mask does not scale to hundreds of masks;
  - the brush created per draw (4 290 in this run) can be one per colour.

## 4. Limits of these measurements

- **Display depth:** only 32 bits per pixel was measured. At 16 bits per pixel the
  band and its conversion are cheaper. At 8 bits (palette), common on 486-class video
  cards, the brush colour is dithered or matched to the palette, and software
  composition needs a palette lookup. A 1-bpp mask with a palette colour is the robust
  choice there. Other depths were not tested, because the test machine's display
  settings are not changed.
- **486:** not measured. A calculated estimate only: CPU-bound GDI and composition
  loops are 25–40 times slower on a 486DX2-66 than on this Pentium III (clock about 14
  times, and fewer instructions per clock). A viewport of these items would then take
  roughly 85–135 ms with 1-bpp masks and 125–200 ms with RGB555, before the slower
  video bus. The ratios between methods are expected to hold.
- **Windows 95:** not run. The functions used are on the Windows 95 list, and
  `GdiFlush` is looked up at run time.
- **Coverage of the measurements:** one fixture page drawn on hardware. Live pages were
  measured for extraction only.

## 5. Pentium III recommendation (3.4a, superseded by §7)

The 3.4a recommendation, on Pentium III measurements only:
- a generic coverage mask, 2 bits per pixel as transmitted, 1 bit for binary content;
- the colour given by the drawing operation;
- only genuine coverage;
- clients that cannot compose threshold 2-bpp to 1 bit.

§6 repeats the benchmark on the Pentium 233, and §7 revises this recommendation.

## 6. Pentium 233 (3.4a.2)

**Machine:**
- W9xRunner's active target, identified by `SYSINFO.EXE` (read-only; `spikes/m2/maskbench/sysinfo.c`);
- processor: GenuineIntel family 5 model 4 (Pentium MMX class), one processor, 233 MHz
  (operator's figure);
- 64 MB RAM, 21 MB available at the start;
- Windows 98 Lite, reporting 4.10.2222 "A". This is not a Windows 95 verification;
- display 1024x768 at **24 bits per pixel**, no palette;
- timers: QueryPerformanceCounter at 1 193 180 Hz, smallest step 6.7 µs, 7.5 µs per
  call; GetTickCount steps of 4–5 ms. Every timed block lasts at least 2.7 ms (isolated)
  or one full page (scroll), so the timer adds under 0.3 %.

**Display difference.** The Pentium III ran at 32 bits per pixel; its resolution was
not recorded. The display settings of neither machine were changed.

**Runs:**
- the same `MASKBENCH.EXE` and `MASKS.PAK` as on the Pentium III, byte for byte;
- three runs, 9 scroll passes in total;
- the scroll medians stay within ±2 % across runs, with three outliers: one empty
  DIB-band pass at 43 ms, and one isolated draw each of `rgb` (diagram) and `m1`
  (diagram) about 40 % high.

**Output correctness:** all seven fidelity sheets are byte-identical to the Pentium
III's. Every mask cell is identical to the simulation, so the fidelity table of §3
holds unchanged.

**Scrolling, µs per band (median of 9 passes; Pentium III median of 6 passes):**

| | Empty band | RGB555 | 1-bpp ROP | 1-bpp cached | 2-bpp dithered | 2-bpp via copies | 4-bpp via copies | Empty DIB band | RGB555 in DIB band | 2-bpp in DIB band |
|---|---|---|---|---|---|---|---|---|---|---|
| Pentium 233 | 2 288 | 3 363 | 3 109 | 3 087 | 3 128 | 4 349 | 4 826 | 5 362 | 6 441 | 6 077 |
| Pentium III | 16 | 196 | 134 | 134 | 133 | 184 | 284 | 16 | 201 | 144 |

Item content alone, the band minus the empty band of the same kind:

| | RGB555 | 1-bpp ROP | 2-bpp via copies | 4-bpp via copies | 2-bpp in DIB band |
|---|---|---|---|---|---|
| Pentium 233 | 1 075 | 821 | 2 061 | 2 538 | 715 |
| Pentium III | 180 | 118 | 168 | 268 | 128 |
| ratio | 6.0 | 7.0 | 12.3 | 9.5 | 5.6 |

**Isolated draws, µs (median of 3 runs):**

| Item | RGB555 | 1-bpp | 2-bpp via copies | 4-bpp |
|---|---|---|---|---|
| 304x115 diagram | 5 525 | 2 289 | 12 764 | 15 759 |
| 215x44 formula | 1 522 | 780 | 3 499 | 4 427 |
| 20x21 icon | 137 | 183 | 248 | 298 |
| all 12 items | 15 274 | 7 469 | 35 419 | 43 941 |

**Does the 2-bpp advantage remain? Not as measured.**
- **Composition itself is the cheapest content:** 715 µs per band, against 1 075 for
  RGB555 and 821 for 1-bpp.
- **The band format undoes it.** The benchmark's DIB-section band is 32-bit. On a 24-bit
  display, copying it to the window costs about 3.1 ms more per band than a compatible
  band (empty DIB band 5 362 µs against 2 288). So 2-bpp in the DIB band ends up the
  slowest way to scroll: 6.1 ms per band, against 3.1–3.4 ms.
- **The copy path has the same problem.** `m2` and `m4` copy band rows into a 32-bit
  work area and back, which converts twice. On the Pentium 233, `m2` costs 1.9 (scroll
  content) to 2.3 (isolated draws) times RGB555, against 0.9–1.1 times on the
  Pentium III.
- On the Pentium III's 32-bit display no conversion is needed, which is why 2-bpp looked
  close to 1-bpp there.

**A band in the display's own format** (24-bit here, 16-bit on other cards) would avoid
the conversion. Composition would then cost about the empty band plus 0.7 ms (an
estimate from these numbers, not measured). It needs composition code for each pixel
format, and 8-bit palette displays still could not compose. A benchmark variant would
measure it; it is not run, pending approval (§8).

**On the Pentium 233, the display dominates scrolling.**
- An empty band (clear 640x16 and copy to the window) costs 2.3 ms, against 16 µs on the
  Pentium III: about 140 times more. Content costs only 6–12 times more.
- A 400-row viewport therefore takes about 57 ms empty, 84 ms with RGB555 content and
  78 ms with 1-bpp masks.
- **Masks save storage and wire bytes on this machine more than drawing time.**

**Temporary memory and GDI resources:** unchanged from §3.
- Work area 19 KB, DIB band 40 KB.
- 4 290 brushes created and deleted per run, at most 23 GDI objects alive.
- The benchmark ran within the 21 MB that were free.

## 7. Recommendation for the protocol extension proposal

**Formats to include:**
- **1-bpp coverage mask: the required baseline.**
  - It is the fastest way to draw these items on both reference machines (content 821
    against 1 075 µs per band for RGB555 on the Pentium 233).
  - Its storage is 6.6 % of RGB555.
  - It is drawn natively by the Windows 95 GDI (`StretchDIBits` with ROP 0xE20746, no
    GDI object per mask), by Windows 3.x GDI, by DOS framebuffers and by the Amiga
    blitter.
  - Fidelity: mean error 4.9 against 1.7 for 2-bpp, the same over any background.
- **2-bpp coverage mask: optional, by client capability.**
  - It is the most faithful affordable depth: no pixel off by more than 48.
  - It is worth drawing only where composition runs in the display's own pixel format.
  - A client declares that it composes 2-bpp; otherwise the server sends the 1-bpp
    threshold. A slow client is then never sent bytes it would throw away. This
    replaces the 3.4a idea of always transmitting 2-bpp and letting clients threshold.
  - The Win32 client does not enable it until a native-format band has been measured
    on the Pentium 233. That measurement is §9: composed in a 24-bit band, 2-bpp is
    the fastest content there.
- **Common rules for both:**
  - the colour is given by the drawing operation;
  - masks are shared by content-hash ids;
  - they are made only from genuine coverage (§2), and only for single-coloured
    content. Other content stays RGB555 opaque.

**Not to include:**
- 4-bpp: composition costs more than 2-bpp, and its fidelity gain (0.4 against 1.7) is
  not visible at these sizes;
- dithered 2-to-1-bit masks;
- inferred masks;
- a GDI bitmap held per mask;
- a glyph cache or glyph decomposition;
- the Symbol font.

Conventional compression stays a separate candidate.

**For the specification (with approval, before any implementation):**
- the resource and drawing messages, and their image-cache accounting;
- the capability flag for 2-bpp;
- the server's extraction pass and its time budget;
- what a client does with a mask it cannot draw.

## 8. Benchmarking on the Pentium 233

**Storage.** The machine uses flash storage. A Windows error was observed during
benchmarking with disk writes; its cause is not confirmed. The 3.4a.2 runs were made
before this was known: one run wrote 18.4 MB of BMP sheets, and the log is flushed
after every line. Further runs there should:
- keep results in memory, and write one small summary at the end;
- write no sheets: output correctness is already established by the byte-identical
  sheets above;
- stay short.

`MASKBENCH.EXE` is not to be rerun there unchanged.

The follow-up measurement (§9) ran under these rules: one job of 51 s, one summary
file of 3.6 KB written once at the end.

**Proposed next measurement, if approved:**
- a variant of the benchmark with a band in the display's own format;
- buffered summary output only;
- a few short runs.

## 9. A band in the display's own format (3.4a.3)

**Question.** On the Pentium 233's 24-bit display, does 2-bpp composition straight into
a 24-bit band avoid the cost of the 32-bit band's conversion (§6)?

**Program:** `MASKB24.EXE` (`spikes/m2/maskbench/maskb24.c`, 33 KB).
- The workload is the same as `MASKBENCH.EXE`'s: the same `MASKS.PAK`, page layout
  (640x2473 px, 104 placed items) and 155 bands of 16 rows.
- `maskcore` composes over 3- or 4-byte pixels with the same code
  (`mc_compose_px`). The host test checks that both give the same pixels for every
  item, background and depth.
- Per band, three phases are timed apart, with `GdiFlush` before each timestamp:
  - fill: the band cleared to white;
  - content: the items drawn or composed;
  - transfer: the band copied to the window.
- Each configuration also runs once per pass without phase timestamps. That gives the
  total time, free of the timer's cost of about 50–70 µs per band.
- Three passes. Results stay in memory, and one summary file is written at the end.

**Bands** (640x16):

| Band | What it is |
|---|---|
| `ddb` | compatible bitmap, the display's format, as the client paints today |
| `d32` | 32-bit DIB section, `MASKBENCH`'s `m2b` band |
| `d24` | 24-bit DIB section |
| `m24` | 24-bit rows in plain memory, put on the window with `SetDIBitsToDevice`; cleared with `memset`; no GDI object |

**Methods:**
- `rgb`: RGB555 with `SetDIBitsToDevice`.
- `m1`: 1-bpp with `StretchDIBits` and ROP 0xE20746.
- `c32` and `c24`: 2-bpp composed in a 32- or 24-bit work area, copied from and back to
  the band.
- `dir`: 2-bpp composed straight into the band's pixels.

**Run:**
- one W9xRunner job on the Pentium 233, 50.9 s, exit code 0;
- 24 bits per pixel display;
- 12.7 MB of physical memory available at the start;
- QueryPerformanceCounter at 7.7 µs per call.

**Results**, µs per band, median of 3 passes. The pass totals agree within 2 %, with
one outlier of +11 % in a `ddb rgb` pass:

| Band and method | Fill | Content | Transfer | Total |
|---|---|---|---|---|
| `ddb` empty | 367 | 7 | 1 942 | 2 275 |
| `ddb` RGB555 | 363 | 1 104 | 1 942 | 3 372 |
| `ddb` 1-bpp | 358 | 826 | 1 980 | 3 120 |
| `ddb` 2-bpp via 32-bit copies | 365 | 2 118 | 1 937 | 4 387 |
| `ddb` 2-bpp via 24-bit copies | 366 | 1 514 | 1 939 | 3 789 |
| `d32` empty | 532 | 8 | 4 839 | 5 356 |
| `d32` 2-bpp | 536 | 774 | 4 845 | 6 115 |
| `d24` empty | 366 | 7 | 1 966 | 2 285 |
| `d24` RGB555 | 361 | 1 093 | 1 950 | 3 351 |
| `d24` 1-bpp | 363 | 789 | 1 977 | 3 083 |
| **`d24` 2-bpp** | 358 | 768 | 1 950 | **3 031** |
| `m24` empty | 168 | 10 | 1 987 | 2 113 |
| **`m24` 2-bpp** | 172 | 766 | 1 983 | **2 885** |

The configurations that 3.4a.2 also ran agree with it within about 1 % (for example
empty 2 275 against 2 288, RGB555 3 372 against 3 363, 2-bpp in the 32-bit band 6 115
against 6 077). The workloads are equivalent.

**Findings:**
- **The conversion was the whole difference.**
  - Transfer of a 24-bit band costs 1.95 ms, the same as a compatible bitmap.
  - Transfer of a 32-bit band costs 4.84 ms. The 32→24-bit conversion therefore costs
    about 2.9 ms per band.
- **Blending itself does not depend on the pixel size:** 766–774 µs per band, at 24 or
  32 bits.
- **In a 24-bit band, 2-bpp is the fastest content:**
  - 2-bpp: 768 µs;
  - 1-bpp: 789 µs (826 in the compatible bitmap);
  - RGB555: 1 093 µs.
- **Totals:**
  - 2-bpp in a 24-bit DIB section: 3.03 ms per band;
  - 1-bpp in the compatible bitmap: 3.12 ms;
  - RGB555 in the compatible bitmap: 3.37 ms.

  The gains are small, because the transfer (about 1.95 ms) and the fill dominate.
- **A plain-memory band is the fastest:** 2.89 ms per band.
  - `SetDIBitsToDevice` transfers it as fast as `BitBlt` transfers a bitmap.
  - Clearing with `memset` costs 170 µs, against about 360 µs for `PatBlt`.
  - It needs no GDI object for the band.
  - It cannot be drawn into with GDI, so RGB555 and 1-bpp items would need their own
    software paths.
- **The copy path stays slower even at 24 bits:** 1 514 µs of content, against 768 µs
  for direct composition, because of two `BitBlt` calls per item and band.
- **A 400-row viewport (25 bands):**

  | Band and method | Viewport |
  |---|---|
  | 2-bpp, plain-memory band | 72 ms |
  | 2-bpp, 24-bit DIB band | 76 ms |
  | 1-bpp, compatible band | 78 ms |
  | RGB555, compatible band | 84 ms |
  | 2-bpp, 32-bit DIB band | 153 ms |

**Validation, in memory:**
- Method:
  - each item over each of the five backgrounds;
  - drawn in 16-row strips;
  - transferred to a compatible bitmap and read back through a 32-bit DIB section;
  - compared with the `maskcore` composition.
- All 540 cells match, over 9 band/method pairs.
- Every mask pixel is exact (tolerance 0 at 24 bits).
- RGB555 pixels are within 7 of the 5-bit value in both the compatible bitmap and the
  24-bit DIB section:
  - 81 % equal bit replication (`v<<3 | v>>2`);
  - the rest follow another rounding.

**Resources:**
- Bands: 30 720 bytes at 24 bits, against 40 960 at 32.
- Work areas: 14 592 bytes (24-bit), against 19 456 (32-bit).
- Heap peak: 678 KB:
  - the pack: 284 KB;
  - the validation buffers: 350 KB;
  - the plain-memory band and the dithered masks.
- GDI objects:
  - at most 21 alive;
  - 4 898 created in all, nearly all of them the brush of each 1-bpp draw;
  - none left at exit.
- Available physical memory fell by 0.5 MB during the run.

**Limits:**
- One machine, one display depth (24 bits), one job.
- A 16-bit display needs its own composition (5-5-5 or 5-6-5), not measured.
- An 8-bit palette display cannot compose.
- The window was the only drawing target. Scrolling with `ScrollWindowEx`, as the client
  does, was not part of the benchmark.

**Consequence for §7:**
- 2-bpp is worth offering on the Pentium 233 when the client composes in a band of the
  display's format. On a 24-bit display that band is a 24-bit DIB section or plain
  memory; on a 32-bit display, a 32-bit band (as measured on the Pentium III).
- A client whose display has another format declares 1-bpp only.
- The 1-bpp baseline and the optional 2-bpp capability remain candidates for a
  negotiated mask feature (D-101). Nothing is implemented.

## 10. Display depths: 16 bits per pixel (3.4a.4)

**Question.** Which display formats can compose 2-bpp masks efficiently, with the
rendering kept on GDI and DIB sections? This section covers the Pentium 233 at 16 bits
per pixel. 8 bits per pixel is prepared and waits for the display mode to be changed
(§11).

**Program:** `MASKDEP.EXE` (`spikes/m2/maskbench/maskdepth.c`, 40 KB). It uses the same
`MASKS.PAK`, page, 16-row bands and phase timing as `MASKB24.EXE` (§9).

It detects the format instead of assuming it from the bit count:
- GDI reports the resolution, bits per pixel and palette;
- the colour masks come from the raw bits (`GetBitmapBits`) of pure red, green, blue and
  white pixels set in a compatible bitmap;
- the effective levels per channel come from a 256-step ramp written to a compatible
  bitmap and read back.

It picks its configurations from the detected depth. At 16 bits:

| Band | What it is |
|---|---|
| compatible bitmap | RGB555, 1-bpp, and 2-bpp through a native work area |
| 16-bit DIB section, 5-5-5 and 5-6-5 | RGB555, 1-bpp, and 2-bpp composed in the band |
| plain memory in the native format | 2-bpp composed in the band |
| 24-bit and 32-bit DIB sections | 2-bpp composed in the band |

**Composition at 16 bits** (`mc_compose16` in `maskcore`):
- a fully covered pixel takes the packed colour;
- a partly covered pixel is unpacked (bit replication), blended as at 24 bits, and
  packed (truncation).

On the host it equals the 32-bit composition over the same unpacked pixels, for both
formats, every item, background and depth (120 360 partly covered pixels).

**Validation:**
- every item over every background, read back before and after drawing in the
  display's raw format;
- composition in the display's format must equal `maskcore`'s over the pixels read
  before, bit for bit;
- mask methods must leave uncovered pixels untouched;
- other paths report their error against the exact 8-bit result.

**Host preparation.** `make mocktest` builds the program against a mock of the GDI calls
(`mock/`) and runs it in all five display modes under the address and
undefined-behaviour sanitizers. A negative build must be caught: it draws one pixel
outside the mask and corrupts one pixel per transfer. The mock checks the program's
logic, not any driver.

**Run:**
- one W9xRunner job, 56.5 s, exit code 0;
- one 5.4 KB summary;
- 11.1 MB of physical memory available at the start.

**Detected format:**
- 1024x768;
- raw red, green and blue `f800 07e0 001f`: **5-6-5**;
- effective levels 32, 64 and 32.

**Results**, µs per band, median of 3 passes (the pass totals agree within 3 %, except one
`ddb copy` pass at +8 %):

| Band, method | Fill | Content | Transfer | Total |
|---|---|---|---|---|
| compatible, empty | 196 | 8 | 1 340 | 1 500 |
| compatible, RGB555 | 200 | 461 | 1 360 | 1 947 |
| compatible, 1-bpp | 201 | 828 | 1 347 | 2 332 |
| compatible, 2-bpp through a 5-6-5 work area | 198 | 1 290 | 1 331 | 2 787 |
| 5-5-5 DIB, RGB555 | 204 | 361 | 1 372 | 1 900 |
| 5-5-5 DIB, 2-bpp (not the display's format) | 194 | 796 | 1 368 | 2 330 |
| 5-6-5 DIB, RGB555 | 195 | 433 | 1 329 | 1 914 |
| 5-6-5 DIB, 1-bpp | 193 | 780 | 1 339 | 2 269 |
| **5-6-5 DIB, 2-bpp** | 190 | 788 | 1 330 | **2 280** |
| 5-6-5 plain memory, 2-bpp | 90 | 798 | 1 351 | 2 189 |
| 24-bit DIB, 2-bpp | 364 | 767 | 1 468 | 2 548 |
| 32-bit DIB, 2-bpp | 532 | 770 | 2 662 | 3 919 |

**Validation results:**
- **Exact.** Every composition in the display's format matches `maskcore` bit for bit:
  the 5-6-5 band, the plain-memory band and the work-area path (0 pixels differ).
- **Untouched.** No mask method changed an uncovered pixel.
- **The 2-bpp paths are within tolerance.** The non-native bands (5-5-5, 24- and
  32-bit) stay within 8 of the exact result (largest 7–8), with mean errors of 0.33–0.35.
- **1-bpp with a plain brush is not uniform at 16 bits.**
  - Covered pixels of one cell take several colours:
    - 16 360 of 64 115 pixels differ from their cell's first colour in the compatible
      bitmap;
    - 28 590 differ in the 5-5-5 DIB section.
  - Errors reach 14. 36 % of covered pixels are off by more than 8 (mean 0.66, against
    0.33 for 2-bpp).
  - This is consistent with the driver and the DIB engine dithering brush colours that
    5-6-5 (or 5-5-5) cannot represent. Nothing was inspected visually.
  - A brush of the nearest displayable colour should avoid it, but that variant was not
    run at 16 bits.
- **RGB555** stays within 4 of its 5-bit values.

**Comparison with the other displays** (totals, µs per band; Pentium III from §3,
Pentium 233 at 24 bits from §9):

| | Pentium III, 32 bpp | Pentium 233, 24 bpp | Pentium 233, 16 bpp (5-6-5) |
|---|---|---|---|
| empty band | 16 | 2 275 | 1 500 |
| RGB555 | 196 | 3 372 | 1 947 |
| 1-bpp | 134 | 3 120 | 2 332 |
| 2-bpp in a DIB band of the display's format | 144 | 3 031 | 2 280 |
| 2-bpp through work-area copies (display format) | 184 (32-bit) | 3 789 | 2 787 |
| 2-bpp in a 32-bit DIB band | 144 | 6 115 | 3 919 |
| content of RGB555 / 1-bpp / native 2-bpp (total minus the empty band) | 180 / 118 / 128 | 1 097 / 845 / 746 | 447 / 832 / 782 |

**Findings at 16 bits:**
- **Native 5-6-5 composition costs the same as 1-bpp:** 2 280 against 2 269–2 332 µs per
  band. The blending itself (about 790 µs of content) costs about the same at 16, 24 and
  32 bits. So 2-bpp is a fidelity gain at no speed cost against 1-bpp, as at 24 bits.
- **The display's format must be followed.**
  - A 5-5-5 band on this 5-6-5 display transfers almost as fast (1 368 against 1 330),
    but its result is no longer exact.
  - 24- and 32-bit bands cost 0.3 and 1.6 ms more per band.
- **At 16 bits, RGB555 draws faster than either mask** (1.90–1.95 ms against
  2.27–2.33). Its content cost falls from 1 097 µs at 24 bits to 447 here, while the
  masks' stays near 800.
  - The 1-bpp cost is mostly per call (`StretchDIBits` and a brush per strip), not per
    pixel.
  - Here masks win on storage and transfer bytes (6.6 % and 12.7 % of RGB555), not on
    drawing time.
- **Transfer dominates less at 16 bits than at 24:** 1.34 against 1.95 ms per band. A
  400-row viewport takes:

  | Method | Viewport |
  |---|---|
  | empty | 38 ms |
  | RGB555 | 49 ms |
  | native 2-bpp | 57 ms |
  | 1-bpp | 58 ms |
- **The plain-memory band is again a little faster** (2 189 µs). Its gain is in the fill.
  It is not proposed: rendering stays on GDI and DIB sections (D-102).

**Resources:**
- bands of 20 480 bytes at 16 bits;
- native work area 9 728 bytes;
- heap peak 632 KB;
- GDI objects: at most 19 alive, 7 353 created (nearly all brushes), none left at exit;
- available memory fell by 0.5 MB.

**Limits:**
- 5-5-5 composition is verified on the host and measured here only as a non-native
  band. No 5-5-5 display has been measured.
- One machine and one driver.
- The 1-bpp nearest-colour brush is untested at 16 bits.

## 11. 8 bits per pixel (3.4a.4)

**Program and run:**
- the same `MASKDEP.EXE` (sha256 `f4c57eeb…`), which selects its 8-bit set from the
  detected depth;
- the display set to 256 colours by the operator;
- one W9xRunner job on the Pentium 233: 41 s, exit code 0, one 4.9 KB summary;
- validation in memory: 0 failures.

**Detected display:**
- 1024x768, 8 bits per pixel, palette device (`RC_PALETTE`), 256 entries, 20 reserved;
- 9 effective levels per channel through a 256-step ramp with the halftone palette
  selected. A halftone palette from `CreateHalftonePalette` had 256 entries.

**Configurations:**
- the compatible band (DDB), with the default palette and with the halftone palette
  realized in the band and the window (`+hp`);
- an 8-bit DIB band whose colour table is the halftone palette;
- a 24-bit DIB band, converted at transfer.

Methods: empty, RGB555 (`SetDIBitsToDevice`, GDI colour matching), 1-bpp with a plain
brush, and 1-bpp with the nearest colour (`GetNearestColor`, as a `PALETTERGB` colour).
No multilevel coverage is composed at 8 bits. The protocol's PAL8 image format was not
part of the set (see "Limits").

**Timings** (µs per band, median of 3 passes; fill, content and transfer from the phased
run; total from the untimed run):

| Band, method | fill | content | transfer | total |
|---|---|---|---|---|
| DDB, empty | 52 | 7 | 624 | 650 |
| DDB, RGB555 | 62 | 568 | 681 | 1 168 |
| DDB, 1-bpp plain | 60 | 643 | 675 | 1 353 |
| DDB, 1-bpp nearest | 62 | 639 | 676 | 1 339 |
| DDB+hp, empty | 51 | 7 | 624 | 650 |
| DDB+hp, RGB555 | 63 | 896 | 688 | 1 172 |
| DDB+hp, 1-bpp plain | 60 | 647 | 675 | 1 345 |
| DDB+hp, 1-bpp nearest | 61 | 656 | 680 | 1 367 |
| 8-bit DIB+hp, empty | 56 | 8 | 642 | 667 |
| 8-bit DIB+hp, RGB555 | 60 | 880 | 694 | 1 171 |
| 8-bit DIB+hp, 1-bpp plain | 61 | 1 164 | 688 | 1 868 |
| 8-bit DIB+hp, 1-bpp nearest | 61 | 1 011 | 680 | 1 713 |
| 24-bit DIB+hp, empty | 367 | 8 | 3 017 | 2 905 |
| 24-bit DIB+hp, RGB555 | 384 | 1 079 | 2 599 | 4 025 |

With the halftone palette, the phased sum of RGB555 (about 1 650) exceeds its untimed
total (about 1 170) by some 480 µs, against 150 without it and under 60 for the masks.
The cause was not established. The totals are the reference for comparisons, and the
phase split of RGB555 under a palette overstates its content.

**Colour accuracy** (60 cells: 12 items over 5 backgrounds). For RGB555, every pixel of
the item is compared with its 5-bit value. For 1-bpp, covered pixels are compared with
the item's colour. Tolerance at 8 bits: 48.

| Band, method | largest | mean | pixels over 48 | covered pixels unlike the cell's first |
|---|---|---|---|---|
| DDB, RGB555 (default palette) | 111 | 11.1 | 62 255 of 491 045 (12.7 %) | – |
| DDB+hp, 8-bit DIB+hp, 24-bit DIB+hp: RGB555 | 33 | 2.5 | 0 | – |
| DDB, 1-bpp plain (either palette) | 151 | 52.8 | 21 445 of 64 115 (33 %) | 42 015 (66 %) |
| DDB, 1-bpp nearest (either palette) | 95 | 36.0 | 6 330 (9.9 %) | 0 |
| 8-bit DIB+hp, 1-bpp plain or nearest | 28 | 19.1 | 0 | 0 |

No method changed an uncovered pixel.

**Findings at 8 bits:**
- **The band is cheap at 8 bits.** The empty band costs 650 µs (1 500 at 16 bits, 2 275
  at 24). An 8-bit DIB band costs the same as the compatible bitmap.
- **A 24-bit intermediate band is ruled out.** Its conversion to the palette at transfer
  costs about 2.3 ms per band more than the compatible bitmap. Empty is 2 905 µs, and
  RGB555 is 4 025 against 1 170.
- **RGB555 is the fastest content at 8 bits**, as at 16:
  - about 520 µs per band over the empty band, for every 8-bit band;
  - selecting the halftone palette costs nothing in total (1 168 against 1 172);
  - it cuts the largest error from 111 to 33, and no pixel goes over 48.
- **1-bpp with a plain brush is dithered.**
  - On the compatible bitmap, 66 % of covered pixels differ from the cell's first colour.
  - Errors reach 151, with or without the halftone palette.
  - That is consistent with GDI dithering solid brushes with the static colours.
- **The nearest-colour brush is uniform on the compatible bitmap, but coarse.**
  - Its error (largest 95, mean 36) is the same with and without the halftone palette.
    So `GetNearestColor` on that memory DC appears to answer from a small fixed set
    (the static colours), not from the realized palette.
  - The cause is not established. A colour chosen from the palette directly
    (`PALETTEINDEX` with `GetNearestPaletteIndex`) was not tried.
- **The 8-bit DIB band draws 1-bpp correctly with either brush.**
  - Every cell is uniform, and errors stay within 28, the spacing of the halftone cube.
    GDI matches the brush to the band's colour table without dithering.
  - It is the slowest mask path: 1 713 µs with the nearest colour, 1 868 with a plain
    brush. That is 46–60 % over RGB555 (about 1 050–1 200 µs of content, against about
    700 on the compatible bitmap).
- **Masks do not save drawing time at 8 bits.** Against RGB555:
  - +15 % on the compatible bitmap, with coarse colour;
  - +46 % on the 8-bit DIB band, with accurate colour.

  For a 400-row viewport (25 bands): 16 ms empty, 29 ms RGB555, 34 ms 1-bpp on the
  compatible bitmap, 43 ms 1-bpp on the 8-bit DIB band, 101 ms RGB555 in a 24-bit band.

**PAL8 against RGB555:**
- Not measured as a drawing path. The set drew RGB555 only, and the client's PAL8 path
  (identity palette, `DIB_PAL_COLORS`, D-035) has no hardware timing at any depth.
- What the data bound: RGB555's whole content cost at 8 bits is about 520 µs per band,
  of a total of about 1 170. A PAL8 image can save at most part of that 520, and only
  if `DIB_PAL_COLORS` drawing is cheaper than GDI's colour matching. That is plausible,
  but unmeasured.
- Known without a run:
  - PAL8 carries half the bytes of RGB555 (D-035, BENCHMARKS);
  - its colours are the displayed palette's exactly, dithered by the server.
- Determining the drawing advantage needs one more 8-bit job, with a PAL8 configuration
  using the identity palette. It is not prepared.

**Comparison with the other depths** (totals, µs per band):

| | Pentium III, 32 bpp | P233, 24 bpp | P233, 16 bpp (5-6-5) | P233, 8 bpp (palette) |
|---|---|---|---|---|
| empty band | 16 | 2 275 | 1 500 | 650 |
| RGB555 | 196 | 3 372 | 1 947 | 1 172 (halftone) |
| 1-bpp, uniform colour | 134 | 3 120 | 2 332 (plain brush, not uniform) | 1 713 (8-bit DIB, nearest) |
| 2-bpp in a band of the display's format | 144 | 3 031 | 2 280 | – (not composed) |
| content of RGB555 / 1-bpp (total minus empty) | 180 / 118 | 1 097 / 845 | 447 / 832 | 522 / 1 046 |

**Resources:**
- bands of 10 240 bytes (8-bit) and 30 720 bytes (24-bit);
- heap peak 682 KB;
- GDI objects: at most 14 alive, 14 657 created (nearly all brushes), none left at exit;
- validation copies 280 KB;
- available memory went from 11.2 MB to 9.2 MB over the run.

**Limits:**
- one machine, one driver, Windows 98 Lite;
- the halftone palette stands in for the client's identity palette (D-035);
- the PAL8 image format was not measured;
- the `GetNearestColor` behaviour on the compatible bitmap is unexplained;
- the 1-bpp nearest-colour brush is still untested at 16 bits.

## 12. Mask architecture across the measured display modes

The measurements so far:
- Pentium III at 32 bits (§3);
- Pentium 233 at 24 bits (§6, §9);
- Pentium 233 at 16 bits, 5-6-5 (§10);
- Pentium 233 at 8 bits, palette (§11).

**What holds at every depth:**
- **Masks save bytes everywhere:**
  - 1-bpp is 6.6 % of RGB555, and 2-bpp 12.7 %;
  - on the wire and in the server-managed image cache, which is 640 KiB in the
    2 MiB profile.
- **Masks save drawing time only at 24 and 32 bits.**
  - At 16 and 8 bits, GDI draws RGB555 cheaply, and the mask's cost is mostly per call.
    There masks draw 0.2–0.5 ms per band slower than RGB555 on the Pentium 233: up to
    14 ms over a 400-row viewport.
- **Correct 1-bpp colour depends on the band, not only the brush.**
  - A plain brush is dithered on a 16-bit compatible bitmap and on an 8-bit one.
  - A DIB band in the display's format with a matching colour table gives one colour
    per cell.
- **Composition in a format other than the display's costs a conversion at transfer.**
  - 24 bits: about 2.9 ms per band for a 32-bit band;
  - 16 bits: 1.6 ms for a 32-bit band;
  - 8 bits: 2.3 ms for a 24-bit band.

**Recommended architecture** (for the protocol proposal of checkpoint 3.4, not
implemented):
1. **A negotiated mask feature.**
   - Clients that do not declare it receive RGB555 or PAL8 as today, so backward
     compatibility is kept.
   - The client declares it whenever it can draw 1-bpp. The server decides per item,
     and may weigh bytes against drawing cost.
2. **1-bpp mandatory within the feature, 2-bpp optional by measured capability.**
   - A client declares 2-bpp only if it composes in the display's own format: 32-bit
     BGRX, 24-bit BGR, 16-bit 5-6-5 or 5-5-5, detected from the display's masks, not
     from its depth.
   - Palette displays declare 1-bpp only. Multilevel coverage at 8 bits is deferred.
3. **Compact wire masks.**
   - 1 or 2 bits per pixel, the colour given by the drawing operation, shared by
     content-hash id.
   - The client's composition format is internal to it, independent of the wire
     format.
4. **Rendering stays on GDI and DIB sections** (D-102). Each kind of display has its own
   band:
   - **24 and 32 bits:** a DIB band in the display's format, with 2-bpp composed in
     software and 1-bpp drawn by GDI.
   - **16 bits:** a DIB band in the detected 5-6-5 or 5-5-5 format.
   - **8 bits:** the compatible bitmap with the client's identity palette realized,
     and 1-bpp drawn with a palette-index or palette-RGB brush (§13, which replaces the
     8-bit DIB band first recommended here from §11). No intermediate band of another
     depth.
5. **The 1-bpp colour is a colour the band can show exactly**, chosen by the client:
   - at 8 bits, a `PALETTERGB` brush, or a `PALETTEINDEX` brush with the index looked
     up once and cached (§13);
   - at 16 bits, the colour `GetNearestColor` returns for the band (§14).

   A plain brush is not relied on at 16 or 8 bits. At 8 bits it is dithered even for
   an exact palette colour.
6. **PAL8 for palette displays** (§13), outside the mask feature and already in the
   protocol:
   - the client realizes its identity palette and declares it;
   - it draws PAL8 with a colour table while its palette may not be the realized one,
     and an index table only while it is.
7. **Not included:**
   - 4-bpp;
   - dithered masks;
   - inferred masks;
   - a GDI bitmap held per mask;
   - multilevel masks at 8 bits;
   - a software renderer;
   - a fixed 32-bit composition format.

**Open before the specification:**
- PAL8 against RGB555 at 8 bits, and palette-index brushes: measured (§13);
- the 1-bpp colour selection at 16 bits: measured (§14): `GetNearestColor`;
- a 5-5-5 display, Windows 95 and the 486 baseline: deferred.

## 13. Palettes, PAL8 and brush colours at 8 bits (3.4a.5)

**Program and run:**
- `MASKPAL.EXE` (`spikes/m2/maskbench/palbench.c`, 47 KB, sha256 `c3c360b8…`);
- the same `MASKS.PAK`, page and 16-row bands as §10–11;
- the Pentium 233 still at 256 colours;
- one W9xRunner job: 27 s, exit code 0, one 7 KB summary, 0 validation failures;
- the program's window was the foreground window (`SetForegroundWindow` reported
  failure, but `GetForegroundWindow` returned the window).

**Equivalent content.** The PAL8 images are made in memory from the RGB555 items, by
the server's rule (exact nearest palette entry, first on ties). There are two sets:
- one for the client's stand-in palette (D-079, what it declares today);
- one for the identity palette the program builds.

They carry the same pixels as the RGB555 items, so differences are the format's.

**Palette states:**
- **none:** the window's default palette, as the Win32 client draws today. The client
  realizes no palette.
- **id:** the identity palette of `docs/clients/win32.md`, realized in the window and the
  band.
- **shift** (validation only): the same colours with entries 10–245 in reverse order.
  It is realized after the image was made, so the image's palette is no longer the
  realized one.

### Palette steps

| Step | Time |
|---|---|
| `CreateHalftonePalette` | 0.20 ms |
| halftone selected and realized in the window (256 entries mapped) | 28.7 ms |
| `GetSystemPaletteEntries` | 139 µs |
| identity palette created (`CreatePalette`) | 211 µs |
| identity selected and realized (256 entries mapped) | 25.2 ms |
| `RealizePalette` again, steady state (20 calls) | median 10 µs, largest 59 µs |
| `GetNearestPaletteIndex` | 67.7 µs per call |

- After realization the system palette holds all 256 identity entries as sent, with no
  repeated colour.
- A row of indices 0–255 lands on system entries 0–255 exactly. This holds both with
  `DIB_PAL_COLORS` and with `DIB_RGB_COLORS` and the identity colours. D-035's procedure
  works on this system and driver (Windows 98; Windows 95 unverified).
- The stand-in palette differs little from the identity one: the largest channel error
  is 51, the mean 1.0.
- A realization that changes the system palette costs about 25–29 ms. It happens when
  the window activates, not per frame.
- `GetNearestPaletteIndex` is slow on this machine (68 µs). A client looks a colour up
  once and caches it, never per draw.

### Storage

The workload's 12 items, once each, by PROTOCOL.md §4.2–4.3, §7.1 and §9.4:

| Format | data_size | image_cost | wire, max_message 16 KiB | wire, 64 KiB |
|---|---|---|---|---|
| RGB555 | 196 616 | 197 384 | 197 150 | 197 080 |
| PAL8 | 98 484 (50.1 %) | 99 252 | 98 948 | 98 920 |
| 1-bpp mask (same accounting assumed) | 12 940 (6.6 %) | 13 708 | 13 348 | 13 348 |
| 2-bpp mask (same accounting assumed) | 24 960 (12.7 %) | 25 728 | 25 368 | 25 368 |

- PAL8 adds the PALETTE capability once (776 bytes in HELLO).
- The client keeps one colour table (1 024 bytes) or one index table (512 bytes).
- Real pages agree: Wikipedia's images measured 628.2 KiB as RGB555 and 316.0 KiB as
  PAL8 in 2.5b (BENCHMARKS).
- The PAL8 copies of this program take 196 968 bytes for both sets, exactly their
  data_size.

### Timings

µs per band, median of 3 passes. The total is from the untimed run; content is the total
minus the empty band of the same band and state.

| State, method | fill | content (phased) | transfer | total | content |
|---|---|---|---|---|---|
| none, empty | 49 | 8 | 623 | 641 | – |
| none, RGB555 | 57 | 582 | 684 | 1 170 | 529 |
| none, PAL8 stand-in, colour table (the client today) | 56 | 368 | 680 | 1 051 | 410 |
| id, empty | 48 | 7 | 620 | 643 | – |
| id, RGB555 | 58 | 899 | 697 | 1 188 | 545 |
| **id, PAL8 identity, index table (`DIB_PAL_COLORS`)** | 54 | 239 | 670 | **916** | **273** |
| id, PAL8 identity, colour table (`DIB_RGB_COLORS`) | 53 | 290 | 672 | 977 | 334 |
| id, PAL8 stand-in, colour table | 57 | 378 | 678 | 1 056 | 413 |
| id, 1-bpp, palette-index brush | 56 | 800 | 677 | 1 485 | 842 |
| id, 1-bpp, palette-RGB brush | 57 | 771 | 683 | 1 476 | 833 |
| id, 1-bpp, plain brush of the exact palette colour | 56 | 835 | 682 | 1 525 | 882 |
| id, 8-bit DIB band, empty | 49 | 7 | 642 | 654 | – |
| id, 8-bit DIB band, 1-bpp exact colour | 52 | 987 | 686 | 1 687 | 1 033 |

- The palette-index, exact-colour and 8-bit DIB rows include one
  `GetNearestPaletteIndex` per draw. That is 2.41 draws per band, about 163 µs per band.
- With the index cached, the palette-index brush would take about 1 320 µs and the
  8-bit DIB band about 1 520. These are estimates, not measured.
- As in §11, the phased RGB555 sum under a realized palette exceeds its total. The
  totals are the reference.

### Colour accuracy

Validation over 12 items, with 5 backgrounds for masks. "Intended" is the colour the
method is meant to show: the image palette's entry for PAL8, the nearest identity colour
for palette brushes, the item's colour otherwise. "Source" is the RGB555 source or the
item's colour. Largest / mean / pixels over 48.

| State, method | intended | source | uniform cells |
|---|---|---|---|
| none, RGB555 | 111 / 11.1 / 12.7 % | same | – |
| none, PAL8 stand-in, colour table | 102 / 10.0 / 12.1 % | 123 / 10.3 / 11.3 % | – |
| none, PAL8 identity, colour table | 102 / 10.0 / 11.2 % | 123 / 10.2 / 11.0 % | – |
| id, RGB555 | 33 / 2.5 / 0 | same | – |
| id, PAL8 identity, index table | **0** (every pixel on its own system entry) | 33 / 2.5 / 0 | – |
| id, PAL8 identity, colour table | **0** | 33 / 2.5 / 0 | – |
| id, PAL8 stand-in, colour table | 8 / 0.0 / 0 | 32 / 2.6 / 0 | – |
| shift, PAL8 identity, index table | **255 / 30.3 / 17.7 %** | 255 / 30.0 / 17.7 % | – |
| shift, PAL8 identity, colour table | 0 | 33 / 2.5 / 0 | – |
| id, 1-bpp, palette-index or palette-RGB brush | 0 (0 of 64 115 off) | 28 / 19.1 / 0 | all |
| id, 8-bit DIB band, 1-bpp exact colour | 0 | 28 / 19.1 / 0 | all |
| id, 1-bpp, plain brush of the exact palette colour | 153 / 28.1 / 15.1 % | 151 / 45.4 / 20.2 % | no: 77 % of pixels uneven |
| id, 1-bpp, plain brush of the item's colour | 151 / 52.8 / 33 % | same | no: 66 % uneven |

No mask method changed an uncovered pixel.

### Findings

- **The client's 8-bit colour today is limited to the 20 static colours.** With no
  palette realized, RGB555 and PAL8 both come out with errors up to 102–111, and 12 % of
  pixels off by more than 48. Realizing the identity palette, as D-035 plans, brings
  RGB555 to an error of 33 and PAL8 to exact. Colour, not speed, is the main gain.
- **PAL8 has a measurable advantage over RGB555 on a palette display:**
  - half the bytes on the wire and in the cache;
  - **23 % less drawing time per band** with the index table (916 against 1 188 µs; its
    content is half of RGB555's);
  - 18 % less with the colour table (977);
  - exact colours where RGB555 is matched by GDI.

  For a 400-row viewport (25 bands): 22.9 ms with PAL8, 29.7 ms with RGB555.
- **An index table (`DIB_PAL_COLORS`) is right only while the image's palette is the
  realized one.**
  - With the palette shifted, every pixel still lands on its own index. But those
    entries now hold other colours: errors up to 255, 17.7 % of pixels off by more
    than 48.
  - A colour table (`DIB_RGB_COLORS` with the declared colours) stays exact under the
    shift, because GDI matches by colour. It costs 61 µs per band more.
  - With no palette realized, both kinds of image drop to the static colours.
- **A stand-in palette that is not the realized one is tolerable with a colour table**:
  an intended error of at most 8, and 1 056 µs per band.
- **1-bpp masks need a palette brush on a palette display.**
  - `PALETTEINDEX` and `PALETTERGB` brushes give every covered pixel exactly the nearest
    identity colour.
  - A plain brush is dithered even when its colour is exactly a palette entry: 77 % of
    covered pixels are uneven.
  - The 8-bit DIB band is also exact, but 200 µs per band slower than the compatible
    bitmap. It is not needed.
- **Masks stay slower than images at 8 bits.**
  - 1-bpp with a palette brush: 1 476–1 485 µs per band, about 1 320 with a cached
    index;
  - against 1 188 for RGB555 and 916 for PAL8 (+24 % and +61 % as measured).
  - At 8 bits, masks save bytes only: 6.6 % of RGB555 and 13 % of PAL8.
- **Resources:**
  - heap peak 669 KB (284 KB of it the pack, 197 KB the PAL8 copies);
  - at most 12 GDI objects alive, none left at exit;
  - available memory 9.6 → 8.9 MB.

### Limits

- One system (Windows 98, this driver). The identity procedure is unverified on
  Windows 95.
- The PAL8 images are made from the RGB555 items, not from the original 24-bit pixels.
- The shifted palette stands in for another application changing the system palette.
  Real background behaviour (`WM_PALETTECHANGED`) was not exercised.
- Brush and index caching are estimated, not measured.

## 14. 16 bits: brush colours (3.4a.5)

**Run:**
- the same `MASKPAL.EXE`, which selected its 16-bit set from the detected 5-6-5
  display;
- the display set back to 16 bits by the operator;
- one W9xRunner job: 41 s, exit code 0, one 6 KB summary, 0 validation failures.

**What was compared.** 1-bpp masks drawn on the compatible bitmap and on a 5-6-5 DIB
band, with four brush colours:
- the item's colour as given (plain);
- `GetNearestColor` of it;
- the colour cut to 5-6-5 levels and widened by bit replication (`k << 3 | k >> 2`);
- the colour cut with zero low bits (`k << 3`).

**Results** (60 cells, 64 115 covered pixels; µs per band, totals). "Word ≠ truncation"
counts covered pixels whose 16-bit word differs from the colour packed by truncation.
Errors are against the item's colour, reading words back by bit replication, so they
are approximate to one level.

| Brush colour | uneven pixels | word ≠ truncation | largest / mean error | total, compatible bitmap | total, 5-6-5 DIB |
|---|---|---|---|---|---|
| plain | 16 360 (25.5 %) | 33 100 | 14 / 6.6 | 2 319 | 2 298 |
| **`GetNearestColor`** | **0** | 25 335 | **10 / 5.7** | 2 280 | 2 263 |
| replication snap | 34 135 (53.2 %) | 53 385 | 14 / 8.9 | 2 314 | 2 298 |
| shift snap | 0 | 64 115 (all) | 14 / 10.8 | 2 273 | 2 246 |

The empty band was 1 499 and 1 490. Both bands gave identical validation results. No
uncovered pixel changed.

**Findings:**
- **`GetNearestColor` prevents dithering**, on both bands, with the smallest error. It is
  the device's own answer, so it is the colour to use.
- **The driver's 16-bit levels are not bit replication.**
  - Colours snapped by replication are dithered more than plain ones.
  - The device's nearest colours pack to a different word than truncation in 40 % of
    pixels, which points to rounding rather than truncation.
  - A client must not compute the displayable colour itself.
- **Shift-snapped colours are drawn solid, but at the wrong level.** Every pixel's word
  differs from truncation, and the error is the largest. They are not a substitute.
- **Speed is not affected:**
  - a dithered brush costs about 40 µs more per band;
  - one `GetNearestColor` per draw is within noise (2 280 against 2 273). Cached per
    colour it costs nothing.
- **Consequence for 2-bpp composition (D-102).** Software composition packs the full
  colour by truncation. GDI draws the same colour (1-bpp masks, `RECT` fills, text) at
  the device's nearest level, which can be one level away.
  - To keep fully covered mask pixels identical to GDI's solid colour, the client takes
    the solid colour's pixel word from the device. One way is to draw one pixel of the
    `GetNearestColor` colour and read its word, once per colour.
  - It then blends partial pixels from that word.
  - The study's bit-exactness checks (§10) were against maskcore's own model. They are
    unaffected.

## 15. Consolidated findings and closure of the study

Study 3.4a ran from 2026-12-07, in six steps (3.4a to 3.4a.5, D-099 to D-105). Every
hardware run was one short job writing one summary, validated in memory, with no failure:
- the Pentium III at 32 bits;
- the Pentium 233 at 24, 16 and 8 bits.

**Totals in µs per band** (16-row bands of the same mask-dense page):

| | P3, 32 bpp | P233, 24 bpp | P233, 16 bpp | P233, 8 bpp |
|---|---|---|---|---|
| empty band | 16 | 2 275 | 1 490–1 500 | 641–643 |
| RGB555 | 196 | 3 372 | 1 947 | 1 188 |
| PAL8 (index table, identity palette) | – | – | – | 916 |
| 1-bpp, uniform colour | 134 | 3 120 | 2 263–2 280 (`GetNearestColor`) | 1 476–1 485 (palette brush) |
| 2-bpp in a band of the display's format | 144 | 3 031 | 2 280 | not offered |

**Bytes** (the workload's items): RGB555 100 %, PAL8 50 %, 2-bpp 12.7 %, 1-bpp 6.6 %.

**Established:**
1. Masks are worth offering for their bytes at every depth. They are faster to draw than
   images only at 24 and 32 bits.
2. Coverage must be genuine: extracted from the browser, never inferred (§2).
3. 1-bpp is drawable everywhere by GDI in one call, with no object held per mask. 2-bpp
   is worth composing only in a band of the display's own detected format.
4. The band follows the display:
   - a DIB section in the display's format at 32, 24 and 16 bits;
   - the compatible bitmap with the identity palette at 8 bits.

   Composing in another format costs 1.6–3.1 ms per band in conversion.
5. Colours of solid masks come from the device:
   - `GetNearestColor` at 16 bits (and, by the same reasoning, at any direct-colour
     depth);
   - a palette brush at 8 bits.

   Plain brushes are dithered at 16 and 8 bits.
6. PAL8 is the better image format on palette displays. The client's identity palette
   management is a separate correction, the 2.5e checkpoint in ROADMAP.md.
7. Rendering stays on GDI and DIB sections. No software renderer.

**Not established** (deferred by decision):
- a physical 5-5-5 display;
- Windows 95;
- a 486;
- 2-bpp on palette displays;
- other drivers and cards.

**The study is closed.** The specification is `PROTOCOL.md` §9.9 (D-106, D-114; the
earlier `MASK_PROPOSAL.md` and the 1.2 candidate are in Git up to `9391363`). Nothing is
implemented.
