# Milestone 2: text positioning accuracy and headless fingerprint

Run on 2026-12-05 with Chromium 159.0.8154.6 (Chrome Headless Shell, Playwright 1.65.3),
Python 3.14, Liberation fonts 2.1.5 (Ubuntu `fonts-liberation`), 800x600 viewport, on the five reference sites. The
scripts are in `spikes/m2/`; the raw output (`spikes/out/m2/`) is not versioned. The
decisions drawn from these results are D-046 to D-049, D-053 and D-054 in
`docs/DECISIONS.md`.

This milestone answers one question: **server-side positioning accuracy**. Can the server
derive each character's position, without measuring every character with the JS walker?
Whether a client's fonts can reproduce those positions (**client font compatibility**,
PROTOCOL.md §8.3) is a separate question, measured with real Win32 fonts in milestone 2.5.

## 1. Method

**Page preparation**, as the server will do it (D-008):
1. load the page with the configured User-Agent (D-007), and wait for network idle plus
   1.5 s;
2. set every element's `font-family` to Liberation Sans, Serif or Mono, chosen from the
   first family in its computed `font-family`. Names matching mono, courier, consolas and
   similar get Mono, serif names get Serif, everything else gets Sans, and icon fonts are
   left alone;
3. add a stylesheet that disables kerning and ligatures on every element and
   pseudo-element (`font-kerning: none`, `font-variant-ligatures: none`,
   `font-feature-settings: "kern" 0, "liga" 0`).

**Ground truth.** A walker (`textval_capture.py`) measures every rendered character with
`Range.getClientRects()` at full precision, grouped into runs (one text node on one line).
For each element that holds text, `CSS.getPlatformFontsForNode` reports the platform
fonts Chromium actually used.

**Server source.** `DOMSnapshot.captureSnapshot` text boxes give an origin, a layout text
and the computed font properties. This is the data the server will have, with no walker.

**Derived positions** (`textval_analyze.py`):
- the face is the Liberation file Chromium selects for the computed family, weight and
  style;
- advances are the face's `hmtx` widths (unhinted, read with a minimal standard-library
  TTF parser), scaled by a font size model;
- `letter-spacing` and `word-spacing` are added, and `text-transform` upper/lowercase is
  applied.

| Font size model | Size used |
|---|---|
| `css` | the computed `font-size`, as reported |
| `fx` | truncated to 1/64 px |
| `key` | truncated to 1/100 px in single precision, then to 1/64 px |

| Position model | How positions are formed |
|---|---|
| `float` | advances accumulated in floating point |
| `fxadv` | each advance quantized to 26.6, then accumulated |
| `fxpos` | positions accumulated in floating point, then each quantized to 26.6; the advances sent are the differences (PROTOCOL.md §2.4) |

Each run starts from its measured first character (to isolate the advance model), or from
its DOMSnapshot text box origin (the full server pipeline).

**Drift** of a run is the largest |derived − measured| position over its characters. The
drift of a line is the largest over the runs of one line box. **Device mismatch** counts
characters whose rounded device pixel (PROTOCOL.md §2.3) differs between derived and
measured positions.

**Error sources** are separated before any statistics. Each run is put in the first
class it matches:

| Class | Criterion |
|---|---|
| extraction | an ancestor with a scaling, rotating or skewing transform, or zoom; vertical writing; measured positions going backwards |
| font | the element's family is not a mapped Liberation face |
| shaping | combining marks, variation selectors, right-to-left or complex scripts |
| transform | `text-transform: capitalize`, small caps |
| fallback | a character missing from the selected face, or another platform font reported for the element |
| spacing | `text-align: justify` |
| clean | none of the above. The remaining drift is the model's own error, rounding included |

## 2. Results

### 2.1 Classification

| Site | Runs | Characters | Clean runs | Not clean |
|---|---|---|---|---|
| wikipedia | 2126 | 33 975 | 2123 | 3 transform (small caps) |
| hn | 362 | 3 771 | 362 | – |
| github | 411 | 9 851 | 411 | – |
| g1 | 1109 | 14 868 | 1098 | 9 font (shadow DOM, §3.3), 2 shaping (emoji with variation selectors, drawn with Noto Color Emoji) |
| discourse | 178 | 2 494 | 178 | – |

