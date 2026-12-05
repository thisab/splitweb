# Decision log

Format: each entry has a date, the decision, the alternatives considered and the rationale.

---

## D-001 · 2026-12-05 · Spike environment

**Decision.** Python virtualenv at `.venv/` (git-ignored) with `playwright`, `pillow`, `numpy`
installed via pip. Chromium is Playwright's bundled build (Chrome Headless Shell
159.0.8154.6), downloaded to `~/.cache/ms-playwright`. No system packages were installed:
the Liberation fonts were already present in `/usr/share/fonts/truetype/liberation`.
The host Python is 3.14 (the server requires 3.11+).

**Alternatives.** System Chrome via `channel="chrome"`; Playwright's "new headless" mode
(`channel="chromium"`).

**Rationale.** The bundled build is reproducible and pinned by the Playwright version. A probe
showed identical LayerTree output in headless-shell and new-headless modes, so the lighter
headless shell is used.

## D-002 · 2026-12-05 · How CDP methods are verified

**Decision.** CDP methods are checked against `json/browser_protocol.json` in the official
`ChromeDevTools/devtools-protocol` GitHub repository, which is the source the documentation
site is generated from.

**Alternatives.** The documentation site itself; `/json/protocol` from the running browser.

**Rationale.** https://chromedevtools.github.io/devtools-protocol/ is now a single-page app.
A plain fetch returns only a redirect notice, with no method definitions.

Verified for milestone 0 (all exist, with these parameters):

| Method | Status | Parameters used |
|---|---|---|
| `DOMSnapshot.captureSnapshot` | domain experimental | `computedStyles`, `includePaintOrder`, `includeDOMRects` |
| `LayerTree.enable` / `makeSnapshot(layerId)` / `snapshotCommandLog(snapshotId)` / `releaseSnapshot` | domain experimental | as listed |
| event `LayerTree.layerTreeDidChange` | domain experimental | `layers` |
| `Page.captureScreenshot` | stable; `captureBeyondViewport` experimental | `format`, `clip`, `captureBeyondViewport` |
| `Page.getLayoutMetrics` | stable | (returns `cssContentSize`) |

`LayerTree.snapshotCommandLog` returns `commandLog: object[]` with no schema in the protocol.
Its shape (Skia calls as `{method, params}`) was observed empirically.

## D-003 · 2026-12-05 · LayerTree: enable after load, then force a compositor update

**Decision.** Call `LayerTree.enable` after the page has loaded, then scroll by 1px and back
to trigger `layerTreeDidChange`.

**Alternatives.** Enable before `goto` (the first attempt); disable and re-enable.

**Rationale.** Enabling before a cross-document navigation produced 0 events on every real
site. `enable` does not emit the current tree, and re-enabling alone also produced 0 events.
The scroll nudge produced the tree every time.

## D-004 · 2026-12-05 · JS walker returns a JSON string

**Decision.** The injected walker returns `JSON.stringify(result)`, which the server parses.

**Rationale.** Playwright's structured serialization of a large object took 1262 ms on
Wikipedia, against 248 ms with a string. The walk itself took about 200 ms in both cases.
Without this change, the walker's cost would have been overstated by about 5x.

## D-005 · 2026-12-05 · Vogons is blocked for the headless browser (resolved by D-007)

**Decision.** Record vogons.org as "did not load" in the milestone 0 spike, without changing
the User-Agent.

**Facts.** Headless Chromium gets `net::ERR_HTTP2_PROTOCOL_ERROR`. `curl` gets HTTP 403. The
site appears to block automated clients. Presenting a desktop Chrome User-Agent is a
product decision (the server browses on behalf of a person), not a technical detail, and
is settled separately in D-007.

**Options considered.** (a) Present a regular Chrome User-Agent. (b) Keep the honest headless
User-Agent and accept that some sites refuse it. (c) Replace Vogons with another
vintage-hardware forum.

---

## D-006 · 2026-12-05 · Milestone 0: choice of extraction data source

### Method

`spikes/extract.py` loads each reference site in an 800x600 viewport (wait for `load`, then
`networkidle` with a 10 s cap, plus 1.5 s), then captures from the same page state:

- a viewport screenshot;
- `DOMSnapshot.captureSnapshot` with 32 computed properties;
- LayerTree: the layer list, plus `makeSnapshot` + `snapshotCommandLog` for every layer that
  draws content;
- the injected walker (`spikes/jswalker.js`, standard DOM APIs only);
- a full-page screenshot, taken last because `captureBeyondViewport` can trigger relayout.

