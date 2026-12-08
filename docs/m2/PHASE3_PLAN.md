# Milestone 2 phase 3: fidelity investigation and checkpoint plan

Status: **plan approved (2026-12-07); checkpoints 3.1 (D-096), 3.2 (D-097) and 3.3
(D-098) accepted.** Before 3.4: feasibility study 3.4a (accepted) and its repeat on the
Pentium 233, 3.4a.2 and its band-format follow-up 3.4a.3 (accepted), and the display-depth
study 3.4a.4 (16 bits accepted, D-102; 8 bits accepted in principle, D-103), and
3.4a.5 (palettes, PAL8 and brush colours: 8 bits accepted, D-104; 16 bits done,
D-105). **The study is closed** (MASK_STUDY.md §15); the protocol extension is specified
in `PROTOCOL.md` §9.9 (D-106, D-114), not implemented; its
checkpoints, and 3.4 after them, are ordered in ROADMAP "Protocol 0.x". The client's 8-bit palette management is a
separate checkpoint (ROADMAP 2.5e). See 4.6. Section 4 records architectural candidates for
3.4 (investigation only). No protocol change has been made. Each checkpoint below needs its own authorization. Scroll
position is part of the same 1.2 candidate.

## 1. Method

- **Tool:** `server/tests/compare.py` loads pages in the same sandboxed Chromium,
  behind the same network guard, as the browsing server. For each page it saves:
  - Chromium's screenshot before and after the font mapping;
  - the converted Page drawn on the host (`tests/render.py`: Liberation glyphs, not the
    Windows 98 renderer);
  - DOM counts of features the conversion does not draw;
  - with `--resize`, the time of each step of a relayout.
- **Deterministic fixture:** `server/tests/pages/fidelity.html`, served by
  `tests/pagesrv.py`, with one section per area:
  - background images, gradients;
  - SVG, masks, canvas, pseudo-element icons;
  - stacking;
  - clipping, visibility, a covered link;
  - transforms;
  - Unicode;
  - HTML and MathML mathematics;
  - fixed and sticky elements.
- **Live pages**, one load each on 2026-12-07 at 640x400, Chromium on the host:
  - g1.globo.com
  - news.ycombinator.com
  - en.wikipedia.org/wiki/Schönhage–Strassen_algorithm
  - the vitalik.eth.limo article on sub-n-log-n multiplication
  - the Wikipedia Intel 80486 article

  Live content differs between loads.
- **Added to the live corpus** after the 2.5e manual tests (§5):
  - www.noemamag.com/intellectual-debt-after-generative-ai/
  - github.com/openai/math/blob/main/lean/OAI/Geometry/SmoothPoincare.lean
  - katex.org/docs/supported
- **Added to the live corpus** after the 0.1 manual browsing (2026-12-08), for
  investigation in 3.6; cause not established:
  - en.wikipedia.org/wiki/Fastest_Fourier_Transform_in_the_West (main text, links,
    borders and the FFTW logo shown; most infobox text and some other text missing,
    the missing content apparently keeping its layout space)
- **Hardware:** no new hardware runs. For Hacker News, the client's screenshot from the
  phase 1 hardware run was used.

## 2. Findings

Each finding is classed as a **defect** (the conversion does something wrong), an
**unsupported** feature (left out by design so far), **variability** (live sites,
timing) or a **budget** limit.

### 2.1 Defects

| # | Finding | Evidence | Effect |
|---|---|---|---|
| D1 | Inline `<svg>` is never drawn. The conversion matches replaced elements by upper-case node name (`SVG`), but DOMSnapshot reports SVG elements in lower case (`svg`). `<img src=x.svg>` works. | fixture §2; G1's brand bar, g1 logo and search/account icons; the vitalik diagrams and theme toggle | missing logos, icons and diagrams |
| D2 | The `<text>` elements of an undrawn SVG are converted as page text, unscaled, without the SVG's transform or clip. | vitalik diagrams: large digits overlapping, labels scattered | the "overlapping numbers" and "incomplete diagrams" of the manual test |
| D3 | MathML identifiers become `?`. Chromium applies `math-auto` (and `mathvariant`) styling by changing code points to Mathematical Alphanumeric Symbols (𝑛 U+1D45B), outside windows-1252. | fixture §6; Wikipedia: every `<mi>` | `?(?) = ?(?log?)` instead of `T(n) = O(n log n)` |
| D4 | Large operators and stretched brackets in display math are text at large sizes. Outside windows-1252 they become a `?` at that size. | fixture §6 (∑); Wikipedia | the "oversized question marks" |
| D5 | Zero-width and format characters (U+200B, U+2060, U+2061–U+2064, U+FE0F) and combining marks (U+0301, U+0302) become a visible `?`. Several are drawn over the next character, because their advance is zero or comes from the fallback glyph. | fixture §5; Wikipedia math (U+2060 ×36, U+0302 ×22); G1 (U+FE0F, U+200B) | stray, overlapping `?` |
| D6 | Characters with a close windows-1252 equivalent become `?`: U+2011 non-breaking hyphen, U+2212 minus, U+2032 prime, U+2217 asterisk operator, U+22C5 dot operator and others. | HN (`kernel?checked`); Wikipedia math (− ×43); vitalik (∗ ×18) | avoidable `?` |
| D7 | A RESIZE that arrives while a relayout is in progress is dropped if the worker has already read the viewport size. The document is then sent for the old size, and no new layout follows. | `browse.py` `on_resize` returns while a job exists; `worker.fit_viewport` reads the size once, before capture | a wrong-size layout after two resizes in quick succession |
| D8 | A link covered by an opaque element is still clickable on the client. Chromium would hit the element on top. | fixture §4 (veil) | an unexpected navigation; rare |