No clean run uses a fallback font. The only fallback seen is emoji, which the server sends
as images anyway (PROTOCOL.md §3.2). No justified text, letter-spacing or transformed
ancestor that scales occurs in these pages.

### 2.2 Drift per line, clean lines (px)

Maximum / 95th percentile. Run origin = measured first character.

| Site | Lines | `css` + `fxpos` | `fx` + `fxpos` | `key` + `fxadv` | `key` + `float` | **`key` + `fxpos`** |
|---|---|---|---|---|---|---|
| wikipedia | 1034 | 0.469 / 0.172 | 0.203 / 0.016 | 0.328 / 0.203 | 0.037 / 0.015 | **0.031 / 0.016** |
| hn | 125 | 0.219 / 0.172 | 0.016 / 0.016 | 0.250 / 0.172 | 0.016 / 0.016 | **0.016 / 0.016** |
| github | 386 | 0.016 / 0.016 | 0.016 / 0.016 | 0.203 / 0.125 | 0.015 / 0.015 | **0.016 / 0.016** |
| g1 | 1087 | 0.016 / 0.016 | 0.016 / 0.016 | 0.203 / 0.047 | 0.016 / 0.015 | **0.016 / 0.016** |
| discourse | 176 | 0.438 / 0.094 | 0.406 / 0.063 | 0.203 / 0.125 | 0.016 / 0.015 | **0.016 / 0.016** |

With the `key` size model and quantized positions, **every clean line on every site is
within 1/32 px** of Chromium, and all but Wikipedia within 1/64 px: the 26.6 resolution
itself. No line exceeds 1 px under any model, so the hybrid DOMSnapshot/walker approach
is not needed for clean text (§4).

Device mismatch (`key` + `fxpos`): 277 of 33 972 characters on Wikipedia (0.8 %), 43/3 771
on HN, 31/9 851 on GitHub, 52/14 795 on g1, 15/2 494 on Discourse. These are positions
within 1/64 px of a half-pixel boundary, where a 1/64 difference flips the rounding. The
visible effect is a 1 px shift of under 1 % of glyphs.

### 2.3 Full server pipeline (DOMSnapshot origins, no walker)

| Site | Text boxes | Matched to walker runs | Origin error | Drift max / p95 (`key` + `fxpos`) |
|---|---|---|---|---|
| wikipedia | 2559 | 1932 | 0 | 0.031 / 0.016 (1466 runs) |
| hn | 362 | 289 | 0 | 0.016 / 0.016 (229) |
| github | 501 | 405 | 0 | 0.016 / 0.016 (381) |
| g1 | 1133 | 1109 | 0 (one box 1/32) | 0.016 / 0.016 (1093) |
| discourse | 178 | 177 | 0 | 0.016 / 0.016 (173) |

The DOMSnapshot text box origins equal the walker's first-character positions exactly,
so the server's own source loses nothing. Unmatched boxes are text the walker does not
see: hidden navigation menus and dropdowns (Wikipedia's main menu, GitHub's product
menu), which have layout boxes but `visibility: hidden` (§3.2). Runs excluded from the
drift column are those under 2 characters or not clean.

### 2.4 Worst clean lines (`key` + `fxpos`)

| Site | Drift | Text | Font |
|---|---|---|---|
| wikipedia | 0.031 | "(PDF)" | Liberation Sans 13.68 px |
| hn | 0.016 | "Joint statement from Anthropic and OpenAI on recent advances…" | Liberation Sans 13.333 px |
| github | 0.016 | "Merge tag 'mm-hotfixes-stable-…' of git://git…" | Liberation Sans 14 px |
| g1 | 0.016 | "Nós usamos cookies e outras tecnologias…" | Liberation Sans 12 px |
| discourse | 0.016 | "Live: Discord-style voice and video rooms…" | Liberation Sans 16 px |