`spikes/analyze.py` turns each source into the same primitives (filled rect, border side,
text run, image region), redraws the page with Pillow using the Liberation fonts, and diffs
the result against the screenshot. Image-like regions (`img`, `canvas`, `svg`, `video`,
`iframe`, background images, and `drawImageRect` for LayerTree) are pasted from the screenshot.
They will be bitmaps in the real system anyway, so the comparison measures only how well each
source describes **text, boxes and borders**.

Metrics:

- **8x8 mismatch**: percentage of 8x8 blocks whose mean color differs by more than 24.
  This is the main metric.
- **px mismatch**: percentage of pixels that differ by more than 48.
- **ink recall**: percentage of non-white screenshot pixels reproduced. Both pixel-level
  metrics are dominated by anti-aliasing differences between Skia and Pillow. For example,
  Wikipedia shows about 38% full-page ink recall for *both* good sources, although the
  reconstructions are visually near-identical (checked by eye). Treat them as secondary.

The score table is committed in `docs/m0/`. The side-by-side images (screenshot |
DOMSnapshot | walker | LayerTree), raw outputs and full reconstructions are regenerated
into `spikes/out/` and are not committed: screenshots of third-party sites are copyrighted
content.

### Results (Chromium 159, 2026-12-05)

Vogons did not load (D-005) and was replaced by Discourse (D-007), which was captured with
the regular Chrome User-Agent. Extraction time is wall time of the CDP call, or the
`evaluate` round trip for the walker. Size is compact JSON.

| site | source | time ms | KB | viewport 8x8 % | full page 8x8 % | text runs drawn | notes |
|---|---|---|---|---|---|---|---|
| Wikipedia (14682 px) | DOMSnapshot | 234 | 1704 | 1.23 | 1.43 | 2416 | 430 pseudo-element/marker nodes captured |
| | JS walker | 296 | 804 | 1.24 | **0.71** | 2041 | 365 `::before/::after` missed; list bullets missing |
| | LayerTree | 101 | 405 | 25.45 | 28.98 | 0 | 845 text blobs, undrawable |
| HN (1183 px) | DOMSnapshot | 43 | 246 | 1.84 | 1.99 | 362 | |
| | JS walker | 50 | 150 | **0.07** | **0.09** | 362 | |
| | LayerTree | 30 | 135 | 17.97 | 17.27 | 0 | 422 text blobs, undrawable |
| GitHub (6144 px) | DOMSnapshot | 95 | 658 | 1.13 | 0.45 | 383 | 1 sticky, 8 fixed |
| | JS walker | 140 | 338 | **0.49** | **0.20** | 383 | 16 pseudo missed |
| | LayerTree | 86 | 343 | 26.79 | 13.41 | 0 | sticky constraint explicit |
| G1 (4635 px) | DOMSnapshot | 215 | 1694 | 2.21 | 3.90 | 111 | 31 iframe documents (ads) |
| | JS walker | 479 | 1042 | **1.65** | **2.69** | 88 | 73 pseudo missed ("— Em" separators) |
| | LayerTree | 38 | 117 | 19.73 | 12.69 | 0 | cross-origin iframes absent |
| Discourse (4463 px) | DOMSnapshot | 112 | 1365 | 3.44 | 1.90 | 164 | 11 fixed, 3 sticky |
| | JS walker | 92 | 169 | **1.51** | **1.09** | 161 | sidebar top painted over (paint-order guess wrong) |
| | LayerTree | 107 | 358 | 54.51 | 13.68 | 0 | 2 sticky layers |

### Answers

**Which source best reconstructs text, boxes, borders and images?**

- **LayerTree cannot be the primary source.** `drawTextBlob` carries only `x`, `y` and the
  paint. It has no characters, glyph IDs or font, so text cannot be rebuilt at all.
  `drawImageRect` carries only dimensions and a Skia `uniqueID`, with no URL and no pixels.
  No command maps back to a DOM node, so links cannot be attached. Boxes, borders and clips
  are exact.
- **The JS walker has the best text placement.** `Range.getClientRects()` per character gives
  Chromium's actual glyph positions, which are exactly the `lpDx` array the protocol needs.
  This is why it wins or ties on every site (HN: 0.07% against 1.84%). Its approximated
  paint order fails on Discourse: a box painted too late covers the top of the sidebar (logo,
  Home, Topics). Its structural blind spot is pseudo-elements: no standard API returns the geometry of
  `::before`/`::after`/`::marker`. It therefore misses list bullets, the tab underlines on
  Wikipedia and GitHub, and the "— Em" separators on G1 (16 to 365 elements per site).
