# Study 3.4a: mask extraction and Win32 mask rendering

Status: **feasibility study, 2026-12-07, awaiting review.**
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

## 5. Recommendation

A generic **coverage mask** resource, independent of glyphs and of Win32:
- **Content:** a width and height, 1 or 2 bits of coverage per pixel (4 bits not
  needed), and rows in a simple fixed layout.
- **Colour:** given by the drawing operation, not by the resource. The same mask can be
  drawn in another colour, and identical shapes are shared through the existing
  content-hash ids.
- **Source:** only genuine coverage (§2). A server checks that the element is single-
  coloured, and otherwise keeps the opaque bitmap.
- **2-bpp as the transmitted depth,** with 1-bpp allowed for content that is already
  binary. A client that cannot compose can threshold 2-bpp to 1 bit at load. This is
  cheap and close to the 1-bpp fidelity measured here (`m1` is that threshold). So one
  format serves both kinds of client, and the server needs no per-client choice.
- **Win32 client:** 1-bpp through `StretchDIBits` with ROP 0xE20746, with no GDI
  object per mask. 2-bpp by composition into a DIB-section band, which needs the band
  to become a DIB section. This and any client integration belong to 3.4, after a
  specification.
- **Other clients:**
  - DOS (VGA or VESA framebuffer, or planar 16-colour modes): a 1-bpp mask is a direct
    masked write; 2-bpp needs software blending, or a threshold at 8 bits per pixel;
  - Win16: the monochrome bitmap and ternary ROP path exists in the Windows 3.x GDI,
    but `CreateDIBSection` does not, so 1-bpp (threshold) is the path there;
  - Amiga: the blitter's mask channel and minterms draw a 1-bpp mask natively, and
    2-bpp can be drawn as two thresholded passes or in software.
- **Not recommended:**
  - masks inferred from screenshots;
  - holding a GDI bitmap per mask;
  - dithering coverage to 1 bit;
  - a dedicated glyph cache or individual glyph decomposition (PHASE3_PLAN §4.5
    review).
- **Separate:** conventional compression of bitmaps (and of masks) stays a separate
  future candidate.

**Still to specify (3.4, with approval):**
- the resource and drawing messages, with their cost accounting in the image cache;
- what a client does with a mask it cannot draw;
- the server-side extraction pass and its time budget;
- the client's DIB-section band.