Under the naive models the worst cases were long body lines at fractional sizes. For
example, a 14.4 px Wikipedia line drifts 0.47 px with the reported size and 0.89 px with
quantized advances.

### 2.5 Cost

| Site | Walker (per-character) | DOMSnapshot (text boxes + 9 properties) |
|---|---|---|
| wikipedia | 240 ms | 151 ms |
| hn | 37 ms | 37 ms |
| github | 97 ms | 50 ms |
| g1 | 303 ms | 185 ms |
| discourse | 42 ms | 105 ms |

## 3. Findings

### 3.1 Error sources, separated

- **Font size quantization, the dominant error.** Chromium does not use the size
  `getComputedStyle` reports. The size that matched every run is: truncate to 1/100 px in
  single precision (so 18.72 becomes 18.71), then truncate to 1/64 px. Without it,
  fractional sizes drift up to 0.47 px per line. Truncating to 1/64 alone leaves
  0.41 px on three sizes (13.9296, 14.144 and 18.72 px). This model is **empirical**: it
  fits all 28 distinct sizes observed. The Chromium source has not been read to confirm
  it, and it may change between versions, so the server must keep re-validating it (D-046).
- **Rounding (26.6).** Quantizing positions (`fxpos`) adds at most 1/64 px. Quantizing
  each advance and accumulating (`fxadv`) adds up to 0.33 px per line with the correct
  size, and 0.89 px with the reported size. Servers must send advances as differences of
  quantized positions. PROTOCOL.md §2.4 now says so.
- **Fallback.** No fallback in Latin text. Emoji fall back to Noto Color Emoji. They are
  not representable in any 1.0 charset and become images.
- **Shaping.** Only emoji sequences with variation selectors. No ligature or kerning
  effects remain once they are disabled.
- **Extraction.**
  - Translations (carousels, sliders) do not affect advances. Only scaling transforms
    would, and none occurred.
  - DOMSnapshot includes text of invisible elements, which the server must filter by
    computed `visibility` (and by the clipping rules of milestone 0).
  - Stacked carousel slides share positions, so geometry alone cannot identify a run;
    the analysis matches by text as well.

### 3.2 Hidden text in DOMSnapshot

DOMSnapshot boxes with no walker counterpart: Wikipedia 627 of 2559, GitHub 96 of 501,
HN 73, g1 24, Discourse 1. Those inspected are menu and dropdown entries with
`visibility: hidden`, which have layout boxes and are reported like visible text. The server's extractor
must request `visibility` among its computed styles and drop those boxes.

### 3.3 Font mapping must reach shadow DOM and late content

On g1, nine navigation links inside a shadow root (`<nova-barra-globocom>`) kept their web
font (Globotipo), because the mapping used `document.querySelectorAll`, which does not
enter shadow roots. Content inserted after the mapping would be missed the same way. The
server's mapping must cover shadow roots and later insertions: for example, a stylesheet
in each shadow root plus a mutation observer, or a mechanism below the DOM such as
blocking web fonts and setting the generic families. That is designed in milestone 2.

## 4. Hybrid approach

The plan required evaluating a hybrid DOMSnapshot/walker approach if drift exceeded
1 px. It does not: the maximum is 1/32 px for clean text with the `key` size model. The
server therefore derives positions from DOMSnapshot text boxes and the font file alone.

The walker keeps two roles:
1. **Validation:** this experiment becomes a regression check, run against each new
   Chromium version, because the size model is empirical.
2. **Fallback for the classes excluded here:** scaling transforms, justified text,
   `capitalize` and small caps. For these the server can measure the affected runs only,
   or send them as images; the choice is made with the extractor in milestone 2.

## 5. Headless fingerprint

`spikes/m2/fingerprint.py`, Wikipedia, in two execution modes with two configurations
each. The request headers are those Chromium actually sent with the navigation. No
third-party echo service was used.

- **Headless:** Chrome Headless Shell 159.0.8154.6, Playwright's default.
- **Headed:** the full Chromium 159.0.8154.6 that Playwright also downloads
  (`chromium-1255`), launched with `headless=False` under Xvfb
  (`xvfb-run -a .venv/bin/python spikes/m2/fingerprint.py --headed`; Xvfb 21.1.22).