- **DOMSnapshot has the most complete structure.** It includes pseudo-elements and markers
  as layout nodes, the exact paint order, visibility, and iframe documents. But a text box
  gives only the line's box and characters, **not per-character advances**. Drawing the string
  with the client font's own metrics drifts or is cut off when the font differs (G1: "dos EU"
  is clipped; on HN, Verdana resolves to Noto Sans on this host, so the spacing drifts).

**How do paint order, `position: fixed/sticky` and clipping show up in each one?**

| | Paint order | fixed / sticky | Clipping |
|---|---|---|---|
| DOMSnapshot | `layout.paintOrders`: one exact integer per layout object | computed `position` only. Bounds are taken at the current scroll. No sticky constraints (they must be derived from the containing block) | not given. Must be derived from ancestors' `overflow`. `clip-path` and `border-radius` clips are lost |
| JS walker | none. Approximated here from (stacking layer by `position`/`z-index`, tree order). Good enough on these 4 sites, but will break on complex stacking | same as DOMSnapshot, via `getComputedStyle` | derived in-page from ancestors' `overflow` (the walker emits a clip rect per item). Same losses |
| LayerTree | exact: command order inside a layer, layer order in the list | fixed and sticky elements get their own layers (position in `transform`, `offsetX/Y` = 0). Sticky layers include `stickyPositionConstraint` (`stickyBoxRect`, `containingBlockRect`). Fixed layers are not labelled as fixed | exact: `clipRect`, `clipRRect`, `clipPath`, including Difference ops |

**What does each extraction cost?**

- Time on the server, for these pages: DOMSnapshot 43–234 ms, walker 50–479 ms, LayerTree
  30–107 ms.
- Raw JSON size: DOMSnapshot 0.25–1.7 MB, walker 0.15–1.0 MB, LayerTree 0.12–0.4 MB. All of
  it stays server-side; what goes on the wire is the binary protocol from milestone 1.
- Page load dominates every extraction: 3–5 s, and about 13–15 s on G1 and Discourse, which
  never reach `networkidle` (ads and long polling). A full-page screenshot of Wikipedia takes
  about 1.1 s.

### Recommendation for v0

*Adopted, with the advance-width plan refined in D-008.*

**Use DOMSnapshot as the primary extractor, with per-character advances computed on the
server from the mapped Liberation fonts. Keep the JS walker as a second implementation
behind the extractor interface. Use LayerTree only as a debugging aid.**

Rationale:

1. Missing structure is the harder problem. Wikipedia alone has 365 pseudo-elements, and no
   standard API returns their geometry. Working around that in the walker would mean changing
   the page (turning pseudo content into real spans). DOMSnapshot already has them, along with
   the exact paint order.
2. DOMSnapshot's weakness, the missing advances, is closed by milestone 2 step 3 anyway. The
   plan already says the advances sent to the client "must come from these fonts". Once page
   fonts are mapped to Liberation, Chromium lays text out with the same TTF files the server
   can shape (for example with HarfBuzz). The server's advances should then add up to the
   DOMSnapshot text-box width. **This is a hypothesis to validate early in milestone 2**:
   compare the sum of computed advances with the text-box width, per run, on all sites. If
   runs disagree by more than about 1 px, measure just those runs in-page with
   `Range.getClientRects()`, the same code as the walker.
3. The walker cost about as much as DOMSnapshot once D-004 was applied. It is the
   engine-independent fallback and a useful cross-check, so it stays alive as the second
   implementation behind the milestone 2 interface. It is not developed further in v0.
4. LayerTree is not usable for text, images or links. It is cheap, and the only source with
   exact clips and sticky constraints, so it remains a debugging tool for paint order and
   clipping.

**Risks.** DOMSnapshot and LayerTree are experimental CDP domains and may change between
Chromium versions. Pin the Playwright version, and keep the walker working.

### Findings that affect milestones 1–2