### 2.2 Unsupported features (by design until now)

| Feature | Evidence | Note |
|---|---|---|
| CSS background images (`url()`) and gradients | fixture §1; G1: 1 019 elements with `url()` backgrounds, including the hero photograph (drawn black); HN vote arrows | the largest visible loss on G1. White text over a missing background image can become invisible (fixture §1). |
| Masked icons (`mask-image`) | Wikipedia's menu, search and bookmark icons; fixture §2 | already counted as `masked` |
| Icon fonts | G1 (9 runs omitted) | already counted as `icon_runs` |
| Characters outside windows-1252: Greek, arrows, maths symbols, CJK, Cyrillic, Arabic, emoji | fixture §5; Wikipedia 80486 (Cyrillic, Arabic in the language list) | the charset is negotiated; there is no glyph fallback yet |
| `border-radius`, `box-shadow`, `transform` (rotated text drawn unrotated) | fixture §2–4; G1 (140 transforms, 143 shadows) | square corners are legible; a transform changes the geometry |
| `position: fixed` and `sticky` | fixture; Wikipedia's sticky header | drawn once, where they are at capture time. The protocol's LAYER (FIXED, STICKY) is not used by the conversion. A fixed bar scrolls away with the page. |
| Frames (`<iframe>`) | G1: 17 frames, mostly advertising | the large empty area on G1 is an advertising slot, empty in Chromium's own screenshot as well (variability, not a defect) |

### 2.3 Variability and timing

- In one of the three loads of the Wikipedia math article, the conversion lost every
  inline formula. Two later loads, with and without the comparison tool's extra
  screenshot, converted them. This could not be reproduced, so it is classed as
  variability, and checkpoint 3.4 re-tests it on the fixture.
- Headlines, ads and story lists differ between loads (G1, HN). The G1 headline missing
  in an earlier manual test was present in this run.

### 2.4 Hacker News on the Pentium III

On the host, HN converts closely: layout, colours and text positions match Chromium.
The differences:
- the vote arrows are missing (CSS background images, §2.2);
- `?` for U+2011 (D6).

On the Pentium III (phase 1 screenshot), the visible difference is the text itself:
- Windows 98 draws Arial without anti-aliasing;
- each glyph is placed at a rounded copy of Liberation's fractional advances (the fxpos
  text model, PROTOCOL.md §2.4), so letter spacing within words varies by about 1 px
  ("conjecture").

This follows from the text model and the Windows 9x renderer, not from a conversion
error. It belongs to the font-fidelity checkpoint (3.3), which evaluates it.

### 2.5 Resize latency

**Coalescing**
- The client coalesces: one `RESIZE`, 300 ms after the last size change, and only if
  the size differs from the last one sent (`net.c`).
- The server coalesces too: a `RESIZE` during a request does not start another. That is
  defect D7.

**Server, host measurements** (relayout without reload: Chromium resize, 300 ms
settling wait, font mapping, snapshot, screenshot, conversion):

| Page | Settle | Fonts | Snapshot | Screenshot | Convert | Server total | Image bytes (RGB888) |
|---|---|---|---|---|---|---|---|
| HN | 311 ms | 6 | 35 | 84 | 38 | 479 ms | 1.2 KB |
| G1 | 325 ms | 64 | 294 | 421 | 102 | 1 226 ms | 1.6 MB |
| Wikipedia, Schönhage–Strassen | 311 ms | 40 | 291 | 429 | 176 | 1 251 ms | 0.5 MB |
| Wikipedia, Intel 80486 | 313 ms | 29 | 261 | 714 | 307 | 1 631 ms | 0.8 MB |
| vitalik article | 321 ms | 33 | 270 | 743 | 315 | 1 688 ms | 1.6 MB |

**Main contributors, in order**
1. The **full-page screenshot**, up to 16 000 px, PNG-encoded and then decoded. It is
   taken whenever the page has one replaced element, even if most of the page has no
   image.