### 5.1 Headless shell

| What the site sees | Default | Configured UA (D-007) |
|---|---|---|
| Configured User-Agent | (none) | `Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/159.0.8154.6 Safari/537.36` |
| `User-Agent` header | `… HeadlessChrome/159.0.8154.6 …` | `… Chrome/159.0.8154.6 …` |
| `Sec-CH-UA` header | `"HeadlessChrome";v="159", "Not/A)Brand";v="8", "Chromium";v="159"` | **same, still `HeadlessChrome`** |
| `Sec-CH-UA-Platform`, `-Mobile` | `"Linux"`, `?0` | same |
| `navigator.userAgent` | `… HeadlessChrome/159.0.8154.6 …` | `… Chrome/159.0.8154.6 …` |
| `navigator.userAgentData.brands` | HeadlessChrome 159, Not/A)Brand 8, Chromium 159 | **same** |
| `userAgentData` high entropy | `fullVersionList` HeadlessChrome 159.0.8154.6; platform Linux; architecture x86, bitness 64; `platformVersion` empty | **same** |
| `navigator.webdriver` | `true` | `true` |

### 5.2 Headed Chromium under Xvfb

The default and configured runs are identical: the UA has no `HeadlessChrome/` token, so
the D-007 substitution changes nothing.

| What the site sees | Default = configured |
|---|---|
| `User-Agent` header and `navigator.userAgent` | `Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/159.0.0.0 Safari/537.36` |
| `Sec-CH-UA` header | `"Chromium";v="159", "Not/A)Brand";v="8"` |
| `Sec-CH-UA-Platform`, `-Mobile` | `"Linux"`, `?0` |
| `navigator.userAgentData.brands` | Chromium 159, Not/A)Brand 8 |
| `userAgentData` high entropy | `fullVersionList` Chromium 159.0.8154.6, Not/A)Brand 8.0.0.0; `uaFullVersion` 159.0.8154.6; platform Linux; architecture x86, bitness 64; `platformVersion` empty |
| `navigator.webdriver` | `true` |

### 5.3 Findings

1. **Headless shell, configured UA:** the `User-Agent` header and `navigator.userAgent`
   say `Chrome`, while `Sec-CH-UA` and `navigator.userAgentData` still say
   `HeadlessChrome`. The UA override changes the UA string but not the client hints, a
   contradiction that a regular browser never produces.
2. **Headed under Xvfb: `HeadlessChrome` is no longer exposed** in the UA string, the
   client hints or `userAgentData`. The brands are those of Chromium (not Google Chrome),
   which is what this binary is.
3. **Reduced UA string.** Headed Chromium sends the reduced form `Chrome/159.0.0.0`, as
   current Chrome releases do, with the full version only in the high-entropy client
   hints. The headless shell sends the full version `159.0.8154.6` in the UA string, and
   so does the D-007 configured UA derived from it. A full version in the UA string is
   itself a difference from a regular browser.
4. **`navigator.webdriver` is `true` in all four runs.** It comes from the automation
   (CDP) connection, not from the headless mode, so it identifies an automated browser to
   any script that checks it.
5. The platform (Linux, x86, 64-bit) is consistent everywhere.

No masking is implemented (D-049). The execution mode is a server configuration choice
(D-054). These results alone do not select a default.

## 6. Maintenance

- The walker and the scripts in `spikes/m2/` are kept as a validation tool (D-047).
- The font size quantization rule of §3.1 is an observation about Chromium 159, not a
  Chromium contract. **Whenever the Chromium version changes** (a Playwright upgrade),
  re-run `textval_capture.py` and `textval_analyze.py` and compare with §2 before relying
  on the server's positions (D-053).
- Positioning accuracy is only one measure. Future extraction work also measures **native
  text coverage** (the share of rendered characters sent as `TEXT`) and **bitmap fallback
  rates** (the share of text runs and page area sent as images, by cause) on the reference
  sites (D-053).