- **Icons drawn with `mask-image`** (Wikipedia's menu, search and other icons) look like a
  colored box in every source. GitHub's icons are inline SVG (101 elements) and already fall
  back to bitmaps. Add `mask-image` / `-webkit-mask` to the bitmap-fallback list.
- **`border-radius` and `box-shadow`** (for example the G1 cookie dialog) are not in the v0
  object model. Rounded corners will render square unless the element falls back to a bitmap.
- **Webfonts and missing fonts** (G1 downloads Open Sans; HN asks for Verdana, which
  fontconfig resolves to Noto Sans here) make the
  font mapping in milestone 2 essential. Generic and unknown families also need a defined
  default mapping.
- **Horizontal overflow:** HN's content is 804 px wide in an 800 px viewport. The protocol
  needs a document width, and the client needs either horizontal scrolling or clamping.
- **Fixed overlays:** the G1 cookie banner is a fixed element covering the content.
  It will appear as a fixed layer, and it cannot be dismissed without forms or clicks on
  non-links (out of scope for v0).
- **Ad iframes:** 31 iframe documents on G1. Each becomes a bitmap fallback, so they can
  dominate bitmap area.
- **Load policy:** G1 never reaches `networkidle`. The server needs a fixed cap after `load`.
- **Infinite scroll (Discourse):** only the first batch of topics is in the document
  (4463 px). More topics load only on scroll, which v0 does not report to the server. This is
  the known virtualized-list / lazy-loading limitation.
- **Bitmaps of backgrounds include their text:** capturing an element that falls back to a
  bitmap because of its background (gradient, shadow, rounded corners) with a clipped
  screenshot also captures the descendants' text. If the descendants are also sent as text
  runs, they are drawn twice. The analyzer showed exactly this artifact on the Discourse
  banner. Rule for v0 in D-009.
- **Engine-generated text** such as `text-overflow: ellipsis` and `text-transform` must be
  handled explicitly (DOMSnapshot text is already transformed; the walker's is not).

---

## D-007 · 2026-12-05 · User-Agent and the fifth reference site

**Decision.**

- **Product:** the server browses on behalf of a person, so it may present a regular Chrome
  User-Agent. This becomes a server configuration option, `user_agent`. The default is the
  bundled Chromium's own UA with the `HeadlessChrome/` token replaced by `Chrome/`. For
  Chromium 159 that gives
  `Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/159.0.8154.6 Safari/537.36`.
- **Benchmark:** Vogons is replaced by https://meta.discourse.org in the reference list.
  It is JS-heavy and uses infinite scroll, so it also exercises the virtualized-list
  limitation.

**Alternatives.** Keep the headless UA and accept refusals; replace Vogons with another forum.

**Rationale.** The server acts as a browser for a person, so it identifies itself as the
browser it is, without the headless marker. Discourse was re-captured with the new UA. The
other four sites were captured earlier with the headless UA and were not re-run.

**To verify in milestone 2.** Playwright's `user_agent` overrides the UA string and
`navigator.userAgent`. It has not been checked whether User-Agent Client Hints
(`navigator.userAgentData.brands`, `Sec-CH-UA`) still report a headless brand on secure
origins. `userAgentData` is undefined on `about:blank`, so it could not be checked there.

## D-008 · 2026-12-05 · Advance widths: disable kerning and ligatures, validate first

**Decision.** Along with the font-family mapping, the server
injects:

```css
* { font-kerning: none; font-variant-ligatures: none; font-feature-settings: "kern" 0, "liga" 0; }
```

so Chromium lays out text with plain font advances. This also matches GDI's `ExtTextOut`,
which does not kern.

**Validation, as the first task of milestone 2.** On every reference site, compare the
per-character positions computed by the server from the Liberation fonts with the positions
the JS walker measures (`Range.getClientRects()`), and report the maximum drift per line.
If the drift stays within 1 px, keep DOMSnapshot plus server-computed advances. If not, fall
back to a hybrid: DOMSnapshot for structure and paint order, and the walker only for
character positions in text nodes. The result is recorded here.

**Rationale.** Chromium shapes text with HarfBuzz (kerning, ligatures), so a plain sum of
font advances would drift from what Chromium actually drew.

## D-009 · 2026-12-05 · v0 rules for the problem cases found in milestone 0

**Decision.** These rules apply to the server in milestone 2. The thresholds are tunable.

1. **`mask-image` / `-webkit-mask-image` icons:** bitmap fallback.
2. **Rounded corners:** fall back to a bitmap only when they are visible. That means the
   largest corner radius is **≥ 4 px** *and* the element paints something at its corners:
   a visible border, or a background color that differs from the color behind the element.
   Otherwise draw a plain rectangle. Below 4 px, at 1x scale, the difference is 1–2
   anti-aliased pixels per corner.
3. **Shadows (`box-shadow`):** fall back to a bitmap when at least one outer (non-`inset`)
   shadow has color alpha **≥ 0.15** and blur + spread + the larger offset **≥ 2 px**.
   Otherwise ignore the shadow.
4. **Size cap for rules 2–3:** if the element's visible area is larger than **50% of the
   viewport** (240,000 px² at 800x600), corners and shadow alone do not trigger a bitmap.
   Draw a plain rectangle instead. A full-width card as a bitmap costs about 240 KB at 8 bits
   and gains little.
5. **Gradients:** fall back to a bitmap under the same size cap. Above the cap, fill a plain
   rectangle with the average of the first and last color stops.
6. **A bitmap includes its subtree.** When an element falls back to a bitmap, the captured
   image contains everything painted inside it, so **no objects are emitted for its
   descendants**, except link regions, which are invisible hit areas. This avoids the
   double-drawn text seen on the Discourse banner (D-006).
7. **Content wider than the viewport** (Hacker News: 804 px): clamp the document width to
   the viewport width. Objects are clipped at the clamped width. Each clamped page is logged
   with its original width.
8. **Iframes,** including ad iframes: bitmap fallback like any iframe, with no special
   handling.
9. **Cookie banners:** no special handling. They are recorded in the per-request log and in
   `docs/BENCHMARKS.md` when seen (G1 in milestone 0).
10. **Load policy:** wait for the `load` event (cap: `load_timeout`, default 30 s), then wait
    for network idle with a hard limit (`settle_timeout`, default **3 s**), then extract
    whatever is there. Both values are configurable. If `load` never fires, extract at
    `load_timeout`.

**Alternatives.** Always bitmap any radius or shadow (exact, but expensive in bytes); never
bitmap them (cheap, but buttons and cards lose their shape).

---

## D-010 · 2026-12-05 · Milestone 1: framing and handshake

**Decision.**

- Each connection starts with an **unframed 8-byte preamble** in each direction:
  `"W9XB"`, `u16 version`, `u16 reserved/status`. A refusal adds a `bstr16` reason. The
  preamble format is frozen across all future versions.
- After the preamble come frames of `u32 length` + `u16 opcode` + payload, where
  `length` counts the **payload only**.

**Alternatives.** Magic and version as the first fields of a framed `HELLO`. A length that
includes the header.

**Rationale.** The handshake must start with magic and version, so that a wrong peer or
version fails immediately. Inside a frame, the first bytes on the wire would be a
length, not the magic. With a frozen preamble, an HTTP client or a newer-version client is
recognized by its first 8 bytes, and a refusal can always be explained in a format every
version can read. A payload-only length means a frame with an empty payload (`BACK`) has
length 0, and the maximum message size is simply `6 + length`.

## D-011 · 2026-12-05 · Messages added to the v0 outline

**Decision.** Beyond the minimal message set (handshake, navigate, click, resize, back;
begin/end document, objects, error), v0 defines:

| Added | Why |
|---|---|
| `HELLO_ACK` | the client needs the server's message limit, ping interval and session id |
| `PING` / `PONG` | application keepalive: TCP keepalive is a system-wide setting on Win9x |
| `DEFINE_FONT` | text runs refer to a `font_id`, so fonts need a definition |
| `IMAGE_DATA` | a full-screen image (800x600x3 = 1.4 MB) does not fit in a client's maximum message |
| `FREE_IMAGE` | the server manages the image cache (D-013) |
| `layer_id` in `CLICK` | a click on a fixed header cannot be expressed in document coordinates: at scroll 2000, the same document y means a different element on the server, whose page is at scroll 0 |
| `revision` in `CLICK` | the server must ignore clicks made on an outdated document |
| `build_ms` in `END_DOCUMENT` | server-side timing for the milestone 5 benchmarks |

`STATUS` / progress messages are reserved (`0x09xx`) but not specified.

## D-012 · 2026-12-05 · 8-bit palette: the client sends it

**Decision.** In 8-bit mode the client sends 256 palette entries in `HELLO`: its own
halftone palette, read with `CreateHalftonePalette` + `GetPaletteEntries`. The server dithers
every image to exactly those entries. The refclient sends a stand-in palette
(`refclient/w9xb/palette.py`: the 20 static colors, a 6x6x6 cube and 20 grays).

**Alternatives.** Hard-code "the Windows halftone palette" in the spec.

**Rationale.** The exact entries of the halftone palette are not documented in a form that
could be verified here, and they may differ between Windows versions and drivers. If the
client sends what it will actually realize, the server and the screen can never disagree.
To verify in milestone 4: whether `CreateHalftonePalette` exists on the original Windows 95.
If it does not, the client sends the palette it realizes instead.

## D-013 · 2026-12-05 · The server manages the image cache

**Decision.** The client keeps every registered image until it receives `FREE_IMAGE`, and
never evicts on its own. The server keeps the sum of `data_size` at or below the client's
`cache_bytes`, freeing least-recently-used images first.

**Alternatives.**
(a) An LRU on the client, with the server mirroring it exactly. Any difference between the
two implementations would silently break drawing.
(b) An LRU on the client, with an "image missing" request back to the server. That adds a
message and a round trip in the failure path.

**Rationale.** There is a single owner of the cache state, so nothing can get out of sync.
The C client gets simpler: no eviction policy, only a safety check on the limit. The LRU
limit still comes from the handshake: the LRU runs on the server, against the limit the
client declared.

## D-014 · 2026-12-05 · Units, fonts and text runs

**Decision.**

- Coordinates are `i32` CSS pixels in document space. The client subtracts its scroll offset
  before calling GDI.
- Font ids are scoped to a document. Every `BEGIN_DOCUMENT` discards them.
- Character advances are integers computed by rounding cumulative positions
  (`dx[i] = round(p[i+1]) − round(p[i])`). They are sent as `u8` unless some value exceeds
  255.
- Only single-byte codepages are supported (874 and 1250–1258), so 1 byte = 1 character =
  1 `lpDx` entry.

**Rationale.**

- Win9x GDI coordinates are 16-bit, but documents are taller than 32767 px (Wikipedia is
  14682 px; longer pages exceed the limit), so the wire needs `i32`.
- Win9x has small GDI heaps, so the client must not accumulate an `HFONT` for every font of
  every page visited. Document scope bounds the count per page, and the client can keep its
  own small `HFONT` cache keyed by face, size, weight and flags.
- Cumulative rounding keeps every character within 0.5 px of its exact position however long
  the line.
- `u8` advances halve the size of the text payload, which is the largest part of a document
  (about 2400 runs on Wikipedia).
- Double-byte codepages would need `lpDx` handling per byte and are out of scope.

## D-015 · 2026-12-05 · Fixed and sticky layers

**Decision.** A `FIXED_LAYER` object has mode FIXED or STICKY. Children keep document
coordinates at scroll 0. The client maps them to the screen with one formula per mode
(PROTOCOL.md §8.2). STICKY carries `sticky_top` and `limit_bottom`, and only vertical
stickiness is supported. Layers cannot be nested. A layer's own `paint_order` sets its
priority for hit testing.

**Alternatives.** Send sticky elements as FIXED (wrong while they are still scrolling).
Send them as document content (wrong once they stick).

**Rationale.** Milestone 0 found sticky elements on GitHub and Discourse. LayerTree reports
exactly these two values (`stickyBoxRect`, `containingBlockRect`), and the client can apply
them with integer arithmetic on every scroll.

## D-016 · 2026-12-05 · Default bind address

**Decision.** The server binds to a configured address. The default is `127.0.0.1`, never
`0.0.0.0`.

**Rationale.** Binding to `0.0.0.0` by default would expose an unencrypted,
unauthenticated service on every interface. `127.0.0.1` is safe, and it
works with the VM setup in the testing note: QEMU and 86Box user-mode networking (SLiRP)
forward the guest's `10.0.2.2` to the host's loopback. Real LAN machines require configuring
the LAN interface address explicitly.

## D-017 · 2026-12-05 · Test vectors and conformance checking

**Decision.**

- Vectors are written in a small assembly language (`protocol/tools/vecasm.py`). It knows
  primitive encodings and frames with automatic length, but not message meanings.
- Expected decodings (`.txt`) are written by hand from PROTOCOL.md, in a canonical text
  format.
- The refclient codec (`refclient/w9xb/protocol.py`) includes a stream checker for the
  ordering and consistency rules (document structure, paint order, fonts and images defined
  before use, chunk offsets, cache limit, object counts). It also includes a command-line
  decoder (`refclient/decode.py`).
- One vector (`09_invalid_stream`) breaks a rule in every frame; it tests the checker.

**Alternatives.** Generate vectors with the codec's own encoder. That is circular: an encoder
bug would be mirrored by the decoder and pass.

**Rationale.** Two independent descriptions of each vector (assembly source and expected
text) catch errors in either. The checker is also the tool that milestone 2 needs to show
that the server's documents are "valid according to the spec". The codec lives under
`refclient/`. Whether the server imports it, or it moves to a shared
package, is decided in milestone 2.