2. **Image retransmission:** every image is cropped again at the new layout. The
   content-hash id changes whenever the crop changes, so most image bytes are sent
   again (G1: 1.6 MB in RGB888, about 1.1 MB in the client's RGB555).
3. The fixed **300 ms settling wait**.
4. The **snapshot** (0.26–0.29 s on large pages) and the **conversion** (0.1–0.3 s).
5. On the client (phase 1 hardware run, Wikipedia 80486): receiving and decoding the
   document. Request to last byte was 1 687 ms for 360 KB on the Pentium III, against
   a server time of about 1.2 s for the same step.

**Explaining the 3–4 s.** Adding the client's 300 ms debounce, about 1.2–1.7 s on the
server, transfer of 0.4–1.1 MB (about 3 MB/s measured for downloads on this client) and
the client's decoding and first paint gives about 2–3 s for one resize of a large page.
A drag that pauses for more than 300 ms sends two RESIZEs, the second processed after
the first completes. This is an estimate from host timings and earlier hardware
figures. The end-to-end resize time on the Pentium III has not been measured on these
pages.

**Scrolling** stays local and unaffected; nothing in this plan changes it.

## 3. Proposed checkpoints

Order principles:
- correctness defects first;
- a shared bitmap-fallback mechanism before the features that need it;
- native text and primitives wherever they suffice;
- the client's budgets respected throughout.

Each checkpoint has its own fixture section and host tests. Hardware validation is
limited to one short run per checkpoint where the client is affected, plus the final
checkpoint. Except where marked, no checkpoint changes the protocol or the client.

### 3.1 Replaced content and selective bitmap fallback (D1, D2)

- Match replaced elements case-insensitively. An `<svg>` becomes an image cropped from
  the screenshot, and its descendants (text included) are not converted.
- Factor out the **bitmap fallback**:
  - crop an element's box from the screenshot;
  - apply minimum and maximum sizes;
  - account every image against a per-document image budget derived from the client's
    `document_budget` and `image_cache`, in paint order from the top of the page, with
    the excess left out and counted.

  Later checkpoints reuse it.
- Selective fallback for small graphical icons: masked elements and icon-font runs up to
  about 48x48 px, cropped instead of omitted.
- Tests: fixture §2, the vitalik diagram, G1 logos. Measure the image bytes added.

**Done (D-096).** Implemented as proposed. Three changes from the proposal:
- **Text in unmapped fonts:** a one-line run of any width (not only up to 48x48)
  becomes a bitmap. G1's brand bar uses a font the mapping does not reach, probably in a
  shadow root; the mapping itself is left to 3.3.
- **CSS `clip: rect()`** is honoured. MathJax hides its copy for screen readers with it,
  and that copy drew `?` over the formula bitmaps.
- **Selection:** the budget is filled from the top, and a bitmap that does not fit is
  skipped.

Results are in `BENCHMARKS.md`, "Phase 3 checkpoint 3.1".

### 3.2 Resize path (D7 and latency)

- Fix D7: compare the captured size with the latest size, and lay out again if they
  differ.
- Take the screenshot only of the areas needed for images (`clip` per region, or a few
  merged bands), not the whole page.
- Replace the fixed 300 ms wait with a wait for two animation frames, plus a short cap.
- Skip the font mapping on a relayout of a page already mapped.
- Measure before and after on the host, then one hardware run with the Wikipedia
  article for the end-to-end resize time.
- Kept separate from 3.1 because it is server-only and independent of rendering. It can
  run first if the resize delay matters more than icons.

**Done (D-097).**
- D7 is fixed in the worker and in the session.
- The fixed wait became a settle check (two animation frames, then a stability poll,
  at most 300 ms).
- Bitmap pixels come from band captures (CDP) of the requested areas only.
- Font mapping on a relayout is cheaper because the page is already mapped. It was not
  skipped, because new elements may appear.

Results are in `BENCHMARKS.md`, "checkpoint 3.2". What remains of resize latency:
- the snapshot (0.2–0.3 s on large pages);
- the bitmap captures (0.3–0.9 s on bitmap-dense pages);
- images re-cropped at the new width (G1: 11 new images, 1.1 MB);
- on the client, transfer and decoding (not measured here).

### 3.3 Unicode and font fidelity (D5, D6, part of D3)

- Normalize text (NFC).
- Drop zero-width and format characters instead of sending `?`; attach combining marks
  to their base character.
- A compatibility table to windows-1252 for characters with a faithful equivalent:
  hyphens and minus, primes, operators, superscript digits that exist in 1252 (¹ ² ³),
  quotes.
- Map Mathematical Alphanumeric Symbols back to Latin letters and digits with the
  matching italic or bold face (D3 for simple identifiers).
- For runs that still contain unrepresentable characters (Greek, arrows, maths symbols,
  CJK, emoji): the bitmap fallback of 3.1, applied to the run's box, within the image
  budget, else `?` as today.
- Evaluate the letter-spacing variation seen on the Pentium III (§2.4). One option is to
  round glyph positions per word instead of per glyph. Measure against Chromium's
  character boxes as `test_convert.py` does.
- Open question for review: Windows 95 ships the **Symbol** font (Greek and many maths
  symbols). Using it natively would need a per-font charset in `TEXT`, which is a
  protocol change. Proposed only if the bitmap fallback proves too costly.

Outcome (D-098):
- **Implemented as planned, with these refinements:**
  - unsupported characters are bitmaps of their own cells, merged with neighbours,
    rather than of the whole run;
  - their advances and ink boxes are measured in Chromium (canvas `measureText`);
  - glyph bitmaps go first within 1/8 of the image budget.
- **Also fixed:**
  - text-box offsets are UTF-16 units: a pre-existing shift after characters outside
    the BMP;
  - fonts of pseudo-elements and open shadow roots are now mapped. G1's unmapped runs
    were `::before` counters, not shadow DOM.
- **Letter-spacing variation on the Pentium III:** not changed. It comes from the
  client's rounding of glyph positions and needs a client-side decision.
- **Symbol font:** on the measured pages the glyph bitmaps cost 2–15 KB, so the bitmap
  fallback is not too costly. The Symbol font stays deferred.

### 3.4 Mathematical expressions and diagrams (D3, D4)

- Rasterize each `<math>` element (native MathML, as on Wikipedia) and each MathJax or
  KaTeX container **as a whole**, from the screenshot, when it has 2-D layout
  (fractions, roots, scripts beyond one level, under/over, stretched operators) or
  characters left after 3.3. Simple linear expressions stay native text, after 3.3.
- Inline expressions keep their baseline position, because the crop is the element's
  box.
- SVG diagrams are covered by 3.1.
- Budget: expressions are small but numerous (Wikipedia: 167). Count them, prefer
  palette formats where the client offers them, and measure the image bytes.
- Re-test the lost-formula observation (§2.3) on the fixture.
- Tests: fixture §6, the Wikipedia article, the vitalik article.

### 3.5 CSS background images

- Draw `url()` backgrounds and gradients as images, cropped from a screenshot taken with
  text made transparent (one extra screenshot, only when such backgrounds exist), so
  that native text drawn over them is not doubled.
- Small sprites (HN arrows, icons) are cheap. Large photographs (the G1 hero image) use
  most of the budget: priority by visible area near the top, a size cap, and the excess
  left as the element's background colour.
- Measure: G1 bytes, client memory, request-to-last-byte.

### 3.6 Paint order, stacking, clipping, visibility and hit-testing (D8)

- The fixture shows stacking (negative and positive `z-index`), overflow clipping and
  `visibility`/`opacity: 0` already right at the top of the page.
- What remains:
  - D8: a region covered by a later opaque element, in paint order, is cut or dropped;
  - transforms: a transformed element with content goes to bitmap fallback;
  - border-radius and shadow: stay square, unless a cheap approximation proves legible;
  - a check that 3.1–3.5's images respect clipping and paint order.
  - the Wikipedia FFTW article (§1 corpus): missing infobox and other text with its
    layout space kept. To be investigated here; no cause is assumed (paint order,
    visibility, clipping, colour or extraction are all open).
- Placed after 3.1–3.5 because those add the objects whose order matters.

### 3.7 Fixed and sticky elements

- Emit `position: fixed` subtrees as `LAYER` mode FIXED and `sticky` ones as STICKY when
  STICKY_LAYERS is enabled. Both already exist in the protocol (§9.6) and the client.
  Their regions go into the layer.
- Cookie and consent bars (fixed at the bottom) then stay on screen as in Chromium,
  which may cost screen space on 640x400.
- Tests: fixture §7 with scrolling; Wikipedia's sticky header.

### 3.8 Integration and physical validation

- Rerun `compare.py` on the fixture and the five live pages; include all images in the
  record.
- Rerun the host test suite.
- One hardware run on the Pentium III with the five pages: legibility, memory, resize
  time, scrolling unchanged.
- Update `BENCHMARKS.md`, `RUNNING.md` and the decisions.

### Not proposed

- Rasterizing whole pages.
- Rendering on the client from the screenshot.
- Running JavaScript on the client.
- `:hover` effects.
- Scroll position (implemented separately in protocol 0.2, D-115).

## 4. Architectural candidates for checkpoints 3.3 and 3.4 (investigation only)

Recorded on 2026-12-07 after checkpoint 3.1. Its opaque RGB555 bitmaps made the vitalik
article 3.1 MB, against 0.9 MB, and filled the client's 3 MiB image cache: 175 formula
and diagram bitmaps, mostly one colour on white.

Nothing here is implemented. Any new pixel format, transparency semantics, resource type
or protocol message needs its own specification and explicit approval. The Symbol font,
for example, would need a per-font charset in `TEXT`.

### 4.1 Compact monochrome and coverage masks

- **1-bpp masks** with a foreground colour: the client draws the colour through the
  mask, so the page background is not baked into the bitmap.
  - Candidates on Windows 95: a monochrome DIB used with `BitBlt` raster operations
    (for example `SRCAND`/`SRCPAINT` with a colour brush), or `MaskBlt` where present.
  - Each must be checked on Windows 95, with a fallback.
- **2-bpp or 4-bpp coverage masks** for anti-aliased content, composed in software over
  the band being drawn. They are bounded by the band size; their cost on a 486 must be
  measured.
- **Detection:** automatic detection of single-colour content (formulas, icons, logos,
  diagrams) from the crop's pixels: few colours, one dominant foreground, background
  equal to the page's.
- **Client storage:** compact, expanded only for the rows being drawn.
- **Measure:** memory saved against drawing cost on the Pentium III and, by estimate, on
  a 486.

### 4.2 Reusable glyph resources

- MathJax SVG output defines each glyph once (`<defs>`, `<use>`): the same glyph shape
  appears many times across formulas.
- Unsupported glyphs could be rasterized individually and reused through the existing
  image cache (content-hash ids, D-096), rather than a separate glyph cache.
- **Identity** is the rendered glyph (its pixels at its size and colour, or the mask),
  not the Unicode code point: one code point has several shapes (fonts, sizes, math
  variants), and different code points can render alike.

### 4.3 Hybrid ("DVI-like") mathematical representation

Chromium's layout is reused; no TeX or mathematical layout engine is written. Per
expression, the cheapest faithful combination of:
- native `TEXT` for characters and fonts the client has (after 3.3's mappings);
- `RECT` for fraction bars, rules and simple lines;
- reusable compact masks (4.1, 4.2) for unsupported glyphs;
- a bitmap of the whole expression (D-096) for radicals, stretched delimiters and
  complex layouts, or when decomposition costs more than it saves or loses fidelity.

The Windows Symbol font (Greek, many operators) stays a candidate native representation.
The per-font charset it needs is deferred until measurements justify it.

### 4.4 Evaluation criteria

Each alternative is compared on:
- wire size, including the effect of compression;
- client memory actually used, and image-cache and resource metadata overhead;
- graphical object count, and rendering and composition cost on the client;
- extraction and rasterization time on the server;
- visual fidelity against Chromium;
- reuse across expressions and across documents;
- aggregate bitmap coverage of the page.

The per-bitmap limit (half the page) does not stop many bitmaps from covering most of a
page together. Coverage is measured before any further limit is decided.

Opaque bitmaps with captured backgrounds have limits:
- content overlapping them;
- fixed and sticky layers (3.7), whose bitmaps would carry the background they had at
  capture time;
- content that changes after capture.

Masks without a baked background avoid most of these.

Mechanisms are preferred that are generic (masks, shared image resources) and also suit
future DOS, Win16 and Amiga clients, not Win32 alone. Whole pages are never rasterized.

### 4.5 Cost study (checkpoint 3.3)

Measured with `server/tests/maskstudy.py` on stored captures of the fixture, Wikipedia,
vitalik and G1 (numbers in BENCHMARKS, "checkpoint 3.3"). Nothing is implemented.

- **Most formula bitmaps are two-coloured.** On vitalik, 138 of 147 bitmaps are
  two-coloured: 2.8 of 6.0 MB of RGB555. The rest are coloured diagrams and stay
  opaque bitmaps.
- **Bit depth matters most.** Relative to RGB555, wire size and client storage are:
  - 7 % for a 1-bpp mask;
  - 13 % for 2-bpp;
  - 26 % for 4-bpp.

  The error against Chromium (mean of the largest channel, 0–255) on formulas is 7.5,
  4.8 and 2.9 respectively, against RGB555's 0.9.
  - 2-bpp is the best size/fidelity balance for anti-aliased formulas.
  - 1-bpp suits small icons and is the simplest to draw on Windows 95 (monochrome
    bitmap with `BitBlt` raster operations).
- **Compression helps the wire, not the client.** zlib reduces RGB555 formula bitmaps
  20× on the wire, but client storage is unchanged. Masks are needed for the client's
  3 MiB cache.
- **Deduplication of glyph pieces adds little.** Cutting expressions at empty columns
  and holding each distinct 2-bpp piece once saves 27 % on vitalik against whole 2-bpp
  expressions, but needs 3.3× the draw objects. It costs more than whole 1-bpp masks.
  Chromium positions glyphs at subpixel offsets, so the same glyph often has different
  pixels. Reuse would need glyph identity from the source (MathJax `<use>` references,
  4.2) and rasterization at whole-pixel positions, not cropping.
- **Whole-expression masks** need the fewest objects. With the existing content-hash
  reuse they are the simplest step for 3.4.
- **Not yet measured:**
  - client drawing cost of masks, 1-bpp `BitBlt` against 2-bpp software composition,
    on the Pentium III and by estimate on a 486;
  - pixel-identical reuse across documents.

A mask format, its colour and transparency semantics and its resource type need a
specification and approval before any implementation.

Review of 4.5 (2026-12-07, at the acceptance of 3.3):
- **Prioritized:** generic 1-bpp and 2-bpp masks, over a specialized glyph-cache
  architecture.
- **Deferred:** the Symbol font, and decomposing expressions into individual glyphs.
  Their 27 % extra storage saving does not justify 3.3 times the draw objects.
- **Separate future candidate:** conventional bitmap compression (for example a
  zlib-like or run-length image encoding). It helps the wire, not client storage, and
  is independent of masks.

### 4.6 Study 3.4a (mask extraction and Win32 rendering)

Done on 2026-12-07, awaiting review. Results are in `MASK_STUDY.md` and the decision in
D-099:
- masks come from genuine coverage (the element painted alone over a transparent
  background), never inferred from flattened screenshots;
- on the Pentium III, 1-bpp masks (`StretchDIBits`, ROP 0xE20746) and 2-bpp masks
  composed in a DIB-section band draw faster than RGB555 opaque bitmaps;
- masks stay faithful over any background;
- the recommended representation is a generic coverage mask, 2 bits per pixel as
  transmitted (1 bit for binary content), with its colour given when drawn.
  Clients that cannot compose threshold it.

3.4a was accepted on 2026-12-07.

**3.4a.2 (2026-12-07, awaiting review): the benchmark repeated on the Pentium 233,** now
the primary performance reference (D-100; MASK_STUDY.md §6–8).
- The output is identical to the Pentium III's.
- 1-bpp masks stay faster than RGB555.
- 2-bpp loses its advantage as measured: its 32-bit band must be converted to the
  24-bit display.
- Recommended for the extension proposal: 1-bpp required, 2-bpp optional by client
  capability; no 4-bpp or dithered masks.
- A band in the display's own format is the next measurement, if approved, under the
  machine's storage restriction.

3.4a.2 was accepted on 2026-12-07, together with the 1-bpp baseline and the optional
2-bpp capability in principle, as candidates within a negotiated mask feature.

**3.4a.3 (2026-12-07, awaiting review): 2-bpp composition in a band of the display's
format** (D-101; MASK_STUDY.md §9).
- One short job on the Pentium 233.
- Composed straight into a 24-bit band, 2-bpp is the fastest mask content and the
  fastest way to scroll: 3.03 ms per band, against 3.12 ms for 1-bpp and 3.37 ms for
  RGB555.
- The 32-bit band's conversion (about 2.9 ms per band) was the whole loss seen in
  3.4a.2.
- Output is validated in memory: all cells exact.

3.4a.3 and D-101 were accepted on 2026-12-07. Rendering stays on GDI and DIB sections;
no software renderer.

**3.4a.4 (2026-12-07): display depths** (D-102, accepted; D-103, awaiting review;
MASK_STUDY.md §10–12).
- **The program detects the display's format from its raw pixels.** The Pentium 233 at
  16 bits is 5-6-5.
- **Native 5-6-5 2-bpp composition** is exact and costs the same as 1-bpp (2.28 against
  2.27–2.33 ms per band). RGB555 is faster than both there (1.90–1.95 ms).
- **1-bpp with a plain brush is non-uniform at 16 bits**, consistent with dithering.
  The nearest-colour brush is untested at 16 bits.
- **8 bits per pixel** (D-103): RGB555 is the fastest content (1.17 ms per band).
  - 1-bpp is uniform and accurate only in an 8-bit DIB band with the palette as its
    colour table (1.71 ms per band).
  - A plain brush on the compatible bitmap is dithered.
  - A 24-bit band costs about 2.3 ms more per band.
  - PAL8 drawing was not measured.
- **The recommended mask architecture across all measured depths** is in MASK_STUDY.md
  §12. It covers the negotiated feature, 1-bpp mandatory, 2-bpp only for
  direct-colour displays in their detected format, and GDI/DIB bands in the display's
  format.

**3.4a.5 (2026-12-07, 8 bits done, awaiting review): palettes, PAL8 and brush colours**
(D-104; MASK_STUDY.md §13–14).
- **The identity palette of D-035 works on this system.** Index `i` lands on system
  entry `i` exactly. Realization costs about 25 ms, once per activation.
- **PAL8 against RGB555** at 8 bits, with the same content: PAL8 is half the bytes and
  23 % faster per band with an index table (0.92 against 1.19 ms), and exact in colour.
  - An index table is right only while the image's palette is the realized one.
  - A colour table stays exact when it is not, at 0.06 ms more per band.
- **The client today realizes no palette.** At 8 bits its RGB555 and PAL8 images come
  out in the 20 static colours (errors up to 102–111). This is a known gap of the
  identity palette deferred in D-079, not changed here.
- **1-bpp needs a palette brush at 8 bits** (`PALETTEINDEX` or `PALETTERGB`): exact and
  uniform on the compatible bitmap, 1.48 ms per band.
  - Plain brushes are dithered, even of an exact palette colour.
  - The 8-bit DIB band of D-103 is exact too but 0.2 ms slower, and is replaced.
- **16 bits** (D-105): `GetNearestColor` gives uniform 1-bpp colour with the smallest
  error. Plain brushes and colours snapped by bit replication are dithered.

**Study closed (2026-12-07).**
- The consolidated findings are in MASK_STUDY.md §15.
- The exact protocol proposal (negotiation, MASK1/MASK2 resources, storage accounting,
  `DRAW_MASK` semantics, compatibility, vectors) was `MASK_PROPOSAL.md`. After its
  review it was consolidated with scroll position in the protocol 1.2 candidate
  (D-106), then merged into `PROTOCOL.md` §9.9 and §10.9 as specified but not
  implemented (D-114). The removed documents are in Git up to `9391363`.

Checkpoint 3.4 itself (specification, extraction pass, client integration) is not
started. The protocol extension is not implemented.

## 5. Manual acceptance findings after 2.5e (2026-12-07)

Observations from the operator's manual browsing tests, with the display depth of each,
then the host investigation. The investigation used `compare.py` (now with
`--color-scheme`), the browsing server with the scripted client, and replays through
libsplitweb. There were no hardware runs.

| Page | Display | Observation |
|---|---|---|
| g1.globo.com | 256 colours | significant visual improvement (the 2.5e palette) |
| Noema article | 24 bits | page title right, navigation completed, content completely blank |
| GitHub `SmoothPoincare.lean` | 24 bits | white background, only a few isolated characters |
| KaTeX supported functions | 24 bits | ordinary text readable; incomplete expressions, missing characters, detached accents, apparently empty table cells |

**Not related to 2.5e.** At 24 bits the palette code of 2.5e is inactive; the client
offers RGB888 there.

### 5.1 Colour scheme

- Chromium's context was already light by default (`prefers-color-scheme: light`). It is
  now stated explicitly for the Splitweb context only (D-111).
- **Under `dark`:**
  - Noema and KaTeX do not change.
  - GitHub switches to its dark theme. It converts correctly, with its own dark
    backgrounds and light text (1000x600, light and dark compared).
- **Dark mode is not the cause** of any of the three failures.
- The fixture `server/tests/pages/dark.html`, a page with its own dark background, keeps
  its colours (host test `test_color_scheme`).

### 5.2 GitHub: `content-visibility: auto` (server extraction; cause established)

- GitHub's code view sets `content-visibility: auto` on four elements.
- Chromium skips painting such content while it is off-screen. At 640x400 the code
  starts at y=408, below the viewport. Chromium's own full-page capture, and therefore
  the server's capture, has a blank code area: 0 dark pixels in the code band.
- **Paint order.** DOMSnapshot gives skipped content paint order 0. Its text (265 TEXT
  objects) and its glyph bitmaps are therefore ordered first, then covered by the white
  `BODY` and code-section rectangles.
  - The stream is correct as a protocol message: RGB888, 50 934 bytes, 0 problems; the
    libsplitweb replay is clean.
  - It faithfully describes a blank page.
- **At 1000x600** the code starts inside the viewport and converts completely.
- **The isolated characters** the client showed were not identified. The 640x400
  stream has some text ordered after the section (for example a narrow "File metadata
  and controls" heading), which is consistent with the observation.
- **Window size and colour format.** The result depends on the window size, not on the
  colour format.
- **Host test with a stylesheet override** (`content-visibility: visible`):
  - code band 0 → 47 612 dark pixels;
  - page height 2 882 → 2 102 px (the placeholder sizes go away).
- **Correction P1, made (D-112, §5.6).** Before the capture, `content-visibility:
  visible` is set inline on each element whose computed value is `auto`, then the page
  settles again. `hidden`, which is deliberate hiding, is unchanged.
- **Separate observation, not investigated:** at 1000x600, lines 39–57 of the same file
  show misplaced or substituted glyphs, for example `∀` drawn as `'` and runs of `ℝ`
  shifted. This is the glyph path of 3.3.

### 5.3 Noema (not reproduced on the host)

- **Host conversion.** Light and dark, at 640x400 and 1000x600: it matches Chromium. The
  article text is black and grey on white.
- **Full sessions** through the browsing server with the scripted client:

  | Format | Bytes | Frames | Problems |
  |---|---|---|---|
  | RGB888 | 3 242 008 | 998 | 0 |
  | PAL8 | 1 449 630 | 946 | 0 |

- **Replay** through libsplitweb with the client's default 8 MiB profile: no document,
  cache or memory overflow.
- **Images at RGB888:** about 3.03 MB of the 3 MiB image cache:
  - the 602x754 hero image;
  - three 640x426 photographs.
- **Ruled out on the page side:**
  - no `content-visibility`;
  - no opacity fade on the article (only a collapsed header part at opacity 0);
  - no unparsed colour;
  - no layer over the article.
- **Remaining suspects, not established:**
  - the Win32 client with large RGB888 images near the cache limit;
  - the window size during the test;
  - a different variant of the page.
- **Status: unresolved reproduction case.** The operator will try to reproduce it
  manually. No large-file replay and no hardware run are planned for now.
  - A later diagnostic, if needed: the RGB888 stream as a client fixture, opened at
    24 bits with the log only. It is about 3.2 MB, so on the Pentium 233 it needs
    explicit approval because of the storage restriction.
- **After D-112:** the conversion of Noema is unchanged (same objects and bitmaps).
  Nothing was revealed, and no colour or transparent-text rule applies to it.

### 5.4 KaTeX (input for checkpoint 3.4; nothing implemented)

The page is 640x26 870, with 20 490 elements and 969 KaTeX expressions, each with
hidden MathML.
- **Image budget, the main cause.** Glyph bitmaps are limited to `GLYPH_SHARE`, one
  eighth of the client's image budget (about 393 KB of 3 MiB), allotted from the top of
  the page. RGB888 costs 1.5 times RGB555 per pixel.

  | | RGB555 | RGB888 |
  |---|---|---|
  | Bitmaps | 863 (glyph 762, svg 94, img 4, font 3) | 724 |
  | Refused over budget | 175 | 314 |

  - At RGB555 only about 0.47 MB of the 3 MiB cache is used: the limit is the glyph
    share, not the cache.
  - Refusals concentrate at 16 000–22 000 px.
- **Font mapping.** KaTeX's own fonts are not mapped to client faces. Characters
  outside windows-1252, or in a math face, go to glyph bitmaps (3.3). A refused
  bitmap leaves `?` or nothing.
- **HTML/CSS composition.** KaTeX builds each expression from absolutely aligned
  pieces (vertical lists, negative margins, struts). The conversion keeps each piece's
  box, so a piece that is present is in place.
  - The top 3 000 px of the host conversion matched Chromium closely: accents, arrows,
    delimiters.
  - Where only some pieces of an expression get a bitmap, the expression is drawn
    partially. This is the likely source of the detached accents, missing characters and
    apparently empty table cells (a cell whose only content was refused).
- **Hidden MathML.** The assistive MathML is clipped out and correctly skipped (4 790
  text nodes). It is not a source of the defects.
- **Clipping:** no defect found. SVG pieces (stretchy delimiters, radicals) are drawn
  as `svg` bitmaps (94).

**Input for 3.4:**
- Rasterize each KaTeX expression as a whole when it has 2-D layout (§3.4), so that it
  is complete or absent, never partial.
- The 1.2 masks reduce its bytes (1-bpp is 1/24 of RGB888 per pixel).
- Revisit the top-down glyph share for pages whose expressions exceed it.
- Measure at RGB888, not only RGB555.

### 5.5 Modern colour syntax and transparent text (server, minor)

- **Modern colour syntax.** `parse_color` reads `rgb()` and `color(srgb …)` only.
  Chromium serializes computed colours given in `oklch`, `oklab`, `lab`, `lch` or other
  `color()` spaces in those spaces. Such text becomes black, and such fills and borders
  are dropped. The fixture `dark.html` shows it (an `oklch()` card).
  - None of Noema, GitHub, KaTeX or G1 uses them: a scan of computed `color`,
    `background-color` and `border-top-color` found none.
  - **Correction P2, made (D-112, §5.6):** Chromium resolves these colours, not
    formulas in the server.
- **Transparent text.** Text whose colour has alpha 0 is blended over white and becomes
  white text. In the corpus only GitHub's hidden code `textarea` has such text.
  - **Correction P3, made (D-112, §5.6):** transparent glyphs are skipped unless an
    effect shows them.

### 5.6 Corrections made (D-112), host validation

**P1, content revealed** (`browsing/convert.py`, `capture()`).
- Elements whose computed `content-visibility` is `auto` are found in the document and
  in open shadow roots. Each gets `content-visibility: visible !important` inline, and
  the page settles again (`worker.settle`). `hidden` stays as it is.
- `capture` returns the count (`revealed`), and the server's log line shows it. The
  inline style persists, so a relayout of the same page reveals nothing new.
- **Fixture `cvis.html`** (test `test_content_visibility`):
  - sections start below a 640x480 viewport;
  - two `auto` blocks, one nested, plus a third further down; one `hidden` block.

  The test checks that:
  - all three lines and the link are converted, and the `hidden` content is not;
  - each line is ordered after the white section box under it;
  - text position and link region are within 1 px of Chromium's geometry;
  - the page height equals the document's.
- **GitHub `SmoothPoincare.lean`** (compare, light scheme):

  | Viewport | Page height | Revealed | Reveal time | Objects | Bitmaps |
  |---|---|---|---|---|---|
  | 640x400 | 2 102 (was 2 882, code blank) | 4 | 88 ms | 394 | 71 |
  | 800x600 | 2 069 | 4 | 90 ms | 406 | 78 |
  | 1000x600 | 2 009 | 4 | 86 ms | 406 | 78 |
  | 1280x800 | 2 025 | 4 | 154 ms | 490 | 122 |

  - The code is complete at every size.
  - Through the browsing server with the scripted client (RGB888, 640x400, then a
    resize to 1000x600): 107 270 bytes, 0 problems; 18 links in 34 and 39 regions.
- **Pages with nothing to reveal:** the reveal costs 6–19 ms (Noema, KaTeX, G1).

**P2, colours resolved by Chromium.**
- `capture()` collects the computed colour values that `parse_color` cannot read:
  - `color`, `background-color`, the four border colours;
  - `-webkit-text-fill-color`, `-webkit-text-stroke-color`;
  - the colour at the start of `text-shadow`.
- Chromium resolves them in one call: each is drawn on a one-pixel sRGB canvas and read
  back. Out-of-gamut colours come back as the canvas maps them.
- The table travels with the capture (`colors`), so a capture converted later needs no
  page.
- `color(srgb-linear …)` was read as `color(srgb …)`. It now goes through Chromium.
- **Fixture `colors.html`** (test `test_color_syntax`): oklch, oklab, lab and lch red
  within 3 levels; `srgb-linear`, `display-p3`, `color-mix()`; a transparent oklch; a
  fill and a border. 0 unknown colours. The `oklch()` card of `dark.html` is now light.

**P3, transparent text.**
- Glyphs are filled with `-webkit-text-fill-color`; its computed value is the `color`
  when it is not set.
- When the fill is fully transparent:

  | Effect | Drawn as |
  |---|---|
  | visible stroke | solid glyphs in the stroke colour |
  | background clipped to the text (`background-clip: text`, with an image or a colour) | a bitmap of Chromium's pixels |
  | visible shadow | a bitmap of Chromium's pixels |
  | none | nothing |

  - With no bitmap, the `color` is used if it is visible; otherwise nothing is drawn.
  - The link region stays.
  - A box whose background is clipped to its text no longer gets a solid rectangle.
  - Partly transparent text keeps the earlier rule (blended over white).
- **Fixture `textfx.html`** (test `test_transparent_text`): transparent, transparent
  link, stroke, fill transparent with stroke, fill colour, gradient clipped to the text,
  colour clipped to the text, shadow, half-transparent text.
- The server's log line now counts unknown colours, transparent runs, effect bitmaps
  and stroked runs.

**Host tests:** 28 server tests pass.

**Unchanged pages.** Noema and KaTeX convert exactly as before at 1000x600 (895 and
9 004 objects; 28 and 858 bitmaps, 173 over budget).

**Remaining GitHub differences, recorded, not corrected:**
- **Special characters** (lines 31–51) are misplaced or replaced: `∀` drawn as `'`,
  `ℝ` and `𝓡` runs shifted or wrong. They vary with the width, and are worse at
  1280x800 than at 640x400.
- **Leading indentation** in `white-space: pre` code was collapsed to at most one space
  (lines 12, 34, 39–40). Corrected later (D-113): see below.

**White space (D-113).**
- Text boxes whose `white-space-collapse` preserves spaces (`pre`, `pre-wrap`,
  `break-spaces`) keep their spaces and tabs, at the edges too. Other boxes collapse as
  before.
- Chromium lays out each preserved tab as a text box of its own, sized by `tab-size`
  (checked with 4, 8 and `24px`). A box of white space alone draws nothing, and the
  text after it keeps Chromium's position. A tab inside a mixed box takes its share of
  the box width.
- **Fixture `ws.html`** (test `test_white_space`): 14 markers in `pre` with spaces, tabs
  and spans, a second line, a proportional font, `pre-wrap`, `break-spaces`, `normal`
  and `pre-line`. Each starts within 1 px of Chromium's position; the previous converter
  was 28.8 px off on the first.
- **GitHub at 640x400, 1000x600 and 1280x800:** the indentation matches Chromium.

### 5.7 Input for checkpoint 3.4

Recorded, not started:
- **KaTeX image budget.** The glyph share (one eighth of the client's image budget,
  allotted from the top) is exhausted on katex.org/docs/supported. At 1000x600, 173
  bitmaps are refused (RGB555 in compare). At 640 px: 175 in RGB555 and 314 in RGB888.
- **Expression-level allocation.** Resources should be granted per expression, all or
  nothing, so that an expression is drawn complete or not at all, never partly.
  Partial grants are the likely source of the detached accents and the empty-looking
  table cells.
- **Special-character positioning.** The glyph defects above (GitHub at several
  widths; `∀`, `ℝ`, `𝓡`) remain from 3.3 and must be resolved or re-measured.
- **Open question: the top of the KaTeX page.** It must be verified whether budget
  exhaustion fully explains the defects seen near the top of the page.
  - Refusals concentrate at 16 000–22 000 px.
  - The host conversion of the top 3 000 px matched Chromium closely.
  - Defects observed near the top would therefore need another cause, for example
    glyph placement, fonts on the client, or 24-bit drawing. Compare the client's
    view at the top with the host conversion before attributing them to the budget.
