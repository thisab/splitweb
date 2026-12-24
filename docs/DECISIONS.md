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
  *Not implemented for `iframe` (found 2026-12-18): the server never made iframe bitmaps, and frame content was not shown (`docs/ROADMAP.md` section H). D-212 adds them as an option, kind `frame`.*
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

*Verified by D-049: client hints still report `HeadlessChrome`.*

*Deferred by D-204: the `user_agent` option was not implemented; the server sends the bundled build's own
User-Agent, and implementing a configured one is formally deferred.*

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

*Validated by D-046 and D-047: the drift stays within 1/32 px, so DOMSnapshot plus
server-computed advances is kept and the hybrid is not needed.*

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
   double-drawn text seen on the Discourse banner (D-006). *Generalized by D-024.*
7. **Content wider than the viewport** (Hacker News: 804 px): clamp the document width to
   the viewport width. Objects are clipped at the clamped width. Each clamped page is logged
   with its original width.
8. **Iframes,** including ad iframes: bitmap fallback like any iframe, with no special
   handling.
   *Not implemented for `iframe` (found 2026-12-18): the server never made iframe bitmaps, and frame content was not shown (`docs/ROADMAP.md` section H). D-212 adds them as an option, kind `frame`.*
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

*Superseded in part by D-026 and D-030: the magic is now `"SPWB"`, and the version field is `u8 major`, `u8 minor`.*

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

*Superseded in part by D-029 and D-035: PROTOCOL.md defines the palette in platform-neutral terms (PALETTE capability, 1–256 entries); the Windows procedure is in `docs/clients/win32.md`.*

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

*Amended by D-029: the budget is counted in image-cost units, `64 + data_size`.*

## D-014 · 2026-12-05 · Units, fonts and text runs

**Decision.**

- Coordinates are `i32` CSS pixels in document space. The client subtracts its scroll offset
  before calling GDI.
- Font ids are scoped to a document. Every `BEGIN_DOCUMENT` discards them. *Superseded by
  D-020: font ids are now scoped to the session, with a cap.*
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

*Superseded by D-027 and D-028: coordinates and advances are 26.6 fixed point, and text uses the charset registry instead of Windows code pages.*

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

*Amended by D-031: the object is now `LAYER`, and STICKY is only sent when the STICKY_LAYERS feature is enabled.*

## D-016 · 2026-12-05 · Default bind address

**Decision.** The server binds to a configured address. The default is `127.0.0.1`, never
`0.0.0.0`.

**Rationale.** Binding to `0.0.0.0` by default would expose an unencrypted,
unauthenticated service on every interface. `127.0.0.1` is safe, and it
works with the VM setup in the testing note: QEMU and 86Box user-mode networking (SLiRP)
forward the guest's `10.0.2.2` to the host's loopback. Real LAN machines require configuring
the LAN interface address explicitly. *Amended: PROTOCOL.md §2 states in bold
that real hardware on the LAN cannot connect until the bind address is set to the server's
LAN IP.*

*Amended by D-042: plaintext is a development channel only; production uses the secure channel (D-040).*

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

*Amended by D-036: the codec is `refclient/splitweb/protocol.py`, and the 1.0 vectors replace the v0 set.*

---

## D-018 · 2026-12-05 · Licensing: MIT, open-source dependencies, OpenWatcom

**Decision.**

- Splitweb is released under the MIT license (`LICENSE`, copyright Thiago Silva).
- Every dependency must be open source with an OSI-approved license. Each one is listed in
  `THIRD_PARTY.md` (version, SPDX license id, use), updated in the same commit that changes
  it.
- No code is copied from other projects without first checking compatibility with MIT, and
  nothing from GPL/LGPL projects (Wine, ReactOS, DOSEMU, QEMU, 86Box). They may be read
  for reference.
- Screenshots of third-party websites are not committed. `docs/m0` keeps only the score
  table.

**OpenWatcom (Sybase Open Watcom Public License 1.0, `Watcom-1.0`).** Reviewed from the full
text shipped by the Open Watcom v2 project (`license.txt`) on 2026-12-05. This is an engineering
reading, not legal advice.

(a) **Programs compiled with OpenWatcom are not covered by the license.** The license
covers only "Covered Code": the Original Code made available by Sybase (source and the
object code compiled from it) and Modifications of it (§1.3, 1.6, 1.7). Our own source
files contain no Covered Code, so they are neither Original Code nor Modifications. The
license makes no claim on the compiler's output for code that is not Covered Code.
**However**, a client binary that statically links the OpenWatcom C runtime (or inlines code
from its headers) contains Covered Code in object form. The binary is then a "Larger Work"
(§1.5). The OWPL keeps applying to that runtime portion (§4), and our code stays MIT.

(b) **We may redistribute client binaries that statically link its C runtime.** §4 allows
combining Covered Code with other code and distributing the result "as a single product",
provided the license's requirements are met for the Covered Code. §2.2 allows Deploying it
(which includes distribution, §1.4) under these conditions, which apply to us as follows:

| Clause | Requirement | What we do |
|---|---|---|
| 2.2(a) → 2.1(a) | keep Sybase's copyright notices and disclaimers in copies of Original Code | never strip notices from the runtime; link it unmodified |
| 2.2(a) → 2.1(b) | include the license with any **source** of Covered Code we distribute | we do not distribute OpenWatcom source; if we ever do, the license goes with it |
| 2.2(a) → 2.1(c) | click-wrap, or a statement that use of the Software means acceptance | include this statement in the binary release notes, to be safe |
| 2.2(b), (c) | mark and publish our **Modifications** of OpenWatcom code | we do not modify the runtime. If we ever patch it, the patched source must be published under the OWPL for at least 12 months |
| **2.2(d)** | when Covered Code is deployed in executable form only: a **prominent notice, in the code itself and in related documentation**, that its source is available under the OWPL and where to get it | the client embeds such a notice string (shown in its About box) and the release documentation repeats it, with the Open Watcom v2 URL |
| 2.2(e) | object code under our own license must be no less protective of Sybase and Contributors | we do not relicense the runtime portion: binary releases state that it remains under the OWPL 1.0 and include the license text |

Other clauses with practical effect: patent retaliation terminates the license (§12.1(c)),
and the trademark clause forbids using "Sybase" or "Watcom" to promote Splitweb (§10).

**Conclusion: both answers are yes.** Client code may be written. Binary releases must carry
the OWPL notice and license text for the runtime portion. The FSF/Debian objection to this
license concerns the duty to publish *modifications* of OpenWatcom itself, even when they
are only deployed internally. It does not affect a program that only uses the compiler
and its unmodified runtime.

**Open question: dependencies that are not OSI-approved under a strict reading.** The SPDX
license list (`isOsiApproved`) flags:

- **Pillow**: `MIT-CMU`, not OSI-approved; it is a variant of `HPND`, which is approved.
- **greenlet** (installed by Playwright): `MIT AND PSF-2.0`. `PSF-2.0` is not flagged,
  although Python's license as a whole (`Python-2.0`) is approved.
- **NumPy**: bundles parts under `CC0-1.0`, which is not approved.

All three are free software. Today they are used only by the milestone 0 spike (Pillow,
NumPy) and indirectly by Playwright (greenlet). Options:

1. Accept licenses that are free and OSI-equivalent: permissive variants of approved
   licenses, and public-domain dedications for data files.
2. Apply the strict rule: replace Pillow and NumPy (needed again in milestone 2 for image
   resizing and dithering), and find a way around greenlet, which Playwright requires.

**Status: resolved by D-025** (accept OSI-approved licenses and well-known permissive
licenses that are FSF-free and compatible with MIT).

**Revision 2026-12-09 (D-132).** The About box and the embedded notice planned above were not
implemented before checkpoint 0.x-M2: the validated client 0.3-M2 (SHA-256 `d4fcd3af…`) has no
About box and no OWPL notice, only the runtime's own copyright string. They are implemented in
`a351ac2` (Help, About), with the source location pinned to an upstream revision. The
interpretation in (a) and (b) is kept and refined by D-132.

## D-019 · 2026-12-05 · Image cache accounting, and images held as DIBs

**Decision (milestone 1 amendment).**

- The cost of an image is what the client actually holds:
  `40` (`BITMAPINFOHEADER`) + `1024` for PAL8 (256 × `RGBQUAD`) + `stride × height`, with
  the stride rounded up to 4 bytes.
- The server keeps the total cost within the client's `cache_bytes`. If it ever exceeds the
  budget, the client refuses the image and sends `CLIENT_ERROR CACHE_OVERFLOW`; it never
  evicts on its own. A new session, including after a reconnect, starts with an empty cache
  on both sides.
- The client keeps images as DIBs in its own memory (header, color table and pixels in one
  block) and draws them with `SetDIBitsToDevice` / `StretchDIBits`. The only long-lived
  GDI bitmap is the back buffer.

**Alternatives.** Count only the pixel bytes (`data_size`), the original D-013 rule; it
undercounts PAL8 images by 1064 bytes each. Hold one `HBITMAP` per image, which exhausts
the 16-bit GDI heap of Windows 9x.

**Rationale.** A server-managed cache only works if both sides compute the same number. The
cost is defined as the client's real allocation, so the budget the client declares is the
memory it actually spends. DIBs live in ordinary process memory, not in the GDI heap.

*Superseded in part by D-029: the cost is `64 + data_size` in every format. How a client stores images is described by its profile (D-035).*

## D-020 · 2026-12-05 · Font ids scoped to the session, with a cap

**Decision (milestone 1 amendment; supersedes the font rule in D-014).**

- Font ids keep their meaning for the whole session and are never redefined.
- The server defines at most `max_fonts` ids per session: a server setting, default 32,
  hard maximum 64 (ids 1–64). It reuses an id whenever face, size, weight and flags match.
- At the cap, the server maps a new combination to the closest existing font (same face,
  then nearest size, then nearest weight), and logs the loss of fidelity.
- The client creates one `HFONT` per id when it is defined and deletes them all at the end
  of the session.

**Alternatives.** Document-scoped ids (D-014): every navigation recreates every `HFONT`,
and the number of fonts is not bounded.

**Rationale.** GDI resources on Windows 9x are scarce. A hard maximum of 64 lets the C
client use a fixed table, and reusing ids across documents avoids recreating fonts on every
navigation.

*Amended by D-032: `DEFINE_FONT` now refers to a face the client declared, and a strike. The 64-id maximum is part of the protocol.*

## D-021 · 2026-12-05 · The palette the client sends is the realized one

**Decision (milestone 1 amendment).** The client creates the palette with
`CreateHalftonePalette`, selects and realizes it in its window DC, and sends the 256 entries
of the **realized system palette** (`GetSystemPaletteEntries`), including the 20 static
colors at 0–9 and 246–255.

**Rationale.** What the server dithers to must be exactly what the screen shows. The
logical halftone palette and the realized system palette can differ (static colors,
drivers). Reading after realization removes that gap.

*Refined by D-035: the client realizes an identity palette built from the system palette, so PAL8 index `i` is system entry `i`.*

## D-022 · 2026-12-05 · CLIENT_ERROR

**Decision (milestone 1 amendment).** A new client → server message, `CLIENT_ERROR`
(`0x0106`), with the same layout as `ERROR`. It carries `CACHE_OVERFLOW` (new code 8,
non-fatal), `PROTOCOL_VIOLATION` and `MESSAGE_TOO_LARGE` (both fatal).

**Alternatives.** Make `ERROR` (`0x0204`) bidirectional. That would break the rule that
the `0x02xx` range is server → client only.

**Rationale.** The client must be able to report a cache overflow (D-019). §4.2 already
required the client to report `MESSAGE_TOO_LARGE`, but v0 gave it no message to do so.

*Amended by D-033: `ERROR` and `CLIENT_ERROR` carry a `subject` field, and add the codes `UNSUPPORTED_MESSAGE`, `DOCUMENT_OVERFLOW` and `OUT_OF_MEMORY`.*

## D-023 · 2026-12-05 · Interactive regions replace link regions

**Decision (milestone 1 amendment).** `LINK` (`0x0304`) becomes `INTERACTIVE_REGION`, with
the same opcode. It has bounds, a layer (the header's `parent_id`), `kind` (LINK, BUTTON,
TEXT_INPUT, CHECKBOX, SELECT; 6–127 reserved, 128–255 experimental), `action`
(REMOTE_CLICK; others reserved), a reserved `flags` field for per-kind state,
`target_node` (the server's element id, `backendNodeId` in v0) and `href` (LINK only).
Only LINK is emitted and required in v0. Regions are independent of drawing: an element
drawn as a bitmap can still have its own region.

**Alternatives.** Keep `LINK` and add new object types later, one per control kind, each
with its own hit-testing rules. Add a separate `layer_id` field, which would duplicate
`parent_id` and could disagree with it.

**Rationale.** Separating the visual representation from the interactive one lets future
form controls (out of scope for v0) be added without new object types or new hit-testing
code in the client. The opcode is reused because nothing has been published.

## D-024 · 2026-12-05 · Bitmapped elements: no descendant objects, except regions

**Decision (generalizes D-009 rule 6).** Whenever **any** element becomes a bitmap (for any
of the D-009 reasons, or as a `canvas`, `svg`, `video` or `iframe`), none of its descendants
is emitted as a separate object. The exception is interactive regions: the element's own
region and its descendants' regions are still sent, as clickable areas over the bitmap.
*Not implemented for `iframe` (found 2026-12-18): the server never made iframe bitmaps, and frame content was not shown (`docs/ROADMAP.md` section H). D-212 adds them as an option, kind `frame`.*

**Rationale.** The bitmap already contains everything painted inside the element, so any
descendant object would be drawn twice (seen on the Discourse banner in milestone 0).
Regions draw nothing, so keeping them costs no fidelity, and the bitmapped content stays
clickable.

## D-025 · 2026-12-05 · Accepted dependency licenses

**Decision.** A dependency is accepted if its license is **OSI-approved**, or a
**well-known permissive license** that is FSF-free and compatible with MIT, such as
MIT-CMU, PSF-2.0 or CC0-1.0. Non-free licenses are rejected. Code under licenses
incompatible with MIT (GPL, LGPL) is never copied into the repository. Pillow (MIT-CMU),
greenlet (MIT AND PSF-2.0) and NumPy (which bundles CC0-1.0 parts) are accepted.

**OpenWatcom notice.** Milestone 2.5 implements the D-018 conditions for client binaries:
a notice in the client's About box that the OpenWatcom runtime source is available under
the OWPL 1.0 (with the Open Watcom v2 URL), the same notice as a line in README.md, and
the OWPL license text shipped next to the client binary.

**Alternatives.** Strict OSI approval only. That would exclude Pillow and NumPy, both needed
for image work in milestone 2, and greenlet, which Playwright requires.

**Rationale.** These licenses grant the same freedoms as OSI-approved permissive licenses,
and they impose no conditions incompatible with MIT. The goal of the rule is a fully free
dependency tree that never pulls copyleft code into the repository; strict OSI listing is a
proxy for that, not the goal itself.

---

## D-026 · 2026-12-05 · Protocol 1.0 replaces the v0 draft

**Decision.** The protocol is revised into a platform-neutral version **1.0**, which
replaces the v0 draft entirely. The magic becomes `"SPWB"` (Splitweb) instead of `"W9XB"`.
PROTOCOL.md is normative and uses RFC 2119/8174 key words. Nothing in it refers to a
particular operating system or graphics API. Platform details live in client profiles
(`docs/clients/`), and a practical guide in `docs/IMPLEMENTING_A_CLIENT.md`. The
reference codec package is renamed from `w9xb` to `splitweb`.

**Alternatives.** Keep v0 and add the new fields as a v0 amendment. Keep the old magic.

**Rationale.** Splitweb is meant to have clients beyond Windows 9x (DOS, Windows 3.1, X11,
other legacy systems). v0 defined units, palettes and text in Windows terms (code pages,
`BITMAPINFOHEADER` sizes, the halftone palette), which a client on another platform could
not implement from the spec alone. No implementation of v0 exists, so a breaking revision
costs nothing now. A new magic makes it impossible to confuse a v0 peer with a 1.0 peer.

## D-027 · 2026-12-05 · Units: 26.6 fixed point, rounding of edges and accumulated origins

**Decision.** Coordinates, sizes, font metrics, border widths and advances are `fx`:
signed 32-bit, 26.6 fixed point (1/64 px). Advances may use `ufx16`, the same meaning in
16 bits. Clients round with `round(v) = (v + 32) >> 6`. They round edges rather than sizes,
and text origins accumulated in `fx`. The exact rules are PROTOCOL.md §2.

**Alternatives.**
- Integer pixels with integer advances (v0). Every client gets the same pixels, but
  sub-pixel positions are lost before the client could use them. A client that can render
  at a higher resolution, or scale, cannot recover them.
- Floating point. It is not available or cheap on every target (486SX), and different
  implementations round differently.
- 16.16 fixed point. Its range (±32768 px) is too small for long documents.

**Rationale.** 26.6 is the convention of FreeType and TrueType hinting, it is exact for the
1/64 px quantization Chromium's layout uses in practice, and its range covers documents
taller than any seen in milestone 0. Integer arithmetic keeps it cheap on a 486. Rounding
accumulated origins bounds the error of every character to 1/2 px however long the run.
Rounding edges guarantees that adjacent boxes neither overlap nor leave gaps.
Advances in `ufx16` cost 2 bytes per character, the same as v0's `u16` mode. For the
common text sizes, v0's `u8` advances saved 1 byte per character. That saving is given
up for precision. The IMPLICIT_ADVANCES feature (D-032) recovers more than that where
the client's fonts match.

## D-028 · 2026-12-05 · Charset registry

**Decision.** Text is encoded in one session charset, chosen from a registry: windows-1252,
cp437, cp850, iso-8859-1, iso-8859-15 and utf-8 (ids 1–6). Platform-specific and
experimental ranges are reserved. In single-byte charsets one byte is one character and
one advance. In utf-8 one scalar value is one character and one advance. Control
characters (C0, DEL, C1) and undefined bytes are never sent.

**Alternatives.** Windows code page numbers (v0). Unicode only, converted by the client.

**Rationale.** Code page numbers are a Windows namespace and do not describe DOS or Unix
clients. Mandatory Unicode would push conversion tables into clients that only have one
8-bit font. A small registry with explicit mapping references (WHATWG, Unicode Consortium
tables) covers the targets: Windows ANSI, DOS OEM, ISO Latin-1/9 for X11 and Amiga, and
utf-8 for modern clients. Tying advances to characters (not bytes) in utf-8 makes the
advance count independent of encoding. Other code pages (1250, 1251, …) can be added by a
minor version.

## D-029 · 2026-12-05 · Pixel formats and image cost

**Decision.** Four pixel formats are defined without reference to any platform API: PAL8,
RGB555 and RGB565 (little-endian 16-bit words), and RGB888 (bytes blue, green, red).
Rows are top-down, padded to 4 bytes with zeros. MONO1, GRAY8 and RGBA8888 are reserved.
Every image in a session uses the one session pixel format. The cache cost of an image is
`64 + data_size`.

**Alternatives.**
- "BGR24" and "RGB555" defined as Windows DIB formats (v0), with bottom-up rows. The
  format is then defined by Windows behavior.
- Per-image formats. They would allow mixing, at the cost of conversion code for every
  format in every client.
- Counting the real allocation of the client, as D-019 did: that number differs per
  platform, so the server could not compute it without knowing the platform.

**Rationale.** Top-down rows are the natural order for streaming, and the order most
non-Windows APIs use. A Windows client places rows bottom-up as they arrive at no extra
cost (D-035). The blue-green-red byte order is that of Windows DIBs and of 24-bit VESA
modes in memory, and the 4-byte stride is that of DIBs, so the commonest clients copy rows
without conversion. One format per session keeps each client to a single conversion path. A
fixed 64-unit overhead per image is a simple, platform-independent bound. A client whose
real per-image overhead is larger declares a smaller budget.

## D-030 · 2026-12-05 · Versioning, frozen preamble and TLV capabilities

**Decision.**
- The preamble stays 8 bytes and frozen. Its version field becomes `u8 major`, `u8 minor`.
- The negotiated version is the client's major and the lower of the two minors. A server
  that does not support the client's major refuses with its own version and a reason.
- `HELLO` is a list of TLV entries (`u16 type`, `u32 length`, value). Unknown types are
  ignored, bytes after the known fields of an entry are ignored, and type ranges are
  reserved for platform-specific and experimental use.
- Minor versions only add things. Anything a receiver could not skip is guarded by a
  negotiated feature.

**Alternatives.** A single version number with exact matching (v0): every addition would
lock out older clients. A fixed `HELLO` structure: every new capability would change its
layout.

**Rationale.** Old clients will stay deployed for a long time on machines that are hard to
update, so a newer server must keep talking to them. With a minor version, skippable
TLVs and features, both sides can add capabilities without breaking each other. The frozen
preamble guarantees that even incompatible majors can always exchange a readable refusal.

## D-031 · 2026-12-05 · Message classes, extension ranges and features

**Decision.**
- Bit 15 of the opcode marks a message as optional: a receiver that does not know it skips
  it. A critical message that is not known ends the connection with `UNSUPPORTED_MESSAGE`.
- Ranges are reserved for future functions (patches, form controls, scroll events, local
  interactions, status), for platform-specific and experimental messages, and for both
  classes.
- Features (`FEATURES` TLV, ids 1–4 in 1.0): the client lists what it supports, and the
  server enables a subset. In 1.0 the features gate `SEMANTIC_TEXT`, STICKY layers,
  stretched images and implicit advances.
- `FIXED_LAYER` is renamed `LAYER`.

**Alternatives.** A per-message flag inside the payload. A registry of required messages
per version, with no class bit.

**Rationale.** The class is in the frame header, so a receiver can decide to skip a message
before parsing it. Information that a client may ignore (semantic text, statistics, hints)
is sent as optional and costs nothing to clients that do not use it. Features let the
server avoid sending things a simple client cannot handle (a DOS client without sticky
layers), with no version change.

## D-032 · 2026-12-05 · Font capabilities, layout authority and compatibility policy

**Decision.**
- The client may declare font faces (`FONT` TLV): family, style, scalability, charset,
  and per-size strikes with ascent, descent and an optional advance table (256 entries for
  single-byte charsets, sparse for utf-8).
- The server's web engine remains authoritative for layout. Every `TEXT` carries the
  engine's positions. Client metrics are used only to choose fonts and to assess how
  faithfully the client can draw a run.
- With bitmap-only fonts, glyphs may overlap or leave gaps. Per run, the server chooses
  degraded rendering (send `TEXT` anyway) or bitmap fallback (send an image). That choice
  is server policy, to be set in milestone 2 from measurements.
- When the client's advance table matches the engine's advances within 1/2 px, the server
  may omit advances (IMPLICIT_ADVANCES).
- No font synthesis: the server does not generate fonts for the client, and no font
  tooling is added at this stage.

**Alternatives.**
- Let the client lay out text with its own metrics. Lines would wrap differently from the
  page, and boxes would no longer fit their text.
- Send glyph bitmaps or generated fonts. That means large transfers and new tooling, and
  the fonts would not be native to the client.
- Always fall back to bitmaps for bitmap-only clients. Text would become images, too
  heavy for a 486 on a slow LAN.

**Rationale.** Keeping layout on the server means that one engine decides every position,
so interactive regions, boxes and text always agree. Declared metrics let the server
measure what a client will actually draw. That turns "will this look right?" into a number
(the drift of a run), which the policy can use. Implicit advances remove 2 bytes per
character, the largest part of a document, when they carry no information.

*Amended by D-045: only advance tables establish compatibility, and bitmap fallback is the default; degraded rendering needs the client's DEGRADED_TEXT feature.*

## D-033 · 2026-12-05 · Document memory budget

**Decision.**
- The client may declare a `document_budget`, separate from the image cache and the
  message limit. A document's cost is 32 units per object plus its variable data. The
  server announces the cost in `BEGIN_DOCUMENT` and must stay within the budget, by
  truncating the page (TRUNCATED flag) or replacing parts with images.
- The client reports a document over budget with `DOCUMENT_OVERFLOW`, and a failed
  allocation with `OUT_OF_MEMORY`. Both are non-fatal and refer to the revision. After
  `OUT_OF_MEMORY` the server halves its budget for the session.
- `ERROR` and `CLIENT_ERROR` gain a `subject` field (image id, revision or opcode) and the
  codes `UNSUPPORTED_MESSAGE`, `DOCUMENT_OVERFLOW` and `OUT_OF_MEMORY`.

**Alternatives.**
- No limit, letting allocation fail on the client. That gives no way to prevent the
  failure, and no way to report it.
- A limit in bytes of the wire format. The wire size does not predict the client's memory
  use: implicit advances, for example, cost wire bytes on one side and memory on the
  other.
- A single memory limit shared with the image cache. Images and documents have different
  lifetimes and different owners: the server manages the cache, the client the document.

**Rationale.** On a machine with 8 MB, a long page can exhaust memory. Milestone 0 measured
about 2400 text runs on Wikipedia. A budget in abstract units, known to both sides, lets
the server degrade the page before sending it. The announced cost lets the client allocate
once and detect a mismatch. Halving the budget after a failure lets the session adapt
when the declared budget was optimistic.

*Amended by D-044: the cost model is provisional and independent of actual heap use.*

## D-034 · 2026-12-05 · Semantic text separate from drawing

**Decision.** An optional `SEMANTIC_TEXT` object (`0x8301`, SEMANTIC_TEXT feature) carries
the text of a region of the page in the session charset. It links to the visual object that
shows it, and has a LOSSY flag. It draws nothing. Visual objects, interactive regions and
semantic text are three independent kinds of content.

**Alternatives.** Put the text inside `DRAW_IMAGE` when the image shows text. Let the
client recover text from `TEXT` objects only.

**Rationale.** When text is drawn as an image (unsupported characters, bitmap fallback),
the client still needs the text for selection, search, copy or a screen reader. Keeping it
separate, and optional, costs nothing to clients that do not use it. It also extends the
principle of D-023 (interaction separate from drawing) to the content.

## D-035 · 2026-12-05 · Win32 profile: image storage, pixel format and palette

**Decision** (`docs/clients/win32.md`):
- At 15/16 bpp the client offers RGB555 only, stored as a `BI_RGB` 16-bit DIB. RGB565 with
  `BI_BITFIELDS` is deferred until measured. (Measured and adopted for verified native 5-6-5
  displays by D-159.)
- Images are stored as bottom-up DIBs, writing row `y` at `(height − 1 − y) × stride` as
  it arrives. Top-down DIBs are not used until verified on Windows 95.
- In 8-bit modes the client builds an identity palette: it realizes the halftone palette,
  reads the system palette, and creates and realizes a logical palette with those
  entries. It sends those entries, and draws PAL8 images with `DIB_PAL_COLORS`.
- Fonts are created with `ANSI_CHARSET`, so windows-1252 works whatever the system code
  page.

**Alternatives.**
- RGB565 by default, closer to the hardware of most 16-bit cards.
- Top-down DIBs, which match the wire order directly.
- Sending the logical halftone entries (v0 D-012).

**Rationale.** Each choice takes the path with the fewest assumptions about Windows 95
drivers: `BI_RGB` needs no masks, and bottom-up DIBs are the original format.
Each alternative is listed as **to verify** in the profile, with the current choice as
the fallback. The identity palette makes index `i` of a PAL8 image display as system entry
`i`, which is exactly the color sent to the server, so dithering and display agree.

## D-036 · 2026-12-05 · Conformance tooling for 1.0

**Decision.**
- `vecasm.py` gains `fx`/`ufx` directives (decimal pixels, rejected unless exact in 1/64),
  `fill8`/`fill16`, and `--list`, which prints each frame's offset, opcode and payload
  length.
- The 1.0 set has 22 vectors. They cover:
  - each handshake direction;
  - version refusal, a newer major, minor negotiation and a wrong magic;
  - fractional coordinates and text rounding;
  - one vector per pixel format;
  - layers, utf-8 text and semantic text, client requests, server and client errors;
  - unknown optional and critical messages;
  - document budget, rule violations, a TLV overrun, a truncated stream and an oversized
    frame.
- The canonical description prints the device positions that §2.4 gives for each text run.
- The `.txt` files are written by hand from PROTOCOL.md, using only the frame lengths
  from `--list`.

**Rationale.** The expected decodings stay independent of the codec, so a codec bug cannot
validate itself (D-017). The `device:` lines turn the rounding rule into something every
client implementation can check against fixed numbers.

## D-037 · 2026-12-05 · Incorporated code versus dependencies

**Decision.** THIRD_PARTY.md separates four categories:
- incorporated code (third-party source in this repository: none);
- external dependencies;
- development tools;
- redistributed runtimes (the OpenWatcom C runtime linked into the Win32 client).

An accepted license, OSI-approved included, permits *use* as a dependency or tool. It does
not by itself permit copying the component's source into the repository. Incorporation
requires a license compatible with MIT for that use, kept notices, and an entry in the
"Incorporated code" section.

**Rationale.** D-025 defined which licenses are acceptable for dependencies. Some of them
(OFL-1.1, Watcom-1.0) allow use and redistribution but are unsuitable for mixing source into
MIT-licensed files. Stating the difference explicitly prevents "it's OSI-approved" from
being read as permission to vendor code.

**Correction (2026-12-12, LIC-1, D-157).** "Incorporated code … none" was true when this decision
was taken and is no longer: the repository now holds vendored zlib, IJG libjpeg 9f and
libjpeg-turbo subsets (D-129, D-148, D-149) and one module derived from libjpeg-turbo
(`sw_pal8_inverse.c`, D-156), all listed under "Incorporated code" in `THIRD_PARTY.md`. The rule
of this decision is unchanged and applies to all of them: incorporation, including selective
reuse and adaptation, needs a licence compatible with MIT for that use, kept notices and an
inventory entry. Copying or adapting GPL or LGPL source remains prohibited (D-018, D-025).

## D-038 · 2026-12-05 · Native clients in three components

**Decision.** Every native client is built from three components (`docs/ARCHITECTURE.md`):

- **`libsplitweb/`**, a portable C89 library for the application protocol: incremental
  decoding, validation, display tree, resource lifecycle and cache accounting;
- a **secure transport layer**, independent of the application protocol and of graphics;
- a **platform backend** (`client-win32/` first) for windows, drawing, fonts, input and
  sockets.

The backend passes bytes between socket, transport and library. The library and the
transport never depend on each other.

**Alternatives.** One monolithic Win32 program, as the original milestone 4 plan implied.
A library that also owns the socket and the cryptography.

**Rationale.**
- The protocol logic is the hardest part to get right, and the same for every platform.
  Written once, portably, it is tested on the development host, and reused by the planned
  DOS, Windows 3.1, X11 and other clients.
- Keeping cryptography out of the protocol library means the transport can be chosen,
  replaced or audited without touching the decoder. The decoder never needs to know
  whether its input was encrypted.
- Keeping the OS out of both makes them testable without Windows.

## D-039 · 2026-12-05 · libsplitweb portability and memory rules

**Decision.** libsplitweb:
- is written in C89;
- makes no OS calls and does no I/O;
- uses a caller-provided allocator and survives every allocation failure;
- uses its own fixed-width types, checked at compile time;
- decodes the wire explicitly, never through native structures, so it is correct on
  little-endian and big-endian hosts;
- uses checked arithmetic on every wire-derived value;
- decodes incrementally from chunks of any size;
- allocates only memory bounded by the session limits (frame buffer, font and image
  tables), plus one arena per document and one block per image.

The test plan covers:
- conformance with the vectors;
- fragmented streams;
- memory limits;
- injected allocation failures;
- malformed and fuzzed input, compared with the Python codec;
- builds with GCC, Clang and OpenWatcom (32-bit and 16-bit);
- a big-endian target under emulation.

**Alternatives.**
- C99 with `stdint.h`: OpenWatcom supports it, but other compilers for the planned
  platforms may not.
- `malloc` directly: it cannot enforce the client's budgets or inject failures.
- Whole-frame decoding only: an `IMAGE_DATA` frame may be as large as `max_message`, and
  a 16-bit client may not afford a second copy of it.

**Rationale.** These rules are what lets one library serve a 486 with 8 MB, a 16-bit DOS
target and a modern machine, and fail safely on hostile or truncated input. Even with
authentication, a compromised or buggy server must not be able to crash the client.

## D-040 · 2026-12-05 · Secure channel boundary in PROTOCOL.md

**Decision.** PROTOCOL.md §6.1 separates the application protocol from the channel that
carries it. Production connections require a secure channel providing:
- authenticated encryption of all application bytes, from the first preamble byte;
- mutual authentication before any application byte is exchanged;
- per-client revocable credentials;
- in-order delivery without replay.

The rules: no early data (0-RTT); no byte reaches the decoder before the channel has
authenticated it; no fallback to another channel. Channel failures are reported by the
channel, not by `ERROR`.

The spec names no cryptographic implementation. The secure channel profile is added
after the security evaluation (D-043).

**Alternatives.**
- Add encryption inside the application protocol, as messages: the preamble and
  capabilities would be exposed, and every message type would need cryptographic rules.
- Name a library in the spec: that would bind every client to it.
- Keep the protocol plaintext and rely on the network: the threat analysis in
  `docs/SECURITY.md` rules this out, since the server holds the user's logged-in
  browser profile.

**Rationale.**
- With the protection below the preamble, protocol negotiation, credentials and input
  events are covered with no special cases.
- The application protocol stays independent: it can be implemented and tested without
  any cryptography, and the channel can change without a protocol version change.

## D-041 · 2026-12-05 · Per-client pre-shared keys; TLS 1.3 PSK-only first

**Decision.**
- Each client gets its own randomly generated 256-bit pre-shared key, with a key id. Keys
  are independent and revocable one by one.
- The first candidate for the secure channel is TLS 1.3 with an external PSK, `psk_ke`
  only, and `TLS_CHACHA20_POLY1305_SHA256`. Early data is disabled and no session tickets
  are issued.
- The cryptographic code ships with the client; the OS's TLS implementation is not used.
- Alternatives (a Noise pattern with a PSK, other reviewed designs) are considered only
  if this candidate fails the evaluation.

**Known limitations, accepted and documented in `docs/SECURITY.md`:**
- no forward secrecy in `psk_ke`; `psk_dhe_ke` with X25519 is evaluated as an option;
- the key id travels in clear;
- legacy clients have no protected key storage.

**Alternatives.**
- Certificates and a PKI: they need signature verification and certificate parsing on a
  486, plus a CA to manage.
- Passwords with a PAKE: the cost and implementation complexity are too high for the
  targets, and it is not available as a TLS 1.3 standard.
- The OS TLS stack (Schannel on Windows 9x): obsolete or absent.

**Rationale.**
- PSK-only TLS 1.3 needs only symmetric primitives (SHA-256, HKDF, ChaCha20-Poly1305),
  which are fast in 32-bit integer code without an FPU or AES hardware.
- It is a standard, widely reviewed protocol, with test suites and server-side
  implementations.
- Per-client keys limit the damage of one lost machine to that machine.

*Amended by D-051: both `psk_ke` and `psk_dhe_ke` are evaluated, and forward secrecy is preferred when it meets the targets.*

*Amended by D-055: Noise with a PSK is evaluated alongside TLS 1.3, after a library survey.*

## D-042 · 2026-12-05 · Development plaintext channel

**Superseded in part by D-140 and D-142 (2026-12-11).** The restriction of plaintext to isolated development no longer applies; PROTOCOL.md §6.1 defines plaintext on a trusted network as the channel of this version.

**Decision.**
- The only channel that exists until the evaluation is complete is the development
  plaintext channel.
- It must be enabled explicitly on both sides: a server command-line option, and a client
  build option plus a configuration setting. It is never selected automatically.
- Its default port is 8091, while the secure channel keeps 8090.
- A plaintext server binds to loopback unless told otherwise, warns on start and on every
  connection, and uses a fresh browser profile, never one with real accounts.

**Alternatives.**
- Plaintext as a silent default during development: it tends to become the production
  setting.
- No plaintext mode at all: protocol debugging with packet captures and the reference
  decoder becomes much harder, and milestone 2.5 would depend on the security evaluation.

**Rationale.** Development needs to inspect the stream, so a plaintext mode is useful. A
separate port, explicit configuration on both sides and no fallback make an accidental
production use unlikely, and visible when it happens.

*Amends D-016*: the bind default stays `127.0.0.1`. Binding a plaintext server to a LAN
address is reserved for isolated test networks.

## D-043 · 2026-12-05 · Security evaluation milestone

**Superseded in part by D-140 and D-142 (2026-12-11).** The rule that no client is used outside an isolated network until the secure channel exists, and the security milestone as a release prerequisite, no longer apply.

**Decision.** A milestone 2.6, after milestone 2.5 and before milestone 4, decides the
production secure channel. It covers library portability (OpenWatcom, C level, 16-bit
prospects), licensing (D-025, D-037), entropy sources on Windows 95/98/ME, key format,
transfer and storage, memory footprint, and handshake and throughput performance on 486,
Pentium and Pentium III machines. It also covers server-side support, and alternatives
only if TLS 1.3 PSK-only fails. No cryptography is implemented and no cryptographic
dependency is added before it. No client is used outside an isolated network until its
outcome is implemented.

**Rationale.** The choice depends on facts that can only be measured: build portability,
code size, and speed on a 486. Measuring before choosing avoids committing the client to a
library that does not fit. Placing the milestone after 2.5 means it can measure inside a
real client build.

*Amended by D-055: the evaluation begins with a library and protocol survey.*

## D-044 · 2026-12-05 · The document cost model is provisional

**Decision.** PROTOCOL.md §9.8 states that document cost units are abstract and
provisional, independent of any client's actual heap use. Each client derives its
`document_budget` from its own measured bytes per unit. Milestone 2.5 measures the Win32
client's real usage and may propose revised constants for a later protocol version.

**Rationale.** The constants (32 per object, 4 per advance) were chosen before any client
existed. Presenting them as provisional prevents clients from treating them as a promise
about memory, and keeps room to correct them with data.

*Amends D-033.*

## D-045 · 2026-12-05 · Text compatibility: advance tables only, bitmap fallback by default

**Decision.**
- Only declared advance tables establish metric compatibility. Family name, size, ascent
  and descent are not evidence of it.
- A run is compatible when its drift is at most 1/2 px and every character has a table
  entry. Only compatible runs may omit advances.
- Without a table, the server sends explicit advances. It may treat a face as compatible
  only under a documented, measured server policy.
- For incompatible runs, **bitmap fallback is the default**: the server should use it
  whenever glyphs would overlap or become illegible.
- Degraded rendering (text drawn with mismatched glyphs) is allowed only if the client
  enables the new feature **DEGRADED_TEXT** (id 5): an explicit client policy, off by
  default in the Win32 profile. The reference codec's feature registry is updated to
  match.

**Alternatives.**
- Let the server choose degraded rendering freely (D-032): a page could become
  illegible with no say from the user.
- A client-side setting not visible to the server: the server could not know which
  policy to apply.

**Rationale.**
- Overlapping or illegible text is worse than a bitmap of the same text. With semantic
  text, a bitmap still keeps the content available.
- Some users will prefer real text despite imperfect spacing, for example on slow links.
  A feature flag lets the client express that preference within the existing
  negotiation.

*Amends D-032.*

## D-046 · 2026-12-05 · Server text positioning model

**Decision.** The server derives character positions from DOMSnapshot text boxes and the
Liberation font files, with no per-character measurement:
- the run origin is the text box origin;
- advances are the face's unhinted `hmtx` widths, at the **effective size**: the computed
  `font-size` truncated to 1/100 px in single precision, then truncated to 1/64 px;
- `letter-spacing`, `word-spacing` and `text-transform` upper/lowercase are applied;
- positions are accumulated in floating point, quantized to 26.6, and the advances sent
  are differences of quantized positions (PROTOCOL.md §2.4, now a SHOULD).

Validation (`docs/m2/README.md`): on the five reference sites, Chromium 159, every clean
line is within 1/32 px of the walker (p95 1/64 px), and text box origins match the walker
exactly. Server positioning accuracy and client font compatibility are separate
questions; the second is measured with Win32 fonts in milestone 2.5.

**Alternatives.**
- The computed size as reported: up to 0.47 px per line.
- Size truncated to 1/64 px only: up to 0.41 px.
- Each advance quantized separately: up to 0.33 px with the right size, 0.89 px without.

**Rationale.** These are the only models that reproduce Chromium within the 26.6
resolution. The size rule is empirical: it fits all 28 sizes observed, but it was not
confirmed in the Chromium source and may change between versions. The validation scripts
(`spikes/m2/`) are therefore kept, to be re-run against each new Chromium version, and the
server should check a sample of runs against the walker at startup or in tests.

*Amended by D-053: the size rule is a version-dependent observation; the validation is re-run whenever the Chromium version changes.*

## D-047 · 2026-12-05 · No hybrid extractor; the walker as a validation tool

**Decision.** DOMSnapshot remains the only extractor for text positions. The hybrid
approach of D-008 (walker positions for text nodes) is not adopted. The JS walker is kept
as a validation and regression tool, and as an optional measurement for runs the model
excludes (D-048).

**Alternatives.** The hybrid, at the walker's cost (37–303 ms per page on the reference
sites, versus 37–185 ms for DOMSnapshot); the walker for every page.

**Rationale.** The threshold for the hybrid was 1 px of drift; the measured maximum is
1/32 px.

## D-048 · 2026-12-05 · Extraction requirements found by the text validation

**Decision.** The milestone 2 extractor must:
1. request `visibility` among the computed styles and drop text boxes that are not
   visible. DOMSnapshot reports text in hidden menus (627 unmatched boxes of 2559 on
   Wikipedia) like visible text;
2. apply the font mapping inside shadow roots and to content inserted after it. On g1,
   links inside a shadow root kept their web font because the mapping used
   `document.querySelectorAll`;
3. not identify runs by geometry alone: carousel slides can be stacked at one position;
4. send as images, or measure with the walker, runs outside the model: combining marks,
   variation selectors and other shaping, fallback fonts, ancestors that scale, rotate or
   skew, small caps, `capitalize`, and justified text. Only small caps (3 runs) and emoji
   with variation selectors (2 runs) occurred on the reference sites.

**Alternatives.** For item 2: a mutation observer plus a stylesheet in each shadow root,
or blocking web fonts and setting the generic families below the DOM. The choice is made
when the extractor is built.

**Rationale.** Each item is an observed failure of the spike, not a hypothetical one.

## D-049 · 2026-12-05 · Headless fingerprint: report only

**Decision.** No fingerprint masking. The findings are documented (`docs/m2/README.md` §5):
with the configured User-Agent of D-007, the `User-Agent` header and `navigator.userAgent`
say `Chrome`, while `Sec-CH-UA` and `navigator.userAgentData` (brands and
`fullVersionList`) still say `HeadlessChrome`, and `navigator.webdriver` is `true`.

**Alternatives.** Setting consistent client-hint metadata; hiding `webdriver`. Either
needs a separate decision.

**Rationale.** The configured UA reduces naive blocking, which was the purpose of D-007,
but the server does not attempt to hide automation. The inconsistency is a known
limitation: sites that compare UA and client hints can detect the server.

*Extended by D-054: headed Chromium under Xvfb does not expose `HeadlessChrome`; `navigator.webdriver` stays `true`.*

## D-050 · 2026-12-05 · Hardware targets and client memory budget

**Decision.** Resource efficiency is an architectural requirement (`ARCHITECTURE.md`
§2.5). Targets: primary Windows 95/98 with 32–128 MiB of RAM, secondary 16 MiB,
experimental 8 MiB or less. CPU baseline: 486 class, no FPU, no hardware cryptography.
The client's total memory, Splitweb included, has a budget by system RAM: 1–2 MiB at
8 MiB, 2–4 at 16, 4–8 at 32, 8–16 at 64, 16–32 at 128. It covers the protocol library,
display tree, image cache, fonts, network buffers, crypto state and platform rendering
resources. No duplicate copies of data and no reliance on swapping. The server adapts
document complexity to the advertised capabilities.

**Alternatives.** A single fixed budget; no budget, relying on the OS.

**Rationale.** The target machines have little RAM and slow disks; swapping makes a
client unusable. The figures are configurable engineering targets, not protocol limits,
and are checked against measurements in milestone 2.5.

## D-051 · 2026-12-05 · Secure transport evaluation targets

**Decision.** Milestone 2.6 evaluates both TLS 1.3 `psk_ke` and `psk_dhe_ke` (X25519),
with ChaCha20-Poly1305 as the primary cipher suite, and prefers forward secrecy if its
cost is acceptable. Targets: steady-state extra RAM ≤ 128 KiB, peak handshake ≤ 256 KiB,
configurable transport buffers, minimal duplication, no swapping, handshake preferably
under 2 s on a 486. Executable size, heap and stack, peak handshake memory, steady-state
memory, throughput, cycles per byte and handshake latency are measured separately. The
TLS 1.3 support of Python 3.13's PSK callbacks is verified, not assumed.

**Alternatives.** `psk_ke` only (D-041's first candidate), accepting no forward secrecy.

**Rationale.** Forward secrecy protects past sessions when a client key leaks, which is
likely on machines without protected storage. Connections are persistent, so a slower
handshake is acceptable; steady-state memory matters more within the D-050 budgets.

*Amends D-041: `psk_dhe_ke` is preferred when it meets the targets.*

## D-052 · 2026-12-05 · Protocol 1.0 is frozen against speculative changes

**Decision.** `PROTOCOL.md` stays at version 1.0. It is changed only when implementation
work demonstrates a concrete ambiguity, defect or limitation. Each such correction is
recorded here first, with the evidence (the input, the implementation behavior, the text
at issue) and the rationale. Wire semantics never change silently. The expected results
in `protocol/vectors/` are never adjusted merely to match an implementation: when an
implementation disagrees with a vector, the specification decides, and the discrepancy
is reported.

**Alternatives.** Keep revising the protocol as ideas arise; freeze completely, including
against demonstrated defects.

**Rationale.** Clients are now being implemented against 1.0. A stable target lets each
implementation be checked against the same specification and vectors, while corrections
backed by evidence keep the specification honest.

## D-053 · 2026-12-05 · Text validation maintenance and extraction metrics

**Decision.**
- The JS walker remains a validation tool (D-047).
- The font size quantization rule of D-046 is treated as an observation about Chromium
  159, not as a Chromium contract.
- The `spikes/m2/` validation scripts are re-run whenever the Chromium version changes,
  and the server relies on its positioning model only for a version that passed.
- Future extraction work measures **native text coverage** (the share of rendered
  characters sent as `TEXT`) and **bitmap fallback rates** (text runs and page area sent
  as images, by cause), not only positioning accuracy.

**Alternatives.** Treat the size rule as stable once validated; measure positioning
accuracy only.

**Rationale.** The rule was inferred from measurements, not from Chromium's source or
documentation, and may change in any release. Positioning accuracy says nothing about how
much text a client actually receives as text: a server that sent everything as images
would be perfectly accurate.

## D-054 · 2026-12-05 · Chromium execution modes: headless and headed under Xvfb

**Decision.** The server is planned to support two execution modes, selected by
configuration: the Chrome Headless Shell (current default of the spikes), and headed
Chromium under Xvfb. No mandatory default is chosen from the fingerprint results alone.
No additional fingerprint masking is implemented (D-049 stands).

Findings (`docs/m2/README.md` §5), Chromium 159.0.8154.6:
- **Headless shell:** client hints (`Sec-CH-UA`, `navigator.userAgentData`) report
  `HeadlessChrome`, also with the D-007 configured User-Agent; the UA string carries the
  full version.
- **Headed under Xvfb:** `HeadlessChrome` is not exposed anywhere. The UA string is the
  reduced form `Chrome/159.0.0.0`, and the brands are Chromium's. The D-007 substitution
  has no effect.
- **Both:** `navigator.webdriver` is `true`, because of the automation connection.

**Alternatives.** Headless only; headed only; selecting headed as the default because it
hides `HeadlessChrome`.

**Rationale.** The modes differ in more than the fingerprint: resource use, rendering
paths and operational needs (an X server) also matter, and are not yet measured. The
choice of a default is left to the server's own measurements. Supporting both keeps the
choice open and gives users an option on sites that block headless browsers.

*Status (D-204): only the headless shell is implemented. Headed Chromium under Xvfb is approved under D-190 as
genuine identification and is being evaluated beside full Chromium running headless; no mode is implemented yet.*

## D-055 · 2026-12-05 · Security evaluation starts with a survey; Noise alongside TLS 1.3

**Decision.** Milestone 2.6 begins with a library and protocol survey (`SECURITY.md`
§6.1). It covers at least wolfSSL, Mbed TLS, BearSSL, and the Noise Protocol Framework
(noise-c, and a Noise layer over Monocypher or TweetNaCl), and it separates complete
secure transport implementations from cryptographic primitive libraries. Each candidate is
assessed for licensing and redistribution under the MIT model, OpenWatcom feasibility and
language level, a 486 without an FPU, PSK authentication and forward secrecy, AEAD
algorithms, code size, RAM and stack, configurable buffers, maturity and maintenance,
security review and conformance vectors, and entropy needs on legacy platforms. Noise
with a PSK is evaluated **alongside** TLS 1.3, not as a fallback. Existing, tested
implementations are preferred; a new handshake or record protocol is not designed. The
memory and performance targets of D-051 are kept. This is planning only: no cryptography
is implemented, no library integrated and no security benchmark run yet.

**Alternatives.** TLS 1.3 first and Noise only if it fails (D-041, D-043 as written);
choosing a library without a survey.

**Rationale.** The size and language level of the available TLS 1.3 implementations are
the main risk on OpenWatcom and a 486. Noise needs much less code for the handshake, at
the cost of a project-defined framing profile. Comparing both on the same criteria
before building anything avoids committing to either on assumptions.

## D-056 · 2026-12-05 · Milestone 2.5 is split into four stages

**Decision.** Milestone 2.5 is done in four stages, each reviewed before the next:
- **2.5a**: protocol framing, decoding and validation (`libsplitweb`);
- **2.5b**: display tree, resource management and memory accounting;
- **2.5c**: minimal Win32 rendering backend and synthetic workload server;
- **2.5d**: Windows 95/98 compatibility, client font metrics, rendering performance and
  resource measurements.

Milestone 2.6 remains the security evaluation. The first test machine is a physical
Pentium III with Windows 98 SE on the development LAN; binaries keep targeting the 486.

**Alternatives.** One milestone for the library and the client.

**Rationale.** Each stage has its own risks and tests, and the decoder can be verified on
its own before anything depends on it.


## D-057 · 2026-12-05 · libsplitweb decoder: pull events, problem callback, two modes

**Decision.** The decoder is a state machine driven by `sw_feed(decoder, bytes, len,
&used)`. Each call consumes input until one event is ready (preamble, message, image
chunk, end of image data, skipped frame, fatal stop) or the input runs out, and returns
the event. Decoded messages are exposed in the decoder structure until the next call.
Protocol problems go to an optional callback as numeric records (code, scope, severity,
parameters); the library holds no message text. There are two modes. In strict mode, for
the client, the first violation stops the decoder in a terminal state that consumes and
counts further input. In checker mode, for tests and tools, every problem is reported and
decoding continues wherever the protocol defines how to resynchronize, matching the
Python `StreamChecker`. Problems found inside a payload are reported only after the whole
payload has decoded, as the reference does.

**Alternatives.** Callbacks for messages (re-entrancy and stack depth inside the
caller's handler); a decoder that needs whole frames (the transport delivers arbitrary
chunks); separate code for the checker (two implementations of the same rules).

**Rationale.** Returning events keeps control in the caller, with no re-entrant calls,
which is what ARCHITECTURE §2.3 requires. Numeric problem records keep text out of the
client binary. One code path for both modes lets the vector descriptions, which list
every problem, test the client's rules.

## D-058 · 2026-12-05 · Stage 2.5a covers the server-to-client direction only

**Decision.** The 2.5a decoder handles what a client receives. The 15 server-to-client
vectors (02, 03, 07–13, 15, 17, 18, 19, 21, 22) are its conformance tests. The 7
client-to-server vectors (01, 04, 05, 06, 14, 16, 20) do not apply to a client decoder.
Messages the client sends are encoded by code that comes with the client in 2.5c.
Receiving a client-to-server message id is a direction violation.

**Alternatives.** A decoder for both directions in the C library.

**Rationale.** Only the server decodes client-to-server streams, and the server is
Python. Decoding them in C would add code to a size-constrained client with no use.

## D-059 · 2026-12-05 · Frame buffer allocated on demand; payloads used in place

**Decision.** A payload that arrives whole within one input chunk is decoded in place,
with no copy and no allocation. A fragmented payload is copied once into a frame buffer.
The buffer is allocated when first needed and grows only to the largest fragmented
payload, never beyond `max_message − 6`. When it grows, the old block is freed before
the new one is allocated, and nothing is copied. `IMAGE_DATA` pixel bytes are never
buffered: they are passed on as chunk events that point into the input. Skipped frames
are discarded as they arrive. Setting `params.reserve` allocates the buffer at
`sw_init`, for a client that fixes all memory at session start. This amends
ARCHITECTURE §2.2, which fixed one `max_message` buffer at session start.

**Alternatives.** Always allocate `max_message` at session start (the original text);
always copy payloads into the buffer.

**Rationale.** Most payloads arrive whole in a network read, so a fixed buffer would be
mostly idle memory on a 4–8 MB machine. Growing without copying keeps the peak at one
block. The reserve option keeps the original behavior available where predictability
matters more than memory.

## D-060 · 2026-12-05 · Checks that need resource tables are deferred to 2.5b

**Decision.** The 2.5a decoder implements every check that needs only constant state.
Checks that need the font table, the image table or the display tree are done in 2.5b,
which builds those tables. They are listed in `libsplitweb/README.md`: font, face and
strike references; image registration, cache budget, chunk offsets and pixel content;
object, parent and visual ids; and the overflow answers. The conformance test removes
the expected problem lines for those checks from each vector's `.txt`, using a fixed
pattern list, and recomputes the problem count. The vectors themselves are not edited.

**Alternatives.** Implement the tables in 2.5a (not in the stage's scope); edit the
expected files (forbidden by D-052).

**Rationale.** The tables are the display tree and resource stages' subject, with their
own memory accounting. Filtering at test time keeps the vectors untouched, and makes
the deferred set explicit and reviewable.

## D-061 · 2026-12-05 · Differences from the Python reference

**Decision.** Where the Python codec differs from PROTOCOL.md, libsplitweb follows the
specification. The differences are recorded, the reference is not changed in 2.5a, and
the differential test normalizes the first two:
1. The Python describer formats quoted text with the session's final charset. The C tool
   uses the charset in force when the frame arrived.
2. The Python checker reports an empty `IMAGE_DATA` chunk only for a registered image.
   libsplitweb reports it always (§9.4: at least 1 byte).
3. With a `REGISTER_IMAGE` whose `data_size` is below `stride × height`, the Python
   checker raises `IndexError` in its pixel check (a defect, found by differential
   testing). libsplitweb reports the size mismatch.
4. Both check object cost totals at `END_DOCUMENT`. Per-object detection needs the
   display tree (2.5b).

**Alternatives.** Reproduce the reference's behavior in C; fix the reference in this
stage.

**Rationale.** The specification takes precedence (D-052). The vectors do not exercise
these cases, so no expected result changes. Fixing the reference is a separate change,
to be reviewed on its own.

*Amended by D-063: items 1 to 3 are fixed in the reference; item 4 is unchanged.*

## D-062 · 2026-12-05 · Toolchain and verification for libsplitweb

**Decision.** The library is built and tested with GCC 15.2 and Clang 21.1.8
(`-std=c89 -pedantic -Wall -Wextra -Werror`), AddressSanitizer and
UndefinedBehaviorSanitizer, and libFuzzer (LLVM 21). It is built for s390x with
`gcc-s390x-linux-gnu` 15.2 and run under `qemu-user` (big-endian). It is built with
OpenWatcom v2, using the `Current-build` snapshot of 2026-12-05 (archive SHA-256
`04dad87fb4193e697cdfb6ad3a32c92c8ea58ae1e4aa2dddddfedd52b25753d5`) installed in the
developer's home directory. Settings are `wcc386 -bt=nt -4r -fpc -ox -za -wx -we`,
`wlink system nt`, and `wcc` in the 16-bit small, compact and large models. 486
compatibility is established from the compiler target and a disassembly check of the
objects, not from running on the Pentium III test machine. The test executable embeds
the vectors, so it runs on the test machine without files.

**Alternatives.** A C99 toolchain baseline; a big-endian check by inspection only; a
release OpenWatcom 1.9 (unmaintained since 2010).

**Rationale.** Each tool covers a different failure class: language level, memory
errors, undefined behavior, unexpected inputs, byte order, and the real target compiler
with its 16-bit `int` and `size_t`. Pinning the snapshot by hash makes the Windows
build reproducible.

## D-063 · 2026-12-05 · Corrections to the Python reference decoder

**Decision.** Three defects of the Python codec (`refclient/splitweb/protocol.py`),
found by differential testing against libsplitweb and listed in D-061, are corrected:
1. **Charset of quoted text.** Each frame records the session charset in force when
   it arrived, and its strings are described with that charset. A HELLO_ACK sets the
   session charset (§6.4) from that point on; it does not reinterpret frames already
   received. Validation already used the charset in force; only the description was
   wrong.
2. **Empty `IMAGE_DATA` chunk.** It is reported whether or not the image is registered
   (§9.4 requires at least 1 byte, without condition). For an unregistered image, the empty
   chunk is reported before the registration problem.
3. **`data_size` different from `stride × height`.** The mismatch is still reported at
   `REGISTER_IMAGE`, but the pixel checks (padding, PAL8 index, RGB555 bit 15) are not
   applied to such an image: its rows have no defined layout. Previously a short image
   raised `IndexError`, and a long one was checked against a wrong layout.

Each fix has a regression test in `refclient/tests/test_vectors.py`
(`ReferenceFixTests`), and each test fails on the previous code. No vector or expected
`.txt` changes: the vectors do not exercise these cases, and all of them still pass.
The differential test no longer normalizes any difference. After the fix, C and Python
descriptions are identical on every input tried: 3 015 mutated vectors and 42 997
corpus-derived inputs, with no Python exception.

**Alternatives.** Keep the reference as is and normalize the differences in the
differential test (D-061); change the C library to match the reference.

**Rationale.** The reference codec defines the expected outputs that implementations
are compared against, so its defects would mislead later tests. The evidence (inputs,
tracebacks and the C behavior per the specification) is in D-061 and the regression
tests. This is a correction of the reference implementation, not a protocol change:
PROTOCOL.md and the wire format are unchanged (D-052).

## D-064 · 2026-12-06 · x86 baseline: 486DX-class CPU with an x87 FPU

**Decision.** The minimum x86 target is a 486DX-class processor. A hardware x87 FPU may be
assumed. The 486SX and other machines without an FPU are no longer mandatory targets.
MMX, SSE, SSE2 and later instruction sets, and hardware cryptography, must not be required.
The wire protocol is unchanged: coordinates remain 26.6 fixed point (D-027), whose purpose
is identical results on every platform. The portable library (libsplitweb) stays
integer-only: its arithmetic is defined by the protocol in integers, its results must be
bit-identical across platforms, and its 16-bit and non-x86 targets keep working. It
therefore keeps running on a CPU without an FPU, which is no longer a requirement.
Backends and tools may use x87 floating point where it is the natural choice. Integer
arithmetic remains preferred where it is natural or faster. Fixed point is not introduced
only to avoid floating point. With OpenWatcom, x86 binaries keep `-4r` (486 instruction
set). Code that uses floating point may be built with `-fp3` (387 instruction set, which
the 486DX's integrated FPU executes). `-fp5` and `-fp6` are not used. The static check of
a binary accepts the 387 instruction set and rejects later x87 additions, MMX and SSE.

**Alternatives.** Keep the FPU-less 486 baseline (every component integer-only, fixed
point wherever arithmetic needs fractions); move to a Pentium baseline.

**Rationale.** The 486SX was the only FPU-less part of the target range, and supporting it
would force fixed-point code into components where floating point is simpler, such as
timing statistics, scaling and future measurement code. Keeping the library integer-only
costs nothing, because its arithmetic is fixed point by protocol. This changes only the
x86 hardware baseline. It adds no x86-specific dependency to the portable library.

*Amends D-050 (CPU baseline), D-056 (binaries target the 486) and D-062 (the floating-point
flag of the 486 build).*

## D-065 · 2026-12-06 · Session layer over the unchanged decoder

**Decision.** Milestone 2.5b adds a session layer to libsplitweb (`sw_session`). It owns
one `sw_decoder` (2.5a, unchanged), feeds it, and applies each event to the font table,
the image table and the document store. It passes the decoder's events through to the
caller and adds the checks that need tables (D-060). Strict and checker modes share all
parsing, storage and protocol checks. They differ only in what a problem does: in strict
mode a violation stops the session, a resource answer becomes a `CLIENT_ERROR` to send,
and data that the protocol tells the receiver to ignore is not scanned. In checker mode
every problem is reported and processing continues. When the session finds a violation
in strict mode, it enters its own terminal state: it consumes and counts further input,
as the decoder does, and does not feed the decoder again. The session reports its
problems for a frame after the decoder's problems for that frame. The test describer
orders the problems of each frame by a fixed rank per problem code, which reproduces
the reference checker's order. The library keeps no text and does not sort.

**Alternatives.** Add the table checks to the decoder (a redesign of the completed
stage); buffer and merge problems inside the library to reproduce the reference order
(code and memory in every client, for the benefit of a test tool); stop the decoder
through a new decoder function (a decoder change with no technical need).

**Rationale.** The decoder is complete and verified on three platforms, so the session
builds on its public interface. Problem order matters only for the canonical text
description, so it is handled by the test tool.

## D-066 · 2026-12-06 · Document store in blocks

**Decision.** A document's display tree is stored as records in a list of blocks, by
default 16 KiB each (a parameter, not an architectural constant). Blocks are allocated
as the document grows. A record never spans two blocks. A record larger than the block
size gets a block of its own, sized for it. Records are variable-length structures with
only 8-, 16- and 32-bit fields and no pointers. Their size is rounded up to a multiple
of 4, so they have the same layout on every platform. Fixed fields are decoded to native
integers. Text and advances are kept in wire encoding and read with the byte readers.
Iteration walks each block from its start up to its used length, then the next block. Every size is
computed with checked 32-bit arithmetic, then checked to fit `size_t` before any
allocation. A record whose block would not fit `size_t` cannot be stored. On a 16-bit
target this happens when a `TEXT` payload comes close to 65 535 bytes. The record is then
handled as an allocation failure of the document (`OUT_OF_MEMORY`, §9.8). The
document keeps what it stored and is marked incomplete. Objects after the first storage
failure in a document are not stored. `BEGIN_DOCUMENT.cost` is checked against the
budget as before, but does not size the storage.

**Alternatives.** One arena sized from the announced cost (ARCHITECTURE §2.2 until now);
an arena sized for the worst ratio of record bytes to cost units; one allocation per
object.

**Rationale.** Record bytes per cost unit range from about 0.8 to 1.0 on the reference
sites, and up to about 2.4 for a rectangle with borders and a clip. One arena sized from
the cost must either reserve the worst case or risk being too small. On 16-bit targets
it could also not exceed 64 KiB. Blocks bound the waste to one partial block, keep the
allocation count low, and fail gracefully at any point. Dropping the objects after the
first failure keeps paint order meaningful: no later object is drawn over a missing one.

*Amends ARCHITECTURE §2.2 and the Win32 profile's single document block.*

## D-067 · 2026-12-06 · Image table, refused images and image sinks

**Decision.**
- **Table.** The image table has a fixed capacity set at session start: `max_images`
  live images, plus 16 entries reserved for refused images. It is one allocation, searched
  linearly with a last-hit cache. An entry holds the id, the size, the bytes received and
  the sink's handle.
- **Refusals.** A `REGISTER_IMAGE` over the `image_cache` budget is refused with
  `CACHE_OVERFLOW`. One the client cannot store (the table is full or the sink fails) is
  refused with `OUT_OF_MEMORY`. Either way the image is kept as a REFUSED entry with no
  storage. Its `IMAGE_DATA` is consumed and ignored, `DRAW_IMAGE` of it draws a
  placeholder, and `FREE_IMAGE` of it or a new `REGISTER_IMAGE` with its id releases the
  entry. When a refusal finds all 16 reserved entries in use, the oldest is released
  and the session records that refusals were forgotten. From then on, in strict mode,
  `IMAGE_DATA` and `FREE_IMAGE` for an unknown image are ignored and reported as
  information, not as violations, for the rest of the session.
- **Sinks.** Pixels are written through an image sink: `create`, `write` and `destroy`.
  `write` receives a span of one row, with its row number and its byte offset in the row.
  The library splits chunks at row ends. The default sink stores one top-down block from
  the session's allocator. A backend sink (for example the Win32 bottom-up DIB) receives
  the same allocator, so all memory stays accounted. A null sink stores nothing and is
  used by the checker tools. `IMAGE_DATA` beyond `data_size` is never written.
- **Pixel checks.** In checker mode, padding, PAL8 indices and RGB555 bit 15 are checked
  as the data streams, with no staging. In strict mode, padding and bit 15 are not
  scanned, because the receiver ignores them (§4.2). PAL8 indices are scanned only when
  the palette has fewer than 256 entries, and an index outside the palette is a
  violation. In both modes the first problem of each kind is recorded as the data
  streams and reported at the end of the `IMAGE_DATA` frame that completes the image,
  as the reference reports it. A strict stop therefore falls at a frame boundary,
  whatever the chunking of the input.

**Alternatives.** Forget refused images at once (a conforming server's data still in
flight would become a violation); keep every refused id (unbounded); release a refused
entry when its data completes (a `FREE_IMAGE` sent before the server read the
`CLIENT_ERROR` would become a violation); synchronize with an extra `PING` after each
refusal (sound only if the server handles client messages in order, which the protocol
does not state); a one-row staging buffer for whole-row callbacks (up to 196 608 bytes
for a 65 535-pixel RGB888 row).

**Rationale.** After a refusal, the server keeps treating the image as registered until it
reads the client's error. Until then it may legitimately send data for it or free it, and
the client cannot know when that has happened. A bounded memory of recent refusals keeps
error detection in the common case. Once that memory overflows, the client gives up
detecting errors about unknown images rather than ever rejecting a conforming stream.
Ignoring such data is harmless. Spans let a backend write rows in any layout without a
staging copy.

*Amends ARCHITECTURE §2.4 (row callback) and the Win32 profile's one-row buffer.*

## D-068 · 2026-12-06 · Memory accounting and limits

**Decision.**
- **Accounting.** All heap memory of the decoder and the session goes through one
  accounting layer over the caller's allocator. That covers the frame buffer, the image
  table, image pixels from the default or a backend sink, document blocks, and the
  temporary id and layer structures. Each allocation is charged its size rounded up
  to a granule, plus a fixed per-block overhead. Both are session parameters that model
  the platform heap (defaults: granule 1, overhead 0).
- **Limits are checked before allocating.** `mem_limit` caps all live charged bytes.
  `doc_bytes_max` caps one document: its blocks, its id set and its layer structures,
  including the old and new tables while a table grows. `image_cache` caps images in
  protocol units (§4.3). `max_images` caps the table.
- **Growth.** While a table grows, the old and new allocations are both live and both
  charged. The frame buffer frees its old block before allocating (D-059). A retained
  previous document stays charged until it is released.
- **Not on the heap.** The `sw_session` structure, with the decoder state and the font
  table, is placed by the caller, and the memory tests count it explicitly.
- **Profiles and allotments.** The per-RAM profiles (ARCHITECTURE §2.5) are split between
  components by configuration. These splits are provisional until measured in 2.5d. The
  library's share of a profile (its allotment) includes its modelled per-block overhead.
  The overhead line of a profile covers only the other components, so nothing is counted
  twice. The 2, 4 and 8 MiB allocator ceilings of the tests are ceilings. They do not
  enlarge the allotment, and memory reserved for components not yet built (rendering,
  network, cryptography, code and the operating system's per-process overhead) stays
  outside it.

**Alternatives.** Count only document and image bytes; check limits after allocating;
leave the overhead out.

**Rationale.** The budgets apply to everything the client holds at once. Peaks come from
overlapping lifetimes: a retained document, table growth, the frame buffer. One charge
function, used by both the library and the tests' capped allocator, makes the library's
limits and the ceilings agree.

## D-069 · 2026-12-06 · Object ids and layers during document construction

**Decision.** While a document is being received, a hash set of object ids
(open addressing, 32-bit keys, doubling at half load) detects duplicate ids and resolves
`visual_id`. A second instance of the same structure maps layer ids to indices in the
document's layer array, so `parent_id` is resolved in constant time. Both are charged to
the document and freed at `END_DOCUMENT`. The layer array (pointers to the layer records,
used for drawing and hit testing) stays with the document and is charged to it.

**Alternatives.** Linear search of the layers (quadratic for documents with many
layers); keeping an id in every record (4 bytes per object, kept after the document
completes).

**Rationale.** The structures cost 4 to 8 bytes per object, and about 6 bytes per layer,
only while the document is being received. A hostile document with thousands of layers
then costs neither quadratic time nor significant memory. The set reuses one small piece
of code.

## D-070 · 2026-12-06 · Client message encoders in milestone 2.5b

**Decision.** libsplitweb includes encoders for every message the client sends: the
client preamble, `HELLO` with its capability TLVs, `NAVIGATE`, `CLICK`, `RESIZE`, `BACK`,
`CLIENT_ERROR`, `PING` and `PONG`. They write into a caller buffer and report the length
needed. They are tested byte for byte against the client-to-server vectors and through
the Python reference decoder.

**Alternatives.** Encoders in the Win32 client in 2.5c (D-058, README until now).

**Rationale.** The session produces the `CLIENT_ERROR` answers, and the encoders are
portable and small. Placing them in the library lets every backend share them and lets
them be tested without a client. ROADMAP already listed them in 2.5b.

*Amends D-058.*

## D-071 · 2026-12-06 · Hit testing and the CLICK point

**Decision.** Hit testing uses the edges the client draws. A device pixel `(c, r)` is
inside a region when `round(x) ≤ c < round(x + w)` and `round(y) ≤ r' < round(y + h)`, where
`r'` is the row mapped through the region's layer (§2.3, §9.6). The `CLICK` point is the
**centre** of the device pixel in document space: `x = 64·c + 32`, and
`y = 64·r_doc + 32`, where `r_doc` is the device row converted to document space through
the layer (`r + sy` for the document, `r` for FIXED, `r + sy − shift` for STICKY). The
point is clamped to the `fx` range. When regions overlap, the topmost hit wins: a region
in the layer with the highest paint order whose screen bounds contain the point, and
within that, the region sent last.

**Alternatives.** The pixel's top-left corner (`64·c`).

**Rationale.** The centre of a pixel that passes the rounded-edge test always lies within
the region's `fx` bounds: `round(x) ≤ c` implies `x ≤ c + ½`, and `c < round(x + w)`
implies `c + ½ ≤ x + w`. The server, replaying the click with exact coordinates, then
lands inside the element the user saw.

## D-072 · 2026-12-06 · Memory workloads derived from the reference extractions

**Decision.** The memory tests use five workload profiles derived from the milestone 0
extractions of the reference sites. A script reduces the git-ignored extraction output to
numbers only: object counts, the distributions of run lengths and href lengths, rectangle
kinds, image dimensions and document height. The profiles are committed. A generator
turns each profile into a 1.0 stream with synthetic text and pixels, behaving as a server
that adapts to the client's limits (§9.8, §10.5). It also produces synthetic boundary and
stress streams, including streams from a server that does not adapt. Generated streams
are build outputs and are not committed. Results are labelled by origin: values measured
from extractions, estimates calculated from them, synthetic streams, and (later) real
protocol streams from the server.

**Alternatives.** Committing captured page content (third-party text and images);
synthetic streams with arbitrary sizes only; waiting for the milestone 2 server.

**Rationale.** No server produces 1.0 streams yet. Profiles carry the dimensions that
determine memory use without any third-party content, and keep the link to the reference
sites explicit.

## D-073 · 2026-12-06 · Retained previous document

**Decision.** The session parameter `keep_previous` selects what happens to the shown
document when a new one begins. With 1, the old document stays drawable until the new
one's `END_DOCUMENT`, so the peak holds two documents. With 0, the old document is freed
at `BEGIN_DOCUMENT` and the new one is drawn as it arrives (§9.1). The provisional
profiles use 0 at 2 MiB and 1 above.

**Alternatives.** Always keep the old document (the Win32 profile until now); never keep
it.

**Rationale.** At 2 MiB, a second document competes with the image cache for the same
memory. Above that, keeping the old page on screen is affordable, and avoids a blank or
partial page during navigation.

## D-074 · 2026-12-06 · Further corrections to the Python reference checker

**Decision.** Two differences between the Python reference checker
(`refclient/splitweb/protocol.py`) and the libsplitweb session, found by differential
testing, are resolved:
1. **Font ids outside 1–64.** A `DEFINE_FONT` whose `font_id` is outside 1–64 is still
   reported, and no longer defines a font: a later `TEXT` with that id is reported as
   using an undefined font. The reference is corrected.
2. **Image row layout.** Rows of an image are laid out with the image's own registered
   format, not the session pixel format, when the two differ (the difference itself is
   reported at `REGISTER_IMAGE`). The reference already did this; libsplitweb is
   corrected, and records the format of each image.

**Alternatives.** For item 1, keep fonts with any id in the checker, which a client with
a 64-entry font table cannot do; or reproduce the reference's behavior in the
library's checker mode only.

**Rationale.** §8.2 limits `font_id` to 1–64, and `TEXT` (§9.3) requires a defined font
id. A receiver that keeps a font it cannot hold would accept runs that no client can
draw. Differences between strict and checker mode are kept to those the protocol
requires (D-065), so the reference changes, not the library.

## D-075 · 2026-12-06 · Rendering helpers

**Decision.** libsplitweb provides backend-independent helpers for drawing and input
(`sw_render.c`), in integer arithmetic, with no allocation:
- **Edges.** A rectangle's device edges are `round(x)` and `round(x + w)` (§2.3), computed
  exactly for every `fx` pair by splitting each value into whole pixels and 1/64
  remainders, so `x + w` never overflows.
- **Saturation.** Other device-space sums (scroll offsets, layer shifts, accumulated
  text origins in pixels) saturate at the `sw_i32` range instead of wrapping. Only
  hostile values reach the limits; text reports it with a flag.
- **Text.** Origins accumulate exactly in `fx` (§2.4), and device advances are
  differences of rounded origins. An `IMPLICIT` run takes its advances from the matched
  strike's table, by byte (table 1) or by UTF-8 code point (table 2, binary search); a
  missing entry gives advance 0 and a flag.
- **Vertical extents.** A record's rows are its bounds, within its clip, and serve to
  skip records outside the viewport. The protocol bounds no glyph (§2.4 gives only the
  client font's cell, which glyphs may exceed), so a `TEXT` record without a clip is
  never skipped on an estimate: its rows are unbounded. A backend that knows its own
  font metrics passes them to `sw_text_rows`, which gives the rows they reach. The
  library keeps no font metrics of its own.
- **Layers.** The offset from rounded document y to screen y follows §9.6. A layer of an
  undefined mode (accepted in checker mode only) scrolls like the document.
- **Hit testing.** As D-071, with two refinements. A region's clip, if any, also limits
  its hits, as it limits what the user sees. §9.6 gives priority to the topmost layer
  whose bounds contain the point, but the protocol does not say which parts of a layer
  are transparent. The client therefore treats a layer as covering the point only where
  it draws something opaque (a filled `RECT` or a `DRAW_IMAGE`; colors and images are
  opaque, §9.2, §4) or has a region. Elsewhere the click passes to the next layer down,
  and finally to the document. Within the layer that takes the point, the last region
  sent wins; if only opaque records cover it, nothing is hit. Borders, text and the
  cases a browser decides with properties the protocol does not carry (for example
  `pointer-events`) are not modelled: a click on a border or on text in a layer with no
  fill beneath can reach a region drawn under the layer.

**Alternatives.** Floating-point positions (permitted on the 486DX baseline, D-064,
but neither exact nor needed); per-character rounding of advances (accumulates error,
§2.4); a fixed text extent such as 2 em above and 1 em below the baseline (a guess that
could drop visible text); a layer that blocks the whole of its bounds (a transparent or
partly occupied layer, such as a wide fixed bar with a few buttons, would hide visible
links beneath); a layer that never blocks (a click on a fixed header's background would
reach a link hidden under it).

**Rationale.** Integer arithmetic is exact, deterministic across platforms and cheap on
a 486. Skipping text only on bounds that are known keeps visible text from being dropped;
the backend can tighten them with real metrics. For hit testing, the opaque records of a
layer are what the user sees covering the document, so the rule follows the drawing
without modelling the browser's hit testing. It needs one pass over the records and no
allocation.

## D-076 · 2026-12-06 · Frame buffer growth stays exact

**Decision.** The decoder keeps its frame buffer policy unchanged: a payload that is not
wholly in one input is copied into a buffer grown on demand to exactly the announced
length, at most `max_message − 6`. The capacity is kept for later messages, and the old
buffer is freed before the larger one is allocated. Complete payloads and `IMAGE_DATA`
never use the buffer. `params.reserve` still allocates the buffer at `sw_init`, for
deterministic tests. No growth increment or other allocation policy is added.

**Alternatives.** A hybrid policy: an initial capacity and fixed growth increments of
1 or 4 KiB, rounding the required capacity up; full preallocation for every client.

**Rationale.** Measured on the Linux host with the decoder alone, over the five-site
workload sequence (D-072) at the 4 MiB profile settings, the buffer is needed for
frames of at most 446 bytes. Exact growth makes 15–94 allocations over the five pages
(94 with 1-byte reads, 64 with 1460-byte reads, 15 with 8 KiB reads) and holds 350–446
bytes. A 1 KiB increment would make one allocation and hold 1024 bytes; 4 KiB, one
and 4096; full preallocation, one and 65 530. Freeing before growing is safe because
growth happens only on the first byte of a buffered payload, when nothing in the buffer
is pending, and data passed with an event is valid only until the next call; the
measured allocator peak equals the buffer peak. The saving of a hybrid policy, a few
dozen small allocations per five pages, does not justify a new parameter. It is to be
reconsidered only if measurements show allocation cost or heap fragmentation to matter.

## D-077 · 2026-12-06 · Text advances in pieces

**Decision.** libsplitweb adds a text cursor (`sw_text_begin`, `sw_text_next`) that
returns the device advances of a `TEXT` record in pieces of a caller-chosen size, with
the device x of each piece's first character. It accumulates origins exactly as
`sw_text_dx` does, which is now a wrapper over it. The pieces together equal
`sw_text_dx` exactly; a test checks every piece size on explicit, WIDE, saturating and
IMPLICIT runs.

**Alternatives.** A scratch array of `char_count` values in the backend, sized from
`max_message` (about 87 KiB with explicit advances at 64 KiB, about 256 KiB with
IMPLICIT runs); a function taking a start index (quadratic for long runs).

**Rationale.** A Win32 client draws text in pieces anyway (bounded `ExtTextOut` length,
16-bit coordinates on Windows 9x, horizontal culling). A cursor keeps its buffer at a
few hundred bytes with linear work, with no change to existing behavior.

## D-078 · 2026-12-06 · Milestone 2.5c in three phases; the browser interface

**Decision.** Milestone 2.5c is implemented in three phases, reviewed at the end of
each, with one acceptance for the milestone:
- **A**: the native browser window and address bar, navigation among local stream
  fixtures, GDI rendering, scrolling, layers, hit testing, screenshots and a basic
  physical validation;
- **B**: the transport interface, the explicit plaintext development transport,
  Winsock 1.1, the synthetic workload server, and navigation and interaction with
  protocol 1.0 messages;
- **C**: the protocol 1.1 navigation controls and downloads (D-080, D-081), the save
  dialog, progress and cancellation, with synthetic file-transfer tests.

Real Chromium navigation and downloads belong to the server (milestone 2). The client
window has three parts built from USER32 controls only (`BUTTON`, `EDIT`, `STATIC`): a
toolbar (Back, Forward, Reload, Stop, the address bar, Go), the **viewport**, a separate
child window that holds the document, and a status strip with a download area. Every
document coordinate (VIEWPORT capability, scrolling, clipping, layers, hit testing,
invalidation) is relative to the viewport's client area, never to the main window.

Address bar:
- An address is at most **2 048 bytes** after conversion. A longer one is rejected with
  a message, never truncated. The control's own limit is set far above it, and text that
  reaches the control's limit is treated as too long.
- `NAVIGATE.url` is in the session charset (§10.2), windows-1252 for this client. The
  text is converted from the system ANSI code page to windows-1252; leading and trailing
  spaces are removed. An address containing a character that windows-1252 cannot
  represent, a byte that windows-1252 leaves undefined (0x81, 0x8D, 0x8F, 0x90, 0x9D) or
  a control character is rejected with a message, never replaced. When the system code
  page is windows-1252 no conversion is needed.
- The address shown after a document arrives is `BEGIN_DOCUMENT.url` (ASCII), unless
  the user is editing the address bar.

The SplitWeb server endpoint (address, port, channel) is client configuration in the
INI file. It is never entered in or shown by the address bar, which holds only website
URLs. The client never fetches a website itself. Navigation history belongs to the
server's browser: the client keeps none.

**Local fixture mode** (phase A, and kept for tests): an INI section maps URLs to local
stream files. The window title and the status strip always say that a local fixture is
shown. An address without a mapping is reported as such. A link click loads a fixture
only if its href is mapped; otherwise the encoded `CLICK` is logged. Back and Forward are
disabled in this mode; Reload replays the fixture and Stop stops reading it.

**Alternatives.** A display-list viewer without browser controls until milestone 4;
separate milestones for local rendering, networking and downloads; the common controls
library (`comctl32`) for a toolbar, status bar and progress bar.

**Rationale.** Splitweb is meant to become a usable browser, so the window is laid out
for navigation and downloads from the start, while each phase stays testable alone.
USER32 controls exist on every Windows 95 installation and cost little. A separate
viewport window keeps the browser controls out of every document coordinate.

*Amends D-056 (the content of stage 2.5c).*

## D-079 · 2026-12-06 · Win32 rendering: bands, fonts, images and panning

**Decision.**
- **Bands.** The viewport is drawn through one compatible bitmap of the screen width and
  a band height chosen so that the bitmap stays within a **drawing-buffer cap** per
  memory profile: provisionally 64 KiB (2 MiB profile), 256 KiB (4 MiB), 1 MiB (8 MiB),
  2 MiB (16 MiB) and 4 MiB (32 MiB). A band as tall as the viewport is a full back
  buffer. `WM_PAINT` draws only the update rectangle, band by band, each band then
  copied to the screen. Full repainting is the correctness baseline and stays available
  as a fallback; `ScrollWindowEx` with invalidation of fixed and sticky layer content,
  at its old and new positions, is added only after basic rendering works.
- **Fills** use `ExtTextOut` with `ETO_OPAQUE` and the background color: no brushes are
  created. Borders are filled strips; dashed and dotted borders are drawn solid.
- **Text** is drawn with `ExtTextOutA` in pieces of at most 256 characters through the
  text cursor (D-077), each at its own rounded origin. Pieces wholly outside the viewport,
  with a margin for overhang, are skipped.
- **Fonts.** The client declares a fixed table of 12 faces (Arial, Times New Roman and
  Courier New in four styles each, SCALABLE, windows-1252, no advance tables until
  milestone 2.5d), omitting faces not installed. An `HFONT` is created on the first
  draw of a font id and deleted at the end of the session.
- **Images** are stored by the client's image sink as bottom-up DIBs written at their
  final place, one block per image, with no `HBITMAP` and no second copy (D-067).
- **Horizontal panning.** When the viewport is narrower than the document, the whole
  drawing, layers included, is shifted by a local horizontal offset. Hit testing adds
  the same offset to the pointer column. Layer mapping is unchanged (§9.6: horizontal
  positions never scroll in 1.0), and no protocol message carries the offset.
- **Deferred:** the identity palette for 8-bit displays and a custom hand cursor, unless
  hardware observations show a need. PAL8 images are drawn with their palette as RGB
  colors.
  *Superseded in part by D-095: the client shows a hand cursor over links.*

**Alternatives.** A full-window back buffer in every profile (438 to 1 750 KiB at
800×560, beyond the 2 MiB profile once the secure transport is counted); direct drawing
to the window (flicker); a brush per color or a brush cache.

**Rationale.** The measured 2.5b peaks leave about 1 000 KiB at the 2 MiB profile for
everything outside the library, including code, fonts, network buffers and the secure
transport. A band bounds the drawing buffer at any screen size, and a band as tall as the
viewport is the same code. `ETO_OPAQUE` fills are the cheapest solid fill available on
Windows 95 and create no GDI objects.

*Amends the Win32 profile (one compatible bitmap the size of the client area; every
scroll repaints the whole client area).*

## D-080 · 2026-12-06 · Protocol 1.1: a requirement-driven extension

**Decision.** Protocol 1.0 is extended to **1.1** under the minor-version rules of §6.2,
for two requirements of a usable browser that 1.0 cannot meet:
- **NAVIGATION_CONTROLS** (a feature): the client requests `FORWARD`, `RELOAD` and
  `STOP`. 1.0 offers only `NAVIGATE` and `BACK`.
- **DOWNLOADS** (a feature): server-mediated file downloads, multiplexed on the existing
  connection with byte credits granted by the client, one outstanding download per
  session, 64-bit sizes and offsets, in six messages (offer, accept, credit, cancel,
  data, end). 1.0 has no way to transfer a file, and images are not one.

Every new message is guarded by its feature. A peer never sends a message of a feature
the session has not enabled. Peers that negotiate 1.0 are unaffected. The message
definitions, state transitions (including `STOP` against document frames already in
flight, and cancellation races), validation rules and compatibility behavior are
written in `PROTOCOL.md` and the vectors, and reviewed, **before** any implementation of
1.1. 64-bit fields are handled in the portable library with 32-bit halves (`sw_wide`),
in C89. Nothing else in the protocol is redesigned.

**Alternatives.** Keep 1.0 frozen and emulate the controls (Reload as `NAVIGATE` of the
current URL changes history; Forward and Stop have no equivalent); downloads over a
separate connection (a second secure channel and handshake per client, and a binding of
the two connections); downloads as images.

**Rationale.** D-052 froze 1.0 against speculative changes, so that implementations
have a stable target; it allowed corrections backed by evidence. These additions are
neither speculative nor corrections: they come from requirements of the product that
the frozen version cannot satisfy, and the version rules of §6.2 exist for exactly this
kind of addition. Features keep 1.0 implementations valid.

*Amends D-052: a requirement-driven extension through a minor version is permitted when
it is recorded as a decision and approved before the specification is changed.*

## D-081 · 2026-12-06 · Server-mediated downloads

**Decision.** The principles that the protocol 1.1 specification of downloads must
follow:
- **Server side.** The server's browser obtains the file, with the session's cookies,
  authentication and redirects. The server spools it within a bounded quota, sends it
  in chunks no larger than the client's `max_message` allows and its memory profile
  suits, gives interactive messages priority, and bounds the data it queues. The legacy
  client never speaks HTTP or HTTPS.
- **Flow control.** The client grants byte credits, and grants more only after the bytes
  have been written to disk. Credits, offsets, sizes and received counts use checked
  arithmetic, and data already granted or in transit is accounted for. Multiplexing
  shares one TCP stream: it bounds how long a document can wait behind download data,
  but does not remove TCP head-of-line blocking.
- **Memory.** No buffer proportional to the file: bytes go from the transport's input
  to the file in small synchronous writes. The memory that remains (socket buffers,
  transport queues, protocol and download state, operating system file caching) is
  accounted for separately and is not claimed to be zero.
- **Files.** Server filenames are untrusted suggestions, sanitized to a valid Windows 9x
  name; the user chooses the destination and confirms overwriting. Data is written to a
  new partial file that never overwrites an existing one. An existing destination is
  replaced only when the download is complete, and never deleted before replacement is
  assured; where Windows 9x offers no safe replacement, the partial file is kept and the
  problem reported. Only partial files created by the current download are ever deleted:
  on user cancellation it is removed where possible; on failure it is kept and reported
  as incomplete. Downloaded files are never opened or executed. No resume.
- **Limits.** One download at a time. The Win32 client refuses files of 4 GiB or more,
  checked cumulatively when the size is not announced. The final length is checked
  against the announced size, if any, and against the terminal message.
- **States.** Offer, acceptance, refusal, cancellation, completion, write failure and
  connection loss have bounded, unambiguous transitions. A completion or failure that
  crosses a cancellation is a valid end, and data of a finished or cancelled download is
  never taken for a new one.
- **Responsiveness.** No worker threads or asynchronous disk I/O unless measurements
  show a need. The save dialog is never opened from inside the decoder loop.

Downloads are independent of documents and navigation: a download continues across
document replacement.

**Alternatives.** A separate connection for transfers (D-080); downloads stored in the
image cache; HTTP in the client.

**Rationale.** The server already holds the browser session, so it is the only place
that can fetch a file the way the page would. Credits let documents keep flowing while
the disk or the user is slow, and bound what is in flight without a client buffer.

## D-082 · 2026-12-06 · Win32 client: narrow bands and screen read-back in tests

**Decision.**
- **Narrow bands.** When the drawing-buffer cap (D-079) holds fewer than 16 rows of the
  screen width, the band is 16 rows tall and narrower than the screen, its width
  rounded down to a multiple of 8 pixels (at least 64). `WM_PAINT` and the test
  screenshots tile the update rectangle horizontally as well as vertically. At 32 bits
  per pixel on a 1280-pixel screen, the 64 KiB cap of the 2 MiB profile gives a
  1024 × 16 band instead of a 1280 × 16 band of 80 KiB.
- **Screen read-back.** The test mode's window checks (`wshot`, `compare`) first test
  whether the display can be read back: a viewport pixel is written, read and
  restored. Where it cannot, the checks are logged as skipped, counted in the result
  line, and are not failures. Rendering is then verified on offscreen screenshots of
  the same drawing code, checked against the expected pixels of the generated scenes.

**Alternatives.** A band of the screen width whatever the cap (exceeds the cap at small
caps and wide screens); a minimum band height below 16 rows (more GDI calls per paint
for each record drawn); failing the window checks on such displays (the display driver
of the physical test machine reads back black from `GetPixel` and no drawn content
through `BitBlt` from the screen, so every comparison failed though the window was
visible and in the foreground).

**Rationale.** The cap is the memory bound promised by the profile and holds at every
screen width. Screenshots taken through bands of 1280 × 204, 1024 × 16 and 256 × 16
pixels on the physical test machine are byte-identical, which also checks text and
images crossing band edges in both directions. Comparison of the window with the
offscreen rendering remains available on displays that can be read back; the paths it
would cover, the final copy to the window and later `ScrollWindowEx`, need another
check where it is not.

## D-083 · 2026-12-06 · Win32 client: scrolling by copy, and its check

**Decision.**
- **Scrolling by copy.** A scroll or pan of less than a viewport moves the window's
  pixels with `ScrollWindowEx` (`SW_INVALIDATE`) and repaints only what the copy cannot
  make right: the uncovered strip, and every drawn record whose layer does not move by the
  scroll distance (FIXED, or STICKY while it sticks), both where its moved copy landed
  and where it now belongs, each as a full-width row span. Text rows include the margins
  of the font metrics used for culling. Pending invalid areas are painted at their old
  position before the copy, which does not move the update region. Full repainting
  remains available (test command `scrollmode full`) and is used for moves of a
  viewport or more.
- **Painting by rectangles.** `WM_PAINT` draws each rectangle of the update region (up
  to 8, from `GetUpdateRgn` and `GetRegionData`) rather than their bounding box: after a
  copy, the uncovered strip and a fixed header lie at opposite edges.
- **Shadow check.** In test mode, `shadow` keeps a bitmap of the viewport's size that
  receives every copy `WM_PAINT` makes to the window and is moved with `ScrollDC`
  whenever the window is scrolled. Where the screen cannot be read back (D-082), window
  checks compare this shadow with an offscreen rendering. The shadow starts magenta, so
  any area no paint reached shows as a difference.

**Alternatives.** Invalidating whole layers by their bounds (layer bounds do not clip
their content); repainting the bounding box of the update region; checking the copy
only on displays that can be read back.

**Rationale.** On the physical test machine (Pentium III, 640 × 400 viewport, 32 bits per
pixel), scrolling the layers scene by 13 rows took 0.35 ms by copy against 5.3 ms by
full repaint; the synthetic site workload, 2.3 to 3.3 ms against 6.9 ms. Before painting
by rectangles, a downward copy cost as much as a full repaint, because the strip and
the header made a bounding box of the whole viewport. The shadow checks the client's own
logic (what it invalidates, paints and copies) against the same rendering code; it does
not check the display driver's copy on the screen, which only a display that can be read
back, or an observer, can confirm.

## D-084 · 2026-12-06 · Win32 client: records of a paint found once

**Decision.** Each paint rectangle first walks the document once and lists, in paint
order, the drawn records whose rows (text with its font margins, at its layer's offset)
reach the rectangle; its bands then draw only that list. The list holds up to 1 024
records (4 KiB of static pointers); a paint that would need more walks the whole
document in every band, as before. Offscreen test renderings keep walking the whole
document, so window checks compare the two paths.

**Alternatives.** A spatial index of the document (memory per document, built at
`END_DOCUMENT`); taller bands (the cap is the profile's memory bound, D-079).

**Rationale.** Under the 2 MiB profile the 64 KiB band is 16 rows tall, and a 400-row
paint is 25 bands. On the physical test machine a full repaint of the densest synthetic
workload page walked about 2 400 records per band, 59 770 culled per paint, and took 29 ms;
with the list it culls 3 850 and takes 4.7 ms. A walk of the whole document per paint
remains, about 2 to 3 ms for the densest page; an index would remove it, and is left
until a measurement on slower hardware asks for it.

## D-085 · 2026-12-06 · Win32 client: addresses without a scheme, fixture URLs, page fixture

**Decision.**
- **Addresses without a scheme.** An address typed without a scheme (`name://` with RFC
  3986 scheme characters) is accepted. In network mode the client sends it in `NAVIGATE`
  as typed, after the D-078 conversion; the server adds the scheme (PROTOCOL.md §10.2),
  trying `https://` first and leaving redirects and any fallback to `http://` to the
  browser engine. An address with an explicit scheme is sent unchanged. Path, query and
  fragment are never altered. The client never contacts a website itself. In local
  fixture mode the same order is applied to the fixture table: an exact match, then
  `https://` + address, then `http://` + address.
- **Fixture URLs.** Each scene fixture's `BEGIN_DOCUMENT` carries the URL the INI file
  maps to it, so the address bar shows that URL after loading and Reload opens the same
  fixture. (The generator previously gave every scene `http://scene.invalid/`.) The
  multi-document workload streams keep the per-site URLs of their documents.
- **Page fixture.** `S09.BIN` (`http://scene.invalid/page`) is a synthetic web page
  for visual and usability checks: header, a STICKY navigation bar, headings,
  paragraphs, pictures, a sidebar, links to the other fixtures and a footer. Its text
  advances come from fonts metric-compatible with Arial and Times New Roman (the
  Liberation fonts, already a recorded tool dependency) read from their TrueType tables.
- **Workload appearance.** The 2.5b workload generator places objects for counts, sizes
  and cost only. In dense profiles its text runs overlap in a diagonal column (wikipedia:
  one run every 6.9 rows, x advancing one pixel per object, fonts of 11 to 21 px). The
  client draws these streams as sent; the generator and its profiles are unchanged, so
  the 2.5b and 2.5c measurements stay comparable, and the behaviour is documented in the
  generator.

**Alternatives.** Adding `https://` in the client (the protocol leaves the scheme to the
server, which can fall back); laying out the workload text legibly (would change the
streams the recorded measurements used); replaying extracted site content (not
synthetic, and copyrighted).

**Rationale.** The server holds the browser engine, so it is the only place that can
choose between schemes and follow redirects. A fixture that advertises another URL made
the address bar and Reload disagree. The workloads measure memory and drawing load; a
legible page is a separate need, met by one small fixture.

## D-086 · 2026-12-06 · Win32 client: network mode over the development plaintext channel

**Decision.**
- **Transport interface.** The client reaches the server through `sww_transport`
  (`client-win32/src/sw_win.h`): open, read, write, close and a window-message handler,
  delivering an ordered, reliable byte stream. Phase B implements it once, for the
  development plaintext channel (PROTOCOL.md §6.1) over Winsock 1.1. The secure channel of
  milestone 2.6 implements the same interface and hands the layers above only
  authenticated plaintext; nothing above the interface knows which channel it uses.
- **Selection.** `[network]` in the INI file: `transport=plaintext` with `server`, `port`
  (default 8091) and an optional `home` address. Without the section the client is in
  local fixture mode, unchanged. Any other `transport` value leaves the client without a
  connection, with an error in the status strip; there is no fallback. The plaintext code
  is compiled into the one executable rather than behind a build option, and in network
  mode the window title and status strip always say "development plaintext (not
  encrypted)". (Amended by D-123: a permanent "Unencrypted connection"
  indicator beside the status strip replaces the title prefix.) The server must be started with `--plaintext` too, so the channel is
  enabled explicitly at both ends.
- **Winsock 1.1, loaded at run time.** `WSOCK32.DLL` is loaded with `LoadLibraryA` in
  network mode only, and 14 Windows Sockets 1.1 functions are resolved with
  `GetProcAddress`, so that the program still starts, in local fixture mode, on a
  Windows 95 installation without TCP/IP. The socket is non-blocking and driven by
  `WSAAsyncSelect` (`FD_CONNECT`, `FD_READ`, `FD_WRITE`, `FD_CLOSE`) on the window thread;
  the server's name, if not a dotted address, is looked up with `WSAAsyncGetHostByName`.
  No threads. The client never resolves or contacts a website.
- **Bounded work per message.** Input goes through one 4 KiB buffer (shared with fixture
  input), one `recv` at a time, decoded in place; one call reads at most 16 KiB and then
  returns to the message loop, resuming through a 1 ms timer. If user input is waiting
  (`GetQueueStatus(QS_INPUT)`), the call yields once to it first. Client frames are
  encoded directly into one 8 KiB output buffer; a partial `send` resumes on `FD_WRITE`.
  Back-pressure: no input is read while the output buffer has less than 1 KiB free,
  because decoding can produce answers (`CLIENT_ERROR`, `PONG`).
- **Connection behaviour.** The first navigation connects; each connection is a new
  session (preamble, `HELLO`, `HELLO_ACK`), and a navigation made while connecting waits
  for `HELLO_ACK`. Connection and handshake together time out after 15 s. With the
  `ping_interval` of `HELLO_ACK`, the client sends `PING` after an interval without
  sending, and closes after three intervals without receiving. When the server closes,
  what it sent before is still read, within 5 s. A refusing preamble, a fatal `ERROR`, a
  protocol violation (after its `CLIENT_ERROR`), a lost connection and a timeout all close
  the connection with the reason in the status strip. The last document stays shown;
  there is no automatic reconnection, and the next navigation opens a new session.
- **Capabilities.** `VIEWPORT` from the viewport window; `PIXEL_FORMATS` PAL8 (with the
  stand-in palette, D-079) under the 2 MiB profile or on a display of 8 bits or fewer,
  RGB555 otherwise; `LIMITS` from the memory profile (`max_message`, `image_cache`,
  `document_budget`); the 12 `FONT` entries of phase A; `FEATURES` STICKY_LAYERS and
  IMAGE_STRETCH. Not offered: RGB888 (the phase A image path stores 16 bits per pixel,
  and RGB888 doubles the cache charge of each image), IMPLICIT_ADVANCES (the client has
  no advance tables yet; 2.5d) and the second charset.
- **Viewport width and RESIZE.** The decoder checks a document's width against the
  widest width declared in the session (`HELLO` or a later `RESIZE`), because a document
  laid out for an earlier, wider viewport may still arrive after a `RESIZE` that narrows
  it. `RESIZE` is sent 300 ms after the window stops changing size.
- **Browser integration.** Enter and Go send `NAVIGATE` with the address as typed (D-078,
  D-085); the address bar then shows the URL of each `BEGIN_DOCUMENT`, which Esc
  restores. A click on a region sends `CLICK`; the server follows the link. Back sends
  `BACK` and is enabled once a document has arrived; the history is the server's.
  Forward, Reload, Stop and F8 are disabled in network mode until protocol 1.1 (phase C)
  and keep their local fixture behaviour.
- **Progressive redraw.** In network mode a document in progress is redrawn at most
  every 300 ms, and at once when it ends. Redrawing after every read, as local fixture
  mode does after every 4 KiB, made about 3 000 full repaints of one 2 MB workload
  received in 113-byte pieces, and delayed the window's timers by up to 1 s on the test
  machine.
- **Synthetic server** (`tools/synthetic/server.py`). Development plaintext only, on
  127.0.0.1 unless another address is given; serves the scenes, the page S09, the 2.5b
  workloads and a test page that closes the connection inside a document, each built per
  session from what the client negotiated (format and palette, faces, features, limits,
  `max_message`, image cache with `FREE_IMAGE`, budget truncation, width clamp). It keeps
  the history and hit-tests `CLICK`. It does not lay out: a page wider than the viewport
  is clamped (`WIDTH_CLAMPED`), so its right part cannot be reached.

**Alternatives.** Blocking sockets on a second thread (the client has no threads, and the
library and GDI state would need locking); polling with `select` on a timer (latency and
idle work); importing `WSOCK32.DLL` (the program would not start without TCP/IP);
reading until `WSAEWOULDBLOCK` in one call (unbounded); automatic reconnection (hides
failures and can loop against a refusing server); a separate build for the plaintext
channel (two executables to test on the hardware; 2.6 can still exclude the channel from
release builds); redrawing after every read (measured above).

**Rationale.** The interface keeps the channel replaceable without touching decoding,
drawing or the browser window. Message-driven sockets on the window thread keep all state
single-threaded and leave the message loop in control of how much work one message does;
yielding to waiting input and bounding each call keep the window responsive on slow
links. Reporting every failure and never falling back keeps the security property of
§6.1: the plaintext channel is used only when both ends were told to use it.

## D-087 · 2026-12-06 · Protocol 1.1 specification: navigation controls and downloads

**Decision.** `PROTOCOL.md` becomes version 1.1, which specifies D-080 and D-081 without
changing anything defined in 1.0:
- **Negotiation.** Features 6 NAVIGATION_CONTROLS and 7 DOWNLOADS, independent of each
  other. A client lists a 1.1 feature in `HELLO` only after a server preamble that
  negotiates minor ≥ 1, so a client that wants 1.1 sends `HELLO` after the server
  preamble rather than with its own. A server never enables a feature the client did not
  offer or one defined after the negotiated version. A client closes a connection whose
  server preamble accepts a minor higher than the one it sent. A message of a feature
  that is not enabled is a `PROTOCOL_VIOLATION`. No new error codes, TLV types or limits;
  a `u64` primitive type.
- **Opcodes**, all critical, in the existing ranges: `FORWARD` 0x0107, `RELOAD` 0x0108,
  `STOP` 0x0109, `DOWNLOAD_ACCEPT` 0x010A, `DOWNLOAD_CREDIT` 0x010B, `DOWNLOAD_CANCEL`
  0x010C; `DOWNLOAD_OFFER` 0x0205, `DOWNLOAD_DATA` 0x0206, `DOWNLOAD_END` 0x0207.
- **Navigation.** No history-state message and no navigation identifiers. `FORWARD`
  mirrors `BACK`, which keeps its 1.0 meaning: both are ignored without an entry.
  `RELOAD` reloads the entry of the latest document sent. `STOP` abandons unanswered
  requests; a document already begun is always completed, and one document of the
  current state follows only if it differs from the last one sent. The URL shown as
  current is always that of the document shown. Navigation never affects a download.
- **Downloads.** One open download, from offer to end; every offer, also a declined one,
  is closed by exactly one `DOWNLOAD_END`; ids increase and are never reused. Server
  download messages appear only between documents. `DOWNLOAD_DATA` carries a 64-bit
  offset and is streamed through the decoder as chunk events, like `IMAGE_DATA`, with no
  frame-sized buffer, and independently of the image cache. The client's `max_size` in
  `DOWNLOAD_ACCEPT` bounds a file of unknown size: the server stops at it with TOO_LARGE,
  so a transfer cannot stall waiting for credit.
- **Flow control.** G (credits granted) and R (bytes sent), 64-bit and exact: R ≤ G,
  G − R ≤ 2³² − 1. Only the initial credit is not backed by stored data. The server
  builds a data frame only when no interactive frame is waiting, and should send at most
  8 KiB of data per frame.
- **Races.** In CANCELLING every `DOWNLOAD_END` status is a valid end, and data that
  arrives is checked and discarded. Client messages for a closed download are ignored by
  the server. `total` equals the bytes received in every state.
- **Win32 client.** Initial credit 16 KiB, topped up after each 8 KiB written;
  `max_size` 2³² − 1, and a known size above it is declined without a dialog. Every
  offer opens the Save dialog; the suggested name is only its default, cleaned by the
  rules in `docs/clients/win32.md` (implemented in Splitweb, not taken from another
  project). The server keeps an unanswered offer open for at least 5 minutes. An
  existing destination is replaced by moving it aside to a unique name, moving the
  partial file into place and deleting the old file; a failed step is undone where
  possible, and the partial file is kept and reported. `MoveFileEx` is exported by
  Windows 95 and 98 but not implemented there, and `ReplaceFile` does not exist, so
  `MoveFile`, which fails when the target exists, is the only primitive used.
- **Security.** The server does not inspect downloaded content (`docs/SECURITY.md` §7).

**Alternatives.** `HELLO` sent with the preamble, with 1.0 servers required to ignore
unknown feature ids (the frozen 1.0 checker reports them, and §6.2 forbids using later
definitions in a 1.0 session); an optional history-state message (deferred: it can be
added later as an optional message without breaking peers); answering `FORWARD` without
an entry with an `ERROR` (`BACK` could not match it without changing its 1.0 meaning);
download frames interleaved inside documents (a document is bounded and would delay a
download only briefly, and §9.1 stays as it is); a new opcode range for transfers;
`CANCELLED` as the only valid answer to a cancellation (it cannot be guaranteed when the
end crosses the cancellation); keeping a completed file under its partial name whenever
the destination exists.

**Rationale.** Each rule closes a case that 1.0's machinery leaves open, and nothing
else is added. Waiting for the server preamble is the only way to offer 1.1 features
without sending a 1.0 server values it is entitled to reject, and it costs one round
trip per connection. Closing every offer with one `DOWNLOAD_END` and never reusing ids
makes the end of a download unambiguous on both sides without extra acknowledgements.
Granting credit only for stored bytes bounds memory and queued data on both ends, and
the same bound limits how much download data can sit in TCP ahead of a document. The
rename sequence keeps the old content in at least one file at every step on systems
without an atomic replace.

## D-088 · 2026-12-06 · Win32 client: protocol 1.1 controls and downloads (2.5c phase C)

**Decision.** Phase C implements D-087 in the Win32 client with these details, which the
specification and the client profile leave open.
- **Handshake.** The client sends its preamble alone and sends `HELLO` when the decoder
  reports the server's preamble, listing NAVIGATION_CONTROLS and DOWNLOADS only when the
  server accepted minor 1 (§6.4). The decoder's `offered` set is the one actually sent,
  so `HELLO_ACK` is checked against it. Local fixtures stay 1.0 sessions, and the fixture
  and workload generators write a 1.0 preamble explicitly.
- **Buttons.** Forward and Reload are enabled once a document has arrived in a session
  with NAVIGATION_CONTROLS (the client keeps no history, and a `FORWARD` without a next
  entry is ignored by the server); Stop while a request has no answer or a document is
  being received. With a 1.0 server they stay disabled and nothing is sent.
- **Address bar.** After `STOP` with nothing being received, and when a navigation is
  answered with `DOWNLOAD_OFFER` instead of a document, the address bar shows the URL of
  the document shown again, and the request counts as answered.
- **File names.** The partial file is `DEST.part` (then `.part2` … `.part99`), created
  with `CREATE_NEW`; an existing destination is moved aside to `DEST.old` (then `.old2`
  …) during replacement. Names stay visible to the user and next to the destination.
- **Empty partial files.** A failure keeps the partial file, except an empty one, which
  is deleted: it holds nothing to keep, and it belongs to the download.
- **Save dialog.** `COMDLG32.DLL` is loaded when the first offer needs it, like
  `WSOCK32.DLL` (D-086), and `OPENFILENAMEA` is given at its Windows 95 size of 76 bytes,
  checked when compiling. If the DLL is missing, offers are declined. A lost connection
  appends what happened to the download to the "Disconnected" status.
- **Tests.** In test mode the script answers offers (save, decline, no answer) instead
  of the dialog, and one mode opens the real dialog and fills it from a timer, so the
  dialog itself is exercised on the test machine. A write failure is simulated in test
  mode only; real disk-full conditions are not provoked on the test machine.
- **Host tools.** The reference gains `StreamDecoder`, an incremental form of
  `decode_stream`, so the synthetic-server checker validates streams of any length (the
  100 MB transfer) in bounded memory.

**Alternatives.** One temporary name per directory (`~SWDLnnn.TMP`), hidden from the
user's view of what the partial file belongs to; `GetTempFileNameA`, which creates the
file under a name the client does not choose; keeping empty partial files; linking
`COMDLG32.DLL` statically; driving the dialog only in manual tests.

**Rationale.** The rules follow the client profile and PROTOCOL.md §10.7–10.8; the
details choose the simplest behaviour that is visible to the user and testable on the
target. Run-time loading keeps the import table at the three system DLLs the checks
allow. Driving the real dialog from the script was the only way to check, on Windows 98,
the structure size and the returned path without an observer.

## D-089 · 2026-12-06 · Win32 client: connection settings dialog and connection errors

**Context.** In the first manual check of network mode, the endpoint could only be changed
by editing `SPLITWEB.INI` and restarting, and a refused connection, a timeout and a lost
session were reported alike, without pointing to what to check.

**Decision.**

- **Errors.** The status strip names the endpoint and the stage: "Cannot connect to the
  Splitweb server HOST:PORT" (no TCP connection), "No session with ..." (connected, no
  completed handshake), "Disconnected from ..." (an established session lost). The reason
  follows, and distinguishes a refused connection (with the advice to check that the
  server is running and its address and port), no answer in time, an unreachable network
  or host, an unresolvable name, a program that is not a Splitweb server (wrong magic), an
  incompatible protocol version, a busy server (preamble status 2) and a reset or lost
  connection. The Winsock error code or preamble status goes to the log, not the status
  strip.
- **Settings, Connection.** A menu item opens a modal dialog built in memory
  (`DialogBoxIndirectParamA`, standard USER32 controls, no resource compiler): transport,
  Splitweb server, port and optional home page, and a note that the endpoint is not a
  website's. The transport list holds only what this version has: *Development plaintext
  (not encrypted)* and *None: local fixtures only*. The secure transport and its port 8090
  are named as not available; there is no inactive secure entry to choose.
- **Validation.** A server is a dotted IPv4 address (four numbers 0–255) or a host name
  (labels of 1–63 letters, digits and hyphens, no leading or trailing hyphen, at most 253
  characters); a port is 1–65535; a home page has no control characters and at most
  2 048 bytes. The checks are portable C (`cfgcheck.c`) with a host test. An invalid field
  keeps the dialog open with the message and the field selected. The same checks apply to
  the INI file at start: invalid values, or an unknown transport, leave the client without
  a connection and say why, with no fallback.
- **Persistence and application.** OK writes `transport`, `server`, `port` and `home` to
  `[network]` with `WritePrivateProfileStringA`, then flushes the Windows 9x profile
  cache. A changed transport, server or port closes the session and requests the shown
  page (or the home page) from the new endpoint; an unchanged endpoint keeps the session.
  If a download is open, the dialog asks before closing the session; the download's
  partial file is kept, as for any lost connection (D-088). If the INI file cannot be
  written, the settings apply to the running program and the status strip says that they
  were not saved.
- **Fixture mode.** `transport=none`, or no `[network]` section, is local fixture mode.
  Selecting None in the dialog keeps the server and port fields (if valid) for later.
- **Winsock** is loaded when network mode first needs it, so fixture mode never loads
  `WSOCK32.DLL`, and switching to network mode in the dialog loads it then.
- **Tests.** Test-mode commands fill and confirm the dialog (`settings`), set INI keys
  (`inikey`) and check the endpoint (`endpoint`); scripts NK and NK2 cover rejected
  values, persistence across processes, a non-default port, each error class and an
  endpoint change during a download.

**Alternatives.** A dialog resource compiled with `wrc` (an extra build tool, for one
dialog); editing the INI file only; listing the secure transport as a disabled choice;
accepting invalid INI values with defaults; reporting the Winsock code in the status strip;
silently switching to fixture mode when the network settings are invalid.

**Rationale.** The settings were the main obstacle in manual testing, and an endpoint
corrected without restarting shortens each attempt. The messages separate the failures a
user can fix on the spot (server not running, wrong port, wrong address) from those that
need the network or the server. Offering only implemented transports keeps the dialog
honest about security, and refusing invalid or unknown settings follows the no-fallback
rule of PROTOCOL.md §6.1. Building the template in memory keeps the build to the
compiler and linker already used.

## D-090 · 2026-12-07 · Win32 client: a download progress window

**Context.** The first manual acceptance of downloads found the status strip's download
area too small for a transfer that lasts minutes: the file, its destination, the
progress and the outcome did not fit in one line beside the page's own messages.

**Decision.**

- **A modeless window** per download, owned by the browser window, built in memory with
  standard controls (as the Settings dialog, D-089). It opens once a destination is
  chosen, centred on the browser window and inside the work area, without taking the
  focus, and is reused by the next download. The status strip keeps one-line messages
  and loses its download area.
- **Contents.** File name, source URL, destination, bytes written and announced size with
  a percentage, a COMCTL32 progress bar, the rate over a sliding window of the last
  4 s of samples (shown once it covers 1 s), and the time left when the size is known,
  after 2 s and with a rate above zero. Without an announced size: bytes only, no bar
  position, no percentage. Updated at most every 250 ms from the download's own counters.
- **End states.** The window stays with a heading (complete, cancelled, failed, received
  but not in place), the total time, the average rate and a short detail written for the
  window; the button becomes Close. An optional checkbox closes it after a success only,
  kept as `autoclose` in `[downloads]` of the INI file (default off).
- **Closing while running** (Esc, close box) asks whether to cancel; No keeps the
  transfer and the window. Nothing cancels or abandons a transfer silently.
- **Long paths** are shortened in the middle with the dialog's font; the field shows the
  whole path while it has the focus.
- **Arithmetic** is unsigned 32-bit and bounded (sizes below 4 GiB, rates and times
  computed without products that can overflow); no floating point.
- **COMCTL32.DLL** is loaded at run time, as COMDLG32 and WSOCK32; without it the window
  shows the numbers only.
- File handling, the protocol and the library are unchanged.

**Alternatives.** Keeping the status-strip area; a modal dialog (blocks the browser); a
window per download kept after each (clutter); an indeterminate or estimated bar for an
unknown size (invented progress); `SS_PATHELLIPSIS` or `DT_PATH_ELLIPSIS` (availability
on the original Windows 95 not confirmed); scrolling a read-only field to its end
(Windows 98 does not scroll an unfocused edit control to its caret, as observed);
linking COMCTL32 statically (a fourth DLL in the import table).

**Rationale.** The window follows the download dialogs Windows users of the period knew,
while showing only what the client measures. A modeless, non-activating window keeps
navigation usable during long transfers. Asking before closing a running transfer makes
cancellation always explicit, and keeping the end state visible lets the user see where
a failed download's bytes are.

## D-091 · 2026-12-07 · Milestone 2: browsing server plan and its first decisions

**Context.** Milestone 2.5c is accepted. The browsing server, which renders real
websites with Chromium, is the next priority; `docs/m2/MVP_PLAN.md` proposes eight
phases toward an end-to-end MVP on the Windows 98 SE test machine.

**Decision.**

- The eight phases are the initial roadmap of milestone 2's server work. Only phase 1
  (one real page rendered on the client: typed addresses and resizing; no clicks,
  dynamic updates, forms or downloads) is authorized. Each later phase is planned again
  from the previous one's findings. Milestones 2.5d and 2.6 remain pending.
- Server structure, sessions, fonts, character encoding and security as listed in
  `docs/m2/MVP_PLAN.md`, "Approved decisions": one shared protocol and session
  implementation for both servers; one Chromium per client session with a temporary
  profile; Liberation fonts as metric-compatible substitutes for the client's Arial,
  Times New Roman and Courier New (PROTOCOL.md §8.3 server policy), positioning accuracy
  kept distinct from rendering fidelity; `?` for characters outside windows-1252 in
  phase 1; non-global destinations refused for every request the browser makes, with
  certificate verification and Chromium's sandbox enabled.

**Alternatives.** A second session implementation for the browsing server (two protocol
implementations to keep in step); a shared browser with contexts from the start
(optimizing before measuring); checking only the URL typed by the user (redirects,
subresources and DNS reach other destinations); disabling Chromium's sandbox when the
host restricts it.

**Rationale.** The synthetic server already implements and tests everything the
protocol needs; the browsing server only needs to produce pages. A narrow first phase
shows on the real client what real pages require, which then guides the later phases.
A server that browses the internet on behalf of LAN clients must not become a way into
the LAN, and the plaintext transport makes that more important, not less.

## D-092 · 2026-12-07 · Browsing server: network guard and sandbox verification

**Context.** D-091 requires that no request made by the browser (navigation, redirect,
subresource, fetch, WebSocket, browser-generated requests) reach a non-global
destination, and that Chromium's sandbox stay enabled. On Ubuntu 23.10 and later
(`kernel.apparmor_restrict_unprivileged_userns=1`), Playwright's Chromium cannot create
the user namespaces its sandbox needs unless an AppArmor profile names its executable.

**Decision.**

- Each browser gets its own filtering forward proxy on loopback
  (`server/browsing/netguard.py`). Chromium is started with `--proxy-server` pointing at
  it, `--proxy-bypass-list=<-loopback>` (which removes Chromium's implicit loopback
  bypass) and `--force-webrtc-ip-handling-policy=disable_non_proxied_udp`. The proxy
  resolves each host once, keeps only globally routable unicast addresses (IPv4-mapped
  IPv6 checked as IPv4), connects to the checked address, and tunnels HTTPS and
  WebSocket with CONNECT, so TLS and certificate verification stay end to end in
  Chromium. Refusals are answered with 403 and logged.
- Local test pages are allowed only through exact (address, port) pairs given
  explicitly with `--allow-test-origin`; normal operation has none.
- Chromium is always launched with `chromium_sandbox=True`; there is no option to
  disable the sandbox. At startup, before accepting sessions, the server launches a
  browser and checks every renderer in `/proc`: seccomp-BPF filter, no_new_privs, and
  user and PID namespaces other than the browser's. An unreadable value counts as a
  failure. On failure the server exits with a message that points to
  `docs/RUNNING.md`. `server/check_sandbox.py` runs the same check with a report.
- On hosts that restrict user namespaces, the one-time prerequisite is an AppArmor
  profile naming only the exact Chromium executable, installed by the administrator
  (`docs/RUNNING.md`). The global restriction stays enabled. The server never changes
  system configuration.

**Alternatives.** Request interception in Chromium (`Fetch` domain or Playwright
routes): does not cover every request type and leaves DNS resolution to Chromium, so a
name could be checked and then resolve elsewhere. Firewall rules or a network namespace
for the server: stronger, but they need system changes per host. `--no-sandbox`:
rejected. Disabling the global user-namespace restriction: weakens the whole host.

**Rationale.** A proxy that resolves and connects itself closes the time-of-check to
time-of-use gap of DNS rebinding and sees every request the network stack makes,
whatever its origin in the page. The test (`server/tests/test_netguard.py`) shows the
refusals for loopback, `localhost`, IPv6 loopback, private and link-local addresses,
redirects, iframes, fetch, beacons, WebSocket and HTTPS, with a listener on the refused
port recording no connection. Limits: the guard covers what Chromium sends through its
proxy settings; it is not a claim of complete SSRF protection, and a firewall or
network namespace remains advisable for deployments.

## D-093 · 2026-12-07 · Browsing server phase 1: conversion and session behaviour

**Context.** Milestone 2 phase 1 (D-091) converts a page loaded in Chromium into a
protocol document for the Win32 client, without protocol changes and without bitmap
fallback for text (phase 3).

**Decision.**

- **Extraction.** After the load event and up to 3 s of network idle, the fonts are mapped
  to Liberation in the page (kerning and ligatures off), then one
  `DOMSnapshot.captureSnapshot` with computed styles and paint order gives the objects.
  Objects are sent in snapshot paint order; within one layout object, background and
  borders before replaced content before text.
- **Text.** One TEXT per snapshot text box, in windows-1252 with `?` for other
  characters. Advances come from the Liberation files under the size and position
  models of the M2 validation; the baseline is the box top plus the font's ascent rounded
  to whole pixels. A box's leading and trailing white space is resolved from the box
  width (a rendered space inside a line, a collapsed one at its edges). Justified lines
  spread the remaining width over their spaces. Glyphs missing from Liberation (drawn by
  Chromium with a fallback font) share the remaining width of their box, so that the
  characters after them keep their positions. Runs in fonts the mapping leaves alone
  (icon fonts) are omitted and counted.
- **Boxes.** RECT for background colors and borders; partial transparency is blended over
  white; dashed and dotted styles are kept. A background color shaped by a mask is not
  drawn (it would show as a solid square). Rounded corners, shadows, gradients and
  background images are not drawn. Ancestor overflow clipping becomes the object's clip
  rectangle; visibility and opacity 0 hide.
- **Pictures.** `<img>`, `<svg>`, `<canvas>` and `<video>` are crops of one full-page
  screenshot (up to 16 000 px tall), with edges rounded to whole pixels as Chromium paints
  them, converted to the session's pixel format (exact nearest palette color for PAL8).
  An image's id is a hash of its content, so that the session's image cache reuses
  images the client holds across resizes and reloads.
- **Navigation.** A new tab for each attempt, so that no earlier navigation (Chromium's
  error page) interrupts it. An address without a scheme is tried with https, then http.
  A load failure is answered with a short document naming the address and the reason;
  an address with another scheme gets a non-fatal NAVIGATION_FAILED. RESIZE sets the
  viewport and captures the same page again without reloading it.
- **Execution mode.** Phase 1 uses the headless shell only; the headed mode of D-054 is
  left for when fingerprinting matters.

**Alternatives.** The injected JavaScript walker for all text (slower, D-047); per-image
screenshots (one capture call each); fetching image files (a second network path to
guard, and decoding of every format); ERROR messages for load failures (the client shows
them only in its status strip); reloading on resize (loses the page state and costs a
load).

**Rationale.** The snapshot path is the one validated in M2 and keeps the conversion of a
large article under half a second. The width-based corrections keep text origins within
1/2 px of Chromium on the test pages, including mixed-style lines and fallback glyphs. On
the Pentium III, Hacker News and the Wikipedia article are legible; naming images by
content cut the bytes of a resized Wikipedia page from 860 KB to 360 KB. Known gaps:
mapping inside shadow roots and for content added after the capture (D-048), bitmap
fallback for omitted runs, and the drawing features listed above.

## D-094 · 2026-12-07 · Browsing server phase 2: links, history and Stop

**Context.** Phase 1 of the browsing server was accepted on the Pentium III. Phase 2
makes links clickable and gives the protocol 1.1 navigation controls (BACK, FORWARD,
RELOAD, STOP) their meaning for real pages, without protocol changes.

**Decision.**

- **Links.** Each `<a href>` with an http or https destination becomes LINK regions
  (`INTERACTIVE_REGION`, REMOTE_CLICK): one per text box of its content (adjacent boxes
  on a line merged), one per picture inside it, and the anchor's own box when it is not
  inline. Regions are clipped like their content and sent after all drawn objects, in
  their content's paint order, so the last region containing a point is the topmost
  link. `href` carries the absolute URL for display (ASCII, at most 1024 bytes);
  `target_node` numbers the link within the document, and the server keeps the full URL
  for each number. Other schemes (`javascript:`, `mailto:`) get no region.
- **Clicks.** A CLICK on the latest document is hit-tested against that document's
  regions (as the synthetic server does) and navigates to the link's URL through the
  same path as a typed address: the same network guard, a new history entry, the current
  page as referrer. The click is not replayed in Chromium: no mouse events and no page
  JavaScript handlers run in this phase. This replaces the `Input.dispatchMouseEvent`
  mapping of the plan.
- **New windows.** `target="_blank"` and other targets open in the same session, as a
  normal navigation (one window, one history).
- **One history.** The session history in `swcore` is the only one. Chromium's own
  history is not used: every load is a fresh navigation in a new tab, and BACK, FORWARD
  and RELOAD load the entry's effective URL again. An entry records the effective URL
  after redirects. RELOAD creates no entry. Typing the address of the current entry
  again reloads it without a new entry. A failed load is an entry showing the error
  document (RELOAD retries it; BACK leaves it). A navigation abandoned before its
  document was sent leaves no entry.
- **Fragments.** A link to another fragment of the shown document makes a new entry
  without reloading and sends the same page again with the new URL. The protocol has no
  way to set the client's scroll position (every new document starts at the top), so
  the target is not scrolled into view. Proposed separately for approval as a protocol
  addition; not implemented.
- **Stop and concurrency.** Chromium work (navigation, capture, conversion) runs on one
  worker thread per session, which owns that session's Playwright and browser; the
  session thread keeps reading the client, answering pings and sending documents. Each
  request carries a generation number; a result whose generation is no longer current
  is discarded, so an abandoned load can never replace a newer document. STOP, a new
  navigation, BACK, FORWARD and RELOAD abandon the load in progress: the network guard
  closes the browser's open connections and refuses new ones until the next request,
  which ends a pending navigation at once. A navigation is committed only when its
  document is sent, so after STOP nothing is sent (PROTOCOL.md §10.7: no answer) and the
  address bar keeps the shown document's URL. A document already begun is completed.
  A RESIZE during a load changes the size the load is captured at.

**Alternatives.** Replaying the click in Chromium (runs page scripts and opens popups,
excluded from this phase); following Chromium's history with `Page.navigateToHistoryEntry`
(two histories to keep in step, and the fresh-tab rule of D-093); asynchronous
Playwright (a larger change to the session); sending a partial document on STOP (allowed
by §10.7, not needed when nothing is committed before the document).

**Rationale.** Following the link's own URL keeps every click under the same policy and
guard as a typed address and needs no client change. One history removes the
inconsistency the plan named as a risk. A worker thread is the smallest change that keeps
the protocol loop responsive while Chromium blocks.

## D-095 · 2026-12-07 · Win32 client: hand cursor over links

**Context.** D-079 kept the arrow over interactive regions and deferred a hand cursor,
because `IDC_HAND` does not exist on Windows 95. During the manual acceptance of
milestone 2 phase 2 the missing link cursor was reported as a defect: the status strip
alone was not enough feedback on real pages.

**Decision.**

- Over an interactive region the client shows a hand; elsewhere in the viewport, the
  arrow. The status strip keeps showing "Link: " and the region's `href`.
- The hand is loaded with `LoadCursor(NULL, MAKEINTRESOURCE(32649))` (`IDC_HAND`,
  Windows 98, 2000 and later). When that fails, as expected on Windows 95, the client
  makes its own 32x32 monochrome hand with `CreateCursor` (available on Windows 95) and
  destroys it at exit. If both fail, the arrow is kept. The log records which cursor is
  used.
- The cursor is chosen on `WM_SETCURSOR` from the existing local hit test
  (`sw_hit_test`). The hover state is recomputed at the pointer's position after
  scrolling, panning and each new document, without waiting for a mouse move. While a
  link is hovered, a 200 ms timer clears the hover when the pointer is no longer over
  the viewport, since Windows 95 has no `TrackMouseEvent`.
- Hover stays local: no event is sent to the server and no `:hover` styling is drawn.
- The test mode gains `pointer`, `cursor`, `hovertext` and `linkcursor builtin`
  (the fallback forced where a system hand exists), used by `NH.TXT` and `NH2.TXT`.
- `tests/check_exe.py` recognizes switch jump tables (targets of an indexed indirect
  `jmp` whose dwords all point into the code) and leaves them out of the instruction
  check, disassembling the code between them separately. OpenWatcom keeps these tables
  in the code section, where their bytes had decoded as `fcmovb`.

**Alternatives.** Keeping the arrow (the reported defect); a cursor resource in the
executable (needs a resource script and `rc` step for one bitmap; `CreateCursor` from two
128-byte masks in the source is equivalent); the system hand only, with the arrow on
Windows 95 (inconsistent feedback across targets); `_TrackMouseEvent` from COMCTL32
(not in the Windows 95 COMCTL32); reshaping the C code to avoid jump tables (fragile:
any later switch can bring one back).

**Rationale.** The system hand looks native where it exists, and the built-in one gives
the same feedback on Windows 95 with an API that exists there. Reusing the click hit test
keeps hover and click consistent after scrolling and replacement. The timer runs only
while a link is hovered.

## D-096 · 2026-12-07 · Browsing server: selective bitmap fallback (phase 3, checkpoint 3.1)

**Context.** The phase 3 investigation (`docs/m2/PHASE3_PLAN.md`) found three problems:
- inline `<svg>` was never drawn, because DOMSnapshot reports SVG element names in lower
  case and the conversion compared them in upper case;
- the `<text>` of an SVG was converted as page text, unscaled and scattered;
- masked icons and text in fonts the mapping does not reach were left out.

Later checkpoints (mathematics, background images) also need bitmaps.

**Decision.**

- **Identification.** Replaced elements (`img`, `svg`, `canvas`, `video`) are recognized
  regardless of case. Their descendants (an SVG's shapes and `<text>`) are not
  converted: they are part of the element's bitmap.
- **What gets a bitmap.** `server/browsing/bitmaps.py` crops content the primitives
  cannot express from Chromium's full-page screenshot, at the element's box: rounded
  edges, the ancestors' clip applied, the element's paint order. Cases:
  - replaced elements;
  - masked boxes up to 48x48 px;
  - single lines (up to 48 px high) of text in a font the mapping left alone: icon
    fonts, and page fonts it did not reach.

  The screenshot is taken when any of these is present.
- **Choosing the bitmaps.** The converter only requests bitmaps; they are chosen after
  conversion:
  - from the top of the page down, within an image budget equal to the client's
    `image_cache` (PROTOCOL.md §4.3 costs, in the client's pixel format);
  - a bitmap that does not fit is left out and counted, and smaller ones below it may
    still be taken;
  - identical crops share one image id (content hash), are charged once, and are drawn
    as often as needed;
  - no bitmap covers more than half of the page area.

  The session's existing document-budget and image-cache handling (§9.8, §10.5) still
  applies when sending.
- **Clipping and transparency.** The CSS `clip: rect(...)` of absolutely or fixed
  positioned elements is applied to their content. It hides content visually, as
  MathJax does with its copy for screen readers, which otherwise drew `?` over the
  formula bitmaps. The protocol has no transparency, so a bitmap holds what Chromium
  painted in its box, the background included.
- **Logging.** Bitmap counts by kind, reuses, budget refusals and bytes are logged per
  document and reported by `tests/compare.py`.

**Alternatives.**
- A separate screenshot per element (`clip`): exact for overlapping content, but one
  capture call per bitmap.
- Rasterizing SVG on the server from its markup: a new dependency, and wrong wherever
  CSS styles the SVG.
- Converting SVG primitives to RECT/TEXT: covers only rectangles and unrotated text.
- Strict top-first selection that stops at the first bitmap that does not fit: leaves
  budget unused.

**Rationale.** The screenshot is already taken for images. Cropping it reproduces
exactly what Chromium shows, with no new dependency and no protocol change. Selection
from the top keeps what the reader sees first when the client's cache is the limit.
Native text and primitives stay native everywhere else.

## D-097 · 2026-12-07 · Browsing server: resize handling and band captures (phase 3, checkpoint 3.2)

**Context.** The phase 3 investigation found two problems:
- **D7, a dropped RESIZE:** a RESIZE that arrived while a relayout was in progress was
  dropped if the worker had already read the viewport size. The client then kept a
  document laid out for the old size, and no new layout followed.
- **Resize latency:** one cause was a fixed 300 ms wait after each viewport change.
  Another was a full-page screenshot, capped at 16 000 px, taken for every page with
  bitmaps (D-096).

**Decision.**

- **Following a RESIZE.**
  - The worker records the viewport size each result is laid out for. After capturing
    and converting, it compares that size with the latest one and does the work again
    at the newest size, up to three times per request.
  - The session discards a result whose size differs from the client's current
    viewport. It never sends it, and lays the same entry out again at its effective
    URL, so the page is not reloaded.
  - Generation numbers (D-094) still discard results of abandoned requests.
  - A RESIZE received while a request is in progress starts nothing (coalescing, as
    before). A RESIZE to the size of the document shown starts nothing either.
- **Waiting after a viewport change.** Instead of a fixed 300 ms: two animation frames,
  then polls every 50 ms until the page's scroll size and element count stop changing,
  at most 300 ms.
- **Capturing bitmap pixels.** Pixels come from screenshots of bands of the live page
  that cover the requested boxes, taken after the snapshot and conversion pass.
  - **Method:** CDP `Page.captureScreenshot` with `clip` and `captureBeyondViewport`
    (browser_protocol.json; the latter is marked experimental), without Playwright's
    per-call preparation.
  - **Merging:** boxes are merged into one band while the gap between them is smaller
    than 1 000 000 pixels at the band's width (`BAND_MERGE_PX`, from host
    measurements: one call costs about as much as a million more pixels in a call).
  - **Size limit:** a band is at most 8192 px high.
  - **Pages beyond 16 000 px:** they now get their bitmaps below that height.
  - **The full-page screenshot** remains available (`capture(full_shot=True)`) for
    stored captures and comparisons.

**Alternatives.**
- One full-page screenshot: equal time on large bitmap-dense pages, but higher peak
  memory and the 16 000 px cap.
- One capture per box: about 100 ms per call on large pages.
- Playwright's `page.screenshot(clip=...)`: twice the per-call time of CDP.
- Presenting a result of the wrong size, then laying out again: one redundant document
  on the wire.
- Keeping the fixed wait: about 200 ms more per resize.

**Rationale.** Measured on the fidelity fixture and five live pages (BENCHMARKS,
"checkpoint 3.2"):
- the band crops are pixel-identical to the full screenshot's;
- layouts after the shorter wait were identical to those after 300 ms, except for one
  animated dot on Wikipedia;
- peak memory is lower in both the server process and Chromium;
- capture time is lower on sparse pages and about equal on dense ones.

The result-size check makes the newest viewport win without sending an outdated
document.

## D-098 · 2026-12-07 · Browsing server: Unicode and font fidelity (phase 3, checkpoint 3.3)

**Context.** The phase 3 investigation found these defects:
- **D5:** zero-width characters and combining marks were sent as stray `?`.
- **D6:** characters with a faithful windows-1252 equivalent were sent as `?`. These
  included the non-breaking hyphen, minus, prime, asterisk operator and dot operator.
- **D3 (simple identifiers):** MathML's mathematical italic letters were sent as `?`.
- **Other characters outside windows-1252:** Greek, arrows, relations, CJK and emoji
  were also sent as `?`.

Unmapped page fonts were drawn as bitmap runs (D-096). On G1 they turned out to be
pseudo-elements with a font of their own, which an inline style cannot reach. Shadow
roots were not traversed.

Checkpoint 3.3 also found that DOMSnapshot gives text-box offsets in UTF-16 code units.
The converter sliced code points, so every box after a character outside the BMP (an
emoji, a mathematical letter) in the same text node was shifted.

**Decision.** The text of a run is normalized (NFC) and split into clusters: a base
character with the marks, variation selectors, emoji modifiers and joined characters
that render with it (`server/browsing/chars.py`). Each cluster is one of the following:

- **Native text.** Covers windows-1252 characters, plus a hand-chosen table of
  characters with the same look and meaning in windows-1252:
  - hyphens and the minus sign as `-`;
  - the prime as `'`, the double prime as `"`;
  - the asterisk operator as `*`;
  - dot operators as `·`;
  - division and fraction slashes as `/`;
  - ratio as `:`, divides as `|`;
  - figure dash and horizontal bar as en and em dash;
  - spaces of other widths as a space;
  - the modifier apostrophe as `’`.

  Plain, bold, italic and bold-italic letters and digits of the Mathematical
  Alphanumeric Symbols block (serif, sans-serif, monospace) and U+210E are drawn as the
  ASCII letter in the face their name gives. The run is cut into `TEXT` objects where
  the face changes.

  Relations, arrows, Greek, script, fraktur, double-struck, superscripts other than
  ¹ ² ³, and a character with a mark that windows-1252 cannot express are never
  substituted.
- **Dropped.** Format characters (Cf: zero-width space and joiners, word joiner, BOM,
  bidi controls, invisible operators) take no room. A soft hyphen is dropped inside a
  line and drawn as `-` where Chromium broke the line at it.
- **Glyph.** The cluster has no native form. It becomes a space in the text, and
  Chromium's pixels of its cell become a bitmap (D-096 mechanism, kind `glyph`):
  - adjacent glyphs are one bitmap;
  - the bitmap is grown to the ink box where measured, and drawn before the run;
  - identical bitmaps are shared by content hash;
  - glyph requests are resolved before other bitmaps, within 1/8 of the image budget
    (`GLYPH_SHARE`), because they are small and part of what the text says;
  - only when no bitmap can be made is a `?` written in its place.

**Advances and layout.** The advance is always the original character's, never the
replacement's:
- from the Liberation face where it has the character;
- otherwise from Chromium: one `page.evaluate` per page measures every such cluster
  with canvas `measureText` in the run's font. This gives the width and ink box with
  Chromium's font fallback. The results are stored in the capture.
- otherwise from the box width, as before.

A substituted character is centred in its original cell. Text clipped to nothing (for
example, assistive MathML) is skipped before classification.

**Font mapping.**
- Open shadow roots are traversed, and each receives the kerning and ligature rule.
- A `::before`, `::after` or `::marker` pseudo-element with a non-icon font of its own
  marks its element with `data-sw-<pseudo>`, and a static rule maps it to Liberation.
- Closed shadow roots cannot be reached.

**Text-box offsets** are converted from UTF-16 units.

**Alternatives.**
- One bitmap per run with any unsupported character: more pixels, and it hides native
  text.
- One bitmap per glyph without merging neighbours: more objects, and little extra reuse,
  because Chromium positions glyphs at subpixel offsets.
- Wider substitution (`<=` for `≤`, `->` for `→`, Greek letters by name): changes
  appearance or meaning and moves the layout.
- Advances spread from the box width only (the previous method): this misplaced text
  when the box also held a trailing space.
- Native Windows Symbol font: deferred (protocol change, per-font charset). On the
  measured pages the glyph bitmaps cost 2–15 KB.

**Rationale.** Measured old against new on the same captures (BENCHMARKS, "checkpoint
3.3"):
- stray `?` disappear from the fixture, Wikipedia and HN, except those in the page text
  itself;
- vitalik's 364 replaced characters are reduced to glyph bitmaps;
- the layout is unchanged;
- the cost is a few kilobytes of glyph bitmaps per page and about 25 % more conversion
  time on large pages.

The compact-mask study recorded in PHASE3_PLAN §4.5 informs a future protocol decision.
It changes nothing in the protocol.

**Amendment (2026-12-07, after acceptance): shaping.** Dropping a format character
only concerns what is sent. Chromium's layout and shaping are unaffected, because the
page text is never edited. Measuring unsupported characters one by one did lose
shaping, though:
- an isolated Arabic letter is wider than the form Chromium draws in context;
- a zero-width non-joiner or joiner changes those forms, and a Devanagari conjunct
  depends on them.

A run of adjacent unsupported characters, with the dropped characters inside it, is
therefore measured as one string in the run's font. Its width is shared by its
characters, and its ink box is applied at its start. The run is one bitmap of
Chromium's shaped pixels.

On the fixture, the previous per-character measurement left an Arabic word's bitmap
4 px short. Now it covers Chromium's box of the word, and the text after it is within
0.5 px (`test_shaping`).

## D-099 · 2026-12-07 · Compact bitmaps: direction after checkpoint 3.3 and study 3.4a

**Context.** Checkpoint 3.3 was accepted, with these decisions:
- generic 1-bpp and 2-bpp masks are prioritized over a specialized glyph-cache
  architecture;
- the Symbol font and decomposition into individual glyphs are deferred: 27 % more
  storage saving does not justify 3.3 times the draw objects;
- conventional bitmap compression is recorded as a separate future candidate.

Before checkpoint 3.4, study 3.4a checked mask extraction and rendering
(`docs/m2/MASK_STUDY.md`, `spikes/m2/maskbench/`). It touched neither the protocol nor
the client.

**Decision (direction for the 3.4 specification, not implemented).**
- **The candidate representation** is a generic coverage mask:
  - 2 bits per pixel as transmitted, 1 bit allowed for binary content;
  - its colour is given when it is drawn;
  - it is shared through content-hash ids;
  - it is used only for single-coloured content, and multi-coloured content stays an
    opaque bitmap.
- **Masks come only from genuine coverage:** the element painted alone over a
  transparent default background (`Emulation.setDefaultBackgroundColorOverride`). The
  extractor checks that the element painted, and falls back to removing backgrounds
  only. Coverage inferred from flattened screenshots is not used.
- **On the Win32 client:**
  - 1-bpp is drawn with `StretchDIBits` and ROP 0xE20746, with no GDI object per mask;
  - 2-bpp is composed in software into a band that is a DIB section;
  - a client that cannot compose thresholds 2-bpp to 1 bit.

**Alternatives.**
- Inferred masks: they missed 44 of 55 single-coloured items on Wikipedia, and accepted
  multi-coloured images with coverage errors up to 0.95.
- 4-bpp: twice the composition cost of 2-bpp for an error of 0.4 instead of 1.7.
- Dithering 2-bpp to 1 bit: worse than thresholding.
- One GDI bitmap per mask: same speed as `StretchDIBits`, but one handle per mask in
  Windows 9x's small GDI heap.
- Composition through copies of the band: about 30 % slower than composing in a
  DIB-section band.

**Rationale.** Measured on the Pentium III (Windows 98 SE, 32 bits per pixel):
- scrolling bands cost 134 µs with 1-bpp masks, 144 µs with 2-bpp composed in the
  band, and 198 µs with RGB555 opaque bitmaps;
- the GDI output matched the simulation exactly;
- masks were faithful over all five backgrounds, while opaque bitmaps were faithful
  only over their own;
- storage is 6.6 % (1-bpp) and 12.7 % (2-bpp) of RGB555.

Not measured: 8- and 16-bit displays, Windows 95, and a 486; the 486 figures are a
calculated estimate.

Any mask resource or drawing message still needs its own specification in
PROTOCOL.md and explicit approval.

## D-100 · 2026-12-07 · Reference platforms; mask formats after the Pentium 233 measurements (3.4a.2)

**Context.** A Pentium 233 became available as a physical test machine: Pentium MMX
class, 64 MB RAM, Windows 98 Lite, flash storage. Study 3.4a's mask benchmark had only
run on the Pentium III, whose display was at 32 bits per pixel.

**Decision.**

**Reference platforms.**
- The Pentium 233 is the primary performance reference.
- The Pentium III remains the secondary performance and functional reference.
- The instruction baseline stays the 486 (D-064).
- Windows 98 Lite results are never counted as verified Windows 95 compatibility.

**Benchmarks on the Pentium 233** keep disk writes to a minimum, because a Windows
error was observed there during benchmarking with disk writes (cause not confirmed):
- results stay in memory, and one small summary is written at the end;
- no image dumps or large files;
- short runs;
- stop at the first unexpected failure.

**Mask formats for the protocol extension proposal** (refines D-099):
- **1-bpp coverage mask:** the required baseline.
- **2-bpp coverage mask:** optional, sent only to clients that declare they compose
  it. Otherwise the server sends the 1-bpp threshold.
- **For both:** the colour is given when drawn, masks are shared by content hash, and
  they come only from genuine coverage of single-coloured content.
- **Not included:** 4-bpp and dithered masks.

**Alternatives.**
- Always transmitting 2-bpp and letting clients threshold (D-099): on the primary
  reference, 2-bpp composition did not pay off as measured, so most clients would
  receive twice the mask bytes for nothing.
- 2-bpp only: as measured, 2-bpp scrolled at 6.1 ms per band, against 3.1 ms for 1-bpp
  and 3.4 ms for RGB555.
- 1-bpp only: loses the anti-aliased fidelity (mean error 4.9 against 1.7) for clients
  that can compose it cheaply.

**Rationale.** The same executable and data were used on both machines
(MASK_STUDY.md §6). The Pentium 233 drew output byte-identical to the Pentium III's.
- **1-bpp** was the fastest mask content there: 821 µs per band against 1 075 µs for
  RGB555.
- **2-bpp composition** was cheaper still (715 µs), but its 32-bit band cost about
  3.1 ms per band to convert to the 24-bit display.
- **Composing in the display's own format** may recover the 2-bpp advantage. That is a
  measurement still to make, with approval, under the storage restriction.

The protocol is unchanged. The extension proposal is to be prepared only with
approval.

## D-101 · 2026-12-07 · Mask feature candidates; 2-bpp composed in the display's format (3.4a.3)

**Context.**
- Study 3.4a.2 (D-100) found 2-bpp composition the cheapest mask content on the
  Pentium 233, but measured it only in a 32-bit band, whose transfer to the 24-bit
  display was slow.
- The 1-bpp baseline and the optional 2-bpp capability of D-100 were accepted in
  principle.
- A follow-up benchmark, `MASKB24.EXE`, measured 2-bpp composition straight into a
  24-bit band: one short job, results kept in memory (MASK_STUDY.md §9).

**Decision.**

**Mask feature (candidates, not implemented).**
- Masks are candidates within a feature negotiated at session start.
- A client that does not negotiate it, including every existing client, keeps receiving
  RGB555 bitmaps exactly as today.
- A client that negotiates it declares its depths:
  - 1-bpp coverage masks: the baseline, required of every client that takes the
    feature;
  - 2-bpp coverage masks: optional, sent only to clients that declare them.
    Otherwise the server sends the 1-bpp threshold.
- D-100's rules for both stand: the colour is given when drawn, masks are shared by
  content hash, and they come only from genuine coverage of single-coloured content.
  4-bpp and dithered masks are not included.

**Composition on Win32.**
- A Win32 client that declares 2-bpp composes it in a band of the display's own pixel
  format. A 32-bit band on a 24-bit display is not used.
- The candidate bands for a 24-bit display:
  - a 24-bit DIB section, drawn by GDI and composed in software;
  - or 24-bit plain memory put with `SetDIBitsToDevice`, which needs software paths for
    every item kind.
- The client declares 2-bpp only for display formats it can compose. 16-bit formats are
  unmeasured, and 8-bit palettes are excluded.

The protocol is unchanged. The specification (messages, capability negotiation,
image-cache accounting, the server's extraction pass) is to be prepared only with
approval.

**Alternatives.**
- **A 32-bit band on every display:** 6.1 ms per band on the Pentium 233, of which
  about 2.9 ms is the 32→24-bit conversion.
- **Composition through a work area of the display's format:** 3.8 ms per band; the
  two copies per item and band cost more than the blending.
- **1-bpp only:** loses anti-aliased fidelity (mean error 4.9 against 1.7) on clients
  that compose it at no extra cost.
- **Masks sent without negotiation:** older clients would receive drawing operations
  they cannot decode.

**Rationale** (Pentium 233, 24-bit display, µs per band, median of 3 passes):
- composed in a 24-bit band, 2-bpp takes 3 031 µs per band, against 3 120 for 1-bpp
  and 3 372 for RGB555;
- with the band in plain memory, 2-bpp takes 2 885 µs;
- blending costs about 770 µs at 24 or 32 bits; the band format alone decides the
  transfer cost;
- all 540 validation cells are exact.

The gains are modest because the transfer to the display (about 1.95 ms per band)
dominates. On this machine, 2-bpp is a fidelity gain at no speed cost, not a speed gain.

## D-102 · 2026-12-07 · Mask rendering on GDI and DIB sections; composition in the detected display format (3.4a.4)

**Context.**
- D-101 left two candidate bands for 2-bpp on Win32: a DIB section in the display's
  format, and plain memory put with `SetDIBitsToDevice`. The plain-memory band was
  slightly faster but needs software paths for every item kind.
- Display depths other than 24 and 32 bits had not been measured.
- `MASKDEP.EXE` measured the Pentium 233 at 16 bits per pixel: one short job, in
  memory (MASK_STUDY.md §10).

**Decision.**

**Rendering stays on GDI and DIB sections.**
- Bands are GDI surfaces: a compatible bitmap, or a DIB section in the display's
  format.
- RGB555 and 1-bpp are drawn by GDI. 2-bpp is composed in software into the DIB-section
  band.
- No software renderer: the plain-memory band is not adopted.

**The composition format comes from the display's detected masks, not its bit count:**
- 32-bit BGRX, 24-bit BGR, 16-bit 5-6-5 and 16-bit 5-5-5 can compose 2-bpp.
- Any other format, and 8-bit palettes, declare 1-bpp only, unless §11's measurement
  shows otherwise.

**1-bpp colours.**
- A 1-bpp mask is drawn with a colour the display can show exactly.
- At 16 bits, a plain brush is non-uniform, consistent with dithering by the driver.
- Which colour selection avoids it (nearest colour, or the colour packed for the
  display) is still to be measured.

**The mask feature itself is unchanged from D-101:**
- negotiated;
- 1-bpp required within it, 2-bpp optional by capability;
- compact masks, with the colour given when drawn;
- the composition format internal to the client, independent of the wire format;
- clients without the feature keep RGB555.

The protocol is unchanged, and checkpoint 3.4 is not started.

**Alternatives.**
- **A plain-memory band:** 2 189 against 2 280 µs per band at 16 bits (2 885 against
  3 031 at 24). The gain is in the fill, and it needs software drawing of RGB555 and
  1-bpp.
- **Composing in a fixed format (32-bit, or 5-5-5) whatever the display:**
  - 32-bit costs 1.6 ms more per band at 16 bits, and 3.1 at 24;
  - 5-5-5 on a 5-6-5 display is nearly as fast, but not exact.
- **2-bpp only on 24- and 32-bit displays:** at 16 bits, native composition costs the
  same as 1-bpp and halves the mean error.

**Rationale** (Pentium 233, 16 bits, 5-6-5, µs per band):
- native 2-bpp: 2 280; 1-bpp: 2 269–2 332; RGB555: 1 900–1 947;
- 2-bpp in a 24-bit band: 2 548; in a 32-bit band: 3 919;
- every native composition is bit-exact against `maskcore`;
- no uncovered pixel changes;
- 1-bpp with a plain brush: errors up to 14, with 36 % of covered pixels off by more
  than 8.

At 16 bits, masks save bytes but not drawing time against RGB555.

## D-103 · 2026-12-07 · Masks on 8-bit palette displays; mask architecture across display depths (3.4a.4)

**Context.**
- D-102 left 8-bit palette displays at 1-bpp only, pending a measurement.
- `MASKDEP.EXE` measured the Pentium 233 at 256 colours in one short job, in memory
  (MASK_STUDY.md §11). It compared:
  - the default and halftone palettes;
  - plain and nearest-colour brushes;
  - the compatible bitmap, an 8-bit DIB band and a 24-bit DIB band.
- With 32, 24, 16 and 8 bits measured, the recommended architecture of the mask
  feature is collected in MASK_STUDY.md §12.

**Decision.**

**8-bit palette displays:**
- They declare 1-bpp only. Multilevel coverage is deferred.
- The band is 8-bit: an 8-bit DIB section whose colour table is the palette the window
  realizes, with 1-bpp drawn by GDI against it.
- No intermediate band of another depth.
- The 1-bpp colour is an entry of that palette, chosen by the client.

**Mask feature, all depths** (recommendation for the 3.4 specification):
- negotiated, with backward compatibility (RGB555 or PAL8 without it);
- 1-bpp mandatory within it;
- 2-bpp optional, declared only by a client composing in the display's detected direct
  format (32 BGRX, 24 BGR, 16 5-6-5 or 5-5-5);
- compact wire masks with the colour given when drawn, and a client-internal
  composition format;
- rendering on GDI and DIB sections, with no software renderer;
- the 1-bpp colour exactly displayable in the band.

**The server decides per item.** Masks save bytes at every depth, but drawing time only
at 24 and 32 bits.

The protocol is unchanged, and checkpoint 3.4 is not started.

**Alternatives.**
- **The compatible bitmap with a nearest-colour brush:**
  - 1 339 µs per band against 1 713, and uniform;
  - but `GetNearestColor` there gave the same coarse colours with and without the
    halftone palette (largest error 95, mean 36). That is not acceptable until a
    palette-index brush is measured.
- **The compatible bitmap with a plain brush:** dithered (66 % of covered pixels
  unlike their cell's first colour, errors up to 151).
- **A 24-bit intermediate band:** about 2.3 ms per band more for its conversion at
  transfer (RGB555 4 025 against 1 172 µs).
- **2-bpp at 8 bits:** deferred. It needs per-pixel palette matching, and the 1-bpp
  path is already slower than RGB555 there.

**Rationale** (Pentium 233, 8 bits, totals in µs per band):
- empty band 650;
- RGB555 1 168–1 172 (halftone palette: largest error 33, none over 48);
- 1-bpp on the 8-bit DIB band: 1 713 nearest, 1 868 plain, uniform, largest error 28;
- 1-bpp on the compatible bitmap: 1 339–1 367;
- no uncovered pixel changed;
- 0 validation failures.

PAL8 drawing against RGB555 was not measured. Its byte saving (half of RGB555) is known.
Its drawing advantage, at most part of RGB555's 520 µs of content per band, needs a
separate measurement with the identity palette (D-035).

## D-104 · 2026-12-07 · Palette displays: identity palette, PAL8 drawing and 1-bpp palette brushes (3.4a.5)

**Context.**
- D-103 left two questions for 8-bit palette displays: PAL8 drawing against RGB555, and
  1-bpp brush colours on the compatible bitmap.
- D-035 planned an identity palette for the Win32 client. D-079 deferred it, so the
  client today declares a stand-in palette and realizes none.
- `MASKPAL.EXE` measured the Pentium 233 at 256 colours in one short job, in memory
  (MASK_STUDY.md §13). The PAL8 images carry the same content as the RGB555 items, made
  by the server's mapping rule.

**Decision.**

**Identity palette.** The procedure of D-035 is confirmed on Windows 98 with this
driver: index `i` displays as system entry `i`. Windows 95 remains to be verified.

**PAL8 at 8 bits.** PAL8 is the preferred image format on palette displays:
- half the bytes of RGB555;
- 23 % less drawing time per band with an index table;
- exact colours.

The client:
- draws PAL8 with an index table (`DIB_PAL_COLORS`) only while its own identity palette
  is the realized one;
- otherwise uses a colour table of the declared colours (`DIB_RGB_COLORS`). It is
  matched by colour, so it stays exact if the palette is merely rearranged, and
  degrades gracefully otherwise.

**1-bpp masks at 8 bits** (amends D-103):
- drawn on the compatible bitmap, with the identity palette realized;
- with a `PALETTERGB` brush, or a `PALETTEINDEX` brush whose index is looked up once
  and cached;
- not on an 8-bit DIB band, and never with a plain brush.

**The mask feature is unchanged:**
- 1-bpp only on palette displays;
- the server weighs bytes against drawing cost. Masks are 6.6 % of RGB555's bytes and
  13 % of PAL8's, but slower to draw than either at 8 bits.

The protocol and the production renderer are unchanged. The client's missing identity
palette is recorded as a known gap for later work.

**Alternatives.**
- **The 8-bit DIB band (D-103):** exact, but 1 687 against 1 485 µs per band.
- **A plain brush of the exact palette colour:** dithered on the compatible bitmap (77 %
  of covered pixels uneven, errors up to 153).
- **An index table in all cases:** 61 µs per band faster than a colour table. But when
  another palette arrangement is realized, its pixels keep their indices and change
  colour (errors up to 255, 17.7 % of pixels off by more than 48).
- **RGB555 on palette displays:** twice the bytes and 1 188 against 916 µs per band.

**Rationale** (Pentium 233, 256 colours, totals in µs per band):
- empty band 641–643;
- with the identity palette realized:
  - RGB555 1 188;
  - PAL8 with an index table 916, with a colour table 977;
  - 1-bpp with a palette brush 1 476–1 485, of which about 163 µs per band are an
    uncached `GetNearestPaletteIndex` (68 µs per call);
- with no palette realized (the client today):
  - RGB555 1 170 and PAL8 1 051;
  - colour errors up to 102–111, 12 % of pixels off by more than 48;
- no uncovered pixel changed;
- 0 validation failures.

## D-105 · 2026-12-07 · 1-bpp colours on direct-colour displays; mask study closed (3.4a.5)

**Context.**
- At 16 bits a plain brush dithered 1-bpp masks (D-102). Which colour choice avoids it
  was open.
- `MASKPAL.EXE` measured four choices on the Pentium 233 at 16 bits (5-6-5) in one short
  job, in memory (MASK_STUDY.md §14).
- With all display depths measured, the study's findings are consolidated
  (MASK_STUDY.md §15). The protocol proposal is written (`docs/m2/MASK_PROPOSAL.md`).

**Decision.**

**1-bpp colour.** On direct-colour displays, a 1-bpp mask is drawn with the colour
`GetNearestColor` returns for the band, cached per colour. On palette displays, a palette
brush (D-104).

**2-bpp composition.** The colour of fully covered pixels is the device's representation
of that colour, so masks match GDI's solid fills of the same colour. Partial pixels are
blended from it.

**The study is closed.** Its conclusions (MASK_STUDY.md §15) are the basis of the
proposal. The proposal:
- protocol 1.2;
- features MASKS (9) and MASKS_2BPP (10);
- resource formats MASK1 (8) and MASK2 (9) through the existing image messages and cache
  accounting;
- a `DRAW_MASK` object (`0x0306`) carrying the colour.

It awaits review. Nothing is implemented; `PROTOCOL.md` and the production renderer are
unchanged.

**The client's 8-bit palette management** (identity palette, PAL8 tables, activation
and palette changes, cached lookups) is a separate client checkpoint (ROADMAP 2.5e). It
needs no protocol change.

**Alternatives.**
- **Snapping the colour to 5-6-5 levels by bit replication:** dithered more than a plain
  brush (53 % of covered pixels uneven).
- **Snapping with zero low bits:** solid, but every pixel one level off, with the largest
  error (mean 10.8).
- **A plain brush:** 25.5 % of covered pixels uneven.
- **Packing the colour by truncation in software for full coverage:** differs from the
  device's word in 40 % of pixels, so a 2-bpp mask would not match a fill of its colour.

**Rationale** (Pentium 233, 16 bits, 64 115 covered pixels):
- `GetNearestColor`: 0 uneven, largest error 10 (mean 5.7), 2 263–2 280 µs per band;
- plain: 2 298–2 319 µs, uneven;
- the driver's levels are not bit replication. A client therefore asks the device
  rather than computing the displayable colour itself.

## D-106 · 2026-12-07 · Protocol 1.2 specification candidate: scroll position and coverage masks

**Context.**
- The scroll-position proposal (`docs/m2/SCROLL_PROPOSAL.md`) and the mask proposal
  (`docs/m2/MASK_PROPOSAL.md`, from the closed study, D-105) were reviewed.
- The review answered the mask proposal's five questions.
- It asked for one consolidated 1.2 candidate, explicit on negotiation, layout,
  validation, placement, storage, display changes and compatibility, with platform
  details kept out of the normative text.

**Decision.** The candidate is `docs/m2/PROTOCOL_1_2.md`. It supersedes both proposals.
It is not frozen, and `PROTOCOL.md` still defines 1.1.

**Scope and negotiation:**
- 1.2 adds SCROLL_POSITION (8), MASKS (9) and MASKS_2BPP (10).
- They are optional and independently negotiated. 10 requires 9, and a missing
  dependency is a violation in `HELLO` or `HELLO_ACK`.
- A session that enables none of them behaves exactly as 1.1.

**Identifiers.** Features 8–10, formats MASK1 (8) and MASK2 (9), and opcodes `SCROLL_TO`
(`0x0208`) and `DRAW_MASK` (`0x0306`). They were accepted after a check of the complete
registry, which found no collision. One test uses `0x0306` as an unknown opcode and must
change when the vectors are added.

**Drawing semantics:**
- The reference coverage weights are exactly 0, 1/3, 2/3 and 1, with explicit integer
  rounding.
- Partial coverage may deviate from the reference by one native display quantization
  level per colour component.
- Zero coverage leaves the destination unchanged. Full coverage equals a solid fill of
  the colour exactly.

**Server policy, not protocol:**
- The 1-bpp coverage threshold.
- The choice between masks and pixel images. Masks are preferred where they help, never
  required.

**Platform independence.** The normative text is platform-independent. GDI, DIB
sections, palette realization and which displays may list which feature belong to the
client profiles (`docs/clients/win32.md`, "Protocol 1.2").

**Implementation order**, one checkpoint each (ROADMAP, "Protocol 1.2"):
1. the client palette correction 2.5e, with no protocol change;
2. the specification freeze, with vectors 37–57;
3. scroll position;
4. compact masks;
5. mathematical rendering (3.4).

**Alternatives.**
- **One feature for scroll and masks together:** couples unrelated client abilities. A
  client that cannot blend would lose scroll positioning.
- **Making the threshold or mask use normative:** constrains servers without improving
  interoperability. Clients must handle both resource kinds either way.
- **Exact equality for partial coverage:** not achievable through display drivers
  whose levels are not bit replication (D-105).
- **Unbounded tolerance:** makes partial coverage untestable.
- **Renegotiation after a display change:** no 1.2 message for it. The client
  reconnects, and may use a degraded rule for MASK2 until then.

**Rationale.**
- The features are independent because they serve different needs and fail
  differently.
- The exact weights and one-level tolerance give a reference renderer an exact answer,
  and let real drivers conform.
- The freeze waits for the review points listed in the candidate's §11.

## D-107 · 2026-12-07 · Protocol 1.2 candidate: settlement of the open review points

**Context.**
- The protocol 1.2 candidate (D-106) and its checkpoint order were accepted in
  principle.
- Four points stayed open (`docs/m2/PROTOCOL_1_2.md` §11).

**Decision.**

**Repeated feature ids.** A repeated id in one `FEATURES` list is a
`PROTOCOL_VIOLATION` in sessions negotiated at 1.2 or later. 1.0 and 1.1 sessions keep
today's behaviour: the repeat is accepted and has no effect.

**Missing masks.**
- A `DRAW_MASK` whose id the client does not hold draws nothing, leaves the destination
  unchanged, and produces a local diagnostic.
- Validation is not weakened: wrong resource kinds, incomplete data, malformed messages
  and wrong `dest` sizes stay violations.
- Pixel images keep the placeholder rule of §10.5.

**Display changes.**
- A client may change its drawing implementation after a display change only if it
  still meets the negotiated semantics, including the MASK2 coverage tolerance.
- Otherwise it ends the session and reconnects, which renegotiates its features.
- Negotiated MASK2 is never reduced to two levels. The degraded rule of D-106 is
  withdrawn.

**Overflow validation.**
- The `stride × height` against `data_size` check, computed without overflow, applies
  to every image format in every protocol version.
- It refuses only streams that were already inconsistent. Vector 58 checks both the
  refusal and the acceptance of the largest valid legacy image.

The candidate is not frozen. The freeze is checkpoint 1.2-F.

**Alternatives.**
- **Repeats as violations in every version:** could break existing 1.0 and 1.1 peers that
  repeat ids harmlessly.
- **A placeholder for missing masks:** masks often stand for text-like content, where an
  outline or box is more misleading than nothing.
- **A two-level fallback for MASK2:** silently breaks the semantics the server relied on
  when it chose MASK2.
- **Leaving overflow to implementations:** a wrapped 32-bit product could make a bogus
  `data_size` look consistent.

**Rationale.**
- Every rule keeps the negotiated semantics exact, or ends the session.
- No valid 1.0 or 1.1 stream changes meaning.

## D-108 · 2026-12-07 · Win32 client: 8-bit identity palette, verified index tables and palette colours (2.5e)

**Context.**
- At 256 colours the client declared the stand-in palette (D-079) and realized none,
  so its images and solid colours showed only the 20 static colours.
- The mask study measured the remedy on the Pentium 233 (MASK_STUDY.md §13, D-104):
  - an identity palette gives index `i` on system entry `i`;
  - PAL8 through an index table is exact and the fastest 8-bit path;
  - an index table shows wrong colours when the indices are interpreted against a palette
    other than the one they were declared for, while a colour table stays exact;
  - `GetNearestPaletteIndex` costs 68 µs per call.
- Checkpoint 2.5e was authorized with no protocol change.

**Decision.**

**Palette.**
- On a 256-colour palette display, the client builds its identity palette from the
  halftone palette's entries (`CreateHalftonePalette`, resolved at run time).
- Where that function or its 256 entries are missing, it uses the stand-in layout.
- In both cases the system's 20 static colours sit at the ends, and the middle 236
  entries are `PC_NOCOLLAPSE`.
- The colours are fixed when the palette is created and do not depend on the foreground
  window at the time.
- In network mode, HELLO declares them as PALETTE.

**Guaranteed correspondence.** After every realization, a probe draws indices 0–255
through the index table into a bitmap of the screen's format, reads it back raw, and
compares the system colour of every pixel with the declared colour. The correspondence
is guaranteed only while all 256 match.

**Table choice.** PAL8 images use `DIB_PAL_COLORS` only when:
- the session declared the identity palette;
- the palette is still the generation it declared;
- the last probe passed.

Otherwise they use `DIB_RGB_COLORS` with the session's declared colours.

**Activation and palette changes:**
- `WM_QUERYNEWPALETTE` realizes in the foreground, probes and repaints.
- `WM_PALETTECHANGED` from another window realizes in the background, probes and
  repaints.
- Paints select and realize the palette in their DC.

**Solid colours.**
- At 8 bits, fills, borders and text use `PALETTEINDEX` of the nearest entry. The
  client finds the entry with its own search and caches the result per colour.
- The cache is reset when the palette is created again. Realization does not change
  the logical entries, so it does not invalidate the cache.

**Other displays.** Nothing changes: plain `RGB` colours, with the stand-in palette and a
colour table when PAL8 is chosen.

**Tests.**
- Portable rules (`palcore.c`) and the Win32 module (`pal.c`) are tested on the host. The
  Win32 module runs against a palette display mock that models foreground and
  background realization.
- The hardware script `TP.TXT` runs at 256 colours only after the operator sets that
  display mode.

**Alternatives.**
- **Building the identity palette from the system palette after realizing the halftone
  palette,** as the study did: correct only if the window is in the foreground at that
  moment.
- **Trusting the realization without a probe:** relies on undocumented driver
  behaviour.
- **Requiring the exact system slot** (index `i` on entry `i`): would reject correct
  mappings to a duplicate colour.
- **`GetNearestPaletteIndex` per lookup:** costs 68 µs a call. `PALETTERGB` brushes and
  colours were also measured slower than `PALETTEINDEX` (MASK_STUDY.md §13).
- **Invalidating the cache on every palette message:** needless, since the logical
  palette is unchanged.

**Rationale.**
- The probe turns the guarantee into a measurement made on the running system.
- The generation rule covers the one measured hazard: indices interpreted against a
  different palette.
- The colour table is exact whenever the declared colours are on screen, and otherwise
  gives the nearest available colours.

## D-109 · 2026-12-07 · Win32 client: remap the palette before background realization (2.5e)

**Context.** In the 256-colour run on the Pentium 233 (Windows 98 Lite), another window
realized a palette of other colours in the foreground. The client then realized its
palette in the background, as D-108 specified:
- the mapping stayed the identity, so every index named its own system entry, which now
  held a foreign colour;
- the probe found 20 of 256 indices correct and selected the colour table;
- the colour table resolves through the same palette mapping, so both tables showed
  foreign colours, with a largest channel error of 255.

**Decision.**

**Remap before every background realization.** The client calls `UnrealizeObject` on its
palette before every background realization (`WM_PALETTECHANGED` from another window).
The next `RealizePalette` then maps every entry to the nearest colour available.

**Requirement while another application owns the system palette:**
- exact colours are not required;
- the client shows the best available mapping and never leaves an index on a stale
  entry;
- foreground realization on reactivation restores the exact colours, as measured.

**Host mock.** It models the observed behaviour, and the test command `palette nearest`
checks for stale indices.

**Alternatives.**
- **Accepting stale colours in the background:** shows arbitrary colours, not the
  nearest ones.
- **Deleting and recreating the palette on each change:** costs GDI objects and a new
  generation, which would also drop the index table for the session.
- **`UpdateColors`:** remaps only the window's existing screen pixels, approximately;
  later paints still go through the stale mapping.

**Rationale.** `UnrealizeObject` is the documented way to make a palette be mapped again
as if never realized. It is in the GDI of Windows 3.x and Windows 95, and costs one call
per palette change.

**Outcome (hardware, 2026-12-07).**
- On the Pentium 233 with Windows 98 Lite, `UnrealizeObject` before the background
  realization did not change the mapping: every index stayed on its own system entry,
  and 234 of 256 indices were stale.
- The background realization took about 30 ms instead of 0.33 ms.
- The test-helper correction and the restoration on reactivation were confirmed.
- The remap requirement above stands; the mechanism is open (ROADMAP 2.5e).
- Diagnosis (report-only run, same day): no variant of realizing the identity palette
  remapped it: `UnrealizeObject`, reselection, a fresh DC or a fresh palette object.
  A palette of the current system colours, and an explicit nearest-entry map, gave the
  nearest colours. The replacement is proposed in ROADMAP 2.5e and is not decided.

## D-110 · 2026-12-07 · Win32 client: system-colour palette in the background, raw 8-bit compares (2.5e)

**Context.** The 2.5e diagnosis on the Pentium 233 (Windows 98 Lite, 256 colours)
found two causes (`docs/BENCHMARKS.md`, diagnostic run):
- **No remap in the background.** No variant of realizing the identity palette changed
  its mapping: `UnrealizeObject` (D-109), reselection, a fresh DC, a fresh palette
  object. 234 of 256 indices were stale. A palette of the current system colours, and
  an explicit nearest-entry map, gave the nearest colours.
- **The page compare's difference was in the test method.** The window copy and a fresh
  rendering held identical device indices. The 24-bit read-back through `GetDIBits` with
  the screen DC converted the same indices differently between reads.

**Decision.**

**The background palette.** On `WM_PALETTECHANGED` from another window, the client:
- reads the system palette;
- creates a palette of those colours with no flags;
- selects it into the band's DC and the test shadow, and realizes it in the background
  through the window and in those DCs;
- deletes the previous one.

If the system colours have not changed since the last time, the palette is kept and
nothing is repainted. While it is in use:
- PAL8 is drawn with the colour table of the session's declared colours;
- solid colours are `PALETTEINDEX` of its nearest entry;
- RGB images are matched by GDI;
- the index table is never used.

**Session state.** The session's declared palette and its generation (D-108) are not
changed by the background palette.

**Foreground.** `WM_QUERYNEWPALETTE` selects the identity palette again, realizes it in
the foreground and verifies it. The index table is used only after a passed verification
through the identity palette.

**Cache.** The colour lookup cache is emptied whenever the drawing palette changes.

**`UnrealizeObject` removed** from the background path: it had no effect and cost
21–40 ms per change.

**Test compares at 8 bits** compare raw device indices. A compare is refused if the
window's last full paint used another drawing palette. Other depths keep the 24-bit
compare.

**Alternatives.**
- **Explicit nearest-entry map** as an index table through the stale identity mapping:
  - 6.7–13 ms per change, no extra GDI object;
  - covers PAL8 and solid colours, but not RGB images;
  - depends on GDI keeping the identity mapping, an unexplained behaviour that may
    differ on Windows 95 or ME.
- **Keeping D-109:** measured ineffective.
- **The 24-bit compare with a looser threshold:** would hide real differences. The
  raw compare is stricter.

**Rationale.**
- The system-colour palette's entries are the system entries, so every drawing path
  through GDI resolves to the nearest available colour, whether GDI remaps or not.
- It costs about 21 ms and one GDI object per change while in the background.
- Restoration is the existing verified foreground path.

## D-111 · 2026-12-07 · Browsing server: light colour scheme stated for the browsing context

**Context.** In manual tests at 24 bits, a Noema article and a GitHub source view came
out blank. The colour scheme was examined first:
- Chromium's context already reported `prefers-color-scheme: light` by default.
- Under `dark`, GitHub switches to its dark theme and converts correctly.
- The defects have other causes (`docs/m2/PHASE3_PLAN.md` §5).

**Decision.**
- The server's browser context is created with `color_scheme="light"`, a parameter of
  `Browser` that defaults to light. This applies to that context only: no global system
  or browser setting is changed.
- Pages that set dark colours themselves keep them.
- `compare.py` takes `--color-scheme light|dark` for comparisons.

**Alternatives.**
- **Leave Playwright's default:** light today, but not stated, so it could change with
  a Playwright or Chromium update.
- **Force light colours on every page** (overriding page colours): would break pages
  designed with dark backgrounds.

**Rationale.**
- The client draws on a light window with a white default background, so a page's light
  variant matches it.
- Stating the scheme makes the server's behaviour independent of library defaults.

## D-112 · 2026-12-07 · Browsing server: revealed content, colours resolved by Chromium, transparent text

**Context.** The investigation of the 2.5e manual findings (`docs/m2/PHASE3_PLAN.md`
§5) found three defects in the server's extraction:
- **Skipped content.** Content with `content-visibility: auto` outside the viewport is
  not painted by Chromium. The capture of a whole page shows it blank, and its
  snapshot paint order is 0. GitHub's code view was blank at 640x400.
- **Unread colours.** Colours serialized as `oklch`, `oklab`, `lab`, `lch` or a
  `color()` space other than sRGB were not read: text became black, and fills and
  borders were dropped.
- **Transparent text.** Text with a fully transparent colour was blended over white and
  drawn as white text.

**Decision.**

**Revealed content.**
- Before the capture, each element whose computed `content-visibility` is `auto`, in
  the document and in open shadow roots, gets `content-visibility: visible !important`
  inline.
- The page then settles again.
- `content-visibility: hidden` (deliberately hidden content, including
  `hidden=until-found`) is not changed.

**Colours.**
- Computed colour values the server cannot read are resolved by Chromium once per
  capture: drawn on a one-pixel sRGB canvas and read back unpremultiplied.
- The table is stored with the capture.
- `rgb()` and `color(srgb …)` are still read directly.

**Text colour.**
- Text is drawn in `-webkit-text-fill-color`.
- When it is fully transparent:
  - a visible stroke draws the glyphs solid in the stroke colour;
  - a background clipped to the text, or a visible shadow, becomes a bitmap of the text
    box;
  - otherwise nothing is drawn, and the link region stays.
- A box whose background is clipped to its text gets no solid rectangle.

**Alternatives.**
- **Scrolling the page through the viewport before the capture,** so that Chromium
  paints each part:
  - costs a capture per viewport;
  - depends on the page reacting to scrolling;
  - the placeholder sizes of content not yet shown would still change the layout.
- **A stylesheet rule `* { content-visibility: visible !important }`:** would also
  reveal `hidden` content.
- **Converting the colour spaces in the server** with the CSS Color 4 formulas:
  - gamut mapping and new syntaxes (`color-mix()`, relative colours) would have to
    follow Chromium;
  - resolving through Chromium gives the colours it paints.
- **Skipping all transparent text:** would lose outlined, gradient and shadowed text,
  which pages use for headings.

**Rationale.**
- The client holds the whole page and scrolls locally, so everything the page would
  show on scrolling must be in the capture.
- Revealing changes layout only where the page asked Chromium to estimate sizes.
- Chromium is the reference for what the page looks like: its colour resolution and
  pixels keep the conversion consistent with the screenshot comparisons.

## D-113 · 2026-12-07 · Browsing server: preserved white space

**Context.** The conversion stripped the leading and trailing white space of every text
box. In `white-space: pre` code, leading spaces are indentation, and it was lost: GitHub
source lines were drawn at the line start.

**Decision.**
- A text box keeps its spaces and tabs when its computed `white-space-collapse` is
  `preserve`, `preserve-spaces` or `break-spaces`. Without that property, `white-space`
  `pre`, `pre-wrap` or `break-spaces` is used.
- Only line breaks are removed at its edges.
- A box of white space alone is not drawn.
- A tab inside a box with other text takes its share of the box width.
- Other boxes are collapsed as before.

**Alternatives.**
- **Computing tab stops in the server** from `tab-size` and the line's start:
  - Chromium already gives each preserved tab its own box with the resulting width;
  - recomputing would duplicate its rules (minimum distance, `text-indent`, spans).
- **Replacing leading white space with a shifted start position:** equivalent on the
  screen, but trailing and inner spaces in preserved text would still be handled apart.

**Rationale.**
- Chromium's text boxes are the reference for positions.
- Keeping the preserved characters with their advances keeps each character where
  Chromium put it, with no rule of the server's own about tabs.

## D-114 · 2026-12-08 · Protocol: one experimental version, 0.1

**Context.** The protocol kept 1.0 and 1.1 compatible, and the 1.2 candidate added a
third level. Every component carried version rules, older-peer emulation and
mixed-version vectors, although Splitweb has no installed base: every client and server
is built from this repository. The proposal is `docs/m2/PROTOCOL_0X_PROPOSAL.md`.

**Decision.**
- **Version 0.1.** `PROTOCOL.md` describes one version. While the major is 0, any change
  may break compatibility; every wire change increments the minor. The preamble format
  stays frozen.
- **Exact match.** A server accepts only its own version and otherwise answers
  `VERSION_UNSUPPORTED` with a reason naming both versions; a client closes on status 0
  with another version. A refusing server shuts down its sending side and discards
  input for a bounded time before closing, so that the reason is not lost to a reset.
- **`HELLO` right after the client preamble,** listing every implemented feature.
- **Strict unknown content.** Opcodes not defined in this version are
  `UNSUPPORTED_MESSAGE`, except 0xF000–0xFFFF, which are skipped. Standard TLV types not
  defined and bytes after a known TLV's fields are violations; platform-specific and
  experimental TLVs are ignored.
- **Unknown capability values** (§5.10). Reserved or invalid values in `PIXEL_FORMATS`,
  `CHARSETS` and `FEATURES` are violations, including feature 6 and coverage formats as
  pixel formats; defined but unimplemented values are skipped and never enabled. A
  repeated feature and MASKS_2BPP without MASKS are violations.
- **Navigation controls in every session.** `FORWARD`, `RELOAD` and `STOP` need no
  feature; id 6 (formerly NAVIGATION_CONTROLS) is reserved.
- **Scroll and masks merged** into `PROTOCOL.md` as features 8–10, `SCROLL_TO` 0x0208,
  `DRAW_MASK` 0x0306, formats MASK1 8 and MASK2 9, marked specified but not implemented.
  No implementation lists or enables them; their messages are violations.
- **Kept:** capability negotiation, resource limits and budgets, strict validation, and
  vectors for the current version only.
- **History in Git:** 1.0 at `88fec31`, 1.1 at `b90ea85`, the 1.2 candidate at
  `fd9d7cf`, the scroll and mask proposals until `9391363`. Earlier decisions stay in
  this log; this entry supersedes their version rules (D-087 negotiation, D-106 and D-107
  on 1.2-only rules).

**Alternatives.**
- **Keeping minor-version compatibility:** protects clients that do not exist, at a cost
  in every specification change and in every decoder.
- **Continuing the numbering (for example 0.12):** keeps a link with 1.x but suggests a
  continuity that the exact-match rule does not have.
- **Skipping unknown opcodes and TLVs as before:** with an exact match they can only come
  from a defect or an experiment; skipping hides defects.
- **Merging scroll and masks after their implementation:** two documents would describe
  the current protocol until then.

**Rationale.**
- One current version keeps the specification, the decoders and the vectors in step,
  and each future change needs no compatibility section or older-peer tests.
- Builds of different versions still refuse each other cleanly through the frozen
  preamble, with a reason the user can act on. A stable major can restore minor-version
  rules when installed clients exist.

## D-115 · 2026-12-08 · Protocol 0.2: scroll position implemented

**Context.** `SCROLL_TO` and SCROLL_POSITION (feature 8) were specified in `PROTOCOL.md`
§10.9 but not implemented (D-114). A link to a fragment of the document shown produced
a new copy of the same document at its top (D-094), and an address with a fragment
opened at the top of the page. Checkpoint 0.x-S implements the feature.

**Decision.**
- **Version 0.2.** Implementing the feature changes the wire format, so the minor is
  incremented (D-114). 0.1 and 0.2 builds refuse each other at the preamble.
- **Feature 8** is listed by the Win32 client and enabled by the servers when offered.
  Without it nothing changes: a fragment of the document shown is sent as a new
  document, and no `SCROLL_TO` is ever sent.
- **Clarifications of §10.9:**
  - an INITIAL whose `revision` is not that of the document it appears in is a
    violation;
  - a document stopped or abandoned before `END_DOCUMENT` applies nothing;
  - the payload is 16 bytes plus the length of `url`.
- **Canonical description.** Each `SCROLL_TO` frame states whether it applies (INITIAL
  at `END_DOCUMENT`, FRAGMENT to the last completed document), is ignored (another
  revision), or is invalid. Both decoders report the same, so the vectors cover the
  revision rule. The device-pixel position after clamping is checked by the Python
  reference client's tests, not by the vectors: the decoders do not know the viewport.
- **Vectors:** 39 handshake, 40 INITIAL, 41 FRAGMENT, URL_ONLY and ignored revisions,
  42 violations, 43 clamping, 44 `SCROLL_TO` without the feature. The planned mask
  vectors move to 45–57.
- **Server policy.**
  - The target of a fragment is the first element whose `id` equals the fragment (as
    written, then percent-decoded), else the first `a` element with that `name`; its
    position is the top-left corner of its first layout box, taken from the capture
    the document was converted from, so it matches the document's coordinates.
  - **Horizontal position (current implementation limitation).** The server always
    sends x = 0. Web pages can overflow horizontally; today the converted document is
    clamped to the viewport width (WIDTH_CLAMPED), so content beyond it is not shown
    and a target there cannot be scrolled to. The protocol allows any x ≥ 0; a later
    change that keeps wider documents (with horizontal scrolling in the client) can
    send the target's x without a wire change.
    `scroll-margin` and `scroll-padding` are not taken into account.
  - The fragment `top` (in any case) and an empty fragment mean the top of the
    document.
  - A loaded address whose fragment has a target gets an INITIAL; one without a
    target opens at the top.
  - A link or typed address to another fragment of the document shown, and Back or
    Forward between entries of the same document, send FRAGMENT with the target's
    position, or with URL_ONLY when the entry has no fragment or the fragment has no
    target. A link to the fragment already shown scrolls to it again, as in a desktop
    browser.
  - The scroll position of a history entry is not restored (reason 2 RESTORE stays
    reserved): Back to an entry without a fragment keeps the current position.

**Alternatives.**
- **Ignoring an INITIAL of another revision** instead of a violation: inside a document
  no other revision can be meant, so it can only be a server defect.
- **Positions measured by script after Chromium's own fragment navigation:** follows
  `scroll-margin` exactly, but needs the live page in the state it was converted from;
  the capture's layout boxes are always consistent with the document sent.
- **Scrolling to the top on Back to an entry without a fragment:** a guess either way;
  keeping the position matches the server policy of §10.9 for fragments without a target.

**Rationale.**
- The client already scrolls locally; the feature only tells it where to start, so the
  change is small on the client and removes a full document transfer for every
  in-page link.
- One minor per feature keeps the exact-match rule simple: a build either has the
  feature in its version or refuses the peer.

## D-116 · 2026-12-08 · Protocol 0.3: coverage masks in the decoders (0.x-M1)

**Context.** Coverage masks (features 9 and 10, `PROTOCOL.md` §9.9) were specified in
0.1 and 0.2 but not implemented: `DRAW_MASK` was a fatal `UNIMPLEMENTED_MESSAGE` in
every session. The mask work is split into three checkpoints (ROADMAP, 0.x-M1 to
0.x-M3). 0.x-M1 implements the protocol side: the specification, the vectors, the
Python reference and libsplitweb.

**Decision.**
- **Version 0.3.** `DRAW_MASK` and the coverage formats change from "never valid" to
  valid with their features, a change of meaning, so the minor is incremented (D-114).
- **Implementation status.** Both decoders implement §9.9. No production component
  lists or enables features 9 and 10 yet: the Win32 client does not list them (it does
  not draw masks until 0.x-M2), and the servers do not enable them (they produce no
  masks until 0.x-M3). §5.9 already requires a peer to list only what it implements.
- **`DRAW_MASK` without MASKS** is decoded and reported as a message of a feature that
  is not enabled (§7.1), like `SCROLL_TO` without SCROLL_POSITION. The mechanism for
  unimplemented messages is kept, empty.
- **Canonical description** (both decoders, vectors 45–58):
  - `REGISTER_IMAGE` with a coverage format whose feature is not enabled is a violation;
    the checker keeps the resource, with its kind, to go on checking the stream;
  - `DRAW_MASK` of a held pixel image, and `DRAW_IMAGE` of a held mask, are violations;
  - `DRAW_MASK` whose `dest.x + dest.w` or `dest.y + dest.h` leaves the `fx` range is a
    violation, checked before the resource is looked up;
  - `DRAW_MASK` of an id that is not held (never registered, freed, or refused by the
    cache) is a note, not a problem (§9.9.2). libsplitweb reports it as an
    informational diagnostic for the client's log;
  - mask padding bits are neither checked nor reported (§9.9.1).
- **Vectors.** 45–57 as planned, with these adjustments: 45 enables 8, 9 and 10
  together; sessions with 9 alone and with 9 and 10 are those of 46–57; 50 is MASK2
  without MASKS_2BPP; a vector **58** `mask_without_feature` covers MASK1 and
  `DRAW_MASK` without MASKS, since one stream cannot both have and lack the feature.
- **Rendering reference.** The Python reference renderer (`refclient/splitweb/masks.py`)
  draws on a canvas with 8-bit channels, where a solid fill stores its colour exactly:
  full coverage gives the colour and partial coverage gives exactly `R`. Its tests check
  vectors 45–49 against an independent statement of the rules, MASK1 exactness, clipping
  with a fractional `dest.x`, and drawing in bands and tiles equal to drawing whole.
- **libsplitweb.**
  - Masks live in the image table with their kind, at their compact `data_size`, and
    are charged the same `image_cost` as pixel images against `image_cache`; the
    default sink stores them compactly.
  - `DRAW_MASK` objects are stored as display-tree records (`SW_REC_MASK`: image id,
    colour, destination). They are not opaque for hit testing: like text, they do not
    make a layer take the pointer.
  - Portable helpers give a pixel's coverage value and the reference value `R`, for
    the Win32 renderer of 0.x-M2.

**Alternatives.**
- **Keeping 0.2** with the same text: the meaning of `DRAW_MASK` changes, and D-114
  increments the minor for any change of meaning.
- **Reporting a missing mask as a problem**, like a missing pixel image: §9.9.2 says it
  is not an error, and the canonical description would then count it as one.
- **Rejecting a coverage resource registered without its feature** (not storing it):
  the stream is already in violation; keeping it lets the checker report what follows
  without cascades of unrelated problems.

**Rationale.**
- The decoders can be completed and tested on the host, with vectors and a reference
  renderer, before any drawing or server code depends on them.
- Not listing the features in production components keeps the deployed behaviour of
  0.2 apart from the version, until the client can draw masks and the server can
  produce them.

## D-117 · 2026-12-09 · Win32 coverage-mask rendering (0.x-M2)

**Context.** Protocol 0.3 decodes coverage masks (D-116). Checkpoint 0.x-M2 adds the
Win32 client's drawing of MASK1 and MASK2 (`PROTOCOL.md` §9.9), the features it lists by
display, and the handling of display changes during a session (§6.5; ROADMAP 2.5e,
"Known limitation"). The mask study (`docs/m2/MASK_STUDY.md`, D-099 to D-105)
recommended MASK1 by GDI (`StretchDIBits` with ROP `0xE20746` and a brush) at every
depth, and MASK2 composed in software in a band of the display's own format.

**Decision.**
- **Band.** On a direct-colour display whose pixel format is 16-bit 5-5-5, 16-bit
  5-6-5, 24-bit BGR or 32-bit BGRX, the drawing band is a bottom-up DIB section in that
  exact format (`BI_BITFIELDS` for 5-6-5). The format is detected from the raw bytes of
  four probe pixels (red, green, blue, white) set in a compatible bitmap and read with
  `GetBitmapBits`, not from the bit count. On any other display (another 16-bit
  layout, fewer than 8 bits), or if a DIB section cannot be made, the band stays the
  compatible bitmap of 2.5c and no mask feature is listed.
- **MASK1 and MASK2 are both composed in software** into the DIB band's pixels at 16,
  24 and 32 bits. This departs from the study's GDI path for MASK1 at those depths.
  - Coverage 0 leaves the pixel untouched, bit for bit.
  - Full coverage writes the **ink**: the pixel that this client's own solid fill of
    the colour gives (`ExtTextOut` with `ETO_OPAQUE`, as `draw.c` fills) in a 1 x 1
    DIB section of the band's format, read back once per colour and kept in an
    eight-entry ring. Rule 2 of §9.9.5 then holds whatever rounding the fill uses.
  - Partial coverage (MASK2 values 1 and 2) widens each channel level to 8 bits
    (§4.2), computes `R` and stores `R` quantized to the format, `q_ref`: zero level
    error. 16-bit formats use per-ink tables of 32 or 64 entries per channel; 24 and
    32 bits use a division table. Integer arithmetic only.
  - The 5-5-5 bit 15 and the 32-bit X byte are kept on partial pixels.
  - Runs of zero mask bytes are skipped without touching the band.
- **256-colour palette display** with the identity palette of 2.5e active: the band
  stays the compatible bitmap, and MASK1 is drawn by `StretchDIBits` of the 1-bit rows
  (colour table black, white) with ROP `0xE20746` and a solid brush of the same
  `PALETTEINDEX` colour that fills use. The brush is kept while the colour and the
  drawing palette (`pal_serial`, D-110) stay the same. MASK2 is not listed at 8 bits
  (D-103). Without the identity palette, no mask feature is listed.
- **Features in `HELLO`:** 9 and 10 on the four direct-colour formats; 9 alone at 8
  bits with the identity palette; neither otherwise.
- **Display changes.** On `WM_DISPLAYCHANGE` the band, the palette and the mask state are
  freed and made again for the new display. If the network session has enabled a mask
  feature that the new renderer cannot draw, the client closes the session and requests
  the current address over a new connection, whose `HELLO` lists what the display
  supports now. The same check runs when `HELLO_ACK` arrives. A mask is never drawn
  with fewer levels than negotiated.
- **Masks not held** (never registered, freed, refused) or incomplete draw nothing
  (§9.9.2) and are counted. Local fixtures keep accepting any feature: a fixture that
  enables MASKS_2BPP on an 8-bit display shows those masks as not drawn, counted.
- **Ordinary rendering** goes into the same DIB band. Fills, text and images are then
  drawn by GDI's DIB engine instead of the display driver. At 16 bits the two can map
  the same RGB colour to levels one apart (MASK_STUDY §14 found driver levels that are
  not bit replication). Within the client, rendering stays consistent (masks, fills and
  the test-mode compares all go through the band); against earlier builds, visible
  colours may differ by one level. The hardware regression at 16 bits is part of the
  checkpoint's physical validation.
- **Host validation** (no hardware in this decision):
  - `tests/test_maskpx.c` checks the portable composition against independent
    references (the level definitions, libsplitweb's `sw_mask_mix` and
    `sw_mask_value`), exhaustively per colour and level;
  - `tests/test_mask.c` runs `mask.c` against a GDI mock (`tests/maskmock`). The mock
    models the device formats, DIB sections, the fill rule and the palette band's ROP,
    with device variations: a fill that rounds instead of truncating, a display driver
    that rounds, DIB sections refused, `GdiFlush` missing. Reference pixels come from
    `refclient/splitweb/masks.py` (`tests/gen_maskref.py`), drawn in each format's own
    levels, with overlapping and clipped masks and many band and tile sizes.
  - In test mode, `mask verify` and `mask selftest` check the real band in memory,
    with no screenshots.

**Alternatives.**
- **MASK1 by GDI at 16, 24 and 32 bits**, as the study recommended. A plain brush is
  dithered at 16 bits, and the snapped brushes were dithered or one level off (D-105);
  `GetNearestColor` gave a uniform colour that is not necessarily the fill's pixel. Full
  coverage equal to a fill would have needed a second mechanism, and there would be two
  drawing paths per depth. Composition was as fast in the study: native 2-bpp 2 280 µs
  per band against 1-bpp 2 263–2 332 at 16 bits, 3 031 against 3 120 at 24 bits
  (Pentium 233), and MASK1 composition is simpler than MASK2.
- **Keeping the compatible-bitmap band** and composing each mask in a separate DIB, then
  copying it into the band: an extra copy and GDI calls per mask, and the band's pixels
  must be read first for partial coverage.
- **The format from the bit count:** 16 bits is 5-5-5 or 5-6-5 depending on the driver.
- **Two-level MASK2 at 8 bits:** fewer levels than negotiated (D-103, D-107).

**Rationale.**
- Exactness by construction: coverage 0 and full coverage are exact byte copies, and
  partial coverage stores `q_ref` itself, so the tolerance of §9.9.5 is not used.
- One composition path for all direct-colour depths, tested on the host bit for bit
  against the reference renderer.
- The display-change handling satisfies §6.5 without a second drawing path: a session
  keeps its features or is renegotiated.

**Open, for the physical validation:**
- drawing and paint time with masks, and copying a DIB band to the screen, on the
  Pentium 233 at 24 and 16 bits;
- the 16-bit regression of ordinary rendering (TR) with the DIB band;
- the palette band and brushes at 256 colours, in the foreground and the background;
- `WM_DISPLAYCHANGE` on a real mode change, and on Windows 95;
- end-to-end reconnection, which needs a server that enables masks (0.x-M3).

**Outcome, 2026-12-09.** Physical validation passed at 24 and 16 bits on the Pentium 233
(exact verification, compares identical; `docs/BENCHMARKS.md`). At 16 bits the DIB band's
transfer to the screen costs 31.7 ms per 640×400 viewport, where the compatible bitmap's
copy is not measurable, and ordinary full repaints are 46 % slower than in 2.5e. The
colour difference against the driver at 16 bits is not observable without screen
read-back. 256 colours, a real mode change and Windows 95 remain open.

**Amendment, 2026-12-09: accepted limitation.** The 16-bit functional validation of
0.x-M2 is accepted. The 16-bit performance regression of ordinary rendering with the DIB
band (full repaint +46 %, 56.1 to 82.1 ms; 300-row scroll +23 %, 35.2 to 43.2 ms, against
2.5e) is accepted as a known, temporary limitation of this decision. The renderer is not
changed at this stage.
- Alternative considered: choosing the buffer adaptively now, per document or per drawing
  band (compatible bitmap where a document or band has no masks, DIB band where it has).
  Rejected for now for lack of evidence.
- Rationale: the relative benefit of the compatible bitmap and of the DIB band depends on
  how masks are distributed across real documents, viewports and drawing bands, which has
  not been measured on a representative sample. Adaptive rendering is not assumed to be
  faster, and it adds complexity, memory and GDI operations.
- Follow-up: a workload characterization study, recorded and not started
  (`docs/ROADMAP.md`, "Mask workload characterization"), will select the physical
  benchmarks that decide between the options.
- Remaining for 0.x-M2: physical validation at 256 colours, after the operator changes the
  display and the run is explicitly authorized; then closure after review.

**Outcome at 256 colours, 2026-12-09.** Passed on the Pentium 233: MASK1 by the palette
band is exact, MASK2 is not offered (caps 1), and the palette regression TP gives the same
results as the 2.5e final run. Physical validation of 0.x-M2 is complete at 24, 16 and 8
bits (`docs/BENCHMARKS.md`). Still open: a real mode change during a session, Windows 95
and the 486, end-to-end reconnection (0.x-M3), and the 16-bit colour difference against
the driver.

**Closure, 2026-12-09.** Checkpoint 0.x-M2 is accepted and closed. Host validation and
physical validation at 8, 16 and 24 bits on the Pentium 233 are sufficient, subject to the
limitations below. The renderer is accepted and kept unchanged (DIB band at 16, 24 and 32
bits; compatible-bitmap band with the palette ROP path at 256 colours). The compares of
the physical runs were against the real screen at 24 bits (read-back available) and
against the test-mode shadow buffer at 16 bits and at 256 colours (raw 8-bit indices at
256 colours). Remaining limitations: actual network mask negotiation (no server enables
masks before 0.x-M3; the `HELLO` feature list was exercised on hardware only through
local fixtures); end-to-end reconnection after a display change (needs 0.x-M3); a real
display-mode change during a session (`WM_DISPLAYCHANGE` only simulated by `mask
display`); Windows 95 and the physical 486; the 16-bit colour difference between the DIB
engine and the driver (not observable without screen read-back). The 8-bit TP scrolling
observation (+24 %, 47.2 against 37.9 ms, single sample) is deferred to the 2.5d
performance investigation, with the 16-bit regression and the display-driver acceleration
item. The 2.5e manual palette acceptance remains pending and separate.

## D-118 · 2026-12-09 · Pre-release corrections before the public release, and their order

**Context.** The manual browsing triage of client 0.3-M2 (`docs/BENCHMARKS.md`, "Manual
browsing triage, client 0.3-M2, 2026-12-09") found server stalls without deadlines, image
bytes that dominate the wire size, and a decoded-image cache too small for common images.
Checkpoint 0.x-M2 is accepted and a public binary release was being considered.

**Decision.**
- The public binary release is postponed until the checkpoints below are complete and
  physically validated. Each checkpoint stops for review before the next starts.
  - A: server correctness and responsiveness (P1 font mapping, P2 deadlines, cancellation
    and observability, P3 capture consistency, P4 HTTP diagnostics).
  - B: client corrections (P5, P9, a persistent unencrypted-connection indicator in place of
    the title prefix) and the adaptive decoded-image cache (D-119).
  - C: protocol 0.4, compressed image transport (D-120).
  - D: integration and validation at 0.4.
  - E: public release, after final acceptance. Nothing is published, tagged or pushed
    without explicit authorization.
- 0.x-M2 stays accepted. 0.x-M3 is not started.
- Deferred and kept separate: 0.x-M3 server mask generation; mask workload
  characterization; DDB/DIB adaptive rendering; driver acceleration comparison; MMX and
  other accelerated implementations; compressed resource caching and on-demand image
  tiles; verification-page handling (P7); oversized-image downscaling and other fallback
  policies (P6) beyond the adaptive budget.
- Resources that still cannot fit are handled safely and reported clearly.

**Alternatives.**
- Release 0.3-M2 now with known limitations. Rejected: raw image transport and a fixed
  3 MiB cache make common pages unusable, for example a 12.5 MB infographic and about
  2.5 MB per NVIDIA page on the wire.
- Start 0.x-M3 first. Rejected: masks do not address these defects.

**Rationale.** The findings of the triage; the checkpoint plan is in `docs/ROADMAP.md`
("Pre-release corrections and protocol 0.4").

Checkpoint contents revised by D-121 (B: client corrections only; adaptive memory budget
and cache in C).

## D-119 · 2026-12-09 · Adaptive decoded-image cache in the Win32 client

**Context.** The client's decoded-image cache has a fixed profile of 3 MiB. The G1
infographic (964x6 472) is 12 478 016 bytes as RGB555 and is dropped. The Pentium 233 test
machine has about 23 MB available during tests (`docs/BENCHMARKS.md`), and the server
already honours the cache budget advertised in `LIMITS`. This entry records the principles;
the implementation details are recorded at checkpoint B.

**Decision.**
- The maximum decoded-image cache budget is up to 30 % of the physical RAM recognized by
  the operating system, further limited by the memory currently available, the client's
  other allocations and the needs of the operating system. A configurable manual limit
  remains.
- The budget is a ceiling: it is neither reserved nor allocated at start.
- Accounting stays strict and separate for decoded resources, documents, rendering buffers,
  network buffers and decoder workspace. Allocations stay bounded and allocation failure
  stays graceful.
- The effective budget is sent to the server in `LIMITS` `image_cache`.
- Low-memory configurations and the 486/387 baseline remain supported. Existing memory
  profiles and protocol limits are reconciled with the policy; no safety limit is removed
  silently.
- Images are not downscaled unconditionally.

**Alternatives.**
- Keep the fixed 3 MiB profile. Rejected: it drops common large images such as the G1
  infographic (12 478 016 bytes as RGB555).
- Downscale oversized images on the server. Deferred (P6).

**Rationale.** With about 23 MB available on the 64 MiB Pentium 233, a larger ceiling is
usable, and the server already honours the advertised budget.

Superseded in part by D-121 (two-level cache; budget split; moved to checkpoint C).

## D-120 · 2026-12-09 · Protocol 0.4: compressed image transport

**Context.** Wire sizes measured in the triage (`docs/BENCHMARKS.md`) are 2.5 MB for the
NVIDIA page, 3.0 MB for the G1 article and 2.1 MB for the Microsoft page, mostly image
bytes, over slow legacy links. This entry records the principles; the wire format is
specified at checkpoint C, in `docs/PROTOCOL.md` and `protocol/vectors/` before code.

**Decision.**
- The experimental protocol advances to 0.4 under the exact-version policy (D-114), with
  no compatibility with 0.3.
- Initial transport codecs: JPEG baseline (photographic and continuous-tone images),
  DEFLATE (lossless bitmaps and masks) and RAW (fallback when compression is unsuitable or
  gains nothing).
- The protocol separates the transport codec, the decoded pixel format, the encoded size,
  the decoded size, the dimensions, and the codec capabilities and negotiation. RGB555,
  PAL8, MASK1 and MASK2 stay decoded formats. JPEG is never used for masks or for resources
  that need exact pixels. The deterministic conversion to the negotiated decoded format,
  including palette handling, is specified.
- Cache accounting uses the decoded cost, never the wire size.
- Decoders validate dimensions, declared sizes and budgets before allocating, and reject
  malformed, truncated, oversized and inconsistent data. They guard against overflow,
  excessive decoder allocations and decompression bombs; decode incrementally into the
  final allocation where practical; avoid holding the full-size compressed data, an RGB888
  image and the decoded image at the same time; and bound their workspace independently of
  the image size where possible. Fragmented-message handling and the resource lifecycle are
  kept; a failed or incomplete resource is never drawable.
- Server policy: JPEG for photographic images at a documented initial quality; lossless
  coding for text-heavy images, diagrams, infographics and masks; RAW when compression does
  not help. Rendered appearance, dimensions, clipping and CSS effects are preserved.
  Passthrough of the original JPEG is optional and only with established equivalence.
  Encoded bytes, decoded bytes, codec, ratio and encoding time are recorded.
- Mature existing C libraries with compatible licences are used, with OpenWatcom,
  portability, memory and 486/387 use verified. No codec is written from scratch.
  Alternative codecs and accelerated implementations come later.

**Alternatives.**
- Keep raw transport. Rejected as the normal representation.
- A broad codec study first. Rejected: JPEG and DEFLATE are mature and sufficient as a
  start.
- A single lossless codec only. Rejected: photographs compress poorly without loss.
- Write own codecs. Rejected for risk and effort; D-037 allows using libraries, and copying
  source only after a licence check.

**Rationale.** The measured wire sizes are dominated by raw image bytes; compression
addresses them while keeping the decoded formats and the cache accounting unchanged.

Amended by D-121 (JPEG quality by decoded size; placeholders).

## D-121 · 2026-12-09 · Two-level compressed image cache, JPEG size policy and visible placeholders (revises D-119 and D-120)

**Context.** D-119 planned a decoded-image cache sized up to 30 % of the physical RAM, and
D-120 planned compressed transport with a decoded cache behind it. Storing every received
image decoded keeps the memory cost of large images unchanged by compression: the G1
infographic (964x6 472) is 12 478 016 bytes as RGB555 and was dropped by the earlier 3 MiB
cache. The Pentium 233 test machine has 64 MB of RAM. This entry revises the cache
architecture, the checkpoint contents and the handling of images that cannot be shown.

**Decision.**
- Checkpoints (revises D-118): A server corrections P1 to P4 (unchanged); B client
  corrections only (P5, the persistent unencrypted-transport indicator in the status area,
  independent of transient messages, so that upstream HTTPS is not mistaken for an encrypted
  Splitweb transport, and P9); C protocol 0.4 specification, compression, the two-level
  resource cache, the memory budget and the placeholders; D integration, host validation and
  preparation of bounded physical tests, run only with separate authorization; E physical
  validation, documentation, public package and release preparation. Each boundary stops for
  review. Nothing is published, tagged or pushed without authorization. 0.x-M2 stays
  accepted; 0.x-M3 is not started.
- Codecs: as in D-120 (JPEG baseline, DEFLATE, RAW; mature licence-compatible C
  implementations, none written from scratch; 486/387 baseline and OpenWatcom kept; exact
  single-version policy, no 0.3 compatibility). The protocol separates the transport codec,
  encoded size, decoded size, pixel format and dimensions.
- JPEG policy: practical browsing on memory-constrained machines takes priority over maximum
  fidelity. The initial quality follows the decoded image size: up to 64 KiB, 85; 64 to
  256 KiB, 70; 256 to 512 KiB, 50; 512 KiB to 1 MiB, 30; above 1 MiB, 15 to 20. These are
  initial engineering defaults, not established optima. Above 512 KiB aggressive compression
  is justified, and above 1 MiB substantial degradation is acceptable. Lossless coding is
  preferred where it gives a suitable representation within the budget; masks are always
  lossless. Encoded sizes and ratios are recorded, since quality does not guarantee a size.
  No codec-selection study comes first.
- Two-level cache in the client. L2, the primary cache, holds encoded image resources. L1, a
  smaller bounded cache, holds decoded images ready for drawing. Images are decoded when
  needed for presentation, decoded entries are reused while held, and L1 evicts by simple
  LRU while the encoded form stays in L2. Ordinary repaints and scrolling do not decode
  again when L1 allows reuse. JPEG is a transport and L2 encoding, not a transport encoding
  followed by permanent decoded storage. The renderer stays simple; GDI, clipping, layering
  and palette behaviour are preserved. Not now: tiles, independently compressed bands,
  partial decoding, network requests for visible regions, disk-backed caching.
- Memory budget (replaces the budget of D-119): up to 30 % of the physical RAM recognized
  by the operating system is the aggregate ceiling for the image caches, subject to the
  memory available and the client's other needs. The initial configurable split is up to
  25 % encoded (L2) and up to 5 % decoded (L1); these are starting values, not fixed
  reservations, and nothing is allocated in full at start. Accounting is explicit for
  encoded resources, decoded resources, decoder workspace, temporary allocations, document
  storage, network buffers, rendering buffers and GDI resources. Peak allocations,
  including decoder workspace, stay within safe limits. Manual limits and graceful
  allocation failure remain. The limits are advertised to the server, with the
  encoded-cache capacity distinct from the maximum decoded image size. The existing memory
  profiles and the protocol's resource accounting are reconciled with this policy.
- Oversized and unavailable images are never silently omitted and leave no unexplained
  holes. When an image cannot be stored or decoded safely within the limits, the client
  draws a visible placeholder with one of the English messages "Image too large", "Image
  cache full", "Image unavailable" or "Image decoding failed"; client and server
  diagnostics distinguish these cases. The element's dimensions, layout, scrolling
  coordinates and links are kept. For very tall images the message is visible wherever the
  region is shown, not as one label that may lie outside the viewport. An image may fit the
  encoded cache and still exceed the decoded limit; this is handled explicitly. Limits are
  not bypassed, no temporary full-size bitmap is allocated outside the budget, and there is
  no partial decoding: some exceptionally large images are not displayed in this first
  implementation. The motivating case is the G1 infographic (964x6 472, 12 478 016 bytes
  decoded as RGB555): it is displayed within safe limits or visibly explained.
- Correctness and security: dimensions, encoded and decoded sizes, codec parameters,
  integer arithmetic and the resource lifecycle are validated strictly. Encoded resources
  are validated (structure and resource limits) before they become usable; deferred
  decoding does not defer that validation. Decoder allocations and execution are bounded.
  Malformed, truncated and inconsistent resources are rejected safely. Malformed protocol
  data is distinguished from valid images that cannot be rendered because of local resource
  limits. Lossless decoding is exact; JPEG tolerances are documented. libsplitweb, the
  Python reference, the synthetic and browsing servers, the Win32 client, the vectors and
  the tools are updated together.
- Validation (C and D): encoded and decoded sizes, compression ratios, network traffic,
  decode latency, first-render latency, repaint and scroll latency, L1 hit and eviction
  counts, frequency of repeated decoding, peak memory, placeholder correctness, memory and
  GDI accounting; repeated repaints, cache pressure, large images, malformed input,
  allocation failures and low-memory profiles; existing workloads are reused.
- Deferred: image tiling and segmentation; partial decoding and random-access regions;
  on-demand image retrieval; disk-backed caching; alternative modern codecs; adaptive
  quality beyond the size thresholds; MMX codec acceleration; DDB/DIB adaptive rendering;
  0.x-M3 mask extraction; the earlier deferred items (mask workload study, driver
  acceleration comparison, verification-page handling P7, oversized-image downscaling P6).

**Alternatives.**
- A decoded-only cache as in D-119. Rejected: memory; compression would reduce traffic but
  not the memory cost of large images.
- Tiles, partial decoding or a disk cache now. Deferred: complexity.
- A single fixed JPEG quality. Rejected: large images dominate memory and traffic.
- Silent omission of images that do not fit. Rejected: unexplained holes in the page.

**Rationale.** Encoded images are much smaller than decoded ones, so holding the encoded
form as the primary cache and decoding on demand fits more pages in 64 MB while keeping
repaints cheap through the bounded decoded cache. Size-dependent quality targets the images
that dominate memory and traffic, and visible placeholders keep page layout and the cause of
a missing image apparent. Checkpoint contents are in `docs/ROADMAP.md` ("Pre-release
corrections and protocol 0.4").

## D-122 · 2026-12-09 · Server: two-pass font mapping, request deadline and watchdog, capture consistency, HTTP outcomes (checkpoint A)

**Context.** The manual triage (`docs/BENCHMARKS.md`, "Manual browsing triage, client
0.3-M2") found a 68 s font-mapping stage on the NVIDIA page caused by alternating style
writes and reads, in-page operations without time bounds, STOP and new navigations that
waited behind an abandoned capture, no consistency check between the DOM snapshot and the
bitmap captures, and no log of the main document's HTTP status.

**Decision.**
- Font mapping reads every computed font first (document, open shadow roots, and the
  `::before`, `::after` and `::marker` of elements with content), then writes. The read
  phase has a budget of 5 s (`MAP_FONTS_BUDGET_MS`); elements not read keep their own fonts
  and are counted as unread; past the budget nothing is read or written. A pseudo-element
  with content is marked whenever its family has a kind, instead of only when it differs
  from its element's family (the earlier rule depended on the order of reads and writes).
  Where the pseudo-element only inherits, the mark gives the font it would inherit anyway;
  where it declares its element's family while the element declares its parent's, it is now
  mapped.
- `document.fonts.ready` is raced against 2.5 s (`FONTS_READY_MS`). Each request has a
  deadline (`--page-deadline`, default 60 s); the navigation timeout is the smaller of
  `--load-timeout` and the time left. The stages load, layout, capture, convert and layout
  check are checked against STOP and the deadline before they start and logged at start and
  end.
- A watchdog thread per session ends that session's own renderer processes (SIGKILL;
  command line with `--type=renderer`, parent chain reaching the session's browser process)
  when a stage stays blocked 2 s after the request was abandoned (STOP or a newer request) or
  5 s past its deadline. The blocked call then fails; nothing is posted for an abandoned
  request. A timeout gives the error document "The page took too long to process", an
  internal error "Internal error in the Splitweb server", a network failure "The page could
  not be loaded"; the next request opens a new tab. Sandbox, network guard and per-session
  isolation are unchanged; only the session's own renderers are ended.
- A layout fingerprint (document size; position and size of every replaced element) taken
  before the snapshot and after the band screenshots triggers one recapture on a difference
  (`MAX_RECAPTURES` 1); a second difference is shown as captured and logged.
- The main document's HTTP status and redirect chain are logged, and each converted page
  gets an outcome line: content, upstream error (the site's own page is shown), or HTTP 200
  with almost no content (fewer than 64 characters and no images), reported as possibly an
  error or a page that needs scripts or verification. Failures are logged as network or
  internal.

**Alternatives.**
- Cooperative cancellation only. Rejected: it cannot stop a page script that never yields or
  a CDP call that never answers.
- `Runtime.terminateExecution` or evaluation timeouts from another thread. Rejected:
  Playwright's synchronous API belongs to the worker thread.
- Restarting the whole browser to abandon a call. Rejected: slower (a new browser and
  context), while ending the session's renderers is enough to release the blocked call.
- Unbounded recapture loops. Rejected: a page that keeps changing would never be served.
- Classifying outcomes by HTTP status alone. Rejected: an HTTP 200 can carry an error
  message (the CNN case).

**Rationale.** The triage showed the stall to come from interleaved reads and writes, not
from font loading, and that a blocked page script can hold the worker indefinitely; ending
the renderer is the only way to interrupt a synchronous call from outside its thread.
Resizing the viewport for band screenshots can change a page's layout, so the fingerprint
check keeps text and bitmaps consistent. Logging the status and outcome separates upstream
pages from Splitweb faults. Measurements are in `docs/BENCHMARKS.md` ("Checkpoint A").

## D-123 · 2026-12-09 · Client: window title from the shown document, permanent connection indicator, capability log (checkpoint B)

**Context.** The manual triage found that a document with an empty title left the previous
page's address in the window title (P5): `after_input()` composed the title before storing
the effective URL. In network mode the title also carried a "[DEVELOPMENT PLAINTEXT]"
prefix, which pushed the page's name aside, and the status strip's plaintext notice was
replaced by the next loading message. The start-up `masks:` line was written before the
palette was set up and said "offered: none" at 256 colours (P9).

**Decision.**
- The window title names the shown document: its title, else its own URL as the server
  announced it, else the address requested; it is composed after the effective URL is
  stored. The composition lives in the portable `uitext.c`, host-tested.
- The title carries no transport words. A separate, permanent indicator beside the status
  strip reads "Unencrypted connection" in network mode with the development plaintext
  transport, and is hidden otherwise. Status messages and link texts are written to the
  status strip only and never replace it. The indicator describes the connection between
  the client and the Splitweb server, not the website's: an `https://` address in the
  address bar means only that the server fetched the page over HTTPS. Local fixture mode
  keeps its "[LOCAL FIXTURE]" title prefix. The transport security policy is unchanged.
- The `masks:` start-up line states the band format only; a second line, written after
  the palette is set up (and naming whether it is active), states what the renderer
  supports. The HELLO log lists the features offered and the HELLO_ACK log the features
  enabled, by name.

**Alternatives.** A title prefix kept alongside the indicator (redundant, and it hides the
page's name in the task bar); a segment of the status strip's own text (overwritten by every
message and link text); an icon (needs resources and a legend, and is less clear on 16-colour
and 256-colour displays).

**Rationale.** A separate control is the simplest way to keep the notice visible whatever the
status strip shows, and the static-edge style available since Windows 95 sets it apart
without a new resource. Taking the title from the shown document removes the ordering
dependency instead of relying on the order of the updates.


## D-124 · 2026-12-09 · Protocol 0.4 candidate: transport codecs separate from decoded formats (accepted)

**Status.** Accepted 2026-12-09; normative wire text in `docs/PROTOCOL.md` 0.4, policy in `docs/IMAGES.md`.

**Decision.**
- `REGISTER_IMAGE` carries the decoded format, the codec, the dimensions, `decoded_size` and
  `encoded_size`.
- The codecs are RAW (always available), DEFLATE (a zlib stream; feature 11) and JPEG
  (baseline, in a narrow profile; feature 12).
- Masks are RAW or DEFLATE only.
- JPEG output is converted to the session format by fixed truncation. In PAL8 sessions it is
  mapped to the nearest palette entry through a 15-bit table.

**Alternatives.**
- A separate CODECS capability. Rejected: features already provide negotiation, enabling by
  the server and dependency rules.
- Codec parameters in `REGISTER_IMAGE`. Rejected: they duplicate the stream headers, which are
  validated at completion.

**Rationale.** D-120 and D-121. This is the smallest wire change that keeps 0.3's lifecycle and
layouts.

## D-125 · 2026-12-09 · Shared image budget: server-managed encoded cache, client-local decoded cache (accepted)

**Status.** Accepted 2026-12-09; normative wire text in `docs/PROTOCOL.md` 0.4, policy in `docs/IMAGES.md`.
Refined on acceptance:
- D counts every paintable document: the shown one, and the one being sent.
- The server may free images that only the previous document uses. Those images draw as
  "Image unavailable" until `END_DOCUMENT`.
- Every image is complete or freed by `END_DOCUMENT`.

**Decision.**
- `LIMITS` advertises `max_images`, the aggregate `image_budget` A, a `decode_reserve` R,
  `max_encoded` and `max_decoded`.
- The server keeps the encoded total U ≤ A − max(R, D), where D is the largest decoded image
  of the current document. It never frees images that the current document refers to.
- The client never evicts encoded resources. It holds decoded copies within A − U, evicting
  them least recently used first.
- RAW images are their own drawable form.

**Alternatives.**
- Fixed 25 % / 5 % partitions. Rejected: an image above 5 % of RAM could never be shown.
- Client-side eviction of encoded resources. Rejected: it breaks the server's exact
  accounting, and the active document's resources would no longer be guaranteed.
- An adaptive memory manager. Rejected: complexity.

**Rationale.** A single inequality gives borrowing in both directions under the aggregate
ceiling of D-121.

## D-126 · 2026-12-09 · Memory budget from physical and available memory (accepted)

**Status.** Accepted 2026-12-09; normative wire text in `docs/PROTOCOL.md` 0.4, policy in `docs/IMAGES.md`.
Refined on acceptance:
- There is no floor above the safe value. Below A_min (128 KiB, a client default) the client
  advertises `image_budget = 0` and shows that memory is insufficient.
- The constants are client defaults, not protocol requirements.

**Decision.**
- A = min(30 % of P, V − O − W_max − H, manual value), with a floor of 512 KiB.
- R = A/6; `max_decoded` = min(15A/16, 16 MiB); `max_encoded` = A − R.
- H = max(2 MiB, P/16). P and V come from `GlobalMemoryStatus` at session start. A swap guard
  runs before decoded allocations of 1 MiB or more.
- Memory profiles lose `cache_kib` and are chosen from P; `-m` still overrides.
- Manual values only lower the limits.

**Alternatives.**
- 30 % of P alone. Rejected: on the 64 MiB test machine it exceeds what is available without
  swapping.

**Rationale.** D-119 and D-121 ("subject to actual available memory"); the measured 21 768 KiB
available on the Pentium 233.

## D-127 · 2026-12-09 · Decode in a paint pre-pass; sticky failure states (accepted)

**Status.** Accepted 2026-12-09; normative wire text in `docs/PROTOCOL.md` 0.4, policy in `docs/IMAGES.md`.
Refined on acceptance:
- Selection is deterministic: resident images are pinned first, then the others are taken in
  paint order and then by id.
- One release path clears pins and workspace on every exit.
- Memory-failure retries wait until the released bytes reach the image's cost, or until a new
  document ends.

**Decision.**
- Before the band loop, each paint pins the images it needs that are already resident, then
  decodes and pins the missing ones in paint order while they fit. The rest are drawn as
  "Image cache full" for that paint.
- No decoding happens inside the band loop.
- FAILED is sticky until `FREE_IMAGE`. A memory failure is retried only after the store
  generation changes.
- Decoding is synchronous, with no threads.

**Alternatives.**
- Decoding inside the band loop. Rejected: repeated decodes per band, and thrashing.
- Background or incremental decoding. Deferred (U5).

**Rationale.** It is the simplest bounded scheme with at most one decode per image per paint.

## D-128 · 2026-12-09 · Explicit image placeholders and validation stages (accepted)

**Status.** Accepted 2026-12-09; normative wire text in `docs/PROTOCOL.md` 0.4, policy in `docs/IMAGES.md`.
Refined on acceptance: PROTOCOL.md §9.4.3 makes explicit that a decoding failure leaves the
session consistent, and fixes how ids behave in FAILED and refused states.

**Decision.**
- **Placeholder object.** A new `IMAGE_PLACEHOLDER` object (reasons TOO_LARGE, CACHE_FULL,
  UNAVAILABLE, DECODING_FAILED) replaces any image the server does not send.
- **Client placeholders.** The client draws the same four messages for its own failures, as an
  opaque fill with the text repeated every 256 document pixels.
- **Validation stages:**
  - field and limit checks at `REGISTER_IMAGE`;
  - structural checks at completion (zlib header; JPEG marker walk), fatal on failure;
  - entropy-data checks at first decoding, non-fatal: `DECODE_FAILED` (12).
- **Decoding memory.** A shortage at paint time is reported as `DECODE_NO_MEMORY` (13).

**Alternatives.**
- Decoding every payload on arrival. Rejected: twice the CPU on slow machines, and no added
  memory safety.
- Treating decode errors as fatal. Rejected: they can surface long after their document.

**Rationale.** D-121's requirements for placeholders and validation.

## D-129 · 2026-12-09 · Codec libraries: zlib and IJG libjpeg 9f decoder subsets (accepted)

**Status.** Accepted 2026-12-09; normative wire text in `docs/PROTOCOL.md` 0.4, policy in `docs/IMAGES.md`.
Refined on acceptance:
- The IJG licence is accepted under the permissive free-software clause.
- The decoder subsets are vendored, with provenance and hashes recorded.
- The versions were confirmed upstream on 2026-12-09. zlib **1.3.2** is chosen over 1.4,
  whose inflate fixes concern APIs the profile does not call. libjpeg **9f** is chosen over
  release 10 (2026-01): stability is preferred over the newest version.
- Codec allocations count in peak accounting, and backing store is disabled.

**Decision.**
- **Libraries.** zlib (inflate only) and IJG libjpeg 9f (decompressor only). Both are compiled
  by the project's OpenWatcom makefiles, with workspace from a capped libsplitweb allocator.
- **libjpeg configuration.** Integer IDCT; warnings treated as failures; no fake EOI.
  *Since D-145 (2026-12-11): the integer "islow" IDCT is the current implementation
  configuration, not a protocol requirement.*
- **Server side.** Pillow and Python zlib, already used.

**Alternatives.**
- libjpeg-turbo without SIMD. The fallback: heavier build and size.
- stb_image. Rejected: full-image RGB888 decoding.
- picojpeg / TJpgDec. Rejected: accuracy, maintenance or licence.
- miniz. The fallback for inflate.

**Rationale.** D-120 and D-121: mature, small, C89 and boundable implementations.

## D-130 · 2026-12-09 · Protocol 0.4: client checks, server obligations and budget enforcement points

**Status.** Accepted 2026-12-09 (interpretations from C2a, accepted with C2a); normative text in
`docs/PROTOCOL.md` §9.4.2, §9.4.5 and §10.5. No wire change; the version stays 0.4.

**Decision.**
- A registration that fails a §9.4.2 step 1 check is a violation and is never refused. Only a
  valid registration can be refused. Registration is atomic: after a refusal or an allocation
  failure only the refusal record and the highest id remain. Zero width or height is always a
  violation; id 0 is a violation in `REGISTER_IMAGE`, `IMAGE_DATA` and `FREE_IMAGE`.
- `IMAGE_DATA` and `FREE_IMAGE` for an id not registered and not above the highest id are
  ignored by the client without any answer. A reference to an id that is not held is never a
  client-side violation; a reference to a freed id is a server error that only a whole-stream
  checker reports.
- Two enforcement points: the storage ceiling A is checked by the client before every
  allocation (the refusal test at registration covers the whole `encoded_size`); the decode
  reserve rule U ≤ A − max(R, D) is a server obligation that a checker evaluates at
  `END_DOCUMENT`, when the document's references are known. The client never evaluates it and
  never relies on it for allocation safety.

**Alternatives.**
- Leaving these rules in vector comments and the reference checker only. Rejected: they are
  externally observable behaviour, which an independent implementation must be able to read in
  the specification.
- Having the client evaluate the D rule. Rejected: it needs every reference of the document,
  and the client's own checks already keep it within A.

**Rationale.** Makes the C2a interpretations normative before libsplitweb implements them
(C2b), and separates allocation safety from server conformance checks.

## D-131 · 2026-12-09 · libsplitweb 0.4 (C2b): image storage interface, checks, reference tracking and test comparison

**Status.** Accepted 2026-12-09 after review, with the corrections recorded here. The
corrections (reference tracking, filter and refusal-record changes) are specified but not yet
implemented: C2b stays pending until they are implemented and validated
(`docs/c2/C2B-REFERENCE-TRACKING.md`). *Note (2026-12-09):* the corrections were implemented
in `5622c8e` and `8eb396b` and accepted; C2b is accepted (IMAGES.md §10).

**Decision.**
- **Temporary 0.3 copy.** The Win32 client compiles libsplitweb's sources directly. During C2
  it builds against a frozen copy, `libsplitweb/v03/` (`client-win32/Makefile`, `LIBDIR`), as
  do its fixture generators and the synthetic server's workload import. The copy is removed
  when C2 completes; it is not multi-version support.
- **Image sink.** The platform stores image data through a sink of four functions: `create`
  (given the image's id, size, format, codec, `decoded_size` and `encoded_size`), `write` (a
  span of the encoded data at an offset), `read` (the stored bytes from an offset, in spans of
  any length) and `destroy`. A NULL from `create` refuses the registration with
  `OUT_OF_MEMORY`, atomically: only the refusal record and the highest id remain. A production
  sink allocates the whole encoded block in `create` (`IMAGES.md` §4.8), so storage never
  fails after registration.
- **Structural checks.** At completion the session runs the zlib header check (DEFLATE) or the
  JPEG marker walk (JPEG) over `read`, separately from any decoding. Both resume across spans.
  A sink that returns no data ends the image FAILED. RAW pixel checks run as the data arrives.
  Structural validation is not decoded-image equivalence.
- **Refusal flags.** The session takes explicit flags for the budget and count refusals instead
  of a sentinel value, since 0xFFFFFFFF is a valid limit.
- **Refusal record.** Bounded at 16 entries (`SW_REFUSED_SLOTS`); past that the oldest is
  forgotten. A forgotten id reads as stale: `IMAGE_DATA` and `FREE_IMAGE` are ignored, and a
  `DRAW_IMAGE` draws "Image unavailable" instead of "Image cache full" (PROTOCOL.md §9.4.5,
  §9.10.2). A record never holds storage or cost; ids only increase, so a forgotten id never
  names a new image. `IMAGES.md` §2 said 64 entries; it is corrected to 16.
- **`refusals_lost` is removed.** In 0.3 it downgraded unknown `IMAGE_DATA` and `FREE_IMAGE`
  from violations to information in strict mode once refusals had been forgotten. In 0.4 the
  highest-id rule (§9.4.5) decides that without any refusal history, and nothing reads the
  field. A diagnostic counter, if the Win32 client wants one (C2f, `imgstat`), is specified
  there.
- **Checker mode after a violation.** An invalid registration is never refused (D-130). When
  `max_images` images are live, the checker keeps it in a spare refusal slot if one is free,
  so diagnosis can continue; the table stays bounded at `max_images` + 16 slots. A strict
  client never stores an invalid registration: the decoder stops before the session sees it.
- **Reference tracking (PROTOCOL.md §10.5, "Frees of referenced images").** Each held image
  carries two flags: *referenced by the document being received* and *referenced by the last
  document*. A `DRAW_IMAGE` or `DRAW_MASK` inside a document that names a held image sets the
  first, whatever the object's kind check, visibility or storage. `END_DOCUMENT` moves the
  first flag to the second for every image and clears the first; `BEGIN_DOCUMENT` clears the
  first (abandoning a document left open); releasing an image clears both with its slot. A
  `FREE_IMAGE` of an image with the first flag inside a document, or with the second flag
  outside one, is reported as a server error at a new severity that never stops a strict
  client and sends no `CLIENT_ERROR`; the image is released as before. Two flags suffice: the
  rules concern only the document being sent and the last document, and the "will refer to"
  half needs the rest of the stream, which no bounded state provides. A re-registration of a
  held id (a violation, checker mode only) keeps the id's flags, since a reference names the
  id; a free ends them, so a re-registration after a free starts without references.
- **Test comparison.** libsplitweb's conformance and differential tests compare against the
  reference's description, with these documented differences:
  - for vectors whose expected text depends on decoding (62, 63, 64, 71, 72, 77, 78, 79), the
    expected text is the reference's `--no-decode` description; they stay pending full
    validation until codec integration and decoding (C2d);
  - the decode reserve rule U ≤ A − max(R, D), which §10.5 makes a server obligation that a
    client does not evaluate, is removed from the reference's text (vectors 73, 78);
  - a `DRAW_MASK` of a freed mask is rewritten as the client's note for a mask not held
    (vector 52, frame 7): a bounded client cannot tell a freed id from a forgotten refusal or
    a legally skipped id;
  - notes are moved before problems only in a frame where such a rewrite happened.

  Frees of referenced images (vectors 52 frame 6, 76 frame 12, 77 frame 15) are no longer
  filtered: the client detects them. The test checker's own sink keeps compressed data in a
  buffer that grows with the data received, so a large declared `encoded_size` costs nothing
  until its data arrives; if it cannot grow, the checker's output says so.

**Alternatives.**
- Migrating the Win32 client within C2b. Rejected: outside the phase (C2e).
- A sink with a single in-memory buffer owned by libsplitweb. Rejected: storage stays the
  platform's (a DIB on Win32, `IMAGES.md` §2), and a 16-bit target needs bounded spans.
- Decoding in the checks. Rejected for C2b: the codec libraries are integrated in C2c and C2d.
- Changing the vectors' `.txt` to libsplitweb's output. Rejected: expected results stay
  independent of the implementation.
- Treating every free of a referenced image as a whole-stream check (the first proposal of
  this decision). Rejected in review: the references already received are known to the client
  at the free, and filtering them hid server errors a streaming client detects.
- A history of freed ids, to report references to freed images. Rejected: unbounded, and ids
  may legally be skipped.
- Reference counts per image instead of flags. Rejected: the rules need only whether a
  reference exists, per document.

**Rationale.** Keeps allocation safety in the client and conformance in the reference, keeps
storage pluggable and bounded, reports every server error that bounded streaming state can
detect, and keeps the remaining differences from the reference explicit and listed.

## D-132 · 2026-12-09 · Open Watcom runtime licensing and toolchain provenance for binary releases

**Status.** Accepted 2026-12-09 as a reasonable technical interpretation, subject to the legal
uncertainties listed below. Not legal advice and not a guarantee of compliance.

**Context.** The Open Watcom licensing review done for W9xRunner (a separate project built with
the same toolchain) applies to Splitweb. The installed Open Watcom files that Splitweb uses
(`wcc386`, `wlink`, `license.txt`, `clib3r.lib`, `kernel32.lib`, `user32.lib`, `gdi32.lib`) are
byte-identical to the toolchain archive with SHA-256
`04dad87fb4193e697cdfb6ad3a32c92c8ea58ae1e4aa2dddddfedd52b25753d5` (checked 2026-12-09).

**Decision.**
- **Licensing.** Splitweb's own code stays MIT. The statically linked Open Watcom C runtime is
  Covered Code under the Sybase Open Watcom Public License 1.0; a client binary is a Larger Work
  (§4). No runtime or linker-output exception is assumed. The runtime is linked unmodified, so
  §2.2(b)–(c) (marking and publishing Modifications) do not apply; they would if runtime or
  startup code were ever changed or replaced.
- **Notices.** A binary release carries:
  - the §2.2(d) notice in the program itself (Help, About; `a351ac2`) and in the related
    documentation, with the source location pinned to an upstream commit;
  - the full OWPL text (`OWPL.TXT`), the MIT licence, and a `NOTICE.TXT` with the §2.2(e)
    statement (the runtime portions remain under the OWPL; differing terms are offered by the
    Splitweb author alone) and the runtime's copyright notices.

  `client-win32/tests/check_exe.py` fails a build whose executable lacks the notice, the pinned
  URL or the runtime copyright string.
- **Provenance levels.** Every binary release states the level reached by its toolchain, and
  never a higher one:
  - *reproduced*: confirmed by an independent rebuild of the toolchain;
  - *dated-release match*: the toolchain archive is byte-identical to an asset of a dated
    upstream release whose tag points to the commit; worded "inferred from CI evidence, not
    independently confirmed";
  - *rolling only*: not sufficient for a release.

  The current toolchain is at the dated-release match level (upstream `2026-12-05-Build`,
  commit `863c45c6e5a507a5466c38fbbb7cf1171b23c5f8`).
- **Evidence.** For every validated or released executable, kept locally outside Git: the
  executable, its link map and objects, the banners, the host check output and a SHA-256 list.
  The toolchain archive and the upstream source archive are kept once, in a local store shared
  by the projects that use the toolchain and keyed by the archive's SHA-256; project records
  refer to the hash, never to another repository's layout. An independent backup is required.
- **Release.** D-118's gate stands: no separate 0.3-M2 binary release; the public binary
  release waits for checkpoint E and protocol 0.4. The validated 0.3-M2 executable, its hash and
  its records are kept unchanged. Its link map and objects were not preserved, and they are not
  reconstructed: a rebuild would not be the validated artefact. The procedure is
  `docs/RELEASING.md`.
- **Plaintext.** A public preview without encrypted transport needs explicit approval and is
  restricted to isolated development networks; it is never presented as suitable for
  Internet-facing use, credentials or sensitive browsing.
  *Superseded in part by D-140 and D-142 (2026-12-11): release notes describe plaintext on a
  trusted network isolated by the operator; the Internet and sensitive credentials remain excluded.*

**Unresolved.**
- Whether a notice reachable from Help, About is "prominent" under §2.2(d); the licence does not
  define the term. A notice also shown at startup would be a more cautious reading.
  *For 0.5-A the maintainer retained the About notice, with the package's `NOTICE.TXT` (D-210).*
- How specific the source location must be; the pinned commit is a precaution.
- The revision of the toolchain is not reproduced (dated-release match only).

**Alternatives.**
- Releasing the validated 0.3-M2 executable with documentation-only notices. Rejected: §2.2(d)
  asks for the notice in the code itself, and the release gate of D-118 stands.
- Rebuilding `7da14cf` to recover the 0.3-M2 link map. Rejected: the result would not be the
  validated artefact.
- Committing the toolchain and source archives to Git (about 220 MB of third-party binaries), or
  referring to the rolling `Current-build` tag, which moves daily.

**Rationale.** Reuses an existing review of the same toolchain and licence instead of repeating
it, implements the notice that D-018 already planned, and keeps strong evidence apart from a
reproduced build.

## D-133 · 2026-12-09 · Codec integration architecture (C2d)

**Status.** Accepted 2026-12-09 with a scope correction and the decisions below; the plan is
`docs/c2/C2D-CODEC-INTEGRATION.md` (§0 records the review outcome). The implementation (d1–d6
and the focused review, `bf4e5e4`, `b52e2b3`) was formally accepted on 2026-12-09; see
"Acceptance" at the end.

**Review outcome.**
- **Platform scope.** The production target is Win32 on Windows 95/98: 32-bit flat model,
  486/387 baseline. The C89 design, explicit accounting, fixed-width types, optional codecs
  and big-endian compatibility stay. 16-bit segmented targets are not a supported target:
  their codec compilation is not a C2d acceptance criterion, and no segment abstraction or
  64 KiB limit is imposed on the Win32 implementation. Existing 16-bit results are historical
  portability evidence. A future DOS client is a separate line of work (transport, memory
  model, codecs, executable and possibly protocol); no commitment is made for it.
- **I4.** A test-only SHA-256 (FIPS 180-4) is allowed under `libsplitweb/tests/` only, with
  known-answer tests including block-boundary lengths, never linked into the library or a
  client. This does not authorize any use for transport security.
- **I1.** A PAL8 index at or above the palette count in decoded DEFLATE data makes decoding
  fail in a production client (FAILED, `DECODE_FAILED`), never clamped. Checker diagnostics
  and the ignored RGB555 bit 15 and padding stay. Normative clarification for C2e; no wire
  change.
- **I2.** The server never produces a JPEG taller than 65 500 rows; it uses DEFLATE or RAW.
  An implementation compatibility restriction for C2g, not a protocol dimension limit;
  libjpeg is not modified.
- **I3, I5, I6** as proposed; the W caps stay 48 and 384 KiB until a separate decision.

**Decision.**
- **One decode function.** `sw_image_decode` decodes one image synchronously from a request:
  the image's description, the sink's `read` for encoded spans, a row function for the
  destination, the W allocator and, for JPEG to PAL8, the palette. It holds no global or
  persistent state and never touches the session. The caller allocates the decoded copy
  (L) before the call and frees a partial copy after a failure.
- **Workspace account.** Every codec allocation is charged to W through a counted allocator
  (`sw_mem`, with `limit = W_max`) before it is made. zlib is built with `Z_SOLO` and gets the
  adapter's `zalloc` and `zfree` (with a 4-entry size table); libjpeg allocates only through a
  project jmemsys (`sw_jmem.c`). Disk backing store is refused. W is separate from A and from
  `decode_reserve`.
- **Build.** `jmemnobs.c` (malloc), `jerror.c` (exit, stdio) and `jdatasrc.c` (stdio, fake EOI)
  stay vendored but are not built. `jconfig.h` gains `NO_GETENV`. Third-party objects use their own warning flags. `SW_NO_CODECS`
  builds libsplitweb without codecs (used by the 16-bit compiles).
- **libjpeg configuration.** The adapter fills the error manager itself: errors and the first
  warning `longjmp` to the adapter. Its own source manager raises an error past
  `encoded_size`. APP0–APP15 and COM are skipped by the adapter's marker processor, and the
  colour space is set explicitly after the header, so no marker or component id affects
  colour (PROTOCOL.md §4.6.1).
- **Output.** DEFLATE writes the destination rows directly. Overrun is detected with a
  1-byte probe outside the copy. JPEG uses one RGB888 row and the §4.7 conversion into the
  destination row. No full-size intermediate image exists.
- **Outcomes.** A data failure gives FAILED. A memory failure gives NOMEM, never FAILED, and
  memory is checked first.
- **Checker decoding.** In checker mode only, the session decodes DEFLATE images at
  completion, as the reference does, so the eight vectors that depend on decoding are compared
  in full. JPEG is validated by a corpus against Pillow under PROTOCOL.md §4.6.4.

**Alternatives.** A single per-block size header for zlib allocations (rejected: inflate makes
two allocations); `jpeg_std_error` with overridden methods (rejected: it links `exit` and
stdio); `jpeg_mem_src` (rejected: it inserts a fake EOI); a full-size RGB intermediate for
JPEG (rejected: memory); decoding JPEG in the checker (rejected: the reference does not).

**Rationale.** Keeps every codec allocation inside an account checked before allocating,
keeps the vendored files unchanged, makes allocation failure distinguishable from data
failure, and validates against the existing reference without new normalization.

**Implementation outcome (2026-12-09).** Steps d1–d6 are implemented and validated on the
host (`docs/c2/C2D-CODEC-INTEGRATION.md` §11). Acceptance of C2d awaits review.
- All 81 vectors are exact with no awaiting list. GCC, Clang, ASan/UBSan and s390x pass.
  OpenWatcom 32-bit links, and the instruction check reports 486/387 only.
- In the sanitize build, `shift-base` reports are silenced only in four libjpeg 9f functions
  that left-shift signed values by design: `jpeg_fill_bit_buffer`, `jpeg_idct_islow`,
  `jpeg_idct_16x8` and `jpeg_idct_16x16`. A clang ignorelist applies to the vendored objects
  only. This hides the reports; the shifts stay undefined in C99/C11. Every other check, and
  every check on libsplitweb's own sources, stays on. No vendored file changes. (Narrowed in
  the review; plan §11.6.)
- Measured W fits the caps: DEFLATE 39 928 B; JPEG 4:2:0 at width 4 096 is 233 928 B, or
  270 792 B with PAL8. No change to W_max is proposed (I6).
- Subsampled JPEG misses the initial PROTOCOL.md §4.6.4 targets against libjpeg-turbo: libjpeg
  9f upsamples chroma by IDCT scaling (4:2:0 E_p999 58, E_mean 2.6). 4:4:4 and greyscale meet
  them. The bounds are unchanged; the choice of a bound, a reference decoder or the server's
  subsampling is open.
- The executable grows by 120 KiB, above the 70–110 KiB estimate.

**Review (2026-12-09).** C2d is provisionally accepted, pending a focused review.
- The 120 KiB growth is accepted; unused upstream functions stay.
- The W caps stay at 48 and 384 KiB.
- A comparison against the original images (plan §11.3.1) shows the following.
  - The inter-decoder difference on subsampled JPEG comes from the upsampling algorithm.
    Neither decoder is closer to the original everywhere: libjpeg-turbo is closer by up to
    0.56 dB on photographic, text and dialog content; libjpeg 9f by up to 1.0 dB on flat
    4:2:0.
  - 4:4:4 costs 1.44–1.63× the 4:2:0 size for photographic and flat content.
- A validation and encoding policy is proposed in plan §11.3.2, not adopted. PROTOCOL.md
  §4.6.4 and IMAGES.md §11 are unchanged.
- The JPEG regression fixtures are committed files, independent of the installed Pillow
  (plan §11.7).

**Acceptance (2026-12-09).** C2d is formally accepted. The acceptance covers:
- full DEFLATE vector equivalence under D-131;
- the JPEG adapter as implemented;
- the 120 KiB executable growth;
- the charged workspace measurements, with the 48 and 384 KiB caps unchanged;
- the fixed JPEG fixtures and their mandatory output-hash checks;
- the function-level UBSan `shift-base` exception for four libjpeg functions. Its limitation
  is recorded: the exception hides the reports, and the shifts remain undefined behaviour.

The UBSan exception stays open as an item for the security review milestone.

**JPEG validation policy (2026-12-09).**
- The server keeps 4:2:0 JPEG and is not restricted to 4:4:4.
- The PROTOCOL.md §4.6.4 targets (E_p999 ≤ 8, E_mean ≤ 1.0 against the reference decoder)
  stay as written. 4:4:4 and greyscale meet them. Subsampled JPEG decoded by libjpeg 9f does
  not meet them against libjpeg-turbo.
- This mismatch is an outstanding tolerance issue, documented and not resolved. It is not
  claimed that the targets are met for subsampled images.
- The accepted direction for subsampled JPEG is to measure a decoder's fidelity against the
  original uncompressed image, rather than to require near-identical output from independent
  chroma reconstruction algorithms.
- The 1.0 dB PSNR margin of plan §11.3.2 is a candidate, not a normative threshold.
- Final thresholds follow a bounded real-photograph study in C2g (IMAGES.md §11).
- Approved for C2g: when JPEG is the selected representation of a genuinely achromatic
  image, the server encodes it as greyscale JPEG.

**Alternatives.**
- Restricting the server to 4:4:4: rejected. It costs 1.44–1.63× on photographic content and
  brings no measurable gain against the original.
- Relaxing the §4.6.4 bounds now: rejected. That would be a bound fitted to one
  implementation, before a representative corpus exists.

## D-134 · 2026-12-09 · Client image store and L1 cache (C2e)

**Status.** Proposed 2026-12-09; accepted 2026-12-09 with E3 and E7 as refined below.
Implemented in libsplitweb (C2e e1–e5) with the corrections of the outcome below; C2e
**formally accepted 2026-12-09**, final correction `936f0d8`. The plan is
`docs/c2/C2E-IMAGE-STORE.md`; where the implementation differs from it, its §12 says why.

**Decision.**
- **E1, storage.** The encoded form of every codec stays in platform storage through the D-131
  sink. libsplitweb owns the policy and the accounting (U in cost units).
- **E2, decoded copies.**
  - Decoded copies are held in platform storage through new copy operations: create, row
    access and destroy.
  - The adapter writes rows directly into the copy, with no intermediate image.
  - libsplitweb owns the L1 policy: least-recently-used eviction, pins within one paint, and
    L in cost units with U + L ≤ A.
  - The C2d checker mode and the client store are exclusive.
- **E3, pin-blocked.** A decode that cannot fit only because the remaining copies are pinned
  in the current paint is "Image cache full" for that paint. It sets no memory-failure stamp
  and sends no `DECODE_NO_MEMORY`.
  - Memory failure is unchanged: the budget is impossible (decoded_cost > A − U), the copy
    allocation fails, or the workspace fails.
  - It is not subject to the retry rule and is considered again at the next paint.
  - Whether a copy can fit is decided before the copy or a workspace is allocated.
  - Without this, an image blocked by pins would never be retried before the next document.
- **E4, accounting.** A is enforced in cost units over U + L, before every allocation. The
  workspace is a nested account per decode, capped at W_max and outside A. All bytes remain
  under the session allocator's limit.
- **E5, reports.**
  - `DECODE_FAILED` is sent once per image (FAILED is sticky, and ids are not reused).
  - `DECODE_NO_MEMORY` is sent once per image per painted-document revision, on by default.
  - Both are queued in fixed per-image flags and drained after the paint.
- **E6, outcomes.**
  - Data failures, the PAL8 index rule (D-133 I1) and unreadable storage are permanent:
    FAILED.
  - Memory failures are transient.
  - UNSUPPORTED and PARAM are internal errors, handled as FAILED.
- **E7, palette.** The session parameters gain the palette colours for PAL8 sessions with
  JPEG.
  - The session copies them at init into its own storage, charged to the session allocator
    (outside A), and frees them at release. They are fixed for the session (PROTOCOL.md §6.5);
    another palette needs a new session, whose predecessor releases all of its L1 copies, so
    no decoded PAL8 copy outlives the palette it was decoded against.
  - Init returns PARAM for a palette count outside 1–256, and for a PAL8 session with JPEG
    and no palette. A JPEG image reaching PAL8 decoding without one anyway is an internal
    error (E6).
  - It is the declared protocol palette, distinct from the palette the Win32 client realizes
    on the display (IMAGES.md §2).
- **E8, renderer.** The platform keeps the record walk and reports wanted ids in paint order;
  libsplitweb decides residency, pins and placeholders.

**Alternatives.**
- A libsplitweb-owned block for encoded forms: a second storage path for no gain.
- Reusing the checker's decoded-buffer hooks: they force a copy into the device bitmap.
- Treating pin-blocked as memory failure: it can starve a visible image until the next
  document.
- A dynamically allocated report queue: unbounded metadata.

**Rationale.** Keeps one storage interface per level and fixed metadata. Every allocation
stays charged before it is made, and the IMAGES.md §4–§5 behaviour is preserved, refined
only where it would starve an image.

**Outcome (implementation, host only).**
- `src/sw_store.c` holds the L1 cache, the pins, the paint pre-pass and the reports. The
  session calls it at registration (T1), `FREE_IMAGE`, `END_DOCUMENT`, every feed and
  release. The table entry grows from 48 to 80 bytes on 32-bit; no other metadata is
  allocated.
- The invariants of the plan (§5.2) are checked after every feed and paint call in the host
  tests, including a failure at each allocation of a scripted session, release after each of
  its steps, a seeded randomized model and 1 000-paint repetition (BENCHMARKS.md, C2e).
- Departures from the plan's wording, none affecting the protocol (plan §12): a feed during a
  paint is refused with a new event, `SW_EV_BUSY`, consuming nothing and leaving the paint,
  its pins, pixel pointers, queued reports and the parser untouched (the feed result is an
  event code and cannot carry PARAM; the first implementation ended the paint instead and was
  corrected); init also checks the palette count.
- The copy operations follow the plan's conditional rule (the first implementation required
  them in every store and was corrected): all three or none; required when DEFLATE or JPEG is
  enabled or can be negotiated (in `dec.features`, in `dec.offered`, or with
  `SW_OFFERED_ANY`); a RAW-only store initializes and paints RAW images without them. A
  compressed image that a non-strict session keeps anyway becomes FAILED there (E6).
- Closure verification (plan §13): final host validation 264 154 checks, 0 failed (GCC,
  Clang, ASan/UBSan, s390x). Image table 80 bytes per entry on 32-bit, 83 200 bytes at
  `max_images` 1024 (1 024 + 16 refusal entries; allocator granule and overhead apart).
  It found one gap: the E7 init rule (PAL8 with JPEG needs a palette) did not hold through
  `HELLO_ACK`, which could choose PAL8 without the session knowing whether it was offered.
- Pixel-format negotiation correction (plan §12): the decoder parameters gain the pixel
  formats the client offered, `offered_formats` (a bit per format, `SW_FORMAT_BIT`), beside
  the features in `offered`. A `HELLO_ACK` choosing a format outside that set breaks
  PROTOCOL.md §6.4 ("the first entry of PIXEL_FORMATS that the server supports"): it is the new
  problem `ACK_FORMAT_NOT_OFFERED` (fatal in strict mode) and the format is not activated; the
  session keeps its previous one. E7 is judged from the offered formats: a store requires
  `palette_rgb` when PAL8 can be negotiated (the initial format, offered, or not checked) and
  JPEG can be enabled. An RGB-only session with JPEG needs no palette; DEFLATE and RAW PAL8
  keep their rules (D-133 I1); palette ownership, lifetime and accounting are unchanged, and a
  JPEG reaching PAL8 decoding without a palette is still an internal error (E6). The default,
  `SW_OFFERED_ANY`, checks nothing, as for features (checker tools, vectors, differential);
  under it the store assumes PAL8 can be negotiated, so the permissive default makes the
  palette rule stricter, never weaker. No wire format, protocol version or vector changes.
  Alternative not taken: a palette required whenever JPEG can be enabled, which would burden
  RGB-only clients.

## D-135 · 2026-12-09 · Win32 client integration of protocol 0.4 (C2f)

**Status.** Proposed 2026-12-09; F1–F8 accepted 2026-12-09 with these implementation
requirements: no persistent GDI object per cached image, and direct access to decoded rows;
the offered features, pixel format and palette computed before the session and used for both
it and `HELLO`, with `offered_formats` explicit; reports collected right after
`sw_paint_end`, in a queue bounded by the most one paint can produce, sent through the
existing non-blocking output with backpressure, never silently dropped and never blocking the
interface; the decoding status drawn without reentrancy and restored afterwards; the memory
categories accounted separately and without double counting; budget constants and caps
unchanged; the client on protocol 0.4 only. The plan is
`docs/c2/C2F-WIN32-INTEGRATION.md`.
Implemented in C2f f1-f6 (0d80889, 1fe1e88, 6edcea9, 28d5523, 26c2b9f, 39647b0, c6b7296);
host validation passed; hardware validation pending (D). Accepted 2026-12-10 with the
completion of C2f.

**Context.** The Win32 client implements protocol 0.3 against the frozen copy
`libsplitweb/v03/`. C2f moves it to the 0.4 library and applies the image budget, the store
and the codecs (IMAGES.md §4–§6, §8). The client creates its session before building `HELLO`
and writes the offered features into the live decoder; 0.4 needs the palette and the offered
features and pixel formats at `sw_session_init` (D-134 E7 and its correction).

**Decision (proposed).**
- The capabilities (profile, budget, codecs, pixel format, palette, features) are computed
  once per connection before the session and used both for the session parameters and for
  `HELLO`.
- F1: images (encoded, RAW and decoded) are plain heap blocks in bottom-up DIB layout from the
  client's private heap, through the session's accounting allocator; no GDI object per image.
- F2: the client offers exactly the one pixel format it offers in 0.3 (PAL8 on palette displays
  or profile 2, else RGB555), declared in `offered_formats`.
- F3: from the first C2f step until C2g the client is 0.4-only, validated on the host and with
  0.4 fixtures; the 0.3 executable and package are kept unchanged; no dual build.
- F4: physical network runs of the 0.4 client wait for C2g's 0.4 synthetic server.
- F5: image reports are drained at the end of every paint into a bounded client queue, sent
  from the message loop and flushed before every feed.
- F6: decoding feedback draws the status strip directly, without message dispatch.
- F7: `HeapAlloc` for every image block; `VirtualAlloc` only if D measures refusals.
- F8: the library's `mem_limit` is computed from the parameters (metadata, documents, A,
  W_max), so the store's accounts bind first for images.

**Alternatives.** A DIB section per decoded copy; offering RGB888 on true-colour displays; a
dual 0.3/0.4 client build; a C2f-only 0.4 replay peer; sending reports inside `WM_PAINT`;
`SetWindowText` for the decoding status; a `VirtualAlloc` path for large blocks now; keeping
`allot_kib` as a profile constant.

**Rationale.** Keeps the renderer, the palette handling and the GDI footprint of 0.3, makes
the session parameters and `HELLO` come from one computation, and keeps the production server
at 0.3 until C2g. Each alternative either adds a resource class outside the accounts or
temporary code without a validation benefit before C2g.

## D-136 · 2026-12-09 · C2f implementation choices

**Status.** Proposed with the C2f review. Revised 2026-12-10 after the report queue review:
the rationale of (a) corrected, (j) added; (a) and (j) accepted 2026-12-10. Revised again
2026-12-10 after the memory-accounting review: the wording and rationale of (c) corrected.
Accepted 2026-12-10 (items a, b, c, d, i, j).

**Context.** The implementation of D-135 (C2f f1-f6) left several details open in the plan
(`docs/c2/C2F-WIN32-INTEGRATION.md`). They are recorded here.

**Decision.**
- (a) The client's report queue holds 2 x `max_images` entries (the plan's §5.2 said
  `max_images`).
- (b) A held compressed mask whose pixels cannot be decoded in the current paint draws
  nothing, like a mask that is not held (PROTOCOL.md §9.9.2).
- (c) The metadata part of `mem_limit` includes a fixed 16 KiB explicit additional safety
  margin (`CAPS_SLACK`). The current library allocation bound does not require it.
- (d) An empty `Codecs` setting in `[images]` means the tier "RAW only": no codec is offered
  and no decoder workspace is reserved.
- (i) A byte-identical copy of the 0.3 `gen_scenes.py` is kept in `client-win32/tests_v03/`
  (with a README) for `tools/synthetic/server.py`, `gen_net.py` and
  `server/tests/test_scroll.py` until C2g. `gen_net.py` moved from `make fixtures` to the
  new target `make fixtures-net`, pending C2g.
- (j) With a connection in use, image reports are sent only while the connection of their
  session is open (states handshake and ready). While there is no connection, or it is
  still being made, they stay queued and are discarded, with the existing log count, when
  their session is released (at the next connection's FD_CONNECT, or at exit). Fixture
  mode logs them as before.

**Alternatives.** (a) A queue of `max_images` entries, dropping or merging codes. (b) Drawing
the mask partially or a placeholder in its place. (c) No slack, or a proportional one. (d)
Treating an empty value as "use the default codecs", or reserving the workspace regardless.
(i) Porting the 0.3 servers and scripts to 0.4 inside C2f; changing the scenes of the 0.3
tools; a dual build. (j) Discarding the queue when the connection closes (a later paint of
the still-shown document can queue new reports); clearing the output buffer at FD_CONNECT;
a separate output path for reports.

**Rationale.**
- (a) One paint queues at most one report per image: each listed image is decoded once
  and ends in one outcome. Paints are not held back while reports wait, so a later paint of
  the same document revision can queue a second report for the same image:
  `DECODE_NO_MEMORY`, then `DECODE_FAILED` when evictions allow a retry that fails.
  `DECODE_NO_MEMORY` is queued at most once per image per revision, and `DECODE_FAILED`
  once, because a FAILED image is never decoded again. No input is fed while the queue
  holds any report, so no new revision or image appears meanwhile, and a client (strict)
  session holds at most `max_images` images. Two entries per image therefore bound the
  queue, and nothing is dropped.
- (b) Consistent with §9.9.2 and with the rule that a mask is never drawn partially.
- (c) Every library allocation belongs to a category the limit already bounds: the image
  table with its refusal records, the palette copy, one decoder frame buffer (at most
  `max_message`), the documents (each within `doc_bytes_max`, which counts charged bytes,
  headers, titles and object-id maps included; at most two at once), the image blocks and
  decoded copies (charged below their cost, so within A) and one decode's workspace (within
  W_max). The margin is therefore not compensation for unaccounted allocations. It is kept
  as an explicit reserve against future library changes. It is not a model of the Windows
  heap's own overhead, which has not been measured. A host test with the limit computed
  without the margin (`test_caps`, "pressure") holds every category at its highest practical
  value at once and finds no refusal by the limit.
- (d) A setting that lists no codec leaves no codec to offer, so no workspace is needed.
- (i) Keeps the 0.3 synthetic server, `gen_net.py` and `test_scroll.py` working until C2g
  without changing their scenes, the same pattern as `refclient/v03` and `libsplitweb/v03`.
- (j) The old session and its document stay shown after a disconnection and can be painted,
  which can queue reports. Writing them then reached a dead output buffer (counted as
  sent), or, during a name lookup or TCP connection, failed on the socket and aborted the
  attempt; a stack answering "would block" would have left a stale report ahead of the
  preamble. The handshake state is set at FD_CONNECT immediately before the session is
  replaced and the preamble and HELLO are written, with no message handled in between, so
  in the handshake and ready states the queue belongs to the current connection and any
  report follows HELLO.

## D-137 · 2026-12-10 · C2g server migration: planner rules

**Status.** U1, U2, U4 and U5 accepted 2026-12-10. U3 accepted in principle 2026-12-10; its exact
rule is in `docs/c2/C2G-SERVER-MIGRATION.md` §12. U6–U16 accepted 2026-12-10 as proposed in the
same section; the rules are restated below.

**Context.** The C2g review (`docs/c2/C2G-SERVER-MIGRATION.md` §1) found that the accepted texts
leave some server behaviour open or state it in two ways.

**Decision.**
- (U1) To make room for a new document's image, after its `BEGIN_DOCUMENT`, the server first frees
  images that no paintable document needs, then images that only the previous document refers to,
  least recently used first. IMAGES.md §11.5 is to say so (editorial, C2g g7).
- (U2) Eligibility is per form: RAW when `encoded_size ≤ max_encoded`; DEFLATE and JPEG when also
  `decoded_cost ≤ max_decoded`. TOO_LARGE means no eligible form (PROTOCOL.md §9.4.2, §9.10.1).
  IMAGES.md §11.4 is to be aligned (editorial, g7).
- (U3) The server never underestimates the client's encoded-image residency when it interprets
  `CLIENT_ERROR OUT_OF_MEMORY`, whose subject is an image id or a revision. An image named by the
  subject stays counted until the server frees it, is never referred to again, and is freed when
  the release rules allow it; a revision named by the subject halves the document budget.
- (U4) PROTOCOL.md §9.4.3 and IMAGES.md §3, which say that a freed id may be registered again, are
  to be corrected to match §9.4.5 (ids are never reused). Editorial; no semantic change (g7).
- (U5) Glyph bitmaps (D-098) are planned like other images, first in planner order, and admitted
  only while the glyph images of the document stay within `GLYPH_SHARE` (1/8) of the room
  A − max(R, D). A refused glyph is sent as `IMAGE_PLACEHOLDER` CACHE_FULL; `?` remains only for a
  glyph whose bitmap cannot be made.

- (U6) Capture limits per document (browsing server), crops taken in planner order (glyphs,
  then top to bottom, then left to right); S is a crop's decoded size in the session format:
  - C1: when A − R = 0, nothing is captured or encoded and every pixel image is
    `IMAGE_PLACEHOLDER` TOO_LARGE;
  - C2: the distinct crops captured satisfy Σ S ≤ 16 × (A − R); a crop past it is not captured
    and gets CACHE_FULL;
  - C3: at most 8 388 608 source pixels of distinct crops per document; a crop past it is not
    captured and gets UNAVAILABLE;
  - `MAX_DIM`, `MAX_PAGE_SHARE` (0.5) and `BAND_MAX_HEIGHT` (8192) unchanged.
- (U7) Candidates are encoded in the session's worker thread (the synthetic server, which has
  none, in its session thread), one image at a time in planner order: J from the RGB crop, then
  F = the session-format bytes, the crop dropped, then L = DEFLATE(F), F dropped when L is
  kept (RAW is then recovered from L). A per-session candidate store, keyed by (content key,
  F, SHA-256 of the palette, enabled codec set, low quality step, k), owned by that thread and
  cleared with the session: entries of the two most recent pages are kept, the others form an
  LRU of at most 16 MiB of stored bytes. Stored forms are pruned: L's bytes when J is eligible,
  L > k × J and J saves at least 10 % of S; J's bytes when J is not eligible; RAW is never
  stored separately. Worst-case image-processing memory per session, at the C3 limit with
  incompressible content: about 152 MiB in RGB555 or RGB565 (72 MiB transient, 64 MiB of the
  two pinned pages, 16 MiB LRU), 200 MiB in RGB888 (88 + 96 + 16) and 104 MiB in PAL8
  (56 + 32 + 16); separate from Chromium's memory and multiplied by the number of live sessions
  (`--max-sessions`, default 4). No global resource manager.
- (U8) The content key is (kind, width, height, SHA-256 of the source samples: 8-bit RGB for
  pixel images, the packed bytes for masks), with no URL. Identical content within one session
  is one image; nothing is shared between sessions. A reused image keeps the form it was
  registered in.
- (U9) JPEG (feature 12) is enabled when the client offers it, with the policy of IMAGES.md §11
  as written (baseline 4:2:0, q(S) with the low step 18, greyscale for achromatic images, k = 2
  or 4 in PAL8, the 10 % rule, the pressure rule). Its fidelity is provisional until the
  decision on the real-photograph study (C2g g6); PROTOCOL.md §4.6.4 keeps the subsampled
  mismatch outstanding. The server option `--no-jpeg` leaves feature 12 disabled.
- (U10) Study corpus: 32 photographs, four in each of eight classes, from Wikimedia Commons
  only, under CC0 1.0 or a public-domain basis checked on each file page, originals at least
  4096 × 3072; `Image.reduce(4)`, then centred crops of 180², 360², 512², 724² and 1024 × 768; a
  committed manifest (`libsplitweb/tests/jpeg_corpus/MANIFEST.tsv`); originals and derived
  images downloaded into the git-ignored `libsplitweb/build/jpeg-corpus/` only after the list is
  approved; no image committed.
  Amended 2026-12-10: originals are preferably at least 4096 × 3072 and at least 2048 × 1536;
  nothing is upscaled; a crop is left out for an image whose reduced size is smaller, and the
  sample count of each crop size is reported.
- (U11) SSIM computed with numpy in the study script: luma BT.601 in float64, separable Gaussian
  window 11 × 11 with σ 1.5, K1 0.01, K2 0.03, L 255, valid region only, mean of the map.
- (U12) `THIRD_PARTY.md`: Pillow's row gains JPEG encoding through its bundled libjpeg-turbo;
  a row for the Python `zlib` module (zlib library), which produces DEFLATE images; both
  updated in the commit that first uses them in a server.
- (U13) Phase boundaries as IMAGES.md §10: the encoder returns a per-image record and the
  session logs it (C2g); refclient placeholder diagnostics stay in C2h, compression and repaint
  measurements in C2j.
- (U14) When the next id would exceed 0xFFFFFFFF, nothing more is registered in the session and
  every image not yet registered gets `IMAGE_PLACEHOLDER` UNAVAILABLE; ids never wrap and are
  never reused.
- (U15) After `DECODE_FAILED`, the content gets `IMAGE_PLACEHOLDER` DECODING_FAILED for the rest
  of the session; no retry in RAW.
- (U16) Synthetic server sources: RGB555 bytes expanded to 8-bit RGB with
  e(v) = (v << 3) | (v >> 2), PAL8 bytes through the session palette, RGB888 bytes from BGR to
  RGB; scene pixel functions evaluated to 8-bit RGB; masks as their packed bytes; the fixed JPEG
  of scene S11 decoded with Pillow and encoded again by the policy.

**Alternatives.** (U1) Keeping every image of the previous document until its replacement ends,
which sends CACHE_FULL placeholders for a page that follows an image-heavy one. (U2) The
IMAGES.md §11.4 wording, which would refuse a RAW form the client accepts. (U3) Reading the subject
as an image id only, which lowers the server's U when the subject was a revision and can make the
server exceed A − max(R, D); reading it as a revision only, which leaves a refused image referred
to. (U5) A conversion-stage glyph budget with the `?` fallback, which cannot see the session's U
and D.

**Rationale.** PROTOCOL.md takes precedence over IMAGES.md, and §10.5 already provides the bounded
transition fallback used by U1. Under U3, overestimating U is always safe: a `FREE_IMAGE` for an
id the client refused is ignored by the client (§9.4.5). U5 keeps glyphs ahead of other images
as D-098 intended, while every pixel image not sent gets a placeholder (§9.10.1).
(U6) Without C1–C3 the server would capture and encode images no client can hold, or an
unbounded amount for a client with a large budget. (U7) Encoding in the worker keeps the socket
thread responsive; the store bounds memory while keeping the images of the page shown and the
one before it. (U8) Sharing by content avoids sending logos and icons again on navigation
within a site. (U9) Without JPEG the size goal of IMAGES.md §10 cannot be measured. (U14) No
reason other than UNAVAILABLE describes the state; it is unreachable in practice.

**Implementation notes (g3, 2026-12-10).** Details the rules above leave to the implementation:
- C2 counts the distinct boxes captured, before their content is known: identical pixels in
  two different boxes count twice. A box whose crop could not satisfy any form
  (S > `max_encoded` and 64 + S > `max_decoded`) gets TOO_LARGE before it is captured or
  encoded.
- Under C1, glyph bitmaps also get `IMAGE_PLACEHOLDER` TOO_LARGE (no bitmap can be held, so the
  `?` fallback, reserved for a glyph whose bitmap cannot be made, does not apply).
- A `DRAW_IMAGE` that would stretch (destination size differs from the image) to a client
  without feature `STRETCH` becomes `IMAGE_PLACEHOLDER` UNAVAILABLE.
- Under U3, a revision named by `OUT_OF_MEMORY` halves the document budget (§9.8), never below
  1: a `document_budget` of 0 means "not declared" (§5.6), so halving 1 to 0 would lift the
  limit (the 0.3 session did that).
- Client error reports are logged once per (code, subject), at most 256 per session.
- `--log-images` adds the per-image record of U13 to the log; a per-document summary
  (registered, reused, freed, placeholders, encoded, U) is always logged.
- Host measurement (development host, Python 3.14): `zlib.compress` releases the GIL (two
  threads took 0.51 of the serial time); Pillow 13.0.0's JPEG encoder does not (1.07). JPEG
  encoding in concurrent sessions is therefore serialized by the interpreter; no change is
  made in C2g (no new concurrency limit).
- The refclient stream checker reports "first frame must be HELLO_ACK" for a session the server
  ends with `ERROR UNSUPPORTED_CAPABILITY` before `HELLO_ACK` (PROTOCOL.md §6.4 allows it); this
  is a limitation of the checker, to be addressed with its diagnostics in C2h.
- (g4) The session asserts that each registration uses a codec negotiated in the session. The
  planner chooses among the forms a candidate has, and the policy makes only enabled forms, so
  this holds by construction; the assertion turns a violation into an internal error instead
  of a protocol violation on the wire.
- (g4) The host replay of the Win32 network scripts (`make netcheck`) checks what reaches the
  server and the stream it returns, through `tools/synthetic/check.py` and the refclient 0.4
  checker; it does not run the client. A replay passes only when no problem occurs other than
  those of the page a session requested on purpose (`test.invalid/corrupt`,
  `test.invalid/drop`), no session ends early and the server logs no session end other than
  the client closing or the drop page. A download the script cancels from the download window
  is replayed with credit held after 1 000 000 bytes and an explicit DOWNLOAD_CANCEL (reason
  USER), so that the outcome does not depend on loopback speed. Results and mutation checks:
  `docs/c2/C2G-SERVER-MIGRATION.md` §14.

## D-138 · 2026-12-11 · Win32 client: reading the `Codecs` setting

**Status.** Accepted 2026-12-11 (`64443fd`). No change to the codec policy, the memory tiers, the
caps or the protocol. Measured on the physical recheck (2026-12-11, `docs/c2/C2G-SERVER-MIGRATION.md`
§16): on Windows 98 4.10.2222 "A", the default `"\x01"` for a missing key comes back as an empty
string; with the correction the client reports "Codecs not set: automatic" and offers DEFLATE and
JPEG. Windows 95 is not measured.

**Context.** In the first physical smoke test of the 0.4 client (Pentium MMX 233, 64 MiB,
Windows 98 4.10.2222 "A", 1024 × 768 at 24 bpp; record in `docs/c2/C2G-SERVER-MIGRATION.md`
§15), the INI file had no `[images]` section, yet the client logged tier 3 and "codecs none" and
offered neither DEFLATE nor JPEG: the reading of a `Codecs` value that is present and empty
(RAW only, IMAGES.md §4.6). `read_overrides` read the key once with the default string `"\x01"`
and took any other first byte as a present value. The returned string was therefore not
`"\x01"`; what the profile API returned (for example an empty string, if it drops control
characters from a default) was not recorded and is not established. The four integer settings
of `[images]` use `GetPrivateProfileIntA` with the default -1, and the same log shows them all
unset on that system (R = A / 6, max_decoded = 15/16 A), so they are not affected; the other
string settings of the client (`[network]`) use printable defaults.

**Decision.**
- `Codecs` is read twice, with the printable defaults `"a"` and `"b"`
  (`CAPS_CODECS_DEFAULT_A`/`_B`). Different results: the key (or the section) is missing, and the
  automatic choice applies (-1). Equal results: the key is present and its value is parsed as
  before (`caps_parse_codecs`): empty or only unknown names, RAW only; `deflate`, `jpeg`, or both.
  The decision is the portable function `caps_codecs_setting` (`caps.c`); `doc.c` makes the two
  reads. `GetPrivateProfileStringA` is in the original Windows 95; no new API or dependency.
- An explicit selection still only lowers: the tiers and the memory limits decide whether a
  listed codec is offered (IMAGES.md §4.2), unchanged.
- The log states the outcome: "Codecs not set: automatic", or the value and what it allows. For
  a missing key the client also reads it once more with the former default `"\x01"` and logs
  the length and first byte of the result, to measure the profile API's behaviour at the next
  physical run (diagnostic only; it does not affect the setting).

**Alternatives.** A printable sentinel in one read (a value equal to it would be misread as
missing); `GetPrivateProfileSectionA` and a parser of the section (more code, own handling of
spaces and case); a key in a separate presence section (changes the INI format).

**Validation.** Host tests (`test_caps.c`) check the interpretation against an in-memory stand-in
for the profile API with a default returned unchanged and with control characters removed:
missing section, missing key, key in another section, empty, blank, each codec, both, unknown,
values equal to either default; the former one-read reading reproduces the smoke-test symptom
under the second stand-in. These tests do not exercise the Windows profile API; its behaviour on
Windows 98 and Windows 95 is measured only by a physical run.


## D-139 · 2026-12-11 · Architectural priorities and performance target

**Status.** Accepted 2026-12-11 as the project's direction. It changes no code, protocol, codec,
cache, resource limit or minimum CPU requirement; each concrete change it may lead to needs its
own decision.

**Context.** The P233 decoder benchmark (`docs/d/D-DECODER-BENCHMARK.md`) showed that client CPU
time, not bandwidth, dominates image handling on the reference machine, and that redundant work
(for example the per-decode PAL8 table) costs more than the arithmetic itself. The client
targets machines whose usable performance comes from the Pentium MMX generation onwards.

**Decision.**
- Priorities, in order: functional correctness, stability, responsiveness and practical
  usability come before additional visual fidelity and bandwidth savings. Memory and resource
  limits remain hard constraints.
- Expensive transformations move to the server whenever practical; client-side computation is
  eliminated before it is accelerated.
- The Pentium MMX and later compatible processors are the **primary performance target** of the
  Windows 9x client. MMX is a strategic optimization target, not a peripheral investigation.
- The **compatibility baseline is unchanged**: 486DX with x87 (D-064) for C2 and until a separate
  decision. Requiring MMX as a minimum would be a separate decision.
- Computationally intensive paths prefer integer and fixed-point arithmetic, which also suits
  MMX acceleration. Portable scalar implementations are kept as correctness references and
  reusable components.
- Existing maintained open-source implementations are preferred to custom SIMD code (reuse,
  then adaptation, then selective reuse of proven modules, then custom code where justified).
- Dedicated Windows 3.11 clients for 386/486-class machines and independent DOS clients for
  earlier hardware (possibly over a serial transport) are future research directions, not
  commitments. Win32 development is not constrained indefinitely around hardware better served
  by those environments.

**Alternatives.** Keep the 486 as the performance target as well as the baseline (rejected: it
limits the Win32 client for hardware that later clients may serve better); require MMX now
(rejected for C2: the baseline is part of accepted checkpoints and needs its own decision).

**Rationale.** Usability on the reference hardware is decided by CPU time and latency; the LAN
makes bandwidth secondary (D notes §6.1, §6.3). Keeping scalar references preserves testability
and the 486 path while accelerated paths are investigated.

**Open.** The existing ROADMAP rule that MMX paths give exactly the same pixels as the generic
ones (2.5d, "MMX") is to be revisited under D-141; it is unchanged until then.

## D-140 · 2026-12-11 · Deployment model and transport protection

**Status.** Accepted 2026-12-11 as the deployment direction. The normative transport text
(`PROTOCOL.md` §6.1, "every production connection MUST use a secure channel") and the
implemented plaintext gating are **unchanged**: changing them is a protocol decision that needs
separate approval. Until then the conflict below is open.

**Decision.**
- The primary deployment environment is a **trusted LAN**. Network isolation is the operator's
  responsibility; direct exposure to untrusted networks and the use of sensitive credentials
  through Splitweb are discouraged.
- Plaintext client–server transport is acceptable on such a network and is not, by itself, a
  release blocker.
- TLS, Noise and PSK-based transport protection (D-040 to D-043, D-051, D-055, milestone 2.6)
  become deferred investigations, not mandatory future commitments.
- The server keeps handling HTTPS to websites through Chromium.
- Transport encryption cannot compensate for compromised legacy operating systems; the legacy
  client is treated as an untrusted, unpatched endpoint whatever the transport.
- Preserved without change: structural validation of every stream, bounds checking, memory
  safety, resource accounting, malformed-stream handling, and the server-side protections
  (non-public address guard, Chromium sandbox, loopback default bind).

**Open (not resolved here).**
- `PROTOCOL.md` §6.1 (MUST use a secure channel; plaintext only for isolated development,
  explicit at both ends; the loopback default bind is not in conflict); `docs/SECURITY.md` §2 and §5; D-042, D-043
  ("no client outside an isolated network until the channel is implemented"); `docs/RELEASING.md`
  plaintext release notes (D-132). Whether to relax the normative MUST, keep plaintext explicit at
  both ends, and how release notes describe the model are decisions for a protocol/release change.
Resolved by D-142 (2026-12-11) for PROTOCOL.md §6.1 and the tracked documents; the local agent rules are the user's.

**Alternatives.** Keep transport encryption mandatory before any release (rejected as a
blocker: the endpoints are unpatched systems on a trusted LAN, and the cost on the client is
CPU time it does not have); drop the explicit plaintext opt-in now (not done: a protocol change).

## D-141 · 2026-12-11 · Image fidelity philosophy

**Status.** Accepted 2026-12-11 as direction. No decoder behaviour, JPEG default, tolerance or
normative requirement changes without separate approval.

**Decision.**
- Priority: text legibility, geometry, interactive controls and meaningful visual information.
  Lower photographic and decorative image fidelity is acceptable when it materially improves
  usability, CPU consumption or memory use.
- Candidates to consider (investigations): faster integer IDCT, simpler chroma upsampling, lower
  JPEG quality, adaptive resizing (IMAGES.md §13), approximate colour conversion.
- Bit-exact equivalence between different decoder algorithms is desirable but not universally
  required. Deterministic regression testing (fixed inputs, recorded outputs per implementation)
  and functional correctness remain required.
- PSNR and SSIM are engineering measurements, not absolute proxies for usability.

**Open.** Where the g6 provisional criteria (`docs/c2/C2G-JPEG-STUDY.md` §7) and the provisional
JPEG tolerance of `PROTOCOL.md` §4.6.4 belong: (a) normative protocol text, (b) implementation-
specific regression tests, or (c) non-normative guidance. Recorded for decision; §4.6.4 is
unchanged.

## D-142 · 2026-12-11 · Normative transport text aligned with D-140

**Status.** Accepted 2026-12-11 (user authorization of normative deployment-requirement changes;
no wire-format or implementation change).

**Decision.**
- `PROTOCOL.md` §6.1 no longer requires a secure channel for production connections. This version
  defines one channel, plaintext TCP, for deployment on a trusted network isolated by its
  operator. Its lack of confidentiality, authentication and integrity is stated normatively; it
  MUST NOT be exposed to untrusted networks; it stays enabled by explicit configuration at both
  ends and never selected automatically; default port 8091.
- The secure-channel requirements are kept as the non-normative reference for a possible later
  version (port 8090 reserved). The no-fallback and no-early-data rules apply to that channel if
  it is defined.
- Structural validation, bounds checking, memory safety, resource accounting and server-side
  protections are unchanged; the channel relaxes no rule of §6.3–§11.
- Superseded in part: D-042 (plaintext "only for isolated development"), D-043 (no client
  outside an isolated network until a secure channel exists; the security milestone as a
  release prerequisite). Their entries are kept and marked. D-040, D-041, D-051 and D-055 remain
  the design record for a future secure channel.

**Alternatives.** Keep the MUST and describe deployments as non-conforming (rejected: the
normative text would contradict the accepted deployment model); remove the explicit opt-in at
both ends (rejected: it is implemented, cheap and prevents accidental exposure; also a behaviour
change not authorized here).

## D-143 · 2026-12-11 · Checkers: a fatal ERROR may end the session before HELLO_ACK (C2h h2)

**Status.** Implemented in C2h h2 (refclient checker and libsplitweb decoder). No protocol or wire
change: the rule follows from the existing text.

**Context.** `PROTOCOL.md` §6.4 lets the server answer `HELLO` with a fatal `ERROR
UNSUPPORTED_CAPABILITY`, and §7.1 requires a receiver to fail the connection with a fatal `ERROR`
(`UNSUPPORTED_MESSAGE`, `MESSAGE_TOO_LARGE`, `PROTOCOL_VIOLATION`) when the client's first frame is
malformed or not `HELLO`; both precede `HELLO_ACK`. The refclient checker and libsplitweb
nevertheless required the first server frame to be `HELLO_ACK` (D-137 recorded the false report).
In libsplitweb's strict mode, used by the Win32 client, the false report was a violation: the
client stopped with its own protocol violation instead of the server's error.

**Decision.** After the server preamble, the first server frame is valid when it is `HELLO_ACK` or
an `ERROR` with `fatal = 1` (any code: receivers handle unknown codes by `fatal`, §10.6). The
session then ends; any later frame is still reported ("frame after a fatal error"). Still reported
as "first frame must be HELLO_ACK or a fatal ERROR": a non-fatal `ERROR`, an `ERROR` whose `fatal`
is not 1, and any other frame. The existing code-specific checks (for example
`UNSUPPORTED_CAPABILITY must have fatal=1`) are unchanged. The client's first frame must still be
`HELLO`. In strict mode the client now stops with `SW_STOP_CLOSED` (the server's error) in the
valid case.

**Alternatives.** Accept only `UNSUPPORTED_CAPABILITY` (rejected: §7.1 makes the violation codes
equally valid before `HELLO_ACK`); amend §6.4 to list them (an editorial clarification, proposed
separately, not needed for the checkers).

## D-144 · 2026-12-11 · C2h scope: diagnostics, placeholder coverage, JPEG fidelity review

**Status.** Decided by the user 2026-12-11 (C2h U1, U2, U4); implemented in C2h h3 and h4.

**Decision.**
- Diagnostics stay separate from canonical descriptions and snapshots: an optional,
  deterministic, machine-readable output (`decode.py --diag`, JSON Lines, schema 1), with its own
  snapshots. The canonical vector descriptions and the C describer are preserved unless a change
  is shown necessary and approved separately.
- C2h covers every defined placeholder reason with host tests; reasons reachable only through
  faults are tested by fault injection in the tests, never by changing production behaviour.
  Undefined reasons and empty destinations are tested as violations, never as reasons.
- JPEG fidelity is resolved in a separate normative review, a checkpoint after C2h and before a
  release decision. The g6 criteria do not become universal normative requirements by default;
  `PROTOCOL.md` §4.6.4 and the current regression tests stay as they are until that review.

**Alternatives.** Diagnostics inside the canonical description (rejected: it would change every
expected `.txt` and the C describer); placeholder coverage by production switches (rejected:
production code changed only to manufacture coverage); deciding fidelity inside C2h (rejected:
a normative question, outside a test phase).


## D-145 · 2026-12-11 · JPEG accuracy: functional requirements normative, fidelity evaluated (D0)

**Status.** Decided by the user 2026-12-11 (closure of the JPEG fidelity normative review of
D-144; proposal `docs/d/D-JPEG-FIDELITY-REVIEW.md`, adopted with adjustments). Normative text
changed in `PROTOCOL.md` §4.6.4 and the conformance list; no wire change, no decoder behaviour
change.

**Decision.**
- Primary objectives of the client: responsiveness, computational speed and low memory use.
  Additional visual fidelity is secondary, provided meaningful visual information stays usable.
- Normative (unchanged): JPEG structure and profile (§4.6.1), failure handling (§4.6.2), colour
  semantics (§4.6.3), output geometry (exactly `width` × `height`, 8-bit R, G, B samples), the
  negotiated formats and the conversion of §4.7, resource limits (§10.5), and exact decoding of
  lossless forms (RAW, DEFLATE).
- Removed: the requirement that a receiver's IDCT be at least as accurate as IJG "islow"; the
  provisional numerical bounds (E_p999, E_mean, E_max) and the rule against relaxing them. No
  IDCT method, upsampling method or numerical fidelity bound is normative, not even as SHOULD.
  Different valid IDCT, upsampling and rounding algorithms are allowed.
- E-measures, PSNR and SSIM are non-normative engineering tools. The g6 study is a documented
  experimental reference, not a conformance requirement. Fidelity is evaluated jointly with
  speed, memory use and practical usability.
- Server-side legibility and content-aware codec guidance live in `docs/IMAGES.md`, not in the
  protocol.
- Each implementation documents its decoder configuration. Deterministic regression is kept per
  decoder configuration (fixed inputs, recorded outputs); a new configuration gets explicitly
  generated and reviewed references; the current configuration's tests are kept.
- D-129's libjpeg 9f with the integer "islow" IDCT is the current implementation configuration,
  not a protocol requirement. The ARCHITECTURE statement on identical results is scoped to one
  build configuration.

**Alternatives.** Keep the islow floor as MUST (rejected: excludes fast integer and
reduced-precision SIMD IDCTs that D-139 and D-141 call for); make islow and interpolated chroma
SHOULD (rejected by the user: no method preference in the protocol); keep coarse numerical
bounds (rejected: a bound against one reference decoder does not protect text and diagrams,
which the server controls); put legibility guidance in the protocol (rejected: codec choice is
server policy, `docs/IMAGES.md`).

## D-146 · 2026-12-11 · Placeholder for an image refused by the half-page capture guard

**Status.** Accepted by the user on 2026-12-11 after host validation of the browsing-server
observation in `docs/d/D1-BASELINE.md` §4, item 5. Physical Win32 placeholder rendering was
verified on the P233 (Windows 98 Lite) in D3 Job 3 (`20261211-205429-62d6e443`,
`image-at-fold.html`: `placeholder server:Image unavailable`, `perf` server reason 3 = 4,
0 errors).

**Context.** `MAX_PAGE_SHARE` (D-096, D-137 U6) discarded an `<img>` request before the
placeholder planner saw it. A 600 × 450 image at y=360 covers 270,000 pixels. In a
640 × 810 document that exceeds half the page area (259,200 pixels). A 640 × 900 viewport
increases the document area enough for the same box to pass the guard.

**Decision.** Keep the `<img>` request and its clipped, pixel-rounded destination in paint
order. The half-page guard still prevents capture and encoding. The existing planner emits
`IMAGE_PLACEHOLDER` with reason `UNAVAILABLE` under PROTOCOL.md §9.10.1. C1 still gives
`TOO_LARGE` when the client has no image room. The correction is scoped to `<img>` requests
rejected by this guard.

**Alternatives and rationale.** Raising the half-page threshold or capturing only the
visible portion would alter the capture policy. The existing placeholder represents this
refusal with the full destination, including the part revealed by local scrolling.

## D-147 · 2026-12-11 · Persistent PAL8 JPEG colour mapping (D2)

**Status.** Accepted on 2026-12-11 after independent review found no critical or high-severity
issues (`docs/d/D2-PAL8-MAPPING.md`). Behaviour-preserving optimization: pixel output and nearest-colour
tie-breaking (`PROTOCOL.md` §4.7) are unchanged; `W_max` (384 KiB) is unchanged; no protocol,
codec-policy or cache-policy change.

**Context.** Before D2, every PAL8 JPEG decode allocated a 32 KiB colour table and a 4 KiB
validity bitset inside the per-decode workspace `W` (`sw_conv_open`), ran `sw_pal8_nearest`
for every distinct 15-bit colour in the image, and freed both tables at the end of the decode.
Session palettes are fixed for the lifetime of a session (`PROTOCOL.md` §6.5). On the P233,
each distinct colour search costs ~59.5 µs, dominating PAL8 JPEG decode time (~1.34 s for a
600 × 450 photo vs ~0.31 s for RGB555).

**Decision.**
- Introduce a session-owned `sw_pal8_map` (`libsplitweb`) with default policy
  `SW_PAL8_MAP_AUTO`:
  1. **Build-time precomputed 32 KiB LUT** (`libsplitweb/src/sw_pal8_lut.c`, generated by
     `libsplitweb/tools/gen_pal8_lut.py`) for the fixed stand-in palette (`pc_standin(out, NULL)`),
     selected **only** after verifying exact palette identity (`palette_n == 256` and 768-byte
     `memcmp` against `sw_pal8_standin_rgb`). A stand-in palette incorporating machine-specific
     static entries fails this match and falls back to the dynamic per-session table. Cost:
     33,536 B static read-only executable data (linked into `SPLITWEB.EXE` even when a dynamic
     palette is used), 0 B persistent heap, 0 B mapping workspace and 0.034 ms init [hw]. The
     dynamic path skips static LUT lookups. Win98 demand paging and physical residency were
     unmeasured.
  2. **Persistent lazy mapping** for machine-dependent palettes (e.g. the Windows 98 system
     halftone identity palette): allocated lazily on the first PAL8 JPEG decode of the session
     as a single 36,864-byte block (32 KiB table + 4 KiB bitset; 36,872 B charged under
     granule 8 + overhead 8), charged to `s->mem` (never `W`), reused across all PAL8 JPEG
     decodes in the session, and freed deterministically in `sw_session_release`.
- **Single mapping allocation:** when `sw_pal8_map` is provided, `sw_conv_open` allocates
  0 B in `W` (dropping `W` peak by 36,872–36,880 B).
- **Explicit memory accounting:** `caps_meta_bytes` (`client-win32/src/caps.c`) adds the
  charged 36 KiB persistent map term only for PAL8 sessions with JPEG enabled (verified across
  2, 4 and 8 MiB / 16–64 MiB profiles); `W_max` remains unchanged at 384 KiB until later stages
  justify revision.
- **Allocation-failure handling:** if allocating the persistent map fails, the decode fails
  cleanly with `mem_failed`, leaving `s->pal8_map` uninitialized (0 B leaked) and the image
  `AVAILABLE` for later retry.

**Alternatives and rationale.**
- *Complete per-session table construction* (32 KiB, no bitset, all 32,768 entries filled on
  first use): rejected as default based on paired P233 hardware measurements (`PAL8_D2.EXE`, job
  `20261211-183718-680927b6`, identical streams and synthetic halftone palette). Filling all 32,768
  entries costs **1,854 ms** upfront before decoding the first pixel (raising first-decode
  latency to 2,168 ms for 600 × 450 and 1,927 ms for 320 × 200, worse than baseline). Persistent
  lazy has 0.34 ms init, cuts the second 600 × 450 image from 1,373 ms to 439 ms (3.13×) and
  warm repeats to 345 ms (3.82×), and is 612 ms faster cumulatively over the 6-decode session
  (2,644 ms vs 3,256 ms; 2.49× vs 2.02× paired against baseline) for 4 KiB of additional
  persistent heap RAM.
- *Unconditional static LUT assumption for stand-in palettes*: rejected because `pc_standin`
  can incorporate machine-specific static entries; exact 768-byte identity verification ensures
  bit-exact equivalence. On the paired stand-in palette, the static LUT is 4.24× faster than
  cold step 0 of persistent lazy (312 ms vs 1,321 ms) and 1.90× faster over the 6-decode
  sequence (1,393 ms vs 2,641 ms), with 0 B persistent heap.
- *Keeping per-decode workspace tables*: rejected due to repeated nearest-colour searches
  (6,584 ms for the six-decode sequence with workspace tables vs 2,644 ms with persistent lazy on the
  paired synthetic halftone benchmark).

## D-148 · 2026-12-11 · Scalar libjpeg-turbo build alternative (D3)

**Status.** Host integration and validation accepted (`6b19bee`); paired P233 physical
validation and production-server smoke test completed on 2026-12-11 (`docs/d/D3-LIBJPEG-TURBO.md`,
`docs/BENCHMARKS.md`), awaiting final D3 acceptance. IJG 9f remains the default until D5.
D4 and D5 remain pending.

**Decision.** Link exactly one JPEG decoder from the shared source lists. The alternative is
the signed libjpeg-turbo 3.2.1 scalar decoder subset. Use independent build directories and
verify the upstream files and locally authored configuration headers by hash. Use upstream
controllers for the common decoder's direct 12-bit and 16-bit references. Splitweb's protocol
walker requires 8-bit SOF0 and one baseline scan. The adapter checks precision, sampling,
geometry and baseline DCT scan parameters before invoking the backend's decode path.

Both backends use `sw_conv_row`, the existing bounded reader and workspace, and the existing
error recovery. Account for the PAL8 map outside `W` and keep `W_max` at 384 KiB. Keep separate
deterministic JPEG regression hashes. RAW and DEFLATE output remain exact.

**ISA verification.** Require each unusual instruction reported by the linear sweep to match a
reviewed OpenWatcom archive member, segment offset, mnemonic and bytes. A new site fails the
check. Matching the 57 recorded sites provides a regression check for the pinned runtime. Physical
486 compatibility and the runtime's CPU probing require separate evidence.

**Alternatives and rationale.** The current 3.2.x release compiles and links with the pinned
OpenWatcom build and supplies original-MMX sources for evaluation in D4. The additional scalar
controllers increase executable size. Keeping them avoids maintaining private error stubs or
patching the decoder's shared controller and preserves upstream error handling. A downgrade
would require a separate security and maintenance comparison. The two build selections allow
binary size and practical memory use to be evaluated on hardware before choosing a default.

## D-149 · 2026-12-11 · Run-time original-MMX libjpeg-turbo build alternative (D4)

**Status.** Implementation, host validation and the isolated P233 benchmark accepted on
2026-12-11; awaiting final acceptance. MMX decoding inside the production client on hardware is
not shown: both smoke jobs (the second an authorised repeat) found too little available memory
for an image budget (`docs/d/D4-MMX.md`). Each MMX wrapper counts its calls
(`sw_decode_result.simd_calls`, store statistics, the client's `crc:` lines), so a run with images
shows whether MMX code executed, not only whether it was selected. IJG 9f remains the default until
D5; D5 has not started.

**Decision.** Add a third build selection, `JPEG=turbo-mmx`: the D3 libjpeg-turbo 3.2.1 decoder
subset with its original-MMX i386 decompression routines, vendored unchanged and assembled by a
pinned NASM 3.02 to COFF. Each build still links exactly one JPEG decoder. Replace upstream's
dispatcher and CPU detection with a project dispatcher (`sw_jsimd.c`) that can answer only MMX
or scalar, and a CPU check (`sw_cpu.c`) that tests the EFLAGS ID bit, then `CPUID` leaf 0 and
the MMX bit of leaf 1. Choose per decode, because libsplitweb keeps no static mutable state;
`SW_SIMD_OFF` in the decode request or session parameters forces scalar for tests and
benchmarks, and the client's `[images] JpegMmx = 0` sets it. Declare the MMX objects and the
CPU check as dispatched regions in the executable check: original MMX plus 486 integer
instructions in the former, `CPUID` only in the latter, `EMMS` before every return after MMX
code, and the 486/387 list unchanged everywhere else. Require exact output equality between
the MMX and scalar paths of the same configuration.

**Alternatives.** Upstream's `simd/jsimd.c` and `jsimdcpu.asm`: they select SSE, SSE2, AVX2 and
3DNow! code and execute `XGETBV`, so they would add instruction sets the targets do not need and
the checker would have to allow. A patched upstream dispatcher: a local modification to
maintain. A process-wide cached CPU result: static mutable state, which the library excludes;
the measured cost of detection per decode is two `CPUID` executions. OMF objects: they round the
routines' 32-byte alignment up to 256 bytes. Project-written MMX code, or SIMD for the RGB555 and
PAL8 conversion: not needed to evaluate upstream's routines and left for later evidence.

**Rationale.** The upstream routines are maintained, gave output identical to the scalar code
on every fixture and benchmark stream tested (islow IDCT, fancy upsampling, colour conversion),
and use only the original MMX set, which the audit confirms instruction by instruction. Keeping them unchanged and confining the project
part to a small C dispatcher and a 68-byte detection routine keeps maintenance low, keeps the
generic code at the 486DX/x87 baseline, and makes the MMX code unreachable unless `CPUID`
reports MMX. Exact equality lets the existing turbo regression hashes cover both paths.

## D-150 · 2026-12-12 · Checker decode buffers follow the decoded bytes; bounded differential runs

**Context.** In checker mode (D-133) the session decodes each DEFLATE image at completion into a
block from `decoded_open`, of the declared `decoded_size`. The test describer (`tests/describe.c`)
took that block from the test allocator, which writes a pattern over every byte it returns, so
the whole declared size became resident. A mutated stream can declare up to 4 GiB with a few
encoded bytes: the differential test's deterministic mutations include four session-mode inputs
that request 0.92 to 3.67 GB (for example 3 170 893 840 bytes from 24 encoded bytes). Earlier
runs passed only because the host had that much free memory at the time; on 2026-12-12 one of
them reached 2.67 GiB resident and was killed by a host-wide out-of-memory event. The Python
reference (`inflate_bounded`) grows its output with the bytes decoded and never allocates the
declared size. The production client does not use checker mode: its decoded copies are charged
against the image budget before they are allocated (IMAGES.md §4), and the session rejects
checker mode together with the client image store.

**Decision.** In the describer, a checker block above 16 MiB comes from `calloc`, whose
untouched pages the host C library leaves unmapped, so resident memory follows the bytes the
decoder writes; blocks up to 16 MiB keep the test allocator's pattern, which exposes a decode
that reports success without writing every byte. The library, the protocol and the descriptions
are unchanged. `differential.py` runs each `sw_describe` with an address-space limit of 4.5 GiB
(above the largest legitimate block) and a CPU limit of 60 s. `tests/regress/` keeps a
derived input declaring 300 MiB; `tests/describe_memory.py`, run first by `make differential`,
requires each describer run on it to stay below 64 MiB resident, and the input is also compared
with the reference by the differential test.

**Alternatives.** Returning no block above a size cap: the checker would report out of memory
where the reference reports the decode's real outcome, a false mismatch. Bounding the block by
the largest output DEFLATE can produce from the encoded size: memory safety would then rest on
that bound inside the library's checker path. A row callback that hashes without a block: an
API change to the session's checker interface, larger than the defect. Disabling the pattern for
all large blocks in the test allocator: it would weaken every other test's check of
uninitialised reads.

**Rationale.** The checker must match the reference's results and, to be safe to run, its
resource behaviour: memory proportional to the data decoded. The change is confined to test code
on the path where the defect is, keeps every description identical, and the regression input
fails a build that reintroduces the defect while touching at most 300 MiB.

## D-151 · 2026-12-12 · OpenWatcom target option: keep -4r

**Context.** The client and library are compiled with `-4r` (486 instruction set, register
calling convention). D5 asked whether Pentium scheduling (`-5r`) or other OpenWatcom options
would speed up decoding on the primary performance target, the Pentium MMX 233.

**Decision.** Keep `-4r` as the baseline for all OpenWatcom builds. Spend no further physical
jobs on Pentium scheduling alone. Other options (`-ot`, `-oh`, `-ol+`, `-6r` and combinations)
remain deferred opportunities, each needing a measured gain before adoption.

**Alternatives.** `-5r`: measured on the P233 in one paired run of the D5 compiler-comparison
benchmark: RGB555 decode totals within 0.4% of `-4r` (scalar 1,455,841 against 1,456,909 µs,
MMX 674,568 against 671,676 µs), with identical output. `-ox -ot`: about 20 KiB larger on the
host benchmark, not measured on hardware. A per-processor build: more executables to test and
distribute, with no measured benefit.

**Rationale.** The measured difference is within run-to-run noise. `-4r` code runs on every
target, keeps the instruction checker's baseline unchanged, and costs nothing measurable on the
Pentium MMX for this workload.

## D-152 · 2026-12-12 · Accepted production JPEG decoder configuration (`JPEG=turbo-mmx`, `s2` default) and client settings (D5 / D5.1)

**Status.** Architecturally accepted on 2026-12-12 from the D5 experimental evidence
(`docs/d/D5-DECODER.md`). Client configuration and `s2` default integrated and host-validated
in D5.1 (`fa03dba`). `JPEG=ijg` remains the default build target in `third_party/codecs.mk`
until the `JPEG=turbo-mmx` production build candidate completes physical production-client
validation under a separate hardware authorisation. No protocol or wire change.

**Decision.**
- **Intended production decoder build:** `JPEG=turbo-mmx` (libjpeg-turbo 3.2.1 with its audited
  original-MMX i386 decompression routines and automatic run-time CPUID dispatch, D-149) in a
  single Win32 executable compiled with OpenWatcom `-4r` (D-151), preserving the 486DX/x87
  compatibility baseline (D-064) and scalar integer fallback with exact bit-for-bit scalar/MMX
  equivalence for equivalent settings.
- **Default decoder setting (`s2`):** accurate integer IDCT (`JDCT_ISLOW`) with non-fancy chroma
  upsampling (`do_fancy_upsampling = FALSE`, selecting merged upsampling and colour conversion
  for 4:2:0 and 4:2:2; greyscale and 4:4:4 unaffected). Fast integer IDCT (`JDCT_IFAST`) is
  opt-in only, not default.
- **Library and client configuration (`fa03dba`):**
  - `libsplitweb` adds `sw_session_params.jpeg_opts` (bitmask of `SW_JPEG_FAST_IDCT` and
    `SW_JPEG_NO_FANCY`, validated in `sw_session_init` against `~SW_JPEG_OPTS_ALL`, forwarded
    to `sw_image_decode` by `sw_store.c` and `sw_session.c`; `sw_session_params_default` keeps
    `0` for existing library callers).
  - `client-win32` sets `CAPS_JPEG_OPTS_DEFAULT = SW_JPEG_NO_FANCY` (`s2`) in
    `caps_session_params` and exposes three validated `[images]` INI keys (`docs/RUNNING.md`,
    `docs/clients/win32.md`):
    - `JpegIdct`: `accurate` (default; aliases `islow`, `slow`, `default`) or `fast` (`ifast`);
    - `JpegUpsampling`: `merged` (default; aliases `no-fancy`, `nofancy`, `fast`, `0`, `default`)
      or `fancy` (`1`);
    - `JpegMmx`: `auto` (default; aliases `1`, `yes`, `on`, `default`) or `0` (`off`, `no`,
      `scalar`).
    Empty/missing values select defaults; invalid values fall back predictably to their defaults
    and log a warning. Active options are logged once per session.

**Alternatives and rationale.**
- *Keep `s0` (fancy upsampling) as default:* rejected because `s2` saves 26–29% decode time on
  non-MMX scalar paths (the slowest targets) and 10–12% with MMX, cuts 640×480 4:2:0 workspace
  by 10.3% (43,904 → 39,368 B on P233), preserves luma SSIM unchanged, and had visually
  acceptable trade-offs in the 32-image corpus and 4× visual comparisons (−0.29 dB mean vs turbo
  `s0`, −0.15 dB vs IJG `s0`, concentrated on saturated chroma edges in small images).
- *Make fast integer IDCT (`s1`/`s3`) default:* rejected because it gains only 1–2% without
  MMX while degrading luma detail at lettering and strong edges (worst luma SSIM −0.022 RGB555,
  −0.036 PAL8; greyscale −1.61 dB worst). Keeping it opt-in preserves the extra ~8% MMX speed
  option for users who want it without making it the general default.
- *Switch `third_party/codecs.mk` default to `JPEG=turbo-mmx` immediately:* deferred until
  physical production-client verification of the `turbo-mmx` candidate runs with a positive image
  budget (blocked on hardware in D4/D5 by the Windows 9x memory-budget issue investigated in
  `docs/d/D5-WIN9X-MEMORY.md`).

## D-153 · 2026-12-12 · Strategy E memory-budget policy with RAM-dependent `κ(P)` and adaptive L1 pressure control (D5.2)

**Status.** Approved engineering policy, implemented and host/P233-validated in D5.2
(`docs/d/D5-WIN9X-MEMORY.md` §13–§14; commits `758619e`, `128552a`, `dd38b7e`, `55f8eac`).
No protocol or wire change; negotiated `LIMITS` remain immutable throughout a session.

**Context.** On Windows 98 after extended uptime, VCache absorbs most free physical RAM so
`GlobalMemoryStatus().dwAvailPhys` drops below `O + W_max + H` (~7.93 MiB on 64 MiB), collapsing
the original Policy A image budget to tier 0 (`A = 0`) even while >30 MiB of reclaimable VCache
is present. The D5.1 P233 VCache experiment (`docs/d/D5-WIN9X-MEMORY.md` §11) proved that VCache
shrinks promptly on touched allocations (7.73 MiB reclaimed at ~50 ms/MiB, 0 synchronous
page-outs), while holding `cpgFree = 0` triggers delayed asynchronous swapfile reservation
(`cpgSwapfileInUse`) not reflected in `VMM\cPageOuts`.

**Decision.**
- **Initial budget (`V_eff`, pure integer C89, no FP):**
  - `R_cache = max(0, cache_current - cache_min)`.
  - RAM-dependent factor `κ(P)` in 1/1024 fixed-point units (accounting for BIOS/UMA slack via
    upper knee `63 MiB = 64,512 KiB`):
    - `P ≤ 32 MiB`: `κ = 1.0` (`1024/1024`), prioritizing functional browsing on constrained RAM;
    - `32 MiB < P < 63 MiB`: linear integer interpolation;
    - `P ≥ 63 MiB` (nominal 64 MiB+): `κ = 0.5` (`512/1024`).
  - `V_eff = phys_free + κ(P) · R_cache` enabled **only** when both cache and paging counters
    pass startup/sample validation; otherwise falls back to `phys_free` (Policy A).
  - Preserves `0.30 P` cap, `H = max(2 MiB, P/16)`, `O`, `W_max`, `R = A/6`, `caps_mem_limit`,
    lowering-only `[images]` overrides, and zero preallocation. Logs counterfactual Policy A
    alongside Strategy E at session start.
- **Portable adaptive L1 soft ceiling (`libsplitweb` + `client-win32/src/memctrl.c`):**
  - Preserves hard invariant `U + L <= A` with immutable negotiated `LIMITS`. Adds an independent
    local decoded-cache ceiling `L <= min(L_soft, A - U)` (`sw_store_set_l1_cap`, deferred safely
    to `sw_paint_end` when pinned, never resetting on `U` changes, never evicting pinned copies
    or server-managed L2).
  - Soft-refused images (`SF_SOFTFAIL`) deduplicate `DECODE_NO_MEMORY`, avoid continuous retries,
    and become retry-eligible via `l1_soft_gen` once `L_soft` recovers without fabricating
    `s->released`.
  - Platform memory advisor (`client-win32/src/memadv.c`) stays outside `libsplitweb`, resolves
    `ADVAPI32.DLL` registry APIs dynamically (preserving 3 static Win95 DLL imports, 0 threads,
    0 `VirtualQuery` walks), samples at ≥ 500 ms paint boundaries and before large copies
    (`≥ 1 MiB`), triggers escalation on `swap_in_use` growth `> 256 KiB` (primary), `cPageOuts`
    growth `> 64` (secondary), sustained `phys_free < 512 KiB` with non-shrinking VCache
    (≥ 2 samples / ≥ 1,000 ms), or actual allocation failure, enforces a ≥ 2,000 ms cooldown
    that absorbs stabilized elevated swap plateaus, recovers additively (`max(256 KiB, A/8)`)
    after 4 calm samples spanning ≥ 2,000 ms, and degrades conservatively to `MC_DEGRADED`
    (`L_soft ≤ A/2`, `phys_free`-only guard) after 2 consecutive monitoring errors.
  - Large-copy swap guard (`img_guard`) uses reliable cache-aware `V_eff` without double-counting
    already-resident client allocations, and refuses under active `PRESSURED` state.

**Alternatives.** Keeping Policy A (`dwAvailPhys` only: collapses to tier 0 after normal Win98
uptime); fixed `κ = 0.25` (overly conservative on 16–32 MiB machines where functional browsing
outweighs OS disk-cache retention); preallocating to probe RAM (triggers unnecessary reclamation
and paging); modifying negotiated `LIMITS` mid-session (violates Protocol 0.4 contract).

**Rationale and scope limits.** These `κ(P)` factors and controller thresholds are engineering
policy choices validated by synthetic host traces (`test_memctrl` 231/0) and six physical P233
jobs (`docs/d/D5-WIN9X-MEMORY.md` §14: ~0.20 ms advisor overhead, `NORMAL → PRESSURED → RECOVERING`
verified under bounded 16 MiB live pressure with 2 soft L1 evictions and 0 leaks). L1 soft
eviction cannot relieve L2-heavy or RAW-only pressure; encoded-cache pressure management remains
a D7 investigation. Swap occupancy does not by itself establish physical page eviction or disk
I/O. 16/32 MiB hardware, Windows 95, and non-MMX CPUs remain physically untested.

## D-154 · 2026-12-12 · D5 closure: `JPEG=turbo-mmx` becomes the default build; D5.2 review corrections; revised optimization order

**Status.** Decoder default switched on the user's authorization after an independent review of
the D5.2 implementation (`docs/d/D5-WIN9X-MEMORY.md` §15). D-152 and D-153 are unchanged in
substance; this entry records the default switch, the review corrections and the proposed order
of the remaining work. The order is a recommendation for review, not an accepted plan. No
protocol or wire change.

**Decision.**
- **Default decoder build:** `third_party/codecs.mk` now has `JPEG ?= turbo-mmx` (libjpeg-turbo
  3.2.1, `s2`: accurate integer IDCT and merged non-fancy upsampling, run-time original-MMX
  selection with scalar fallback, optional fast IDCT, OpenWatcom `-4r`, 486DX/x87 baseline).
  `JPEG=turbo` (scalar) and `JPEG=ijg` (IJG 9f) remain explicit alternatives, and all three pass
  `make check`. Non-IJG configurations keep their own build directories, so the default client is
  built in `client-win32/build/turbo-mmx`. Moving the default into `build/` was rejected because
  existing IJG objects share base names with libjpeg-turbo objects (`jdhuff`, `jdapimin`,
  `jcomapi`, ...) and could be linked stale. NASM 3.02 becomes a tool of the default build
  (already listed in `THIRD_PARTY.md`).
- **No new physical job for the switch.** The six D5.2 P233 jobs ran the same `turbo-mmx`
  configuration (production MMX, forced scalar fallback, fast IDCT, CRC equivalence, clean
  termination). The commits since then change memory-failure classification, PerfStats
  start/stop pairing and the placement of one constant table; none touches the decoder.
- **Review corrections (implementation):** workspace `SW_DEC_NOMEM` and PAL8 map preparation
  failures under an active soft cap are soft failures, as specified (`4fa621e`); PerfStats
  `StartStat` is always paired with `StopStat` (`520e02b`); the toolbar label table left the code
  segment, so the `JPEG=turbo` executable passes the instruction check again (`42f7087`).
- **Review corrections (specification text, aligned with the implementation):** `MC_DEGRADED`
  caps `L_soft` at `A/2` from any state; the advisor requires five of the six VMM counters, with
  `cpgSwapfile` as an optional range check; the advisor stays open for the process lifetime
  rather than per session.
- **Proposed order for the remaining work:** D5.3 measurement only (client-context timing
  attribution and an 8 bpp versus 16 bpp physical comparison); D5.4 exact acceleration of the
  first-use PAL8 mapping; then D6 (greyscale selection, adaptive resizing), D7 (network, codec
  selection, cache policy, L2/RAW pressure, executable residency) and D8 (integrated validation).

**Alternatives.** Keeping `JPEG=ijg` as the default until 486, Windows 95 or low-memory hardware
is available: rejected. The scalar path is exact against MMX on hardware, the 486 instruction
baseline is checked on every build, and IJG stays available as an explicit configuration.
Starting D6 before attributing the timing variance: not recommended. On 256-colour displays the
first-use PAL8 cost (about 980 ms for a 600×450 photo with 16,904 new colours, against about
116 ms of warm MMX decoding) and the unexplained excess of about 920 ms would hide the effects of
resizing.

**Scope limits.** All production-client timings so far come from one Pentium MMX 233 running
Windows 98 at 1024×768 with 8 bpp (PAL8, system-dependent palette). They do not carry over to
direct-colour display modes. Original non-MMX processors, Windows 95 and 16/32 MiB machines
remain physically untested.

---

### D-155 — D5.3 timing attribution, revised D5.4 library-first strategy, and client INI reference (2026-12-12)

**Decision.** Accept D5.3 (`docs/d/D5.3-TIMING-ATTRIBUTION.md`) as complete (measurement only, no
optimization), keep its diagnostic instruments in `libsplitweb` and `client-win32`, establish
`docs/CLIENT-CONFIGURATION.md` as the authoritative client configuration reference (must be updated
in the same commit as any client INI change), and revise the D5.4 optimization strategy
(`docs/d/D-PLANNING-NOTES.md` §6.9) to prioritize mature external libraries and server-side LUT
generation ahead of custom algorithms or approximate mapping.

**Findings recorded.**
- *Phase-level attribution on P233 (`600×450` `q=50` JPEG, identical payloads across 8 and 16 bpp,
  `n=3` × 4 cells × 2 modes):* MMX JPEG scanline processing takes `50–58 ms` (~3× faster than scalar
  `143–194 ms`); cold `PAL8` nearest-colour search adds `~985 ms` (`16,904` misses on `img5`,
  `~1,056 ms` conversion, `~1,117 ms` total cold MMX decode); warm `PAL8` conversion takes
  `71–72 ms` (`~55%` of `129 ms` warm MMX decode); `RGB555` conversion takes `51–52 ms` (`~50%` of
  `104 ms` MMX decode). Both warm conversions justify later library-first + optional MMX
  investigation (noting `RGB555` bit-packing vectorizes differently from `PAL8` LUT lookups, as
  original MMX lacks arbitrary indexed gathers).
- *Display-mode trade-off and `image 6` anomaly:* 8 bpp retains ~2× L1 copy memory, 1 MiB band-fit,
  `SetDIBitsToDevice`, `BitBlt`, and cached-paint advantages over 16 bpp. The historical ~920 ms
  `image 6` excess was **not reproduced** in 24 randomized replay runs (`0/24`); its root cause
  remains unknown.
- *Server encoding policy finding (deferred to D6/D7):* `server/swcore/imgenc.py` dropped 600×450
  `RGB555` from `q=50` to `q=30` (`540,000 B > 512 KiB`) and switched `id=1,2,4` from DEFLATE to
  JPEG (`K_DEFAULT=2` vs `K_PAL8=4`). Lowering JPEG quality reduces encoded size without reducing
  decoded memory or conversion/blit cost; future D6/D7 policy must separate encoded memory, decoded
  memory, transfer, client decode, client conversion, display rendering, and visual quality.

**Alternatives and rationale.**
- *D5.4 custom pruned search first vs library-first + parallel server-side LUT evaluation:* revised to
  evaluate (1) direct integration of mature libraries (starting with `jquant2.c`, Pillow `Palette.c`,
  and other fixed-palette inverse-colormap libraries) and (2) server-side 32 KiB LUT generation
  (with exact client palette identity, bounded cache reuse, wire/decompression cost, and no
  unapproved changes to frozen protocol 0.4) before writing custom search/SIMD code or relaxing
  exact 32,768-entry mapping semantics. This minimizes legacy-client complexity, maintenance risk,
  and non-MMX CPU cost while keeping exact verification across all 32,768 inputs.

---

### D-156 — D5.4 exact PAL8 inverse-colormap acceleration via selective `jquant2.c` reuse (2026-12-12)

**Decision.** Implement Client C2b (`libsplitweb/src/sw_pal8_inverse.h` and
`libsplitweb/src/sw_pal8_inverse.c`, derived from vendored `third_party/libjpeg-turbo/src/jquant2.c`
version `3.2.1` under the IJG License and `D-037`), switch `SW_PAL8_MAP_AUTO` to allocate and
populate the complete `32,768 B` exact `PROTOCOL.md` §4.7 inverse-colormap LUT eagerly on first
JPEG decode when the display palette does not match the `0 B` static stand-in LUT, keep explicit
`SW_PAL8_MAP_LAZY` (`36,864 B`) and add diagnostic `[images] Pal8Map=auto|lazy|complete` and
`perf-dec: pk=%u` telemetry, keep frozen protocol `0.4` unchanged, and defer server-side LUT
offloading and approximate palette mapping.

**Source reuse and licensing (`D-037`).**
- Direct `jquant2.c` library integration was rejected on both semantics (`2:3:1` NTSC weights and
  `(v<<3)+4` centers vs §4.7 `1:1:1` weights and `e(v) = (v<<3)|(v>>2)`) and architecture (`128 KiB`
  per-image histogram vs persistent `32 KiB` session LUT, coupled to pass-2 libjpeg buffers).
- Selective reuse of `find_nearby_colors`, `find_best_colors`, and `fill_inverse_cmap` over `8×8×8`
  boxes of `4×4×4` cells (`STEP = 8`, `minc = 33*box`, explicit `sw_i32`/`sw_u8`/`sw_u16` widths,
  strict `<`/`<=` deterministic tie-breaking) satisfies `D-037` without exception. Upstream
  `third_party/libjpeg-turbo/` stays byte-identical (`make -C third_party verify`). `sw_pal8_inverse.c`
  is third-party-derived code adapted for Splitweb: it keeps the upstream `jquant2.c` notice verbatim
  (`Thomas G. Lane` 1991–1996; `D. R. Commander` 2009, 2014–2015, 2020, 2022–2023; the `README.ijg`
  reference), adds a Splitweb modifications copyright line and lists all Splitweb modifications. The
  whole file, modifications included, is under the IJG License (SPDX `IJG`), not MIT, and is
  recorded in `THIRD_PARTY.md`; its header `sw_pal8_inverse.h` holds no upstream code and is MIT.
  `AGENTS.md` is updated with the permanent source-reuse rule covering all project components.

**Validation summary (`docs/d/D5.4-PAL8-INVESTIGATION.md` §7).**
- *Host:* Exhaustive `32,768`-key oracle checks pass (`0` mismatches) across 7 palettes; all host
  checks pass (`libsplitweb` `test` 265,112/0, `sanitize` 265,112/0, `differential` 12,864/12,864 ×2,
  `watcom` Win32 + 16-bit DOS `ms`/`mc`/`ml` 0 warnings, `owlinux` 265,005/0, `JPEG=ijg`/`turbo`;
  `client-win32` `hosttest` + `fixturecheck` 412,637/0 + `check_exe.py` 125,735 486/387
  instructions).
- *Pentium MMX 233 (`1024×768`, `8 bpp`, `n=3` × 4 cells × 2 suites = 24 runs, all `RESULT: ok`,
  0 leaks, 100% `d1_verify` CRCs):* eager `sw_pal8_inverse_fill` initializes in `103.8–104.6 ms`
  once per session (`-4,096 B` heap vs lazy); `img5` cold decode drops `1,120.5 → 207.7 ms` MMX
  (`5.39×`) and `1,283.2 → 316.8 ms` scalar (`4.05×`); warm `sw_conv_row` drops `71.7 → 42.7–44.0 ms`
  MMX (`1.64×`), making warm `600×450` PAL8 MMX (`98.7–100.7 ms`) faster than RGB555 (`103.1–104.3 ms`).
  Even a single `64×64` thumbnail already wins (`112.8` vs `186.6 ms`); a 4-colour `256×256` sparse
  image incurs only `+100.3 ms` once per session. No adaptive heuristic is warranted.

**Scope limits and deferred work.** Server-generated LUTs and approximate mapping stay deferred
(revisit server LUTs only in `0.5+` if 486DX cold init proves unacceptable); warm `PAL8`/`RGB555`
conversion acceleration (mature libraries / optional MMX) stays deferred to D7 alongside network,
codec/quality policy, and Strategy E refinements, after D6 (greyscale and adaptive resizing).
Acceptance remains pending user review and an independent licensing/provenance audit.

## D-157 · 2026-12-12 · Licensing and provenance remediation (LIC-1)

**Decision.** After an independent retrospective licensing and provenance audit (no evidence
of copied GPL/LGPL code, nor of unattributed third-party source, within the inspected scope),
the project corrects the gaps it found and adopts lightweight permanent controls:

- **Derived code keeps its upstream licence, stated once and in full.** `sw_pal8_inverse.c`
  carries the upstream jquant2.c notice and a Splitweb Modifications copyright line (the
  project's copyright holder, as in `LICENSE`). It declares that the whole file, Splitweb
  modifications included, is under the IJG License (SPDX `IJG`). Its header holds no upstream
  code and is MIT. The local `third_party/libjpeg/jconfig.h` carries the notice of the IJG
  template it is derived from. `CONFIG.sha256` (local files) is updated; `UPSTREAM.sha256`
  (upstream files) is not.
- **The repository-level MIT statement is scoped.** `LICENSE` keeps the standard MIT text.
  The README, `THIRD_PARTY.md` and a machine-readable manifest state that MIT covers
  Splitweb's own material only. The manifest follows the REUSE Specification 3.3:
  `REUSE.toml`, SPDX texts in `LICENSES/`, SPDX headers on non-MIT project files only, and
  vendored files annotated instead of edited.
- **Historical development binaries** (protocols 0.1 and 0.2, 0.3-M2 and the
  hardware-validated 0.3-B) lack the OWPL notice and are not to be published. They are
  identified by SHA-256 and source commit in `THIRD_PARTY.md`, because two different binaries
  carry the label "0.3-B". The client's version label changes whenever notice content changes.
- **Release packaging is implemented, not only described.** `make release` derives the
  required notices from the link map and assembles them. `check_package.py` verifies the
  produced zip and rejects defective copies (`docs/RELEASING.md` §4). The notices of the
  derived IJG module go with every JPEG configuration.
- **Self-contained server distribution is gated** on an inventory of the bundled native
  dependencies (`THIRD_PARTY.md`, "Server distribution").
- **Tracked contribution policy.** `CONTRIBUTING.md` holds the library-first order, the
  licensing and provenance review before incorporation (AI-assisted work included), the
  same-commit and commit-message requirements, and the release requirements. Agent
  instructions only point to it.
- **Tools.** REUSE (`reuse lint`) and ScanCode Toolkit are used locally and optionally, never
  as build or run-time dependencies, and never through online services.
- **Unpublished history corrected at its source.** The D5.4 commits had not been published
  when the audit ran. Before publication they were rewritten so that `sw_pal8_inverse.c`, its
  `THIRD_PARTY.md` entry, D-156 and the D5.4 investigation record enter the history with the
  corrected notices and descriptions. The original commits are preserved locally. Published
  history is unchanged, so the `jconfig.h` correction, to a file already published, is a
  separate commit. The D5.4 measurements used an executable built from the original source
  snapshot. The rewritten source differs from it only in comments and documentation, and an
  executable rebuilt from it differs only in its PE time stamp.

**Alternatives.**
- Appending a scope note to `LICENSE`: rejected, because it alters the standard text that
  tools and readers recognise.
- Adding SPDX headers to every file: rejected as churn; the manifest covers them.
- Licensing the Splitweb modifications of `sw_pal8_inverse.c` under MIT, making a mixed-licence
  file: rejected as needless ambiguity.
- Rewriting the derived module to avoid attribution: rejected; the library-first strategy
  stands.

**Rationale.** The findings were documentation, attribution and packaging gaps, not
incompatible material. The corrections keep upstream obligations visible in source and in
binaries, make them checkable by tools, and put the rules where every contributor sees them.
The comment-only source changes leave the client's code unchanged (the rebuilt executable
differs only in its PE time stamp), so the D5.4 measurements stand. This is an engineering
record, not legal advice. The questions left for qualified review are listed in the LIC-1
report: the OWPL §2.2(d) "prominent" notice, IJG "accompanying documentation" for an
executable published alone, the status and ownership of AI-assisted contributions, and the
copyright notice for the modifications.

## D-158 · 2026-12-12 · D7.1 memory-pressure controller correction: capacity separated from pressure evidence

**Status.** Accepted design (2026-12-12) with the refinements of its independent review;
implemented, host-validated and validated on the Pentium MMX 233 (`docs/d/D7.1-MEMORY-CONTROLLER.md`
§14–§18). Supersedes the controller rules of D-153 (`docs/d/D5-WIN9X-MEMORY.md` §13.3); the
Strategy E budget, the advisor and the refusal and retry rules of D-153 stand. No protocol, wire or
`LIMITS` change.

**Context.** In the D6 hardware campaigns 93 of 426 jobs escalated, 92 of them on the `LOW_FREE`
trigger alone, with 46–54 MB of reclaimable VCache, no page-outs and no allocation failure. On
Windows 98, free physical memory near zero with a large VCache is the idle steady state, and VCache
does not shrink because nothing asks it to. Each false escalation halved the occupancy rather than
the cap, repeated at every cooldown expiry and could not recover, because the low-free condition
persisted and samples were taken only at paints. `L_soft` fell from 14–18 MB to 0 in 41 jobs.

**Decision.**
- Low free memory is not pressure evidence. A capacity target
  `T = min(C_max, max(0, L1 + V_eff − H/2))`, with full cache and paging telemetry only, lowers
  `L_soft` after a dwell of 2 samples over 1 s when `T + B < L_soft` (`B = max(512 KiB, A/16)`).
  It sheds at most half the occupancy per step, and a deficit only once per fall of `V_eff` by
  more than `B`.
- Evidence is qualified swap growth (more than 256 KiB, and depleted cache, at least 1 MiB, or a
  further 256 KiB at least 1 s later), more than 64 page-outs, or an allocation failure. A swap or
  page-out step halves `L_soft` (a limit) and trims the occupancy once to half (a target). An
  allocation failure keeps the D5.2 emergency step. Swap and page-out references settle after 2
  samples without growth, in every state.
- Recovery needs 4 calm samples and 2 s per step of `max(256 KiB, A/8)`, bounded by `T`, and
  completes when the gap to `C_max` is below `B`. Without full telemetry the D5.2 gate
  (`phys_free ≥ 1 MiB`) stays. `DEGRADED` is unchanged and permanent.
- Paint-independent sampling at most once a second from `TIMER_NET`. One repaint when a recovery
  step makes a soft-refused image eligible.
- The store keeps the lowest one-shot trim target deferred during a paint and offers a read-only
  query for eligible soft-refused images.
- Test scripts gain `memadv off | on`. It simulates absent counters and is not reachable from
  the network.

**Alternatives.** Disabling `LOW_FREE` without a capacity target leaves no response to scarcity
when swap counters lag. A fixed minimum `L_soft` floor is unsafe on 16 MiB machines. Gating
`LOW_FREE` on depleted cache keeps the occupancy halving and stationary repetition.
`dwMemoryLoad` shares the free-memory defect. A dedicated timer is unnecessary. From the
reviewed proposal: applying `T` inside evidence steps (counts a deficit twice), exponential
recovery back-off (no supporting evidence; recovery would take minutes), and a reversible
`DEGRADED` (no observed transient failures).

**Rationale.** The 94 logged D6 trigger snapshots replayed through the corrected controller give
0 reductions (minimum `(V_eff − H)/A = 1.175`); 278 synthetic-trace checks pass. On the P233, 17
jobs at 1024×768×16 showed:
- no change in the D6 state (free 36 KiB, VCache 50.6 MB) or on six D6 cells that had collapsed;
- two evidence steps under genuine swap growth;
- a soft-refused image redrawn by an unattended recovery repaint, and recovery to `NORMAL`;
- an advisor cost under 0.07 % of the CPU at one sample per second.

Thresholds stay provisional: two D6 swap events, one D5.2 run and the D7.1 campaign support them.
Untested physically: the allocation-failure step, 16/32 MiB machines, Windows 95, 486 and
non-MMX processors, and display depths other than 16 bpp.



## D-159 · 2026-12-12 · D6.1 native display-format image rendering: negotiate the display's own 16-bit layout

**Decision.** On a 16 bpp display whose band is a verified native 5-6-5 DIB section, the client
offers `RGB565` in `HELLO` (a format `PROTOCOL.md` already defines; the server and libsplitweb
already produce it) instead of `RGB555`, draws it with 16-bit `BI_BITFIELDS` sources, and keeps
`RGB555` otherwise. `[images] PixelFormat=rgb555` forces the old session.
- Verification at every `draw_init`: a direct-bits read-back test of 1:1, 2:1 and 3:2 draws, and a
  test of the production blit (2:1 at both column parities, with clips, at the band edge). A
  failure keeps `RGB555`.
- A display change recomputes the verification; an open session keeps its format.
- 8 bpp stays `PAL8`; 15 bpp, 24 bpp and 32 bpp stay `RGB555`; no `RGB888` session is introduced.
- Stretches whose first written band column is odd are drawn one pixel to the right and moved one
  pixel left inside the band (`stretch565_odd`), because the display driver measured places the
  content of a same-format 5-6-5 stretch one pixel too far right at odd columns.
- No protocol change, no libsplitweb change, no change to cache accounting, `decoded_size`, the
  D7.1 controller or the canonical RGB555 decoding.

**Alternatives.** Keep `RGB555` and convert locally (strip conversion, device bitmaps, DIB
sections with `StretchBlt`): extra copies or memory, slower or unaccounted GDI memory, a measured
custom path slower than GDI and pixel-different for non-integer ratios, and impossible for RAW
blocks, which belong to the server-managed L2 cache. Convert at decode into 5-6-5 under an
`RGB555` label: the label would no longer describe the data. An `RGB888` session for 24 and 32 bpp
displays: +50 % persistent memory and an accounting change, with no physical measurement; left to
an architectural review.

**Rationale.** [P233, 1024×768×16] Cached repaint of stretched images 195–386 ms → 113–131 ms,
first-paint GDI stretch time 91–337 ms → 9–26 ms, 40-row scroll 20–28 ms → 17 ms, 1:1 unchanged,
heap identical, decode time identical, 64/64 jobs with equal image checksums. The on-device
read-back test compares 23,072,000 pixels: 480/480 integer-ratio cases exact against the source
words, 1:1 exact in both paths; differences against the `RGB555` session are the green's lowest
bit (GDI converts 5-5-5 as `g6 = g5<<1` at 1:1 and `g5<<1 | g5&1` stretched, the server's 6-bit
green differs from the old rendering by at most one level, mean error against the source 1.25
versus 2.625) and the first destination column of one non-integer shrink (37→25). These are
documented difference classes, not bit identity.

**Limits.** One display driver, Windows 98 only. Documentation on 5-6-5 bit fields in original
Windows 95 conflicts; Windows 95, 24, 32 and physical 8 bpp are not validated. The init-time tests
are the safeguard, not a proof. Details: `docs/d/D6.1-NATIVE-RENDERING.md`.

*Amended by D-160: the odd-column compensation is enabled only where the start-up test detects the
need; the 24 bpp and 8 bpp parts were measured afterwards.*

## D-160 · 2026-12-12 · D6.1 closure: RGB555 stays the 24 bpp session, detection-gated workaround, RGB565 scene coverage

**Decision.**
- **24 bpp keeps the `RGB555` session.** No persistent `RGB888` storage and no `RGB888` setting are
  introduced. 15 bpp is not offered by the test machine's driver and was not forced; 32 bpp
  keeps `RGB555` and its physical validation is deferred to D8.
- **The odd-column compensation (`stretch565_odd`) is applied only where the start-up test shows
  it is needed** (`G.odd565`), only to `RGB565` stretches that start at an odd band column. The
  production blit is first tested without it; a driver that draws odd columns exactly keeps the
  plain path; a driver that still fails with it keeps the `RGB555` session. Its saved-column
  accesses are bounds-checked. The cause of the behaviour inside the driver is not established
  and is recorded only as observed.
- **`RGB565` is part of the generated scene suite** (image scenes and a RAW/DEFLATE/JPEG codec
  scene) and the host capability fixtures offer it.
- **An 8 bpp pixel-geometry check** (`dibcheck` at 8 bpp, script `TB8`) joins the 16 bpp one.
- **D6.2 input.** Resizing policy at 24 bpp stays conservative and availability-oriented, unless
  later evidence shows an acceptable recurring rendering cost that favours a different choice.
- **Candidate for D7, not implemented:** software stretching into transient 24-bit strips drawn 1:1.

**Alternatives.** An `RGB888` session at 24 bpp (3 bytes per pixel, +50 % persistent memory, new
accounting and limits); persistent converted copies as 24-bit DIB sections or device bitmaps
(+50 % memory, one GDI object per image, driver memory unaccounted for bitmaps); keeping the
compensation unconditional (simpler, but a cost and a risk on drivers that do not need it).

**Rationale.** [P233, 1024×768×24] Native-format matching does not eliminate the GDI stretch
cost at 24 bpp: a 24-bit source stretches 1–4 % faster than the 5-5-5 source (0.418 against
0.434 µs per destination pixel at 960×640 from 640×427; 0.290 against 0.292 from 240×160); only
1:1 draws gain (98.0 against 47.8 ms for 960×640 by `SetDIBitsToDevice`). Integrated, an
`RGB888` session shortened 1:1 cached repaints by about 50 ms (248 → 197 ms) and changed
stretched repaints and scrolls by under 2 %, while the heap after the first paint grew by 25–44 %
(6 % for a 12-image grid). The conversion penalty is therefore not recurring in the way the
5-5-5 → 5-6-5 one was. Reduced-resolution `RGB888` could use less memory than full-resolution
`RGB555` (3/f² against 2 bytes per display pixel, break-even f ≈ 1.22), which belongs to the D6.2
review together with the negotiated limits, admission and cache accounting. Software stretching
into transient strips measured 1.7–1.9× faster than GDI's stretch in a microbenchmark; it changes
the pixel mapping on non-integer ratios (exact reproduction of GDI's sampling is not required for
photographic content; geometry, clipping, visual correctness and consistent rendering are), uses
a transient workspace the controller must count, and needs integrated validation. [P233, 8 bpp] The
refactored `blit_dib`: 39 scene compares identical, palette tables exact, seams 0, image-store
suite ok, 5,589,196 pixels checked with 0 wrong, cached repaint and scroll equal to the D6 PAL8
baseline within its spread. [16 bpp] 680 edge cases with a whole-band scan of 1.43 billion pixels:
0 failed; RGB565 scenes: 39 and 16 shadow compares identical.

**Limits.** One driver per depth, Windows 98 only; Windows 95, 15 and 32 bpp, other drivers,
486 and low-memory machines are not validated. Pixel checks at non-integer ratios compare with the
source (and the 5-5-5 path), not with a model of GDI's stepping. The scene compares are against a
shadow copy, not an independent oracle. Details: `docs/d/D6.1-NATIVE-RENDERING.md`.

## D-161 · 2026-12-12 · D6.2: adaptive server-side image resolution (availability and performance policies)

**Decision.**
- **Mechanism.** The server may send a photograph at 1/1.5, 1/2, 1/3 or 1/4 linear size and draw it into the
  box it was cut from (`DRAW_IMAGE` with `IMAGE_STRETCH`). The reduced pixels are an ordinary image with
  their own content key. No protocol, client, libsplitweb, cache-semantics or D7.1 change; nothing is
  reduced without `IMAGE_STRETCH`.
- **Stage 1, classification.** Both sides ≥ 64 px, `zlib(RGB888)/JPEG q75` ratio ≥ 4, top-16 colours
  ≤ 40 %, at least 256 colours; large images are analysed on 25 % of their rows. Only `img`, `video` and
  `canvas` crops are eligible. Text, UI, line art, sprites, masks and small images keep their resolution.
  No tolerance-based grey conversion; exact-grey JPEG selection is unchanged.
- **Stage 2, resolution.** Smallest ladder factor whose SSIM_y against the original (stretched back by
  nearest sample) is ≥ 0.80. SSIM is computed by an exact banded NumPy implementation; no dependency is
  added. P1 (availability): conditional admission of boxes the per-image limit or rule C2 would refuse,
  and a document fit that reduces the largest encoded cost one step at a time until the planner's own
  demand formulas fit; when no accepted reduction satisfies the limits the placeholder stays. Count
  exhaustion is not helped by reduction. P2 (performance): soft targets per image and per viewport-high
  window, decided before encoding, transactional per window, independent of scroll position.
- **Stage 3, codec.** No rule changes.
- **Option.** `--image-resize {auto,off,availability,balanced,speed}`, default `auto`. `balanced`
  250 000 / 500 000 px, `speed` 100 000 / 250 000 px. `auto`: `balanced` for `PAL8` and `RGB565`,
  `availability` for `RGB555` and `RGB888`.
- **Residual item.** `PAL8` on a high-colour display (≤ 2 MiB profile) is unvalidated under `balanced`;
  `--image-resize availability` is the override. Reporting the display depth in `HELLO` would need
  architectural review and is not proposed here.
- **Not decided.** Budgets independent of negotiated memory (constants), fidelity floor 0.80 (validated
  starting value), a grey-photograph gate relaxation (no data).

**Alternatives.** OpenCV or scikit-image for SSIM (54 and 94 ms/Mpx against 73 for the banded NumPy
code; compiled dependencies needing architectural and licensing review); PAL8 on `availability` under
`auto` (rejected: the 8 bpp measurements and the server saving favour `balanced`, the unmeasured case is
rare); `RGB555` on `balanced` (rejected: reducing there doubled the repaint); budgets scaled by the
negotiated memory (rejected: conflates capacity with work); resizing inside the planner (rejected:
prediction before encoding avoids encoding the original); a lower floor (rejected after visual check:
stair-stepping already visible at 0.826).

**Rationale.** [host] 4 of 112 images reduced on the captured pages cut decoded memory by 23 %; three of four
`TOO_LARGE` placeholders were rescued under a 0.75 MiB budget; the classifier accepted 0 of 21 protected
items; the PAL8 encode path fell from 1.83 s to 0.71 s per photograph in total; banded SSIM equals the
whole-image value (≤ 1e-6, 2.8e-5 against float64). [P233] PAL8 at 8 bpp: first paint −29…−32 %, heap
−48…−56 %, repaint within ±6 %; RGB565 at 16 bpp: first paint −25…−52 %, heap −50…−59 %, repaint equal; RGB555
fallback: repaint +97…+130 %. 32 jobs, all `RESULT: ok`, CRCs equal.

**Limits.** One machine, one driver per depth, Windows 98 only; two workload pages and a no-photograph control;
Windows 95, 15/24/32 bpp, the 486 and low-memory profiles are unvalidated. The availability fit predicts
against an empty client. Details: `docs/d/D6.2-ADAPTIVE-RESIZING.md`.

*Amended by D-162: `auto` is `balanced` only for `RGB565`; a pass at one factor is never inferred from
another, and availability measures every admissible factor; exactly-grey images need 128 grey levels
instead of 256 colours. D6.2 accepted and closed 2026-12-12.*

## D-162 · 2026-12-12 · D6.2 review and closure: per-factor fidelity, C2 accounting, grey-level gate, `auto` availability for PAL8

**Decision.**
- **`auto`.** `balanced` for `RGB565` only; `availability` for `PAL8`, `RGB555` and `RGB888`. Operators
  whose `PAL8` clients run 8 bpp displays may pass `--image-resize balanced`.
- **Fidelity.** Each factor used has its own SSIM_y measurement; a pass is never inferred. Availability
  (admission and fit) measures every admissible factor until one passes, since the alternative is a
  placeholder. Performance (`balanced`, `speed`) keeps conservative early termination: factors above a
  measured failure at ×2 or more are skipped, searching upward from ×2 and measuring ×1.5 only if ×2
  fails; a skipped factor can only forgo a reduction, never lower fidelity. The absence of
  counterexamples above ×2 is an observation, not monotonicity.
- **Availability.** A conditionally admitted box counts towards C2 at the smallest factor that admits it
  and is never sent smaller than that: admission selects a factor ≥ that one, the performance plan and
  the fit only raise factors. An image that cannot be reduced keeps its placeholder without
  stopping the fit of the others. Candidates replaced by a reduced form are unpinned from the page.
- **Grey.** An image whose every pixel is exactly grey passes the colour test with 128 distinct levels;
  the ratio and flat-colour tests, exact-grey detection and the JPEG grey path are unchanged.
- **Kept.** The fit's empty-client prediction (the planner enforces limits at send time; a cache-aware fit
  is D7 work), the constant budgets, the 0.80 floor, the banded NumPy SSIM.

**Alternatives.** Keep `balanced` for `PAL8` (rejected: on a 16 bpp display with the 2 MiB profile the
cached repaint rose 61–114 % for a 5–11 % shorter first paint, and the server cannot tell this from an
8 bpp display); a new client option or capability to report the display (rejected: frozen protocol, a
production feature for an experiment); keep monotone inference (rejected: 15 of 64 corpus images score
higher at ×2 than at ×1.5, so passes would be wrongly inferred); infer nothing (rejected: no violation was
found from ×2 upwards, and for the performance policy skipping saves measurements at no fidelity cost);
skip in availability too (rejected at acceptance: it can leave a placeholder where a larger factor
passes); a lower grey threshold or
a tolerance-based grey test (rejected: no evidence below 153 levels; tolerance would weaken protection).

**Rationale.** [P233, 1024×768 16 bpp, `-m 2`, PAL8 negotiated] page 12: repaint 134 → 288 ms, first
paint 712 → 635 ms; page 14: 127 → 204 ms, 674 → 642 ms; 8 jobs, all `RESULT: ok`, CRCs equal. [host]
captured pages unchanged in output; `speed` SSIM runs 38 → 42; a gallery of failing photographs 68 → 34
SSIM runs and `resolve` 3.84 → 2.59 s; the grey gate changes one decision in 252 (a real 254-level grey
photograph); all grey protected controls fail the ratio test. The C2, fit and pinning corrections are
covered by tests that fail on the previous code.

**Limits.** The high-colour PAL8 run is a 64 MiB P233 using the 2 MiB profile, not a 16 MiB machine; the
grey threshold rests on one real and 64 synthetic photographs. Details: `docs/d/D6.2-ADAPTIVE-RESIZING.md`
§11.2 and §14.

**Closure.** Accepted 2026-12-12 with the final refinement (availability measures every admissible
factor; deterministic non-monotone tests) and the SSIM memory baseline stated per part (image storage,
band workspace, peak per call). Follow-up items, not blockers: empty-cache availability fit (remaining
D7), fixed soft budgets, limited real grey coverage, extra cost on galleries where every candidate fails
(kept as a D8 server-performance and concurrency case), real 16/32 MiB systems, Windows 95 and older
processors, 32 bpp, transient software stretch for expensive direct-colour paths. No protocol change for
display depth or stretch performance.

## D-163 · 2026-12-13 · D7 E2: on-demand diagnostic workspace; instruction-verifier table and module rules

**Decision.** The read-back windows and edge tables of the D6.1 `dibcheck`/`dibmap` diagnostics
(256,768 bytes) are one `VirtualAlloc` block taken when either command starts and released when it
ends, instead of static data in every process. Allocation failure skips the diagnostic with a log
line and reports failure. The block is outside the program heap and the memory controller's
account, since it exists only during a test-script command. The instruction verifier
(`client-win32/tests/isa486.py`, `check_exe.py`) changes in two ways:
- Indexed jump tables are also found in the bytes. A table qualifies when a `jmp [reg*4+disp32]`
  has a disp32 that is a PE base relocation site naming code and every dword of the run is a
  relocation site. It is left out only when an instruction of the final decoding indexes it. A
  relocated indexing site whose table is never confirmed fails. An executable without base
  relocations fails.
- Decoding restarts at the start of every module's code contribution named by the verbose map.
  The rules for leaving data out still use the code segments. The reviewed ambiguity list drops
  the three entries that only arose from the sweep entering a module (57 → 54 sites).

**Alternatives.** An exception for the failing address, or for `insb` in memctrl, would hide the
cause and break at the next layout change. Recognising tables by symbol name was also rejected:
OpenWatcom emits no symbol for switch tables. Excluding the ambiguous opcodes broadly would weaken
the check everywhere. A separate production build without the diagnostics was measured as a
feasibility study (D7-INVESTIGATION §6). It is deferred: most of its memory gain is reachable by
allocation on use while the shipped binary stays the tested one.

**Rationale.** [P233, 1024×768×16] The process commit (`VirtualQuery`) falls from 2,560 to 2,308 KiB
at start in 5 of 5 paired jobs, and the image falls by 258,048 bytes. The `dibcheck` output is
identical in every figure. The committed build was rechecked at start-up. The failing `insb` was
the first entry of `mc_state_name_`'s switch table. OpenWatcom places such tables before the
dispatching function, so the linear sweep can swallow the indexing jump; the accepted baseline
had the same latent defect. The relocations cover every table entry and every indexing disp32 in
all builds examined. A table run therefore cannot extend into code, because no instruction
starts at a relocation site. Restarting at module starts removes a desync that every build had at
`_wstart_` (an alignment byte swallowing its first jump). After the change, three JPEG
configurations and two feasibility layouts decode the same 54 reviewed sites.

**Limits.** Physical residency of the released pages is not measured: Windows 98 reports almost no
free physical memory because of its file cache. The verifier still trusts `objdump`'s linear sweep
for data that is neither a table nor text. Tables reached only through a load (not a jump) are found
only from the decoding, as before. Details: `docs/d/D7-INVESTIGATION.md` §6.

## D-164 · 2026-12-13 · D7 1a: test-mode, log and diagnostic storage committed on use; one executable

**Decision.** The production executable stays the one the hardware scripts run; there is no separate
diagnostic build at this checkpoint. Storage that only the test-script engine or a diagnostic uses
moves out of the image into blocks committed on use, all outside the program heap and the memory
controller's account:
- the test-mode workspace (95,340 bytes: the script text and the larger buffers of the script
  commands), committed by `script_start` and released at exit by `test_release`, which clears the
  script pointer first; the three hooks that production code calls in test mode do nothing without it;
- the 32 KiB log buffer, committed by `log_open` (`-l`, `-t`) and released by `log_close`; without it
  each line is written at once;
- the remaining D6.1 sources (`dibcheck`, `dibmap`), added to the D-163 workspace, and a separate
  29,160-byte block for the PAL8 `dibcheck`.
Allocation failure fails the script: no workspace ends the run with `RESULT: FAILED`; a diagnostic
that cannot run is logged as skipped and counted as a failure, `dibmap` included. The `mem` command
reports the test-mode blocks on their own line.

**Alternatives.** A separate production build (D7-INVESTIGATION §6, F2) would also drop the engine's
code and constants, but the shipped binary could no longer run the hardware scripts; reconsidered only
at release packaging, if distribution size or a measured cost requires it. Allocating each command's
buffers per command would lower the test-mode peak slightly but add a failure path to every command;
one block for the script's lifetime keeps the static semantics (zeroed at start, values kept between
commands). Allocating from the program heap would change the heap figures that benchmarks and leak
checks read. The coverage-mask tables (5.9 KB, `tmask.c`), the engine's constants (13 KB, initialised
data) and the benchmark record stay static.

**Rationale.** [P233, 1024×768×16] The image falls from 901,120 to 741,376 bytes and zero-initialised
data from 326,861 to 160,533 bytes. A test run commits 2,280 KiB at start instead of 2,308, with 128
KiB of test-mode blocks included, so an ordinary session commits 2,152 KiB (2,184 with `-l`), in 2 of 2
paired jobs per build. The `dibcheck` and `dibmap` outputs are identical to the E2 build and the commit
returns to its start value after each; the program heap is unchanged; three fault-injection builds
show each failure path. The instruction and import checks pass unchanged on six new layouts (54
reviewed sites, every relocated jump table confirmed).

**Limits.** Physical residency is not measured (Windows 98's file cache, as in D-163); a test run holds
the same bytes as before. The ordinary-session figure is the measured test-mode commit less the
blocks' committed sizes read in the same process, not a measurement of a process without `-t`. The PAL8
`dibcheck` block is not yet run on hardware (8 bpp needs an operator-set session). Details:
`docs/d/D7-INVESTIGATION.md` §6.

## D-165 · 2026-12-13 · D7 E1: the receive slice keeps its confirmatory `recv`

**Decision.** The receive slice keeps reading until a `recv` reports "would block" (the existing rule).
The variant that ends a slice after a short read (B), and the variant that adds a recovery probe (C),
are not adopted. The slice moves unchanged into a portable function, `rx_slice`
(`client-win32/src/rxloop.c`), which `doc_net_input` drives. The host tests run the same code through a
model of the Windows Sockets 1.1 notification rules and the message queue (`tests/test_rxloop.c`, part
of `make check`). B stays reachable only from test scripts, through the command `netrx short`; the
default and production rule is `netrx confirm`. `rxstats` logs the receive counters: would-block reads
and their time, read sizes, and slices by source and by end reason.

**Alternatives.**
- **B: stop after a short read.** Windows Sockets 1.1 allows it: a `recv` re-enables `FD_READ` and
  posting is level-triggered. It saves one would-block `recv` per slice.
- **C: B with a recovery probe.** A 250 ms unconditional probe adds four `recv` calls a second when idle
  and hides lost notifications behind a delay. A probe armed after each short read costs timer work of
  the order of the saving.
- **Larger buffers or a second thread.** Excluded by D7 §2.

**Rationale.** [P233, 1024×768×16; 6 paired jobs, 48 connections per rule; `RESULT: ok`, CRCs equal,
bytes equal, no stall, every document before the server's close]
- **What B saves.** A would-block `recv` costs about 155 µs, so B saves 11.6 ± 2.1 ms per 259 KB page,
  about 3 % of that load's handler time. The difference in total busy time (−7 ± 34 ms) is within
  run-to-run variation, and go-to-document time does not change measurably.
- **What B costs.** B costs 5 ms more on an 11 KB page sent at once (more slices). Pointer latency
  during bursts rises by about 30 µs, with the maximum under 1 ms.
- **Idle.** Idle socket activity is zero under both rules.
- **Host model.** A also tolerates a stack that re-enables `FD_READ` only after a failed read (0 of
  200 schedules stall); B does not (111 stall). B would therefore rest correctness on one more stack
  property for a benefit that is not practical.

**Limits.** Windows 98 Lite on a Pentium MMX 233 only. The model is not evidence of Windows behaviour,
and the experiment says nothing about the 486, Windows 95 or other Winsock stacks (D8; `netrx short`
repeats the measurement there). Arrival timing on the test network varies more than the effect, so the
end-to-end comparison is bounded, not measured. A possible stale-`FD_CLOSE` misattribution after socket
handle reuse in `pt_event` is recorded, not changed, in `docs/d/D7-INVESTIGATION.md` §2.

Qualified 2026-12-13 (D-173): the host-model figures of the E1 investigation came from a model that silently
dropped posts when its queue filled. The corrected model keeps this decision's evidence: the physical measurements
are unaffected, and A still tolerates a stack that re-enables only after a failed read (0 of 200 stall; B 116). The
investigation's statement that B raises `FD_READ` messages and timer slices does not hold in the corrected model.

## D-166 · 2026-12-13 · D7 E4: libjpeg-turbo linked for 8-bit lossy decoding only

**Decision.** `JPEG=turbo` and `JPEG=turbo-mmx` link only libjpeg-turbo's 8-bit lossy decoder. The 12-bit
and 16-bit wrappers and the 8-bit lossless modules (`jddiffct-8`, `jdlossls-8`) stay vendored and unchanged
but are not compiled. `libsplitweb/src/sw_jprec.c`, a project-owned unit, defines the 19 module initialisers
that `jdmaster.c` still names. Each fails with the upstream `JERR_NOT_COMPILED` through the caller's error
manager, writes nothing to the decompressor and never returns. The selection is unconditional for those two
configurations, with no build switch; `ijg` is unchanged. The unit depends on libjpeg-turbo internals, so
every change of the vendored version revalidates it as `third_party/libjpeg-turbo/PROVENANCE` lists. The
release link-map check requires `sw_jprec.obj` and no 12-bit, 16-bit or lossless module. Host tests
(`test_jpeg_precision`) keep the refusal, the cleanup and the supported output fixed.

**Alternatives.**
- **Upstream configuration.** None exists for 12-bit lossy; `D_LOSSLESS_SUPPORTED` can be cleared only by
  editing `jmorecfg.h`, and removes only the lossless branches.
- **Linker elimination** (`option eliminate`, `-zm`). -4,096 bytes; `master_selection` keeps every precision
  initialiser referenced.
- **Object selection alone.** Leaves 19 unresolved references; unresolved or aliased symbols do not fail closed.
- **Editing vendored sources.** Not needed; it would break byte-identity with the release archive.
- **Keeping the full link.** Sound, since through Splitweb the omitted code is unreachable (structure walk,
  `header_ok`, colour conversion), so the change is a footprint change, not a correctness or security fix.
  Not chosen: the gain is exact and the cost is one small unit whose failure modes are link errors or closed
  decode errors.
- **A build switch** (`JPEG_PREC`, used in the experiment). Not kept: no permanent variant without a need.

**Rationale.** [host and P233 1024×768×16; `docs/d/D7-INVESTIGATION.md` §6.1]
- **Equivalence.** 95 valid inputs in every output format, IDCT and upsampling setting, SIMD automatic and
  off: identical CRCs on gcc, OpenWatcom Linux and the P233. The library suite's recorded hashes are
  identical, and the retained objects byte-identical. On the client, 8 paired P233 jobs (4 MMX, 4 scalar):
  56 of 56 decoded CRCs equal, codec time unchanged within run-to-run variation (MMX +0.5 %, scalar -1.2 %
  on average). The standalone `turbo` executable: 14 of 14 CRCs equal on the P233.
- **Rejection.** 131 unsupported or malformed inputs: identical verdicts and adapter results. 12-bit, 16-bit
  and lossless frames are still stopped by the structure walk before any decode (problem 152, verified on
  the P233 for `turbo-mmx` and `turbo`). A direct libjpeg call now fails at `jpeg_start_decompress` instead
  of `jpeg_read_scanlines`, with the workspace released.
- **Footprint.** File and image -110,592 bytes in `turbo-mmx` (454,144 and 630,784 bytes; -19.6 % of the
  file); commit as Windows 98's `VirtualQuery` counts it -108 KiB at start (2,172 KiB in test mode) and
  after decoding; estimated ordinary-session commit 2,044 KiB (derived). Physical residency is not measured,
  and no equivalent physical saving is claimed; no start-up time gain is claimed.
- **Cost.** About 70 lines and a shorter object list. The coupling to 19 upstream-internal names is guarded:
  an added or renamed initialiser fails the link, and a changed contract under the same name is caught by
  the required revalidation, not by the link.

**Limits.** Pentium MMX 233, Windows 98 Lite; not a 486, Windows 95 or low-memory result (D8). The adapter
alone accepts five non-profile 8-bit lossy streams when the structure walk is bypassed; that is pre-existing,
the protocol-level guarantee is the walk (PROTOCOL.md §4.6.1), and E4 does not change it.

## D-167 · 2026-12-13 · D7 E5: software stretching into strips for RGB555 and PAL8 on 16 and 24 bpp bands

**Decision.** A stretched draw of an RGB555 source, or of a PAL8 source on a direct-colour display, is built in
software a few rows at a time at its destination size and drawn 1:1 with `SetDIBitsToDevice`, when the band is a
16-bit 5-6-5 DIB section with the native path verified (D6.1) or a 24-bit BGR DIB section, and a check of the strip
draw on that band (`ss_check`: both sources, integer and non-integer ratios, both column parities, clips on every
side, one column wide, over the band's edge, multi-row strips) passes at drawing setup. Every other case keeps the
GDI path: RGB565 on its native band, PAL8 on a palette display, every 1:1 draw, RGB888, masks, 15- and 32-bit bands,
compatible-bitmap bands, a failed check. The mapping is nearest neighbour at the pixel centre,
`floor((2d + 1) sn / (2 dn))`, from the offset inside the image's whole destination rectangle, never inside a clip,
band, strip or dirty rectangle; 5-bit channels widen by replication (PROTOCOL.md §4.2 intensity). The path is chosen
before an image is drawn, from the image, its destination size, the display and the workspace only.
One project-owned C89 module (`client-win32/src/sstretch.c`, integer only, host-tested) holds the mapping, the row
builders (both 24-bit builders store four pixels as three 32-bit words), the plan and the strip loop;
`blit_dib` gains one branch. The workspace is one block of the program heap (palette table 1,024 B, column map 2 B per
band column, strip 8 KiB or one 24-bit band row if wider: 11,264 bytes at 1,024 columns), counted in the program-heap
counters and reported by `mem`, outside the image budget and the D7.1 controller; allocated at the session's first
such draw, released at the session's end and with the drawing resources (display change, exit). If it cannot be
allocated, GDI stretches every image of that session, with no new attempt until the next session or display change.
Diagnostics of the GDI path (`dibcheck`, `dibmap`) force GDI; the strip path has `ssdiff` and the test command
`stretch`. No protocol, store, codec-threshold, server-default or controller change.

**Alternatives.**
- **Keep GDI everywhere.** Correct, but the stretched RGB555 and PAL8-on-high-colour draws stay 2-4x slower than
  needed on the P233 (D7 §7).
- **External scalers** (SDL `SDL_stretch.c`, stb_image_resize v1/v2, pixman; D7 §7.2, a focused pass, not an
  exhaustive survey). None combines a clip-independent mapping, 5-5-5 and palette conversion, integer-only scalar code
  and strip output; GPL/LGPL code is excluded by policy. SDL confirms the pixel-centre fixed-point convention.
- **A static workspace** (the prototype's 256 KiB array) or one allocated at drawing setup. Not chosen: static storage
  enlarges the image for every session; setup-time allocation charges sessions that never stretch such images.
- **Workspace per draw or per strip.** Repeated allocation during repaint; rejected.
- **Retrying a failed allocation on later paints.** Could switch paths inside a page (two sampling conventions on
  one page) and costs an allocation attempt per paint under pressure; rejected for once per session.
- **Strips for native RGB565** (0.75-0.78x, slower) **and for 8 bpp PAL8** (GDI efficient): not used.
- **Matching GDI's 5-bit widening by shift.** Would make integer ratios bit-identical to GDI on this driver, but the
  protocol defines intensity c/31; replication keeps white white. Differences at most 4 (16 bpp, green low bit) and
  7 (24 bpp) per channel, documented.
- **MMX row builders.** Not justified: no gain on a 486, and the transfer and the band blit remain.
- **The byte-wise PAL8 24-bit builder** (the prototype's). Replaced: a packed builder through a 32-bit table cut the
  image draw on the PAL8 pages by about 20 % (82-84 to 64-67 ms per repaint, P233 24 bpp, 4 paired jobs) for about 15
  lines and 256 more table bytes.

**Rationale.** [host; P233 1024×768 at 24, 16 and 8 bpp; `docs/d/D7-INVESTIGATION.md` §7.10]
- **Gain.** Cached full repaint, GDI to software, paired in one session:
  - 16 bpp: RGB555 1.60-2.23x (four cells), PAL8 1.58/1.65x;
  - 24 bpp: RGB555 1.63/1.81x (1.44-1.83x over four cells on the first build), PAL8 1.51/1.52x;
  - the image draw itself 2.4-4.2x faster, scroll up to 1.64x faster.

  The band blit is unchanged and bounds the whole-page gain. No first-paint gain is claimed.
- **No regression.** Native RGB565 1.01/1.03x, with no workspace and no attempt. 1:1 pages 1.00x. 8 bpp PAL8 stays on GDI,
  with no workspace in any session. Masks: 0 errors. `dibcheck` and `dibmap` are identical to their earlier references,
  with GDI forced at 16 bpp and on PAL8 at 8 bpp. The D6.1 odd-column workaround stays engaged and the strip check passes
  with it.
- **Correctness.** Host: 1,141,512 checks under sanitizers, including every 16-bit value and palette index through the
  packed builders. 2,684,715,011 mapping offsets agree with 64-bit arithmetic. Device: integer ratios differ from GDI's
  by at most 7 (24 bpp) or 4 (16 bpp) per channel, by the same counts at 1-130 tiles. Scroll-walk and partial-repaint
  compares are identical, and the mapping mutants are detected. GDI's own result at non-integer ratios depends on the
  tiling; with GDI forced, a 1.5x compare differs by 3,103 px, as on the unchanged executable.
- **Fallback.** With injected allocation failures, the session draws everything through GDI with one attempt. The next
  session recovers, display-change cycles reallocate, and the heap is 0 after every cycle.
- **Cost.** About 2.4 KB of code (file +9,216 B), 11,264 B of heap in sessions that stretch such images, no new import.
  The instruction verifier passes without exceptions.
- **Resizing modes.** Explicitly selected `balanced` now costs 1.23x (16 bpp) and 1.02x (24 bpp) of `availability`,
  instead of 2.13x and 1.44x. D6.2's automatic defaults are unchanged; reassessing them is a D8 item.

**Limits.** Pentium MMX 233, Windows 98 Lite, one display driver; not a 486, Windows 95, 15/32 bpp or low-memory
result (D8). 15 and 32 bpp bands use GDI until validated. First paint is not claimed. The whole-page gain is bounded by the band blit (117-128 ms per full repaint at
24 bpp, 78 ms at 16 bpp), which does not change.

## D-168 · 2026-12-13 · Display requirements and support classes

**Decision.** Splitweb requires a functional graphics driver that provides at least an 8-bit, 256-colour display mode
and the GDI operations the renderer uses. Hardware acceleration is not required, provided that the driver performs
those operations correctly. Display configurations fall into three classes:
- **Supported:** the physically validated modes, which at D7 are 8, 16 and 24 bpp at 1024x768 on the test machine.
- **Untested:** 15 and 32 bpp (their validation stays pending), other drivers and graphics cards, and resolutions other
  than the validated ones down to 640x480.
- **Explicitly unsupported:** the generic Windows Standard VGA driver in 16-colour mode, any display with fewer than 256
  colours, and resolutions below 640x480. These are outside the testing and compatibility scope.

The minimum supported resolution is set by D8 usability and rendering validation, not assumed. D8 also evaluates
whether unsupported modes can be detected reliably and reported by a clear start-up message instead of drawn
incorrectly. E5 adds no display compatibility path. The classes are stated in the README, required in the release
notes (`docs/RELEASING.md` §5) and carried in the D8 plan (ROADMAP).

**Alternatives.**
- **Support 16-colour displays.** Not chosen: every image and colour path assumes at least a 256-colour palette or
  direct colour; a 4-bit path would be a new renderer with no target user identified.
- **Declare every resolution supported.** Not chosen: layout, the band and the image budget were validated at 1024x768
  only; lower resolutions are untested and may be unusable.
- **Require hardware acceleration.** Not needed: the renderer uses only GDI operations that unaccelerated drivers implement.

**Rationale.** Validated evidence exists for 8, 16 and 24 bpp at 1024x768 only (D6.1, D7 §7.10). Separating supported,
untested and unsupported configurations keeps release notes from claiming untested modes and bounds the D8 matrix.

**Limits.** One test machine and driver; the classes change only through physical validation or a new decision.


## D-169 · 2026-12-13 · D7 closure: consolidated review, TR palette expectation, measurement validity, four display classes

**Decision.** D7 is recommended for closure with every accepted outcome and production default unchanged: the D7.1
controller (D-158), E2 and 1a (D-163, D-164), the existing receive loop (D-165), the E3 codec thresholds, the
8-bit-only libjpeg-turbo link (D-166), the E6 RAW ownership and accounting, and E5 software stretching (D-167).
The consolidated review (`docs/d/D7-CLOSURE.md`) found no defect in production code. Four points are settled:
- **TR palette expectation.** The scene script `TR.TXT` checks `palette expect display` instead of
  `palette expect off`. The new keyword requires no palette on a direct-colour display and an active palette on a
  palette display. Neither display class skips the check.
- **Replay streams built for another palette.** The 8 bpp E5 replays used PAL8 DEFLATE streams quantized for the
  stand-in palette. Their timings, path selection and decoded CRCs stay valid, because the client draws them with the
  production index table and the work does not depend on the colour an index shows. Their colours are not valid
  visual evidence, and no 8 bpp format-selection conclusion rests on them. No measurement is withdrawn or repeated.
- **Software-stretch workspace and the budget.** The 11,264-byte workspace is allocated after V is read and released
  at session end, so it falls within the 256 KiB slack of the fixed term O (IMAGES.md 4.5). A, R and the hard
  invariants are unchanged; no accounting change follows.
- **Display classes** (refining D-168's wording, not its scope):
  - *intended:* a functional driver with at least 256 colours (8, 15, 16, 24 or 32 bpp) and the GDI operations the
    renderer uses, at 640x480 or more (minimum to be set in D8);
  - *physically validated:* 1024x768 at 8, 16 (5-6-5) and 24 bpp on the Pentium MMX 233, Windows 98 Lite and its
    driver;
  - *untested:* the rest of the intended scope (15 and 32 bpp, other drivers and cards, other resolutions,
    Windows 95 and ME, 486-class processors);
  - *explicitly unsupported:* the Standard VGA 16-colour driver, any display below 256 colours, resolutions below
    640x480.

  Release notes claim only validated configurations as validated.

**Alternatives.**
- **Remove `palette expect off` from TR, or skip it at 8 bpp.** Not chosen: that drops a valid direct-colour
  assertion, and a skip records nothing at 8 bpp.
- **Restrict TR to direct-colour displays.** Not chosen: TR's compares, navigation and cycles are useful at 8 bpp
  and pass there.
- **Repeat the 8 bpp replays with streams quantized for the halftone palette.** Not needed for any accepted
  conclusion. It becomes worthwhile only for visual references (checkpoint F) or for 8 bpp format-selection work.
- **Charge the workspace to the image budget, or report its failures to the controller.** Not chosen: 11 KiB is
  below the controller's resolution, the budget's slack covers it, and D-167 keeps it outside both.

**Rationale.** [host; P233 1024x768 8 bpp] Client `make check` and instruction checks pass for `turbo-mmx`, `turbo`
and `ijg` (54/54 reviewed sites; 11/11, 11/11 and 10/10 jump tables; imports unchanged). The library suite passes
with and without sanitizers (265,456/0), as do the 81 vectors and the differential check (12,864 x 2, 0
mismatches). `make release` passes for the three configurations from a clean revision. REUSE is clean, and ScanCode
of the E5 sources finds nothing. On the device, TR with the new expectation gives RESULT ok with 0 errors and 0
skipped checks, and its other lines match the earlier 8 bpp run. An independent read of the E5 diff found no
confirmed defect.

**Limits.** One machine, one driver, Windows 98 Lite only. The test change adds 4,096 bytes of image (test-command
text; commit at start 904 → 908 KiB in the fixture harness). The 8 bpp `wshot` capture remains unfaithful
(checkpoint F prerequisite). D8 stages and acceptance criteria are listed in `docs/d/D7-CLOSURE.md` §8.

## D-170 · 2026-12-13 · Checkpoint F direction: adaptive image quality and hardware calibration (post-release)

**Decision.** After release, a checkpoint F may add selectable image quality with hardware calibration in this
direction:
- `classic` (the current behaviour) is the initial and default setting;
- `medium`, `high` and `auto` are future options;
- the quality preference is independent of installed RAM, and memory remains managed automatically by the existing
  budget and controller;
- `auto` relies on a short, transparent, persistent local performance calibration;
- quality policy, the measured performance profile and the memory controller remain separate components.

Nothing of F is designed, scheduled or implemented, and no protocol extension, quality profile or calibration
experiment is begun before release. Prerequisite: a faithful 8 bpp capture (`shot`/`wshot` reads the band through
the screen DC's default palette).

**Alternatives.**
- **Tie quality to installed RAM.** Not chosen: it would mix a user preference with the memory controller's job.
- **Start F before release.** Not chosen: the release gates come first (D8, checkpoint E).

**Rationale.** D7's visual reference (local only; third-party photographs, not committed) shows the separate
contributions of resolution reduction, JPEG and 5-bit quantization for one photograph. It is preliminary reference
material, not a characterization of the dominant source of degradation. Fixing the direction now keeps D8 and E from
adding quality settings ad hoc.

**Limits.** A direction, not a design; any F work needs its own investigation and decisions.

## D-171 · 2026-12-13 · Connection identity of asynchronous Winsock messages: one message number per attempt, reused only behind a retirement marker

**Decision.** The Win32 client identifies the connection a `WSAAsyncSelect` or `WSAAsyncGetHostByName` message belongs
to by its message number and its handle together, not by the handle alone. Each connection attempt holds one of 64
slots (`src/netid.c`); its socket messages use `WM_APP_SOCKET0 + slot` and its lookup message `WM_APP_LOOKUP0 + slot`.
A message whose number or handle is not the current attempt's is ignored and counted. When an attempt ends, the client
cancels notification (`WSACancelAsyncRequest`; `WSAAsyncSelect(s, hWnd, 0, 0)` and `closesocket`) and then posts a
retirement marker with `PostMessage` on each message number the attempt registered, with a `wParam` Windows Sockets never
sends: `INVALID_SOCKET` on the socket number, 0 on the lookup number. The slot becomes free again only when every marker
has been dispatched back. Attempts take free slots in turn; if all 64 still wait for markers, the attempt is refused
(logged, ordinary connection failure) rather than reusing a slot early. If a marker cannot be posted, its slot stays out
of use for the session (logged). No markers are posted during shutdown, after the message loop has ended. Three narrow corrections accompany it:
- an `FD_CONNECT` is acted on only while the attempt is connecting (Windows Sockets 1.1 posts it once; a repeated one
  would start the session a second time);
- a repeated `FD_CLOSE` does not restart the 5 s bound within which reading must finish after the peer's close;
- `pt_connect` closes its socket when `WSAAsyncSelect` or `connect` fails at once; the socket was left open with its
  notification registered, because the connection layer had not yet left `NET_IDLE` and so never closed it.
The receive slice (D-165), the protocol, the transport interface and every timeout are unchanged. Test scripts gain
`netid gen|legacy` (`legacy` restores the handle-only rule, as a negative control only) and `netreuse MS URL`; the
executable check's Windows 95 list gains `Sleep` and `PeekMessageA`, which only `netreuse` calls. `netstats` reports
the slots waiting for markers and the attempts refused.

Revision (same day, review of the first version). The first version (commit 644e4aa) used the slots in strict rotation
without markers: attempt *g* took slot *g* mod 64 and reused it unconditionally. Its safety rested on an argument that
a stale message cannot outlast 63 further attempts in the queue. That argument is not a structural guarantee (see
Facts), so the retirement barrier replaces it; the message numbers, the identity check and the three corrections are
unchanged.

Final checks (same day). A marker is posted only for a source that can post nothing more; the first barrier posted
the lookup marker whatever `WSACancelAsyncRequest` returned. Now:
- a socket counts as silent once `WSAAsyncSelect(s, hWnd, 0, 0)` or `closesocket` succeeded (either stops posting,
  4.3.7); if both fail, no marker is posted and the slot stays out of use for the session (logged);
- a lookup counts as silent when `WSACancelAsyncRequest` returns 0 (cancelled), `WSAEALREADY` (completed, its message
  queued or dispatched) or `WSAEINVAL` (no operation in progress with that handle). After any other failure
  (`WSAENETDOWN`; `WSAEINPROGRESS`, which needs a blocking call the client never makes) the lookup may still complete,
  write the shared result buffer and post. It becomes the slot's orphan: no marker, its own completion (the last
  message it can post) retires the number, and no new lookup starts until then (a dotted address still connects);
- closing sockets is never taken to end a lookup; each source is judged on its own cancellation result.
Shutdown skips markers only in `net_shutdown`, after the message loop. Every cancellation result is logged.

**Facts.**
- Documented (Windows Sockets 1.1, 20 January 1993): after `WSAAsyncSelect(s, hWnd, 0, 0)` or `closesocket`, messages
  already queued may still be delivered, and "the application must therefore be prepared to receive network event
  messages even after cancellation", while the call "immediately disables event message posting for the socket"
  (4.3.7); a `SOCKET` may take any value except `INVALID_SOCKET` (2.6.1) and `closesocket` releases it, with no
  guarantee that the next socket receives a different value; the application chooses `wMsg` per socket (4.3.7); a
  cancelled lookup's completion message may still be queued (`WSACancelAsyncRequest`, `WSAEALREADY`), and "0 is always
  an invalid asynchronous task handle".
- Documented (Win32, "About Messages and Message Queues"): except `WM_PAINT`, `WM_TIMER` and `WM_QUIT`, the system
  always posts messages at the end of the message queue, so a window receives them first in, first out. A message
  filter either matches two messages with the same number or neither, so of two posted messages with the same number
  the earlier is retrieved first under any filter. `PostMessage` returns without waiting and dispatches nothing;
  `PeekMessage` and `GetMessage` deliver pending sent messages during the call.
- Code (until this decision): `pt_event` ignored a message only if its handle differed from the current socket's, and
  `ensure_connected` cleared the peer's-close flag before any queued message of the previous socket was dispatched. A
  queued `FD_CLOSE` of the previous socket, delivered after a new socket received the same handle, therefore marked
  the new connection as closed by its peer (closed 5 s later by `net_tick`), or closed it at once if it carried an
  error. The new connection must be opened before the stale message is dispatched: in one handler (Settings, a display
  change, a features mismatch at `HELLO_ACK`, a test script) or by a posted message queued ahead of it.
- Code (reachability of the rotation's wraparound): attempts start only in `ensure_connected`, from a navigation while
  idle: the address bar, the one navigation after the Settings dialog, `WM_DISPLAYCHANGE` (acted on only when the
  session is ready, which needs a message of the current attempt, posted after any stale one), a features mismatch at
  `HELLO_ACK` (same condition), one script step per posted script message, and `netreuse`. Each handler starts at
  most one attempt; an attempt that fails at once (lookup, socket, `WSAAsyncSelect`, `connect`) consumed a slot but
  does not start another. The only message loops are the main unfiltered `GetMessage` loop and the modal loops of the
  Settings dialog and message boxes, which dispatch posted messages rather than skip them; production code never
  removes messages with a filter (the `PeekMessage` of `netreuse` is test-only and does not remove). Input is retrieved
  after posted messages. Under these conditions only a few attempts can begin while a given stale message is queued.
  The bound rests, however, on unstated retrieval details of Windows 95 USER and on every future path keeping to one
  attempt per handler; 64 attempts before a queued message is consumed are not reachable today but are not excluded
  by any documented guarantee.
- Observed [hw] (P233, Windows 98 Lite): every socket of a session received the same handle; an `FD_CLOSE` queued
  before `closesocket` was still queued afterwards and was delivered to the new socket's window procedure with that
  handle; under the handle-only rule this terminated every new healthy connection of the test (D8-VALIDATION §5).

**Alternatives.**
- **Purge queued socket messages at close** (`PeekMessage` with `PM_REMOVE` and the attempt's message numbers after
  cancelling notification). Not chosen: `PeekMessage` delivers pending sent messages during the call, so the network
  code could be re-entered from inside `pt_close` (a broadcast `WM_DISPLAYCHANGE` reaches `net_check_caps`); the
  marker needs no retrieval at close.
- **Delay `closesocket` until a marker message posted after cancellation comes back**, so that the handle cannot be
  reused while messages of the socket are queued. Not chosen: it keeps closed connections open for an unbounded time,
  adds a list of closing sockets and changes when the server sees the close. The chosen marker gates only the reuse of
  a message number; sockets still close at once.
- **More message numbers in strict rotation** (a wider generation). Not chosen: it moves the wraparound without
  removing it, and the safety argument stays a reachability argument.
- **A hidden window per connection.** Not chosen: more window management than the problem needs, and what becomes of
  messages queued for a destroyed window is not documented for Windows 95.
- **Keep the handle-only rule as a low-likelihood risk** (E1's assessment). Not chosen: the P233 reuses handles at once,
  and the sequence is reachable from user actions.

**Rationale.** The message number is the documented per-socket value the application controls, so it separates
attempts without new state in Winsock. The marker makes the reuse of a number safe from two documented facts alone:
nothing is posted for a registration after its cancellation, and a later posted message of the same number is never
retrieved before an earlier one. When a slot's markers have all come back, no message of its earlier attempt can still
be queued, whatever the number of attempts, the retrieval filters or the order across numbers. The mechanism adds one
`PostMessage` per registered number per attempt and one counter per slot. It uses no polling, delays, threads,
timing assumptions or retrieval at close, and it has no reentrancy: `PostMessage` dispatches nothing, and markers are
counted in the ordinary window procedure. The host model checks the barrier against reused handles, delayed stale
messages of every kind, wraparound at 63, 64, 65, 128 and 200 attempts, and random churn across three retrieval orders,
with negative controls that detect the strict rotation, the handle-only rule, immediate slot reuse and markers that
overtake their slot's messages (D8-VALIDATION §5.3).

**Limits.** Windows 98 Lite on one machine (P233: 70 reuse cycles with markers, 75 attempts, the slots reused after
wraparound, no slot ever left waiting; 6 lookups completed with `WSAHOST_NOT_FOUND` and 6 pending lookups cancelled
with result 0, no message after any cancellation; the socket calls succeeded on every close). The cancellation
failures themselves (`WSAENETDOWN`) are exercised in the host model only; Windows 95, 486 systems and other Winsock implementations are not
observed. The barrier assumes the two documented facts above; an implementation that posted after cancellation would
defeat any client-side scheme short of not reusing numbers at all. A refused attempt (all 64 slots waiting) and a
quarantined slot (marker not posted) are logged; refusal arises only in the host model's artificial sequences (more
than 63 attempts with nothing dispatched), not in any production sequence. `PostMessage` failure is
not specified in detail for Windows 95 (queue size); it would remove one slot per failure.

## D-172 · 2026-12-13 · D8.7 human exploratory validation, a mandatory pre-release gate; final checks become D8.8

**Decision.** D8 gains D8.7, human exploratory validation, as a mandatory pre-release acceptance gate (G10). The
operator browses freely with the physical legacy client, the production client and server at their release defaults,
choosing sites and interactions spontaneously; no fixed site list or navigation sequence is prescribed. The agent
prepares the environment and bounded diagnostic logging that does not noticeably change production behaviour or
perceived performance, records evidence (URL, configuration, interaction sequence, client and server logs, resource
state when practical; visual captures with the operator's approval; no unnecessary personal information, credentials
or sensitive browsing content), turns confirmed reproducible defects into targeted regression tests where
appropriate, and classifies findings as release-blocking defects, non-blocking defects, known architectural
limitations, unsupported website capabilities and post-release quality improvements. Release-blocking defects are
corrected and their regressions validated. Human acceptance is required: the agent never declares G10 passed. D8.7 runs
after the relevant technical stages and before D8 closes, may include the final extended soak, and does not begin
until the operator is available. The final executable, protocol, memory-safety and licensing checks (G9), D8.7 in the
first D8 plan, become D8.8, so that they run on the candidate D8.7 accepted.

**Alternatives.**
- **Treat automated D8 evidence as sufficient for usability.** Not chosen: document counts, checksums and accounting
  consistency do not show acceptable visual presentation, and test workloads are chosen by those who wrote the code.
- **Prescribe a site list for D8.7.** Not chosen: predictable workloads are what the gate is meant to escape.
- **Keep final checks as D8.7 and number the human gate D8.8.** Not chosen: the final checks must run on the candidate
  that human validation accepted, so they come last.

**Rationale.** Successful protocol processing does not imply successful visual presentation, and exploratory use finds
sites, interaction sequences and visual defects that scripted workloads miss. The initial release scope is not widened
to accommodate every modern website.

## D-173 · 2026-12-13 · Transport model: no silent event loss; documented retrieval order; E1 model evidence qualified

**Decision.** The host transport model (`client-win32/tests/test_rxloop.c`) is corrected:
- **Queue.** Its capacity is the documented per-queue limit of `PostMessage` (10,000 posted messages; no figure is
  documented for Windows 95). A post beyond it fails the run in every experiment; nothing is dropped silently. The
  one deliberate loss, the "one `FD_READ` lost" fault injection, is counted and reported as such.
- **Retrieval order.** Posted messages are retrieved before input, as `GetMessage` documents (sent, posted, input,
  paint, timer); the model had mixed input into posting order. Input waiting time is measured.
- **Race injection.** An arrival moves to the edge of a `recv` only if it falls within that call (200 µs); before,
  the next scheduled arrival was pulled forward from any distance, which compressed one-byte schedules to the
  client's own read rate.
- **One-byte schedule.** One-byte segments arrive 0-3 ms apart, as in the physical E1 fragment workload (1-64 B,
  0-3 ms); before, 0-200 µs, faster than the model client's `recv` cycle. That pace is kept as a named overload
  experiment on streams under 10,000 bytes, with its queue high-water and input waits reported.
- **Counters.** Queue high-water, messages posted, `FD_READ` arrivals while the event was disabled, deliberate losses
  and input waiting time are reported for every experiment.
Production code and policy are unchanged; E1 variant A remains the default.

**Facts.**
- [model] The 8,192-entry queue overflowed only in E1 runs of the 205 KB stream S10, one-byte schedule, rule A, seeds
  2001 and 2003 (7 runs): 546,480 `FD_READ` or input posts and one peer reset were dropped. With an unbounded queue the
  same runs reach 92,421 queued messages, and rule A's S10 totals become `FD_READ` 905,996 (recorded 360,480), `recv`
  1,018,715 (937,926), would-block reads 112,855 (32,052). Rule B never overflowed. No stall, wrong output or premature
  close was hidden: those counts are 0 with and without the loss.
- [model] Mechanism: each `recv` re-enables `FD_READ` and, with data present, a message is posted (Windows Sockets
  1.1, 4.3.7; several reads per message may produce several messages). When segments arrive faster than the client's
  read cycle, every read finds new data, a slice of many reads posts many messages and consumes one, and the queue
  grows for as long as the arrivals last. Input scheduling contributed nothing measurable; spurious duplicates were
  not involved.
- [hw] The physical E1 measurement had 120 messages and 92 `FD_READ` slices per 259 KB load for both rules: no
  backlog in that regime. The server writes whole messages; the one-byte schedule at 10,000 segments a second is not
  a regime it produces.

**Alternatives.**
- **A larger fixed queue.** Not chosen: it hides the same loss later and has no basis.
- **Coalescing duplicate `FD_READ` messages in the model.** Not chosen: Windows does not coalesce posted messages,
  and Windows Sockets documents the duplicates.
- **Keeping the fast one-byte pace for every stream.** Not chosen: on S10 it needs more queued messages than a
  Windows queue holds, so the result would not describe any Windows behaviour.

**Rationale.** The model must fail on event loss it was not asked to inject, follow documented queue semantics, and
use schedules whose results could occur on Windows. The corrected model agrees better with the physical E1
measurement (equal `FD_READ` slice counts for A and B).

**Limits.** The model is not evidence of Windows behaviour. The overload experiment shows rule A accumulating
`FD_READ` messages (up to 3,842 queued on an 8 KB stream) and input waiting up to 1.2 s of model time, while rule B
stays at 3 queued messages; whether any physical workload reaches that regime (for example a long download on a
fast network to a slow client) is not measured. It is recorded for review, not acted on.


## D-174 · 2026-12-13 · Start-up detection of display modes outside the intended scope: reported, not refused

**Decision.** The client classifies the display at start-up and after every `WM_DISPLAYCHANGE`:
- **Fewer than 256 colours:** `GetDeviceCaps` `BITSPIXEL` x `PLANES` below 8. A driver that reports 0 counts as
  fewer than 256 colours.
- **Smaller than 640x480:** `GetSystemMetrics` `SM_CXSCREEN` below 640 or `SM_CYSCREEN` below 480.

A mode in either class is reported, never refused, and the client keeps running:
- **Start-up:** a warning message box, after the window is shown and before the first page is requested. Test mode
  suppresses the box.
- **After a display change:** the status strip. No modal box is shown inside `WM_DISPLAYCHANGE`.
- **Always:** a log line.

The message names the reason (colours with the bits per pixel, or the screen size). It says what will go wrong:
pages show wrong colours, or parts of the window will not fit. It also says what to change in Control Panel,
Display, Settings. Its text comes from portable code (`uitext.c`) and is tested on the host. The test-mode commands
`display expect` and `display simulate` check the classification on the device and log the message for any mode.

**Facts.**
- [code] `BITSPIXEL` x `PLANES` is how the client already chooses its band, palette and mask formats (`draw.c`,
  `pal.c`, `mask.c`). A 16-colour mode reports 4 by either layout: 1 x 4 planar (Standard VGA) or 4 x 1 packed. A
  monochrome mode reports 1. `GetDeviceCaps` and `GetSystemMetrics` exist in every Windows version, Windows 95
  included. The check adds no import.
- [code] `NUMCOLORS` is not used. On a 256-colour palette display it reports the reserved system colours (20), not
  256, so it would misclassify the supported 8 bpp mode.
- [code] Below 8 bits the client still runs. It negotiates PAL8, has no palette and no mask renderer, and GDI maps
  every colour to the driver's few colours. This is untested on hardware.
- [host] The host tests cover the classification, every message, both thresholds, values a driver might report
  (0, negative), the longest message and short buffers. They pass, and three seeded faults fail them.

**Alternatives.**
- **Refuse to start.** Not chosen: a false positive on an odd driver would lock the user out. The user can also
  still change the mode from Control Panel while the client runs, and the display-change path then re-classifies
  it.
- **No detection, documentation only.** Not chosen: the condition is cheap and reliable to detect, and the failure
  otherwise looks like a client defect.
- **Detect from `NUMCOLORS` or `SIZEPALETTE`.** Not chosen: both describe palettes, not depth, and misreport
  direct-colour or 256-colour modes.
- **Show a box on display changes too.** Not chosen: a modal loop inside `WM_DISPLAYCHANGE` runs network and paint
  messages during the change; the status strip suffices there.

**Rationale.** The decision D-168 asks for, on the most direct evidence available: the same device capability the
renderer already depends on. Warning rather than refusing keeps every intended mode unaffected and leaves the user
in control.

**Limits.** Hardware confirmation needs a mode with fewer than 256 colours set by the operator (`TC16.TXT`), and the
driver must offer one. The 640x480 threshold is the D-168 minimum. If D8.3's usability runs set a higher minimum
resolution, that resolution becomes the threshold through a later decision. Windows 95, other drivers and multiple
monitors (Windows 98: the primary display is classified) are unverified.

**Review clarifications (2026-12-13, accepted with D-174).**
- **Still unsupported.** A detected mode stays explicitly unsupported (D-168, D-169) while the client keeps running. The
  warning makes no claim that the mode works.
- **Wording.** The message says pages *may* display incorrect colours and parts of the window *may* not fit. It does
  not say this will happen.
- **Persistent indication.** The permanent indicator beside the status strip shows "Unsupported display" for as long
  as the mode is outside the scope. With the plaintext transport it shows "Unencrypted connection, unsupported
  display". Navigation and link texts change only the status strip, so they cannot hide the indicator.
- **Return to a supported mode.** A display change into the scope clears the indicator. The status strip then says
  the mode meets the requirements again, and the change is logged.
- **Memory safety and cleanup [code, host].**
  - Below 8 bits the mask format probe finds no direct-colour layout. The band is then a compatible bitmap with no
    pixel pointer, and every direct band access is guarded by that pointer. No mask renderer is offered.
  - Release follows the same path as at every other depth (`draw_free`).
  - One defect was found and corrected: the band sizing divided by zero when a driver reported 0 bits per pixel and
    the 16-row floor applied. Band sizing moved to portable code (`caps_band_size`), which charges at least one byte
    per pixel. Below 8 bits that is more than the bitmap holds, so the charge is never too small.
  - The host tests cover depths -1 to 5000, screens 0x0 to 40000x40000 and caps 0 to 4 MiB. With the old rule they
    crash on a division by zero.
  - On hardware, `TC16.TXT` draws, scrolls and cycles fixtures in a 16-colour mode and checks heap and GDI at exit.
    It runs only where the driver offers such a mode.
- **Test hooks.** `display pretend BITS W H | off` runs the display-change path for a pretended mode without
  changing the display, so the indicator, its survival across navigation and its clearing are tested in any
  supported mode (`TC.TXT`). `layout`, `window` and `settings measure` record window geometry for the 640x480
  usability assessment (`TL.TXT`). These hooks add no import outside the reviewed Windows 95 list.


## D-175 · 2026-12-13 · Initial frame fitted to the desktop work area

**Decision.** After the frame is created, and before it is shown, its size and position are fitted to the work area
that `SystemParametersInfoA` `SPI_GETWORKAREA` reports. The whole screen is used if that call fails.
- **Size.** Each dimension keeps the default 640x480 where the work area holds it. Otherwise it takes the work
  area's size, but never goes below the minimum tracking size (320x200).
- **Position.** Windows' default position is moved only as far as needed to lie inside the work area. A work area
  smaller than the minimum gets the minimum at its top-left corner, so the caption and menu stay reachable.
- **Unchanged.** Resizing, maximizing and the minimum tracking size are not affected.

The calculation is portable (`ui_fit_window` in `uitext.c`) and tested on the host. The test-mode command
`window fit L T R B` applies the same production path to a pretended work area. The message for a 1-bit display now
reads "1 bit per pixel".

**Facts.**
- [hw] At 800x600 the frame was created at 640x480 at (110,110), Windows' cascade position. It ended 18 px below the
  572-px work area, so in ordinary use the taskbar covered part of the status strip. With the correction the same
  start-up placed it at (110,92) (P233, 800x600x16, `dfa536b`).
- [code] At 640x480 a 640x480 frame cannot fit: the default taskbar leaves 452 px.
- [host] The tests cover 640x480, 800x600 and 1024x768 with the taskbar at the bottom, top, left or right, two rows
  high, half the screen wide, or auto-hidden. They also cover work areas smaller than the frame and than the
  minimum, and default positions inside, beyond and before the work area. All 124 checks pass. Three seeded faults
  (no fitting, no move, no shrink) give 8, 6 and 7 failures.
- [hw] `TL` at 800x600x16 ran with pretended work areas: 640x452 (bottom taskbar), 640x452 at y 28 (top), 580x480 at
  x 60 (left), 580x480 (right), 800x572 and 400x300. In each the frame fitted inside, with no control overlapping or
  outside it and the menu bar on one line. The address bar was at least 151 px wide; the viewport was 612x338 for
  640x452 and 372x186 for 400x300; both scroll bars reached the far corner.

**Alternatives.**
- **A smaller default size for every screen.** Not chosen: it shrinks the window where 640x480 fits (800x600 and up).
- **Start maximized on small screens.** Not chosen: it changes the window state the user expects. The work-area fit
  keeps a normal, restorable window.
- **Positioning only, without shrinking.** Not chosen: at 640x480 no position keeps a 640x480 frame inside the work
  area.

**Rationale.** The smallest change that keeps the whole initial window visible with the taskbar on any edge. It
uses only imports already on the reviewed Windows 95 list (`SystemParametersInfoA`, `GetWindowRect`,
`SetWindowPos`).

**Limits.** Only the primary display's work area is used (multiple monitors are not handled specially). A taskbar
that moves after start-up is not followed. Real taskbars on edges other than the bottom were not set on hardware;
those cases are pretended through `window fit`.

## D-176 · 2026-12-13 · D8.3 automated portion closed; manual display checks consolidated into D8.7

**Decision.** D8.3's automated portion is closed. Physical rendering and geometry passed at 800x600 and 640x480, 8 and
16 bpp, with D-174 and D-175 accepted. The following are **not passed**. They move to one consolidated operator
campaign inside D8.7, together with the G10 human acceptance (`docs/d/D8-VALIDATION.md` §6.2):
- the physical 16-colour check (`TC16`);
- the start-up warning box outside test mode;
- the real-mode unsupported-display indicator and its recovery;
- visual usability at 640x480: navigation controls, menus, dialogs;
- indexed- and direct-colour visual quality;
- manual resizing, maximizing and restoring;
- exploratory browsing, extended navigation and resource monitoring.

The campaign is ordered to minimise operator actions:
1. the release default mode first;
2. then 640x480 at 16 and 8 bpp, one depth change (whether this driver needs a reboot for it is for the operator to
   confirm);
3. the 16-colour mode last, entered and left with one reboot each.

C2 (additional drivers, 15 and 32 bpp) was not run in D8.3. It moves to the D8.4 plan, where the P3 933 is
activated.

**Facts.** [operator] Entering 16 colours on the P233 needs a full reboot. [hw] The automated matrix: 20 jobs, RESULT
ok, heap and GDI 0 (§7.3). [hw] The manual-assessment server was stopped by its own pid after this decision; it had
received no connection.

**Alternatives.**
- **Reboot into 16 colours now.** Not chosen: the reboot, and the return, add operator actions that one D8.7 session
  can share with the other manual checks.
- **Close D8.3 with the manual items marked passed on geometry.** Not chosen: geometry does not establish human
  usability, and nothing deferred is passed until the operator accepts it.
- **Keep C2 in D8.3.** Not chosen: it needs the P3 933, a hardware activation that belongs with D8.4's other machines.

**Rationale.** Automated evidence is closed where it is complete. Human acceptance stays a separate, explicit
operator step (D-172), with the fewest reboots and mode changes.

**Limits.** Until D8.7 runs, the release notes may not claim the unsupported-mode warning as verified on hardware
in a real 16-colour mode, nor 640x480 as accepted for human use.

## D-177 · 2026-12-13 · D8.4 re-planned: P3 933 first, low-memory P233 second, legacy targets kept as unvalidated; evidence categories for support claims

**Decision.**
1. **D8.4 order changes** to what the available hardware allows: (1) the Pentium III 933 with Windows 98, a small
   representative matrix (C2); (2) the Pentium MMX 233 with reduced RAM, physical modules preferred and an
   OS-limited configuration only by explicit operator decision (M7); (3) legacy targets recorded without hardware (M6,
   C1, C5). Each stage ends with a stop for review. No Windows 95 installation or 486 is available, and preparing one
   is not a prerequisite for the initial release.
2. **Release without Windows 95 or 486 validation is allowed**, provided the documentation does not claim verified
   support. The compatibility targets stay in the architecture: the 486DX with x87 baseline (D-064), no MMX or SSE
   baseline, the reviewed Windows 95 import list. The instruction-set baseline is not raised because older hardware
   is currently unavailable.
3. **Support claims use six categories, and a result is stated in one category only:**
   - *physically validated*: run on the named machine, operating system, graphics driver and display mode;
   - *OS-limited physical*: run on physical hardware with the operating system limiting usable RAM (`MaxPhysPage`);
     physically installed RAM stays stated, and the result is not a claim about a machine that has less RAM installed;
   - *forced-scalar*: the scalar decoder path forced on a processor that has MMX; it does not establish a physical
     non-MMX processor;
   - *static compatibility check*: the import and instruction verifiers; not a test on the real system;
   - *intended compatibility target*: stated in the architecture, no evidence;
   - *untested*.
4. **P3 933 constraints.** The campaign is for compatibility and regression only. The full P233 performance
   campaign is not repeated, and nothing is optimised for the P3. 15 and 32 bpp stay on GDI unless a separate decision
   enables another path on validated evidence. Matrix, criteria and operator actions: `docs/d/D8-VALIDATION.md` §8.
5. **Low-memory stage constraints.** Avoid aggressive artificial pressure, particularly at 16 MiB. Measure the runner's
   own memory overhead independently of the client. Any configuration change is proposed with backup and restore
   steps and approved by the operator first; the original configuration is restored afterwards. Windows and the client
   must both report the memory actually available.

**Facts.** [operator] Hardware: P3 933 with Windows 98, P233 with Windows 98, possibly smaller SDRAM modules for the
P233 (compatibility not established); no Windows 95 installation. [repository] The runner admits one live runner
per share root (W9xRunner `USAGE.md` §3), so the P3's runner and the P233's runner cannot be live on the same root
together. The client's `info` line does not report the processor; the read-only `SYSINFO.EXE` (spikes) does.

**Alternatives.**
- **Keep the D-176 order (P3, then M7 on the P233, then Windows 95).** Kept in outline; Windows 95 and the 486 move
  to "recorded as unvalidated" because they cannot be provided.
- **Make a physical 486 with Windows 95 and 16 MiB a release prerequisite.** Not chosen: substantial operator effort
  for one combined configuration, and a failure there would mix three dimensions.
- **Treat forced-scalar P233 runs as non-MMX validation.** Not chosen: the processor, the memory system and the
  timing differ; the run proves the scalar code path, nothing else.
- **Treat an OS-limited 16 or 32 MiB as equal to physical.** Not chosen: the OS reserves and caches differently, and
  the installed RAM still serves the runner and the driver.
- **Raise the baseline to what is available.** Not chosen: it would drop the 486 target without a decision to do so.

**Rationale.** The release is gated on evidence that exists. Keeping the categories separate prevents a test on one
configuration from standing in for another, and the stage order puts the cheapest operator actions first.

**Limits.** None of the categories above is a pass of a stage; the stage results will be recorded in D8-VALIDATION
as they are produced.

## D-178 · 2026-12-14 · D8.4 P3 stage closed; reduced-RAM P233 stage: 32 MiB physical first, 16 MiB exploratory only

**Decision.**
1. **The P3 stage is closed.** The P3's driver offers 8, 16 and 32 bpp only; all three passed (D8-VALIDATION §8.2.2 to
   §8.2.4). 15 and 24 bpp are recorded as *unavailable on this adapter and driver*, neither failed nor tested, and no
   further P3 test or display change is planned. The strip-workspace accounting question is resolved (§8.2.3,
   §8.2.5): the 512 B is the column map of the wider band, not a discrepancy.
2. **Reduced-RAM P233 stage (M7) is planned around a physical 32 MiB module**, in one operator intervention (module
   change, normal boot, the display resolution and colour depth kept unchanged, system and memory information taken
   through `SYSINFO` and `MEMDIAG` with minimal manual checks), with the campaign of §8.3: identity and
   memory honesty, negotiated budget against the rule for the V measured, allocation and cache behaviour, graceful
   degradation, cleanup, and responsiveness recorded without a target.
3. **Results are stated in one of three classes:** full browsing functionality with a reduced image budget;
   controlled degradation (placeholders, functional text navigation), where a zero image budget satisfies graceful
   degradation but does not establish full browsing functionality at that memory size; or a failure or
   resource-management defect. The optional pressure test (R7) needs its own operator approval.
   **16 MiB is an exploratory operating-limit test, not a release criterion**; its decision is deferred until the 32 MiB
   results exist. It needs a separate approval, whether
   by a physical module (if one exists) or by `MaxPhysPage` with a backup and restore of `SYSTEM.INI`; the result is
   stated as OS-limited physical with the installed RAM. An inability of Windows 98 SE with the loaded drivers and the
   runner to operate at 16 MiB is a valid recorded result, not a SplitWeb defect.
4. **Defects and OS limitations are separated by evidence** (page-out and swap counters, the client's own counts, the
   runner status), and an unexplained case is reported as unexplained. A client defect found is corrected only with
   its own regression test and review.

**Alternatives.**
- **Start at 16 MiB.** Not chosen: with an unknown OS, driver and runner footprint a failure to boot or run would
  say nothing about the client, and it would mix several dimensions.
- **Use `MaxPhysPage` instead of the 32 MiB module.** Not chosen: a physical module is available, and the category
  *physically validated* is stronger than *OS-limited physical*; `MaxPhysPage` stays the means for 16 MiB.
- **Measure the runner overhead with a mandatory no-runner baseline.** Not chosen: it needs a second operator action;
  it is requested only if the result lies within the runner's likely footprint of a threshold.
- **Grade responsiveness against a fixed target.** Not chosen: the stage is a compatibility and graceful-degradation
  check, not a performance campaign; a large ratio to the 64 MiB reference triggers an investigation instead.

**Rationale.** The evidence order follows what the hardware allows and keeps one variable (installed RAM) changing per
step. Preserving normal Windows virtual-memory behaviour keeps the result about the machine as it would be used.

**Limits.** Windows 98 Lite on the P233 does not establish Windows 95, a 486, a 16-bit runtime or any other machine
with less RAM (§8.1). The thresholds quoted for the budget are the IMAGES.md §4 rules; the V values at 16 and 32 MiB
in its table are assumptions until this stage measures them.

## D-179 · 2026-12-14 · D8.4 32 MiB normal operation accepted; R7 bounded pressure proposed; 16 and 24 bpp added at 32 MiB

**Decision.**
1. **Accepted for the P233 with 32 MiB physical RAM at 800x600 and 8 bpp:** functional browsing with images, automatic
   image-budget adaptation, correct client and server memory accounting, controlled cache eviction and placeholder
   generation, and rendering performance comparable to 64 MiB in the same mode. The memory-budget policy (Strategy E,
   D-153) and the rendering policies are **preserved**; neither is changed because a low-memory configuration is slower or
   keeps fewer images. The 818 ms paint is an observation, not a defect or an OS limit.
2. **R7, bounded memory pressure at 8 bpp**, is proposed with a cumulative ceiling of 8 MiB (stage A) and 12 MiB (stage
   B), 512 KiB increments, the client's own paging, latency, time and allocation stops, and go and abort criteria
   (D8-VALIDATION §8.3.3). It needs the operator's approval before execution. It exercises the controller and does not
   aim at operating-system exhaustion; if the controller cannot be driven out of NORMAL within the bounds, that is
   recorded as a limitation and the pressure is not raised.
3. **The reduced-memory campaign is extended to 16 bpp (priority) and, if the driver offers it at 800x600, 24 bpp,** at
   the same resolution, with the 32 MiB module installed throughout, one display change per request, no DOS interaction
   and no alternation between machines (§8.3.4). R7 is not repeated at 16 bpp automatically. No 32 bpp campaign.
4. **16 MiB stays deferred** until the complete 32 MiB campaign is finished; `SYSTEM.INI` is not modified and no memory
   replacement is requested before then. It remains an exploratory operating-limit test, not a release criterion.

**Alternatives.**
- **Repeat R7 at every depth.** Not chosen: the depth changes the band by a few hundred KiB and the strip workspace by
  about 11 KB, small against the controller's margins; a repeat is requested only if the evidence would differ materially.
- **Drive the pressure until the controller trims at any cost.** Not chosen: the objective is the controller's
  behaviour, and paging beyond the client's own stops would measure the operating system.
- **Change the budget policy to retain more images at 32 MiB.** Not chosen: the stage validates the policy as designed.

**Rationale.** The stage order keeps one variable changing per step and the operator's shared monitor in one place for as
long as possible.

**Limits.** The 32 MiB results hold for this machine, driver and mode, and for the workloads run; behaviour under
pressure is unknown until R7 is approved and run.

## D-180 · 2026-12-14 · D8.4 R7 closed: R7A accepted, R7B cancelled, R7C run; guard semantics corrected

**Decision.**
1. **R7A is accepted** as evidence of dynamic memory-controller adaptation under moderate pressure at 32 MiB, and the
   unverified behaviour under severe pressure (CONSTRAINED, DEGRADED, large L1, controller-caused placeholders,
   rendering after a trim) stays a documented coverage limitation. The missing shadow comparisons stay missing evidence.
2. **R7B is cancelled**; no pressure above what was demonstrated; no threshold is lowered or raised to reproduce a
   transition. One R7C job with a ceiling of 4 MiB was authorized and run (§8.3.6): the controller stayed NORMAL, which is
   recorded as a limitation.
3. **The job-wide limits of the test-mode pressure helper are trip-wires, not bounds.** They are evaluated at the start of
   each job-mode command and after each chunk; paging between samples can exceed them (R7A: 1.44 MB against 256 KiB).
   Every job-mode stop halts growth for the rest of the job and releases the held memory at once. Documentation does not
   claim a hard cumulative bound. The decision logic is a portable module with a host test.
4. **No production policy changes**: the memory-budget policy (D-153) and the rendering policies are unchanged.

**Alternatives.**
- **Run R7B (12 MiB).** Not chosen (operator): the headroom measured is too close to the V_eff and further pressure
  would measure the operating system's paging.
- **Lower the thresholds or add pressure until PRESSURED is reproduced.** Not chosen: the aim is the controller's behaviour
  at its own thresholds, and a transition that depends on the machine's state is recorded as such.
- **Keep the per-chunk-only check.** Not chosen: pressure accumulated between commands was seen only after one more
  allocation (a 1.08 s stall in R7A).

**Rationale.** The evidence is kept apart from what was not shown, and the safeguard says what it does.

**Limits.** The guard remains a test instrument for this machine; the PRESSURED transition of R7A was not reproduced.


## D-181 · 2026-12-14 · D8.4 closed: 32 MiB at 800x600 (8, 16, 24 bpp) accepted; 16 MiB deferred; three levels of support claim

**Decision.**
1. **D8.4 is accepted and closed.** The P3 933 stage (8, 16 and 32 bpp, D-178) and the P233 campaign at 32 MiB physical at
   800x600 and 8, 16 and 24 bpp (D-179, D-180) are accepted. At 32 MiB they establish functional browsing with images,
   automatic budget adaptation (Strategy E), correct client and server accounting, rendering-path correctness, cache
   eviction and resource cleanup. The production implementation and its memory-management and rendering policies are
   unchanged.
2. **Screen compares and shadow compares are reported separately.** A screen compare reads the physical screen back
   (available at 24 bpp on the P233 and 32 bpp on the P3); a shadow compare reads the window's shadow bitmap (8 and 16 bpp
   on both machines). A shadow compare is not reported as screen evidence.
3. **16 MiB is deferred** and not run before the first release; it is recorded as physically unvalidated, neither failed
   nor unsupported. `SYSTEM.INI` is not modified. The D8.4 criterion "A > 0 at 16 MiB" stays unevaluated.
4. **No release blocker** from the absence of physical Windows 95, 486 or non-MMX validation. Support statements use
   three levels: *physically demonstrated* (named machine, system, driver, mode and installed RAM), *static verification*
   (imports, instruction allow-list, forced-scalar decoding) and *architectural compatibility* (intended, not run).
5. **The D8.4 coverage limitations are kept** (severe pressure states, rendering after a controller-induced trim,
   PRESSURED reproducibility, limited screen read-back, limited resolution and session-duration coverage, host-only
   corrected abort paths of the test helper, display formats the drivers do not offer, unavailable legacy hardware).
   Long-session and human visual acceptance remain in D8.7.
6. The P233 may return to 64 MiB. Further display or hardware changes are requested only when a stage needs them; the
   two machines share one monitor.

**Alternatives.**
- **Run 16 MiB before the release.** Not chosen: the likely outcome is paging-dominated, with sustained writes to the
  machine's flash storage, on a configuration that is not the Windows 95/486 target; it is not a release criterion.
- **Use `MaxPhysPage` in `SYSTEM.INI` for an OS-limited 16 MiB run.** Not chosen: it changes a working system and gives
  OS-limited evidence only.
- **Count shadow compares as display evidence.** Not chosen: they do not read the pixels the driver put on the screen.

**Rationale.** The 32 MiB evidence covers the functions the reduced-memory stage was planned to show; what it does not
cover is stated, not inferred from configurations that were not run.

**Limits.** One machine per configuration, one resolution at 32 MiB, short jobs; Windows 98 Lite is not Windows 95.

## D-182 · 2026-12-14 · D8.5 closed: concurrent-session isolation accepted on the host; Chromium containment for tests; residual-memory criterion superseded

**Decision.**
1. **D8.5 is accepted and closed** (`docs/d/D8-VALIDATION.md` §9.12). On the host it establishes:
   - functional isolation of four concurrent sessions with different negotiated limits (exact semantic equivalence with
     isolated runs);
   - deterministic image decisions and encoded sizes;
   - admission control at the session limit;
   - independent session termination and complete Chromium process cleanup;
   - aggregate resource use within the 2 GiB test ceiling.

   The production server is unchanged.
2. **Test containment.** Chromium asks the user's systemd, over the session D-Bus, for a unit of its own and leaves a
   memory-limited scope. Host test runs therefore start the server without `DBUS_SESSION_BUS_ADDRESS` in its
   environment and verify containment (`server/tests/containment.py`). This is a verified test configuration, not a
   production deployment guarantee. `docs/RUNNING.md` §5.8 records the caveat.
3. **Authoritative and diagnostic measurements stay separate.** The three-burst run (§9.10) is the authoritative
   resource measurement under repeated turnover; the instrumented run (§9.11) is diagnostic. Verified aggregate cgroup
   peaks, earlier partial cgroup figures, sums of independent peaks and per-process figures are reported as different
   kinds.
4. **Residual-memory criterion.** The criterion "server RSS within 100 MiB of its start after release" was not met and
   is superseded by five criteria for D8.7's resource validation:
   - release of session-owned resources;
   - no unjustified reachable session state (20 MiB of Python-tracked memory after one diagnostic full collection, a
     provisional diagnostic criterion);
   - characterized retention with the remainder reported;
   - no materially unexplained cumulative growth under equivalent workloads (open);
   - resource peaks within operational limits.
5. **Limitations kept:**
   - long-term boundedness of retained memory not established;
   - no automatic full collection observed in the diagnostic run;
   - session reference cycles not identified;
   - 23 MiB of unexplained private memory growth;
   - no claim that the server is free of leaks;
   - one host, one Chromium build, one workload.
6. **Deferred to D8.7**, with workload, duration, safeguards and criteria defined before execution:
   - extended turnover in one persistent server, long-session and soak validation;
   - natural collection behaviour, live allocations and the session-object lifecycle;
   - containment and cleanup, peaks and headroom;
   - a bounded source-level review of session reference cycles.

   No forced collection, `malloc_trim`, allocator or collector tuning, or periodic restarts.

**Alternatives.**
- **Keep the 100 MiB RSS margin.** Not chosen: it measures how much freed memory the allocator keeps, not whether
  session state is released.
- **Adopt "no new residual maximum after the second burst".** Not chosen: shaped by the observed sequence and not a
  property of correct allocator behaviour.
- **Correct the session reference cycles now.** Not chosen: the cycles are not identified and no ownership defect is
  demonstrated.
- **Contain Chromium in production the same way.** Not chosen: verified on one host and one build only.

**Rationale.** The functional evidence is exact and repeated. The memory evidence explains the mechanism of the
residual but not its long-term bound, so the bound is tested where long runs belong.

**Limits.** Host only (8 cores, 18 GiB); generated gallery fixture, not photographs; three bursts; sampling-based
containment detection.


## D-183 · 2026-12-14 · D8.6 C6 closed with a keep verdict; C3 matrix approved for staged execution with criteria fixed before measuring

**Decision.**
1. **C6 is accepted and closed: keep** (`docs/d/D8-VALIDATION.md` §10.1). The current cache policy, planner and
   empty-client fit prediction of the resize stage stay as they are. The evidence:
   - the 18 historical H runs reproduce exactly on the current code;
   - no placeholder of any kind in 36,000 documents at the physically validated memory profiles (32 MiB at 800x600 at
     8, 16 and 24 bpp; 64 MiB at its capped and lowest typical logged budgets), with correct fit predictions;
   - no measured benefit from a change at any supported profile.
2. **Fit-prediction errors and planner lifecycle decisions are distinct.** The 12 historical extra placeholders are a
   planner lifecycle outcome (a reused image's decoded cost counts from `BEGIN_DOCUMENT`, before the previous document's
   images may be freed), not a fit-prediction action; the prediction's false positives are recorded as such.
3. **Re-registration of a reuse that does not fit** (free before `BEGIN_DOCUMENT`, register again after) stays a
   post-release idea for small-memory profiles. It is not implemented.
4. **C3 is approved for staged execution** on the P233 (target pc1 only) with its original 64 MiB, at 1024x768, 24 bpp
   first, then 16 bpp after a separate review; three repetitions per cell; the D6.2 replay streams (content identical to
   D6.2's) and the D6.2 §10 method. The criteria and their interpretation are fixed in §10.3 before any measurement and
   are not changed after results are seen.
5. **Representation is not display depth.** Cells are defined by the negotiated representation under D-160 (RGB555 at
   24 bpp by default; RGB565 control, RGB555 fallback and forced PAL8 at 16 bpp; forced PAL8 at 24 bpp), and the
   rendering path actually used is verified per job. A result for a representation on one display does not establish
   the result for every session that negotiates it: RGB555 also arrives from 15 and 32 bpp displays, which draw through
   GDI, and PAL8 from 8 bpp displays and the small profile.
6. **No policy change in D8.6.** If balanced helps only under rendering conditions the server cannot tell apart, this is
   recorded as evidence for post-release policy work. Renderer-capability negotiation, new session metadata, protocol
   changes, adaptive quality profiles and hardware calibration are out of scope. A keep verdict for C3 is acceptable
   even if individual configurations benefit from balanced.

**Alternatives.**
- **A cache-aware fit prediction.** Not chosen: no benefit at supported profiles, and where the extra placeholders
  occur it would lower resolution to solve a room problem that a full-resolution registration solves.
- **The planner re-registration now.** Not chosen: it touches the release rules for a case absent from every supported
  profile.
- **Running C3 at 800x600 with the current 32 MiB module.** Not chosen: the pages would need new preparation and lose
  comparability with D6.2 and D-167; the operator visit for the module change allows 1024x768 at no extra cost.
- **The full 16 bpp matrix without review.** Not chosen: the 24 bpp results may show that a smaller campaign suffices.

**Rationale.** C6 asked whether placeholders occur at supported profiles that an isolated visit does not produce; they
do not. C3 asks whether E5 changed the balanced-versus-availability trade; criteria stated in advance keep the answer
independent of the results, and the representation rules keep a favourable result on one display from being
generalized to displays the server cannot distinguish.

**Limits.** C6: one synthetic workload whose photographs cannot be reduced; model, not hardware. C3: one P233, one
display driver, two images pages and a control page; not a 486, Windows 95, 15 or 32 bpp result.

## D-184 · 2026-12-14 · D8.6 closed with a keep verdict: `auto` resize rules, cache policy and fit prediction unchanged; C3 evidence carried to post-release policy work

**Decision.**
1. **D8.6 is accepted and closed: keep** (`docs/d/D8-VALIDATION.md` §10.8). The production policies stay as they are:
   - `--image-resize auto`: balanced for RGB565; availability for RGB555, PAL8 and RGB888;
   - the cache policy and planner (C6, D-183);
   - the empty-client fit prediction of the resize stage (C6, D-183).
   No production code or default changed in D8.6.
2. **The C3 results at 24 and 16 bpp are accepted** (§10.4 to §10.7) and kept as recorded: every repetition, the failed
   criteria (5 for RGB555 at 24 bpp; 2 for the RGB555 fallback and for PAL8 under the small profile at both depths), the
   identical-content control (failed at 24 bpp, met at 16 bpp), the first-paint variability (differences below about
   20 % not resolved), the page-12 first-decode exception, the representation and rendering-path distinctions, the
   memory, decode and encoded-size reductions, and the hardware and workload limitations.
3. **Reading of the evidence.** The software stretch (E5, D-167) materially improved the balanced trade-off: the cached
   repaint penalty fell from 1.4-2.3x (D6.2) to 1.1-1.2x for the RGB555 fallback and PAL8 on high colour, and to parity
   for RGB555 drawn into a 24-bit band. It does not justify a general change to `auto`: the representations whose rule
   would change still fail the repaint criterion in at least one rendering condition the server cannot tell apart.
4. **Post-release carry.** The configuration-specific findings (balanced acceptable for an RGB555 session only on a
   24-bit band with the software stretch; heap -49 to -60 %, decode -49 to -71 %, encoded size -10 to -54 % under
   balanced in every representation) go into the existing post-release adaptive-quality work (ROADMAP checkpoint F,
   D-170) as evidence for a future investigation of renderer-aware policy selection. The post-release scope stays as
   established. Not authorized now: renderer-capability negotiation, protocol extensions, adaptive quality profiles,
   automatic hardware calibration, new resizing or cache policies.
5. C3 is not repeated and its matrix is not expanded.

**Alternatives.**
- **`auto` = balanced for RGB555.** Not chosen: met only on a 24-bit band; failed on the 5-6-5 band (fallback), and 15
  and 32 bpp sessions (GDI path) were not measured, yet all three negotiate the same representation.
- **`auto` = balanced for PAL8.** Not chosen: the repaint criterion failed at both depths under the small profile;
  8 bpp palette displays were not re-measured.
- **Renderer information in the session to select per path.** Not chosen: a protocol or session-metadata change, out
  of scope before release (D-183).

**Rationale.** The criteria were fixed before measurement (§10.3) and applied as written. A keep verdict preserves the
D6.2 behaviour that every supported configuration already met, while the recorded gains stay available as evidence for
work that can tell the rendering paths apart.

**Limits.** One Pentium MMX 233 with 64 MiB, Windows 98 Lite and one SiS driver, at 1024x768 (24 and 16 bpp); three
repetitions per cell; two image pages and one control page from one capture; PAL8 only under the 2 MiB profile on
high-colour displays; 15 and 32 bpp, 8 bpp palette displays (since D6.2), a 486, Windows 95 and 16 MiB not measured.

## D-185 · 2026-12-14 · D8.7 plan approved: order D, C, B, A, with the conditions of D8-VALIDATION §11.7

**Decision.**
1. **The D8.7 plan of `docs/d/D8-VALIDATION.md` §11 is approved** with the order D (session ownership review), C (server
   soak: C1 authoritative, C2 diagnostic), B (P233 long session), A (G10 human acceptance). The conditions are recorded
   in §11.7, in particular:
   - each stage starts only after the previous one is reviewed;
   - any production correction found in D is approved separately;
   - interpreter or dependency changes need separate approval and count as experimental variables.
2. **C criteria.** The plateau test compares the maximum over bursts 21 to 30 with the maximum over bursts 11 to 20:
   - C1 private memory: at most +64 MiB;
   - C2 glibc heap in use: at most +16 MiB;
   - C2 ended-session backlog: no growth;
   - after the final diagnostic collection: zero ended-session objects.
   D-182 criteria 1 to 5 are kept. A preventive stop at 1600 MiB (no further burst) is separate from the 1.75 GiB
   emergency abort. A campaign cut short by resource growth is a finding, not a pass.
3. **B** is one job of about 60 minutes (timeout 75 minutes) on the P233 at 64 MiB, 1024x768 at 16 bpp, with the
   payload and output limits of §11.3. Latency is compared by workload and phase.
4. **A** prefers the P233, 64 MiB, 1024x768 at 16 bpp, with production settings. This is an acceptance environment, not
   a default or a mandatory mode. G10 stays the operator's decision.
5. The production restrictions of D-182 and D-184 stay: no forced collection, collector or allocator tuning,
   `malloc_trim`, periodic restart, speculative ownership correction, protocol or policy change, or adaptive quality.

**Alternatives.**
- **C before D.** Not chosen: a correction found in D would require running C again.
- **A before B.** Not chosen: A runs on the final candidate (D-172).
- **Heavyweight tracing throughout C2.** Not chosen: tracemalloc changed the D8.5 measurements materially (§9.11).

**Rationale.** D is cheap and decides whether the soak runs on corrected code. The server soak needs no operator and
bounds the memory question before the physical and human stages. The margins and safeguards were fixed before any
measurement.

## D-186 · 2026-12-14 · D8.7 stage D closed with no correction; dependencies fixed for the soak

**Decision.**
1. **Stage D is accepted and closed with no production correction** (`docs/d/D8-VALIDATION.md` §11.8):
   - the CPython 3.14.4 collector reading (automatic collections are increments; there is no automatic full
     collection);
   - the reference cycles P1 (Playwright's per-call stack capture), S1 (network guard and its server, with the log
     closure) and S2 (the recursive closure of `to_page`).
2. **Readings kept apart in C and B:** collectible cyclic garbage, reachable retained session state, delayed
   reclamation, allocator-retained free memory, and operationally unacceptable growth. The absence of reachable
   session state in one diagnostic session does not establish bounded memory use. P1 also builds up during active
   sessions.
3. **Dependencies.** The soak runs on CPython 3.14.4 and Playwright 1.65.3, and each run records the exact versions and
   build.
   - Interpreter and Playwright comparisons are deferred if the soak meets its criteria.
   - If it fails through cyclic-garbage accumulation or related growth, they may be reconsidered before release:
     whether a later Playwright removes P1 first, one variable at a time, each separately approved.
   - No installation, upgrade, interpreter replacement or system change is authorized.
   - S1 and S2 are not changed without evidence of a meaningful benefit.
4. **C harness preparation is authorized (test-only).** It covers:
   - 30 bursts with a fixed overall deadline;
   - a latching preventive stop at 1600 MiB, separate from the emergency abort above 1792 MiB;
   - final readings at 15, 60 and 300 s;
   - the light observer;
   - in C2 only, one cycle walk followed by the single diagnostic collection.
   C1 carries no diagnostic instrumentation.

**Alternatives.**
- **Break S1 and S2 now.** Not chosen: P1 reaches the same objects, so nothing would be released earlier.
- **Compare with CPython 3.14.5 or a later Playwright before the soak.** Not chosen: two variables, and an installation
  the soak may show to be unnecessary. The current runtime is the one to be validated.

**Rationale.** Validating the runtime actually in use answers the release question directly. A dependency change is
kept for the case where the soak shows it to be needed.

## D-187 · 2026-12-14 · D8.7 C1 evidence accepted without a stability verdict; C2 capped at eight bursts; release scope of the server soak

**Decision.**
1. **C1** (`docs/d/D8-VALIDATION.md` §11.10). Its evidence is accepted: all 32 sessions passed the functional,
   containment and cleanup checks. Its stability verdict is not accepted: the preventive stop came after 8 of 30
   bursts, through cumulative server memory growth, and criterion 4 was not evaluated.
2. **C2 runs at most eight bursts** instead of 30. This is a test-only harness change.
   - Unchanged: the workload, the reference, the runtime, the light observer, the deadlines, and the safeguards
     (1600 MiB preventive stop, 1792 MiB abort, 2 GiB scope, no swap).
   - The final 15/60/300 s readings, the budget-checked cycle walk and the single diagnostic collection keep their
     approved order.
   - C2 runs without a further approval checkpoint.
3. **Release scope.** The target is trusted-LAN retrocomputing, not high-density multi-tenant operation. The
   incomplete 30-burst stability criterion is not automatically release-blocking.
   - If the growth is predominantly collectible garbage and allocator retention, C may close with documented
     limitations.
   - Any concrete ownership or resource leak is reported separately.
   - Long-term boundedness is not claimed.
4. **Restrictions for C.** No additional campaign, tracemalloc, dependency comparison, collector or allocator tuning,
   or production change. Memory optimization is deferred until after release unless a concrete blocking defect
   emerges. The 20 MiB Python live-memory criterion (D-182 criterion 2) stays unmeasured.

**Alternatives.**
- **C2 at 30 bursts.** Not chosen. C1 showed that the same envelope stops the campaign near burst 8, so further
  bursts are unreachable without raising a limit, which the safeguards fixed before measurement exclude.
- **Raise the preventive stop or the scope.** Not chosen, for the same reason. Limits are not changed after a
  measurement.
- **tracemalloc in C2, or a separate tracemalloc run now.** Not chosen: tracemalloc changed the D8.5 measurements
  materially (§9.11), and the release question does not need it.

**Rationale.** C2's value is the attribution of growth up to the stopping point, not an acceptance verdict, and eight
bursts cover the range C1 could reach. Bounding the release question by the deployment target avoids open-ended
memory work while keeping any real leak visible.

## D-188 · 2026-12-14 · D8.7 stage C closed with limitations; B adapted to the client's script limit

**Decision.**
1. **Stage C is accepted and closed with limitations** (`docs/d/D8-VALIDATION.md` §11.10, §11.11).
   - C1 and C2 stay recorded as incomplete stability campaigns, not passes.
   - Accepted mechanisms: collectible cyclic garbage with delayed reclamation, and allocator-retained memory.
   - Long-term boundedness remains unproven.
   - Idle retention (the high-water mark kept while idle) is documented as observed on CPython 3.14.4 and Playwright
     1.65.3, without generalization.
2. **Before release:** no further server-memory campaign, dependency comparison, cycle correction, or collector or
   allocator tuning. Optimization is deferred until after release.
3. **B adapted, by operator choice.** The candidate client reads at most 16,383 bytes of test script, and §11.3's
   workload needs 21.9 KB.
   - Kept: 46 cycles of the same eight documents, G3 on every document, 10 reconnects and about 390 documents.
   - Reduced: scrolling to the gallery and the first mixed-images page of each cycle, and reference sites to four
     rounds.
   - Fixture addresses are typed without a scheme, through the server's address resolution.
   - MEMDIAG is not run, because the authorization covers one physical job.
4. **`reuse lint`** could not run for the D8.7 commits (the tool is absent on the development host). It is recorded
   for D8.8, which runs it over the whole candidate. Installing it was not authorized in D8.7.

**Alternatives.**
- **Enlarge the client's script buffer.** Not chosen: it changes the candidate executable that B and A validate.
- **Split the soak into several jobs or client runs.** Not chosen: B measures one long-lived client process, and one
  job was authorized.
- **Full scrolling with G3 only at cycle points.** Offered and not chosen. The operator kept G3 on every document.

**Rationale.** The memory mechanisms found in C bear on deployment sizing, not on correctness, under the trusted-LAN
release scope (D-187). B's adaptation keeps its central measurements: one long session, the encoded-total check and
reconnection. The candidate stays unchanged.

## D-189 · 2026-12-16 · D8.7 stage B accepted with limitations; script truncation recorded as a test-tool limitation; stage A prepared

**Decision.**
1. **B is accepted with limitations** (`docs/d/D8-VALIDATION.md` §11.12, §11.13).
   - Accepted: the 389-document soak, G3 exact on every document, 10 of 10 reconnects, stable memory and timing
     within each equivalent state, and complete cleanup.
   - Kept on record:
     - the 20-minute duration;
     - the reduced scrolling and site coverage;
     - the missing MEMDIAG;
     - the literal all-cycle margin exceedances caused by the state that follows a site round.
   - No repeat campaign.
2. **Test-mode script truncation is a test-tool limitation.** The candidate reads at most 16,383 bytes of test
   script and ignores the rest without a warning.
   - The candidate executable is not changed.
   - Test scripts are sized below the limit before submission.
   - The limit is documented with `-t` (`docs/CLIENT-CONFIGURATION.md` §1).
3. **Stage A is prepared as in §11.14.**
   - It starts at the P233's current configuration: 64 MiB, 1024x768, 16 bpp.
   - The client runs with production settings and `-l`. The server runs at release defaults, listening on the
     trusted LAN, contained and sampled.
   - Display changes and reboots are grouped as in §11.5.
   - `TC16` and per-block identity checks are the only automated jobs.
   - Findings are classified before any correction is proposed. Only a concrete release-blocking defect justifies a
     further pre-release change.
   - G10 needs the operator's explicit acceptance.

**Alternatives.**
- **Enlarge the script buffer, or warn on truncation.** Not chosen. Either changes the candidate that B and A
  validate, and ordinary sessions read no script.
- **Repeat B for the planned 60 minutes.** Not chosen. Within each state, document time and memory were flat over 389
  documents, and the operator judged the evidence sufficient.
- **Separate servers per block.** Not chosen. One contained server for all of A needs no operator action on the host,
  and it gives one continuous memory record.

**Rationale.** B's central measurements hold, and its deviations are recorded rather than hidden. Keeping the
candidate fixed lets A validate exactly what B measured. Grouping the display changes keeps the operator's
interventions to those §11.5 planned.

## D-190 · 2026-12-16 · G10 not accepted after A1; release on hold; findings classified before correction

**Decision.**
1. **G10 is not accepted** (`docs/d/D8-VALIDATION.md` §11.15).
   - D8.8 and the release are on hold.
   - A2 and A3 are not run until the A1 findings are resolved.
2. **Classification of the A1 findings**, each traced on the host:
   - Four are server defects, proposed as release-blocking:
     - images not loaded at capture time because of lazy loading (A1-01 to A1-03);
     - a capture method whose cost explodes on some long pages (A1-04);
     - capture scripts that trust page-controlled element properties (A1-05).
   - Two are refusals by the sites, and an architectural limitation of a client without page interaction
     (A1-06, A1-07).
   - Two client usability defects (X1 and X2) and one test-tool defect (X3) are recorded as not blocking.
3. **No correction is implemented before the operator reviews** the classification, the proposed corrections C1
   to C4, their regression tests, and the interaction reassessment.
   - Anti-bot protections are not bypassed, and the User-Agent stays as decided in D-007.
   - Audio and video playback are not proposed.

**Alternatives.**
- **Accept G10 with the findings as known limitations.** Not chosen by the operator. Missing images, a failed
  Wikipedia page and an internal error on a major site affect ordinary browsing.
- **Correct at once.** Not chosen. Findings are classified first, and only concrete release-blocking defects
  justify pre-release changes.

**Rationale.** The automated stages measured correctness and resources on pages whose images were already loaded and
whose scripts were well-behaved. Human browsing exercised conditions they did not cover: lazy loading, very long
pages and hostile page scripts.

## D-191 · 2026-12-16 · G10 remediation: corrections C1 to C4 and X3; page interaction (I1 to I3) made a first-release milestone

**Decision.**
1. **The A1 classifications of D-190 are accepted.** A1-01 to A1-05 are release-blocking defects. G10 stays open
   and the release stays on hold.
2. **C1 to C4 and the X3 repair are authorized and implemented** (`docs/d/D8-VALIDATION.md` §11.16):
   - **C1, lazy images.** Before the snapshot:
     - lazy images are made eager and waited for;
     - if image boxes are still unloaded, one scroll pass is made, bounded by the page height measured before it,
       so an endless feed is not followed; the scroll position is then restored and the images waited for again.
     - The acquisition has at most 9 s, and less when the request's deadline is nearer. The 60 s request deadline
       is unchanged.
     - An image still unloaded at the snapshot is sent as an `UNAVAILABLE` placeholder, not as a crop of the
       site's empty box.
   - **C2, viewport capture.**
     - Image pixels are captured by scrolling each band into the viewport and capturing without
       `captureBeyondViewport`. Bands are merged only within one viewport.
     - A fixed or sticky element follows the viewport when a tile is scrolled into it. If the element did not
       cover that area at the snapshot's scroll position, it is made transparent while the tile is captured, and
       restored after it. Crops show what the snapshot showed.
     - Each capture checks the request's deadline. A capture slower than 5 s stops further capturing: the boxes
       not yet captured keep the rules for images that could not be captured.
     - The scroll position is restored afterwards.
     - The former method stays as a fallback for pages that cannot scroll to a box.
   - **C3, page-controlled properties.**
     - The capture scripts read and write `style` through the native accessors of the HTML, SVG and MathML element
       prototypes, and isolate failures per element.
     - Isolated-world execution was evaluated and found safe and cheap. It is proposed, not yet adopted (§11.16).
   - **C4, client.**
     - The connection indicator shows "page shortened" while the document shown was cut by the server (TRUNCATED)
       or ended incomplete.
     - The address bar selects all of its text when it receives the focus, as browser address bars conventionally
       do. This holds from the keyboard, as before, and now also from the click that gives the focus, unless that
       click drags a selection of its own. Clicks in a bar that already has the focus place the caret or select
       normally, so editing is not disturbed.
   - **X3.** `server/tests/compare.py` sets the session's encoding policy.
   - **A1-05, second cause** (found by the host recheck once the capture no longer failed). The converter follows
     CSS overflow viewport propagation: the root element never clips its content, and neither does the body when
     the root's overflow is `visible`. YouTube's 0 px body with `overflow: auto` had hidden the whole page.
   - **R1, residual.** The viewport capture's scrolling makes some sites change their layout during the capture
     (feeds, sticky headers). The D-118 recapture then runs more often, and on some pages the layout still
     differs after it. R1 is recorded as a fidelity defect to correct before G10 is repeated. A freeze of page
     scripts was probed and is not a drop-in correction (§11.16).
3. **Page interaction (I1 to I3) becomes a first-release requirement**, as milestone D9 before final acceptance.
   - Scope:
     - buttons and checkboxes;
     - text entry in a native dialog, field editing and form submission;
     - correct click coordinates and scroll context;
     - protection against stale targets;
     - a full-document refresh after interaction;
     - at most one bounded late recapture after loading.
   - Excluded: incremental patches, continuous refresh, drop-down lists, password fields over plaintext, CAPTCHA-
     specific mechanisms, frame interaction, and audio and video.
   - Browser identification stays honest (D-007).
   - A minimal protocol 0.5 design is presented for review (`docs/d/D9-INTERACTION.md`). It is not implemented
     before approval.

**Alternatives.**
- **C1: scroll the whole page always, or follow the page until its height stops growing.** Not chosen. The first
  costs time on pages that load everything already. The second follows endless feeds without bound.
- **C1: keep the crop of an unloaded image.** Not chosen. A crop of the site's placeholder box looks like a defect of
  the client. An explicit placeholder says what happened.
- **C2: keep `captureBeyondViewport` with a per-call time bound.** Not chosen. The bound would stop the capture of
  long pages instead of making it fast. The cost of that parameter grows with the page (154 s for one small box on a
  39,686 px page).
- **C2: hide fixed and sticky elements by changing their position or display.** Not chosen. That changes the layout
  the snapshot described. Transparency does not move anything.
- **C3: isolated world now, instead of native accessors.** Not chosen for this step. The native accessors close the
  observed defect with a small, testable change. The isolated world changes how every capture script is run and
  is proposed separately, with its evaluation.
- **C4: select all on every click in the address bar.** Not chosen. It would prevent placing the caret to edit an
  address. Selection happens only on the click that gives the focus.
- **I1 to I3 after the first release.** Not chosen by the operator. Without interaction, search boxes, consent
  buttons and simple forms leave common sites unusable.

**Rationale.** The corrections address the traced causes of A1-01 to A1-05 within bounds the server already
enforces: the 60 s request deadline, the image and document budgets, and no unbounded page expansion. Interaction
needs a protocol change, so it is designed and reviewed before any implementation.

## D-192 · 2026-12-16 · R1 corrected by verifying bitmap owners; capture scripts in an isolated world; D9 design approved with corrections; protocol 0.5 drafted for review

**Decision.**
1. **The C1 to C4 and X3 host results are accepted provisionally.** Physical validation stays pending. G10 and the
   release stay on hold. A1.LOG and the exact X2 operator action are still awaited; no cause is assumed for X2.
2. **R1 is corrected by verification, not by freezing the page** (`docs/d/D8-VALIDATION.md` §11.17):
   - Every bitmap request names its owner: the snapshot node whose box it crops. A pseudo-element's owner is its
     element. The owner is resolved from the snapshot's backend node id (`DOM.resolveNode`) into the capture's
     world.
   - Before and after each tile capture, the owners in that tile are measured in the live page
     (`getBoundingClientRect`, or a `Range` for a text node) and compared with their reference within 1 px.
   - The reference of a text node or a replaced element is its snapshot box. For other elements, whose snapshot
     box can differ from the live one (for example off-screen elements), the reference is the live box measured
     when the owners are resolved, and only if the layout key then equals the snapshot's.
   - A bitmap whose owner moved gets no pixels from that tile. If every owner of the bitmap kept its size and was
     seen at one other position only, all by the same offset, it is captured again where it stands, in a second
     pass, and checked there before and after its tile as in the first. Sites that lay themselves out differently
     while scrolled (a title bar that shrinks by 4.4 px) keep their pixels this way; the geometry stays the
     snapshot's, and the pixels are those of the same box.
   - If bitmaps still moved, the worker captures the page once more, without a new acquisition. What still moves
     after that is sent as an `UNAVAILABLE` placeholder (a glyph as `?`), and counted in the log. Geometry and
     pixels that disagree are never combined.
   - A box the page cannot be scrolled to (the page shrank while it was scrolled) is a placeholder too.
     `captureBeyondViewport` is no longer used anywhere in production capture, so every capture call is bounded by
     the request deadline.
   - The whole-document layout check of D-118 is replaced by this per-owner check.
3. **Lazy-image acquisition is separated from the consistent capture.** The acquisition (C1) runs once per load,
   and again only after a relayout. It is followed by a layout settle: the layout key is read every 100 ms until two
   readings agree, at most 1 s. The snapshot and pixel capture come after it. A recapture does not acquire again.
4. **All capture scripts run in an isolated world** of the main frame (`Page.createIsolatedWorld`, stable), through
   `Runtime.evaluate` and `Runtime.callFunctionOn`. The world is renewed at each document boundary, and a call is
   never retried by itself.
5. **State is restored on every exit path:** scroll position, the transparency of fixed and sticky elements, the
   marks on unloaded images, and the owners' object group, in `finally` blocks. No script execution is disabled, so
   none needs restoring.
6. **A tab whose renderer ended is closed at once.** Playwright fails its own pending calls when a renderer ends,
   but not commands sent through a CDP session; those would wait for an answer that never comes. Closing the tab
   ends them with an error, so the watchdog of D-118 still ends a blocked capture.
7. **D9: the eight design decisions of `docs/d/D9-INTERACTION.md` §8 are approved**, subject to the review's
   corrections:
   - the actual hit-test target is validated after the client's scroll is restored and read back, immediately
     before the dispatch; box membership alone is not enough;
   - refresh and navigation races, stale revisions, pending interactions and open text dialogs are specified;
   - every interaction ends with an explicit result, including one that changes nothing;
   - password values are never transmitted, entered text is never logged, and the client warns that text is sent
     unencrypted on the plaintext transport;
   - INPUT_TEXT without feature 13 is a protocol violation (the design's earlier "ignored" is withdrawn);
   - the input and document budgets, bounded refreshes and the 486/Windows 95 baseline are kept.
8. **Protocol 0.5 is drafted for review**, not merged and not implemented: `docs/d/D9-PROTOCOL-0.5.md` and
   `protocol/vectors-0.5/` (12 draft vectors). Main changes: a 34-byte CLICK with `seq`, `target_node` and the
   scroll position; INPUT_TEXT (0x010D); INTERACTION_RESULT (0x0209) with eight outcomes; region kinds and actions
   for interaction, with the region field `href` renamed `text`; SCROLL_TO reason RESTORE; the late recapture.
   Implementation waits for the protocol review.

**Alternatives.**
- **Freeze page scripts during the capture with `Emulation.setScriptExecutionDisabled`.** Not chosen. Probed on the
  host: while frozen, the capture works; after it, the page's self-rescheduling `requestAnimationFrame` loops and
  `setTimeout` chains never run again, and scroll, IntersectionObserver and MutationObserver deliveries made during
  the freeze are lost. The page would be left broken, which D9 cannot accept.
- **Freeze with `Page.setWebLifecycleState` frozen** (experimental). Not chosen. Probed: it had no effect on a
  visible page; timers and observers kept running.
- **Capture regions outside the viewport without `captureBeyondViewport`** (clip only, or a device-metrics
  override). Not chosen. Probed: the area is not rasterized, and the pixels come back white.
- **Send every moved owner as a placeholder, without the relocation pass.** Not chosen. In the first host recheck
  it turned many static Wikipedia images into placeholders: the page's title bar is 4.4 px shorter while the page
  is scrolled, so every image below the first screen is offset in its tile, the same way in each capture.
- **Keep the whole-document layout check and recapture until it is stable.** Not chosen. On pages that keep
  changing, it either loops or combines a snapshot with pixels of a different layout. The per-owner check finds
  exactly which bitmaps are wrong, keeps the others, and bounds the work to one recapture.
- **Use the snapshot box as the reference for every owner.** Not chosen. Measured on the reference pages, text nodes
  and replaced elements agreed 100 % with their snapshot boxes, other elements 88 % to 97 % (pseudo-elements and
  off-screen boxes). Those would have been reported as moved while they had not.
- **Keep native accessors in the main world (C3) instead of an isolated world.** Not chosen now that the scripts
  also resolve and measure owners. The isolated world closes the whole class of page-controlled properties, its
  cost was measured as negligible (§11.16), and D9 needs it for interaction.
- **Ignore INPUT_TEXT without feature 13.** Not chosen. A peer that did not negotiate interaction has no reason to
  send one; a silent ignore would hide a client fault.

**Rationale.** A page cannot be stopped without being damaged, so the capture checks instead, per bitmap, that what
it crops is where the snapshot put it, and replaces what it cannot verify with an explicit placeholder. The checks
reuse bounds the server already has (the request deadline, one recapture), and isolated-world execution removes the
page's ability to alter what the capture reads. The interaction corrections close the gaps the review found before
any code is written, which is when a protocol change is cheapest.

## D-193 · 2026-12-16 · R1 and isolated-world execution accepted on host evidence; protocol 0.5 draft revised before freezing

**Decision.**
1. **R1 and isolated-world execution are accepted on host evidence** (`docs/d/D8-VALIDATION.md` §11.17, §11.18).
   - Physical validation stays pending until D9 is complete.
   - The documented capture-consistency limitations and the remaining placeholders are kept as recorded:
     - bitmaps still moving after the recapture are sent as placeholders;
     - boxes the page can no longer be scrolled to are placeholders;
     - images still unloaded at capture are placeholders;
     - the relocation pass costs time on long pages.
   - No further capture optimization or real-site campaigns are made now.
2. **The protocol 0.5 draft is revised before it is frozen** (`docs/d/D9-PROTOCOL-0.5.md`, "Review before
   freezing"):
   - **Pending interactions.**
     - The BUSY outcome is removed.
     - A second `CLICK` or `INPUT_TEXT` before the previous result is a protocol violation, which the server can
       detect.
     - An interaction waits behind a load, then finds the newer document.
     - The server holds at most one interaction and no queued results.
   - **Sequence and completion.**
     - `seq` strictly increases within a session.
     - The result carries the latest completed revision, which a decoder checks.
     - REFRESHED and NAVIGATED require their document (or, for a fragment, `SCROLL_TO` FRAGMENT) since the previous
       result.
     - Exactly-once is defined per session, including disconnects.
   - **Races.**
     - Superseding applies at any step before an interaction's document begins. A begun document completes and
       reports normally.
     - A page that navigated by itself yields a document of the new page, and STALE.
     - A disconnect abandons the interaction, and clients never resend on their own.
     - The live target must be rendered as well as hit.
   - **Text entry.**
     - `BEGIN_DOCUMENT` gains flag bit 2 SAME_PAGE, so the client can tell a refresh from another page load.
     - The open entry is invalidated by another page load, by its field's disappearance or change to a password
       field, or by a disconnect.
     - The entry keeps its own copy of the value.
   - **Encoding and confidentiality.**
     - Region values and `INPUT_TEXT` follow §3.1 for the session charset (`utf-8` well-formedness, no C1 controls, no
       undefined bytes), with CR LF as the only control exception.
     - TRUNCATED means a prefix cut at a character boundary, possibly empty.
     - Values total at most 16,384 bytes per document, a decoder-checked limit.
     - Password values are excluded from every message.
     - The plaintext notice appears at every opening.
   - **Features and memory.**
     - INTERACTION requires SCROLL_POSITION (8), since refreshes use `SCROLL_TO` RESTORE.
     - SAME_PAGE and RESTORE are violations without INTERACTION.
     - The client's interaction state is a fixed amount outside `document_budget`, absent without the feature.
   - **Vectors.**
     - Draft vectors 02, 03, 05 to 10 and 12 are revised; vectors 13 to 15 are added.
     - `EXPECTED.md` separates assembly validity (`vecasm --check`) from decoder conformance, which no decoder has
       verified yet, and from session conformance, which vectors cannot show.
3. **Implementation does not begin** until the operator has reviewed the revised draft and its expectations.
   A1.LOG and the exact X2 action remain pending; they do not block the protocol review.

**Alternatives.**
- **Keep BUSY and bound the stored results** (for example at one). Not chosen. A conforming client never has a
  second interaction outstanding, so BUSY would exist only for faulty clients. A violation the server can detect is
  simpler and stores nothing. A click during a load is answered by waiting, then STALE, which tells the user the same
  thing.
- **Let the client infer a refresh from `SCROLL_TO` RESTORE** instead of a flag. Not chosen. RESTORE arrives after
  `BEGIN_DOCUMENT`, so the client would learn only inside the document whether its entry is still valid. Relayouts
  after `RESIZE` carry no RESTORE either. A flag in `BEGIN_DOCUMENT` is known at once and costs a reserved bit.
- **Keep "previous valid message" in the `seq` rules.** Not chosen. Every violation is fatal, so a peer never sees
  a message after one. The decoder's way of continuing past faults is a convention of the checker, stated with the
  vectors.
- **Make INTERACTION independent of SCROLL_POSITION.** Not chosen. Without `SCROLL_TO`, a refresh would send the
  user to the top of the page after every interaction.

**Rationale.** The review closes the gaps that would otherwise surface during implementation: unbounded server
storage, ambiguous completion, an entry that could outlive its page, text rules that ignored two of the session
charsets, and a feature that silently depended on another. Each correction makes a rule checkable, by a decoder or
by the peer that receives the message.

## D-194 · 2026-12-16 · Protocol 0.5 frozen with five final corrections; D9 implementation order

**Decision.**
1. **The 0.5 draft and its expectations are accepted** subject to five corrections, applied as the draft is merged
   into `docs/PROTOCOL.md`, which now defines 0.5 (frozen 2026-12-16):
   - **Deadlines** (§10.12 "Deadlines"). An interaction's time runs from the server's receipt of its whole frame.
     Waiting behind earlier requests counts. The dispatch never begins later than 10 s after receipt; an interaction
     past that point is answered STALE without being dispatched. The result is sent within 60 s of receipt; past
     that, a document not yet begun is not sent and the answer is FAILED, while a begun document is completed first.
   - **Revalidation of text targets** (§10.12 step 5). The dispatch of an `INPUT_TEXT` is split into focus, a check
     that the element still qualifies and is now the focused element, the entry of the text, and, with SUBMIT, a
     further check before Enter (no navigation started, same element connected, focused, single-line, enabled,
     writable, not a password). A failed check before entry is STALE with nothing entered. A failed check before
     Enter sends no key; the result carries the new flag bit 0 NOT_SUBMITTED (§10.11), allowed only with
     dispatched outcomes.
   - **No silent overwrite** (§10.12 steps 2 and 4, §10.14). An `INPUT_TEXT` naming an older revision of the same
     page load is accepted only if the field's value and flags have not changed since it; the server compares whole
     values. Immediately before the dispatch, the live value must equal the value captured for the latest
     document, and the single- or multi-line state must be unchanged. A client whose open or confirmed-but-waiting
     entry sees its field change in a SAME_PAGE document shows the new value and requires a new confirmation; an
     unchanged field moves the entry to the new revision.
   - **URLs in logs** (§10.12 step 8, §10.14). A form submitted with GET carries the entered values in the next
     URL's query. No log, trace or diagnostic of either peer records the query or fragment of any URL of the
     session; URLs are recorded as scheme, host and path, with at most the presence and length of a query.
   - **Late recapture** (§10.13). Origin at the `END_DOCUMENT` of the page load's document; the check begins
     within 5 s; nothing is sent if the refresh has not begun 10 s after the origin. Any navigation request,
     `CLICK`, `INPUT_TEXT` or `RESIZE` received before its `BEGIN_DOCUMENT` cancels it for good and is handled at
     once; keepalive, `CLIENT_ERROR` and download messages do not. A begun refresh is completed before the request.
   - Vectors: 08 gains a valid NOT_SUBMITTED result; 09 moves its reserved-flag case to bit 1 and gains
     NOT_SUBMITTED with STALE. The other corrections are session rules, which vectors cannot show (§11.5).
2. **Implementation order:** reference decoder and vectors; libsplitweb and differential checks; server; Win32
   client with its native text dialog; integrated host regression. Each is committed locally as a checkpoint.
   No 0.4 compatibility layer, drop-down lists, frame interaction, challenge-specific logic, audio or video,
   continuous refresh or incremental patches. G10 and release stay on hold until human acceptance.

**Alternatives.**
- **One deadline from the dispatch.** Not chosen. Time spent waiting behind a slow or failed load would not count,
  and a click could be replayed long after the user made it.
- **A new outcome for an expired interaction.** Not chosen. STALE already means "not dispatched; try again", which
  is what the user must do.
- **Report a skipped Enter as STALE or REFUSED.** Not chosen. The text was entered, so those outcomes, which mean
  "not dispatched", would be false; a flag keeps the outcome truthful and tells the user what did not happen.
- **Compare values by the transmitted, possibly truncated text only.** Not chosen. A change beyond 1024 bytes, or one
  hidden by LOSSY replacement, would be overwritten unseen.
- **Redact only URLs that follow an interaction.** Not chosen. A value may have been entered before, or typed in an
  address; redacting every query is simpler and leaves no case to track.

**Rationale.** Each correction closes a window between what the user saw and what the server does: time (an
interaction that waited too long), focus handlers and input events (the element that receives the text or the Enter),
concurrent page changes (a value replaced unseen), and indirect disclosure (values copied into logged URLs). They are
narrow: one flag bit, no new message, and session rules that the host tests check.

## D-195 · 2026-12-16 · D9 server interaction: element identity, checks in the isolated world, refresh comparison

*Item 2 amended by D-215: ARIA selection roles become CHECKBOX regions.*

**Decision.** The browsing server implements protocol 0.5 interaction (PROTOCOL.md §9.5, §10.10 to §10.13) as follows:
1. **Element identity.** A region's `target_node` is allocated per element, named by its `backendNodeId`, for one
   page load, named by the main frame's id and its `loaderId` (`Page.getFrameTree`). `history.pushState` and
   fragment navigations keep the loader, so their documents are SAME_PAGE; a load, a reload or a navigation started
   by the page gets a new loader. The count of `target_node` values goes on across loads, so a value is never
   reused in a session. A document is SAME_PAGE exactly when its page load is that of the latest document.
2. **Regions.** Links as in 0.4, now one `target_node` per `<a>` element rather than per URL. With INTERACTION:
   text-like `<input>` and `<textarea>` (TEXT_INPUT), checkboxes and radio buttons, `<button>`, button-type
   `<input>`, `<summary>`, `role=button`, and the outermost element whose computed `cursor` is `pointer` outside
   links and controls (BUTTON), at most 512 per document; disabled, read-only, inert and `pointer-events: none`
   elements get none. Form controls are drawn as bitmaps of kind `control` (the browser's own value, checkmark
   and password masking), only with INTERACTION. Values come from the snapshot (`inputValue`, `textValue`) and
   are converted by the §9.5 rules; a password field's value is never put in a region.
3. **Whole-value comparison.** A field's value is identified by its length and the CRC-32 of its UTF-16 code
   units, computed in the server for each document and in the page by the check script. It is compared, never
   sent or logged, and is not a security measure.
4. **Checks.** Step 4 of §10.12 runs as one script in the capture's isolated world (D-192) on the element resolved
   from its `backendNodeId`: connected, rendered, same kind, enabled, then for a click the scroll restored and read
   back and `document.elementFromPoint` (descending into open shadow roots) at the viewport point, which must be
   the target or inside it in the composed tree; for text, the field state and its whole value. The dispatch uses
   `Input.dispatchMouseEvent`, `DOM.focus`, `Input.insertText` and `Input.dispatchKeyEvent`.
5. **Completion.** A navigation is detected from the tab's main-frame navigation requests and a changed loader. A
   page opened by the click (`target=_blank`, `window.open`) is closed and its address loaded in the tab, as a
   navigation; one tab per session remains. Otherwise the page settles (no DOM mutation and no change of size or
   element count for 500 ms, at most 5 s) and is captured again from the top of the page, as a load is, and the
   result is compared with the document shown object by object; any difference is a refresh.
6. **Late recapture** 2 s after the document of a new page load, one capture compared in the same way, sent only
   when complete and different; the option `--late-recapture` changes the delay (at most 5 s) or disables it (0).
   A cancelled recapture stops its bitmap capture at the next tile and is never ended by the watchdog.
7. **Logs.** Every server log line passes through one filter that replaces the query and fragment of anything
   URL-like with their length, so no path of the code can log them. Entered text and values are logged only as
   lengths.
8. **Test client.** `tools/synthetic/check.py` accepts the widest viewport width declared, as the Win32 client does
   (D-086): a `RESIZE` waits behind an interaction, whose refresh is laid out for the earlier size.

**Alternatives.**
- **Element identity by a marker attribute written into the page.** Not chosen: the page can read, copy or remove
  it, and writing it is a mutation the page observes.
- **Comparing values with a cryptographic hash.** Not chosen: the comparison guards against a changed field, not an
  adversary, and the project adds no cryptography before its milestone; the value itself is never sent.
- **Following a link by its URL, as in 0.4.** Not chosen with INTERACTION: §10.12 step 5 dispatches a click, which
  also runs the page's own handlers; sessions without INTERACTION keep the 0.4 behaviour.
- **Leaving pages opened by a click in their own tab.** Not chosen: the session shows one tab, and further tabs
  would hold memory and run scripts unseen.
- **Comparing captures by a digest of the visible pixels.** Not chosen: a capture already yields the objects a
  document sends, so comparing them detects exactly the differences a client would draw.

**Rationale.** Element identity from the browser's own node ids needs nothing written into the page, and the page
load from the loader id matches §9.1 directly. Running every check in the isolated world keeps the page from
changing what the checks read (D-192). Comparing converted documents keeps refreshes to visible changes, and
capturing from the top of the page makes a refresh comparable with the load it follows.


## D-196 · 2026-12-16 · D9 Win32 client interaction: portable state, native text entry, notices, accounting

**Decision.** The Win32 client implements protocol 0.5 interaction (PROTOCOL.md §10.14) as follows:
1. **Offer.** HELLO lists INTERACTION (13) with SCROLL_POSITION (8) in every session; the client version becomes
   0.5-A. Without INTERACTION enabled, a click on a LINK sends `CLICK` with `seq` and `target_node` 0, as in 0.4,
   and other region kinds do nothing.
2. **Portable state.** The session's interaction state (one outstanding interaction and its `seq`, the result
   checks of §10.11 that only the client can make, one text entry with its own copy of value, revision,
   `target_node` and flags, the effect of each document on it, the text rules) is a module without Win32 calls
   (`src/ia.c`), host-tested against a stream built with the reference encoder. The Win32 part (`src/interact.c`)
   shows that state and sends what it says.
3. **Clicks.** LINK, BUTTON and CHECKBOX regions with REMOTE_CLICK send `CLICK` with the next `seq`, the region's
   `target_node` and the scroll position. While a result is awaited a further click is not sent and the status
   strip says so; navigation controls stay available. SELECT and experimental kinds are not acted on; the status
   strip and the hover text say that drop-down lists and password fields are not supported. The hand cursor marks
   only regions that can be acted on, and the hover text never shows a field's value.
4. **Text entry.** A TEXT_ENTRY region opens a modal dialog built in memory (`DialogBoxIndirectParamA`, standard
   USER32 controls), single- or multi-line after MULTILINE. Every opening over the plaintext transport shows that
   the text is sent unencrypted; TRUNCATED, LOSSY, or characters the ANSI code page cannot show add the notice that
   sending replaces the whole value. A single-line field offers "Send and submit" (SUBMIT, the default button) and
   "Send only"; a multi-line field only "Send". The text is converted from the ANSI code page to windows-1252
   with `WideCharToMultiByte` and its used-default flag: what cannot be converted, line breaks in a single-line
   field, other control characters and more than 1024 bytes are refused with a message in the dialog, and
   nothing is sent.
5. **Documents during an entry.** The network is read while the dialog is open. Another page load, a vanished
   field, a field that became a password field, or a disconnect closes the dialog or drops the confirmed entry,
   and a message box says that the text was not sent. A changed value or flags reopen the dialog with the new
   value and a notice; what the user had typed is discarded, so text never replaces a value the user has not
   seen. A confirmed entry waits for an outstanding result; a navigation request or STOP sent meanwhile drops it.
6. **SAME_PAGE and RESTORE.** A SAME_PAGE document keeps the scroll position while it is received; at its
   `END_DOCUMENT`, RESTORE keeps the position it had at `BEGIN_DOCUMENT`, clamped, and its absence shows the top.
7. **Logs.** Every log line passes through the rule of the server's logs: the query and fragment of a URL become
   their length. No entered text and no field value is logged; a field is named by its `target_node`.
8. **Memory.** The entry's copy and the conversion buffers are one heap block (10,268 bytes), allocated when a
   session enables INTERACTION and freed when one does not. That block and an 8 KiB allowance for the dialog's
   windows and edit buffer are added to O, the overhead subtracted before the image budget is computed
   (IMAGES.md §4.5), whenever INTERACTION is offered. `document_budget` is unchanged: region texts stay in the
   document cost.
9. **Test mode.** Script commands `entry MODE [TEXT]` (send, submit, cancel, or leave open) answer the next
   dialog and log which notices it showed, never the value; `result OUTCOME [notsubmitted]` checks the last result.
10. **Host integration.** A POSIX harness (`make netia`) runs the same portable code (`caps.c`, libsplitweb,
   `ia.c`) as a TCP client of the browsing server with local test pages, including one whose fields change,
   vanish or become password fields while a confirmed text waits. The buffer layout and the fixed amount are
   defined in `ia.h`, so the client, its HELLO test (`hello_dump`) and the harness count the same O.

**Alternatives.**
- **A modeless entry window.** Not chosen. A modal dialog keeps the page from being clicked while text is edited,
  so one entry and one interaction at a time follow from the window structure; the socket messages are still
  dispatched by the dialog's message loop.
- **Keep the user's typing when the field changes.** Not chosen. Merging the user's text with a value that changed
  on the page would send text the user did not compose against a value the user did not see; showing the new
  value and asking again is what §10.14 requires and the simplest rule.
- **Send a waiting entry after a navigation request.** Not chosen. The text would be sent for the page the user
  is leaving, which the request is about to replace; dropping it and saying so is simpler than relying on the
  server's STALE answer.
- **Redact only the URL fields that are logged.** Not chosen. The status texts, which the log also records, carry
  URLs too; one rule in `log_line` covers every path.
- **Static buffers.** Not chosen. They would exist without the feature, which §10.14 excludes.

**Rationale.** The protocol rules that need state are tested where they are decided, on the host, independent of
Windows. The dialog uses only controls and calls present on the original Windows 95. The notices are those §10.14
requires at every opening, and each case in which nothing is sent is reported to the user.

## D-197 · 2026-12-16 · D9 physical validation: discarded text always reported, typeahead at a re-opened entry, test-mode dialog execution

**Decision.** The operator approved the user-interface decisions of D-196 with one condition: text the user typed
and that is discarded produces an explicit notice, and nothing is lost silently or submitted unintentionally. For the
physical validation of the 0.5-A client on the Pentium MMX 233:
1. **Wording.** Every notice of a dropped entry (another page loaded, field gone, field masked, connection closed,
   navigation or Stop requested) states that the text was discarded and not sent. The re-opened entry after a change
   of its field states that what the user had typed was discarded and not sent, and that the field's new value is
   shown for review.
2. **Typeahead at a re-opened entry.** When the entry is shown again because its field changed, keyboard messages
   already queued for the thread are removed before the new dialog takes input (their number is logged). A key
   pressed for the closed dialog, Enter in particular, can no longer send and submit the page's new value, which the
   user has not seen.
3. **Real dialogs in test mode.** In test mode the notice boxes are shown as for the user (`MessageBoxA`), their text
   logged and closed with OK by a thread timer; before, test mode did not show them. Script answers to the entry gain
   `reopen` (left open until the field changes and the entry is shown again, then sent) and `enter` (the Enter key
   posted to the edit control, so the dialog manager and the default button act). Script commands `clickr KIND N`
   (click the centre of the Nth element of a region kind), `fieldis N TEXT` (compares a field's value without logging
   it), `dialogs BOXES` (no entry dialog or other popup open, and the number of notice boxes shown), `waitr S TOTAL`
   (until a number of interaction results) and `position mark|marked` are added. The script limit of 16,383 bytes
   is unchanged.
4. **G3 per document.** The client's log line at every document end also gives its encoded total U, so the
   integrated accounting can be compared with the server's for the refresh documents that interactions produce, not
   only at the script's sampling points.
5. **Fixture.** `server/tests/pages/entry.html` keeps the page busy for about three seconds after a button (so a text
   confirmed meanwhile waits deterministically), then sets, removes or masks a field; a button removed six seconds
   after the load (after the one late recapture) gives a deterministic stale target; a check box far below the fold
   tests the scroll position kept by SAME_PAGE with RESTORE. `make netia` gains the matching host scenario.

**Alternatives.**
- **No typeahead removal; rely on the notice.** Not chosen. A key queued while the dialog is replaced reaches the
  new dialog before the user can read the notice.
- **No default button on a re-opened entry.** Not chosen. It changes the approved Enter behaviour for a deliberate
  key press after review; removing only the keys typed before the dialog appeared is narrower.
- **Coordinates computed on the host for the hardware script.** Not chosen. The viewport depends on the frame's
  placement on the test machine; clicking regions by kind and index from the shown document is independent of it.

**Rationale.** The condition set by the operator is met in the wording of every case in which typed text is lost.
The test-mode additions run the client's real Win32 dialog and message boxes on the hardware without a person at
the machine, and only change what test mode does.

## D-198 · 2026-12-16 · D9 physical evidence accepted; dialog allowance kept; limitations recorded

**Decision.** The operator accepts the D9 physical evidence (D9-INTERACTION §9) and the test-only corrections:
1. The corrected job with client `9f7fadeaae362710` passes: real dialogs and notice boxes on Windows 98, every drop
   reported, the open dialog closed by an arriving page, waiting text, stale targets, NOT_SUBMITTED, scroll kept,
   reconnect, G3 on 25 of 25 documents, heap and GDI cleanup, logs without typed text, values or URL queries.
2. Test mode closes a notice box by trying, in turn, the OK command, the OK button's click, `BM_CLICK`,
   `WM_SYSCOMMAND SC_CLOSE` and `EndDialog`, and logs the way that worked; on Windows 98 it was `SC_CLOSE`. This
   changes test mode only.
3. The 8 KiB allowance for the dialog in O (D-196) is kept. The process heap and committed memory did not change while
   a dialog was open; the dialog's cost is in the system's USER and GDI heaps, which the client cannot measure, so the
   allowance stays a conservative bound, not a measured value.
4. The test harness's host start condition for this short job on local pages is 6 GiB of available memory (the
   75-minute D8.7 soak used 8 GiB); the 2 GiB scope, containment and the emergency stops are unchanged.
5. Not extended, and recorded as limitations: ANSI code pages other than 1252, other hardware and Windows versions.
6. G10 remains open; the renewed acceptance follows D9-INTERACTION §10. D8.8 is not started.

**Alternatives.**
- **Reduce the allowance to the measured process cost (0 bytes).** Not chosen. The system's share of a dialog is not
  visible to the client; removing the allowance would let the image budget use memory the dialog needs.
- **Run other code pages or machines now.** Not chosen by the operator: outside this checkpoint.

**Rationale.** The evidence distinguishes the host tests of the portable core from the execution of the Win32 dialog
on the target, and the limitations are stated where a reader of the results finds them.

## D-199 · 2026-12-16 · D9 closed; G10 resumed

**Decision.** The operator accepts the D9 physical validation with the limitations recorded in D9-INTERACTION §9
(ANSI code page 1252 only; one machine, Windows 98 Lite on a Pentium MMX 233; the typeahead race not reproduced).
D9 is closed. The renewed G10 acceptance resumes with the tested production candidate (SHA-256 prefix
`9f7fadeaae362710`, release package 0.5-A at 5438f49), following D9-INTERACTION §10, with priority on the A1
findings (D8-VALIDATION §11.15) and on the practical use of page interaction. During the operator's campaign the
logs are preserved and findings are collected; nothing is changed in production code, no automated campaign runs,
and D8.8 does not start until the operator accepts G10.

**Alternatives.** Extending D9 to other code pages or machines before G10: not chosen by the operator.

**Rationale.** The interaction milestone required by D-191 is implemented and validated; human acceptance is the
remaining gate before D8.8.

## D-200 · 2026-12-16 · G10 second acceptance findings: Enter in multi-line search boxes, click validation after the scroll, images on refresh, history diagnostics

**Context.** The operator suspended G10 after the second acceptance (findings A1-08 to A1-13). The release stays
blocked. Google's and DuckDuckGo's search boxes are `textarea` elements: their regions are TEXT_INPUT with MULTILINE,
and 0.5 allowed SUBMIT only for single-line fields, so "Send and submit" was unavailable (A1-08, part of A1-13). Clicks
deep in a page whose content moves after a scroll were STALE ("another element is at the point", "the element is
gone"), each after two full captures of 10 to 12 s (A1-11). Refreshes and late recaptures are captured without the
lazy-image acquisition of a load, and showed more UNAVAILABLE placeholders than the loads before them (A1-12; the
operator's Back sequence and the client logs are still to be examined). DuckDuckGo once answered with its own error
page (`418`); that page is the site's and not a Splitweb defect; its cause is not established.

**Decision.** No wire-format change; the 0.5 version stays.
1. **SUBMIT with multi-line fields** (PROTOCOL.md §10.11, §10.12 steps 4.5 and 5.4). SUBMIT is allowed for any
   text field when the entered text contains no line break; with a line break it remains REFUSED. Before Enter the
   field must still be of the same single- or multi-line state. Enter is sent as a user's key press; what the page
   does with it is reported as the page then is. The server does not remove a line break the key inserted and does
   not infer from the absence of a navigation that nothing was submitted (a page may submit without navigating).
   The client offers "Send and submit" for a multi-line field while its text has no line break.
2. **Click validation after the scroll** (§10.12 step 4). After restoring the client's scroll the server may let
   the page react for at most two animation frames and 300 ms without layout or DOM change (1 s in all, measured by
   the server); it then checks the page load (including a navigation started but not yet committed), the element,
   its state and the scroll again (a scroll that the page changed meanwhile is STALE), runs the hit test, and
   dispatches at once.
   The user's point is never moved to where the target went; a target no longer at the point stays STALE.
3. **Regions that match the hit test.** No LINK region is made from a box with `pointer-events: none`, which the
   browser's hit test passes through; a positioned box painted over a region hides it for clicks also when it is
   transparent, as it receives the hit test.
4. **The refresh before a STALE result keeps its second capture** (see Alternatives).
5. **Images on refreshes and late recaptures.** Before such a capture, images already in the page that are still
   loading are waited for, within the request's existing deadline and the acquisition limit of a load; lazy images
   are made eager. No scroll pass is made (a growing feed is not extended), and the acquisition runs at most once
   per capture request.
6. **Diagnostics.** The server log records BACK and FORWARD with the history position, the counts of images
   unloaded at a recapture's capture, and, for a STALE click, what the hit test found against the target
   (element names, positions and distance moved; never text or values).

**Alternatives.**
- **Remove a line break inserted by Enter and report NOT_SUBMITTED when nothing navigated.** Not chosen: a page may
  submit without navigating, and undoing the key would change the page behind the user's back.
- **A separate "press Enter" command.** Not chosen: it would need a wire change, and SUBMIT already means "Enter
  after the text".
- **Move the click to where the target went.** Not chosen: the user would act on a point that was not shown; it
  would also need a protocol change.
- **Capture the refresh before a STALE result only once** (proposed with the A1-11 analysis to shorten STALE from
  10-12 s to about 5 s). Not adopted: in the three STALE refreshes of the G10 log the first capture found 13, 25 and
  31 bitmaps whose owner had moved; the second capture is what kept them from being sent as UNAVAILABLE placeholders,
  so capturing once would make A1-12 worse. Fewer STALE results (item 2) shorten the interaction instead.
- **The full lazy-image acquisition, with its scroll pass, on every refresh.** Not chosen: the scroll pass makes
  growing feeds longer and adds seconds to each interaction.

**Rationale.** The changes keep every protection of 0.5 (no action on a target that is not where the user saw it,
no Enter to another element, no value overwritten unseen) and remove the cases where a common page form or the
server's own timing made an interaction impossible. A 0.5 client that never sends SUBMIT for a multi-line field is
unaffected; a newer client sending it to an older server gets REFUSED. The version stays 0.5: no message, field or value
changes its meaning (SUBMIT still means Enter after the text); the server accepts one more combination and checks a
click once more after the scroll. Splitweb has no installed base, and the 0.5-A package was not released.

## D-201 · 2026-12-16 · D-200 accepted; 0.5 kept as a pre-release correction; targeted physical job; remaining findings

**Decision.** The operator accepts the multi-line Enter semantics and the click-safety corrections of D-200, and
the second capture of the refresh that precedes a STALE result. Protocol 0.5 is kept: D-200 is recorded as a
pre-release correction, and no backward compatibility with the 0.5-A package is required. One targeted job on the
Pentium MMX 233 (64 MiB, 1024x768, 16 bpp, local test pages only) validates the candidate with SHA-256 prefix
`e37d6cdc45d34874`: multi-line submission, the line-break restrictions, the dialog's behaviour and the click-safety
cases. Before G10 resumes, three findings are investigated with minimal general corrections proposed: interactive
regions of fixed and sticky elements against what the browser can click; images missing after Back, separated by
cause (late loading, movement during the capture, budget, unavailable resources) within the existing limits; and
DuckDuckGo's 32x32 button, with the site's own 418 page treated as the site's. The G10 package is not rebuilt yet.

**Alternatives.** Incrementing the minor version for D-200: not chosen; Splitweb has no installed base and 0.5-A was
not released.

**Rationale.** The corrections are validated on the target before the remaining findings change the capture again.

## D-202 · 2026-12-16 · Corrections after D-201: dialog refusals, viewport-fixed layers, instant capture scrolls, image diagnostics

**Decision.** The operator accepts the D-200 physical evidence except the entry dialog's missing refusal message, the
DuckDuckGo finding as resolved (the 32x32 control clears the search field), and the G1 findings as documented capture
limitations. Corrections, with no protocol change and no site-specific code:
1. Entry dialog: every refusal is logged by its fixed reason (never the text), the message is shown, repainted and
   read back into the log; "Send and submit" is re-evaluated after any programmatic change of the text (a multi-line
   EDIT sends no EN_CHANGE for WM_SETTEXT); in test mode a refused confirmation, and an Enter that leaves the dialog
   open, are logged and cancelled so that the script continues. The cause of the missing message is to be established
   on the target from these lines.
2. Image diagnostics (F2 a): the images unloaded at the capture are logged as still loading or without a source, with
   how many lie below the scroll pass's height and the page's height when they were marked. The targeted pass (F2 b) is
   deferred; the scroll pass is not extended.
3. Viewport-fixed layers, phase 1: an element with `position: fixed` whose containing block is the viewport (no
   ancestor with transform, translate, rotate, scale, offset-path, perspective, preserve-3d, filter, backdrop-filter,
   clip-path, mask, `clip` on a positioned ancestor, contain layout/paint/strict/content, container-type size or
   inline-size, content-visibility, a will-change of these, or an inline SVG; not in the top layer, not slotted, not
   inside a replaced element) is sent as a `LAYER` with mode FIXED when it paints above every document part it overlaps
   horizontally (positioned boxes that receive clicks included), has no painted part with `pointer-events: none`, is
   visible in the viewport, and the document has at most 16 layers. Otherwise it stays in the document as before.
   Children are normalised by the snapshot's scroll offset; the clip restarts at the root and is cut to the viewport;
   blockers and region merging are per layer, so a layered element no longer removes document regions; document crops
   are taken with every layer faded, a layer's crops at the snapshot's scroll only. Roots are marked with a per-capture
   token, at most 64 per capture; planning is bounded. Sticky elements stay in the document (documented limitation).
4. Every scroll the server makes (acquisition pass, bitmap tiles, the click's scroll) is instantaneous
   (`behavior: 'instant'`): with `scroll-behavior: smooth` the click's read-back failed (STALE), tiles became
   unreachable and the snapshot was taken mid-scroll.

**Alternatives.** Layering sticky elements: deferred. Deciding a layer from the converted records' paint order: not
chosen; the decision must precede conversion, so a conservative estimate on the layout is used, which can only keep
more elements in the document. A targeted image pass after the scroll pass (F2 b): deferred.

**Rationale.** A flattened fixed element is out of place after the client scrolls and, since D-200, hides the document
links under its first position at every scroll. The client always draws layers above the document, so only elements
proven to paint above it become layers; the server's hit test before each click is unchanged. Independent review
(implementation, then the corrections of its findings) preceded the commit.

## D-203 · 2026-12-16 · Scroll by copy: repaint rows planned per layer record, as disjoint spans

**Decision.** The operator accepts the D-202 physical validation (functional results and resource cleanup); the
scroll cost of fixed layers stays open until measured. On a scroll by copy the client no longer unions the repaint
rows of every record of a layer that does not move with the document (FIXED, or STICKY while it sticks) into two
spans: each such record adds where its displaced copy landed and where it now belongs to a sorted list of at most
7 disjoint full-width row spans (overlapping or touching spans merge, disjoint ones stay apart), and each span is
invalidated alone. With the strip ScrollWindowEx uncovers this is at most the 8 rectangles `paint()` draws one by
one. More disjoint spans than 7: one span from the first to the last row asked for (bounded fallback). Pages without
layers, scrolls of a whole viewport or more, and `scrollmode full` are unchanged; drawing, clipping, paint order and
the protocol are unchanged. Test mode's `scrolltime` also logs, per step, the rectangles and rows `paint()` drew and
the records it drew and culled. The planning is a portable module checked on the host against a row-by-row
simulation of the copy and the repaint (fixed, overlapping and sticky layers, both directions, small and large steps,
the fallback, saturating extremes, a fixed-seed random sweep).

**Alternatives.** A per-layer row extent (one span pair per layer): coarser when a layer's records are far apart.
An unbounded list or a region object per scroll: unbounded work and GDI use per step. Merging spans separated by a
small gap: possible later if measurements show the per-rectangle cost (a document walk per rectangle) outweighs the
rows saved.

**Rationale.** On the P233 (D-202 job) a page with a fixed header and a fixed bottom banner repainted all 366 rows
on every incremental step (about 40 ms, against 6.9 ms for the same content without layers), because the two unions
spanned the viewport. Only rows whose content the copy cannot make right need repainting. Independent review found no
correctness defect; the gain is to be established by a paired physical measurement (old and new client, identical
workload).

**Acceptance (2026-12-16).** The operator accepts the implementation and the paired Pentium MMX 233 measurement
(`docs/BENCHMARKS.md`, "D-203"): on the page with fixed layers a 13- or 24-row step by copy takes about 16 ms instead
of 40 ms, a 120-row step 25 ms; a 300-row step, a full repaint and the page without layers are unchanged; the
client's shadow comparisons are identical for both clients (22 of 22 each). Limitations kept: only that page was
measured (five fixed layers, about twenty records); each rectangle repainted walks the whole document, so the cost on
large documents with many scattered fixed records is not established; the shadow comparison checks the client's own
copy of what it gave the window, not the physical screen. No further optimization is made.

## D-204 · 2026-12-16 · Browser backend evaluation: genuine headed Chromium admissible under D-190; custom User-Agent deferred

**Context.** On G10 (D-190) `https://edition.cnn.com/` showed only "Unknown Error". A bounded host reproduction showed
that the site sends this 13-byte body (HTTP 200, no `Content-Type`) to the Chrome Headless Shell, with and without the
network guard: capture and conversion are not involved. With the same code path, guard, sandbox and default identity,
the full Chromium build running headed under Xvfb received the site's regular page. VOGONS refused both (an HTTP/2
protocol error for the headless shell, an HTTP 403 page for headed Chromium). The comparison involved two binaries
and differed in `Accept-Language` (headed Chromium sent the host's language), so the factor the site reacts to is not
established. The server never implemented D-007's `user_agent` option or D-054's headed mode.

**Decision.**
- Running the genuine headed full Chromium build is accepted under D-190 as honest identification, not as a bypass of
  anti-bot protections. Identification and automation indicators are never altered (`navigator.webdriver` stays
  `true`, D-049).
- The custom User-Agent of D-007 is formally deferred; the server sends each build's own User-Agent.
- Before Xvfb is adopted, three configurations are compared on working control sites with comparable workloads:
  A, the current Chrome Headless Shell; B, the full Chromium build running headless; C, the same full build running
  headed under Xvfb. B and C use the same build and its native identity.
- The three use the same explicitly configured locale and time zone, so that the host's settings reach no site.
- `--hide-scrollbars` and audio muting (`--mute-audio`) are approved launch arguments for headed Chromium (Playwright
  already passes both in headless mode).
- Xvfb and the full Chromium build are candidate dependencies. Sandboxing, the AppArmor confinement and the network
  guard are kept; system configuration changes need separate approval.
- One bounded load of CNN with configuration B is authorized; VOGONS is not loaded again after its refusal.
- No production implementation until the measurements and an independent review are accepted.

**Alternatives.** Implementing the D-007 User-Agent (changes only the string; client hints would still name the
headless build). Adopting headed Chromium under Xvfb directly (more processes and memory per session, an X server per
session for isolation). Keeping the headless shell and treating such sites as refusals.

**Rationale.** A full build running headless needs no X server; if it is served like headed Chromium, it is the
simpler backend. Equal locale, time zone and launch arguments make the configurations comparable and keep host
settings private. Measuring all processes of each configuration inside one memory-limited scope gives costs that
support a sizing rule.

**Results (2026-12-16, host only; one host, live sites).** Three alternating rounds (A, B, C, three times) on
Wikipedia, Hacker News and G1 at 640x400, each process in its own 2 GiB scope with a minimal environment (no session
bus, no audio, no inherited display), locale `en-US`, time zone UTC; every browser, driver and Xvfb process was
verified inside the scope, and none remained afterwards.
- Identity, native in each: A sends `HeadlessChrome/159.0.8154.6` with `HeadlessChrome` in `Sec-CH-UA`; B sends
  `HeadlessChrome/159.0.0.0` with only Chromium brands in `Sec-CH-UA`; C sends `Chrome/159.0.0.0` with the same brands
  as B. `navigator.webdriver` is `true` in all three.
- Geometry and conversion: viewport, client width (640 in C with `--hide-scrollbars`) and hover and pointer media
  queries are identical; text, rectangle and image geometry differs no more than between two loads in the same
  configuration on Wikipedia and Hacker News; G1 changed during capture and shows no equivalence either way. No page
  produced a layer, so layer equivalence is untested. Bitmap pixels were not compared.
- Cost (scope peak including the measuring process, the converter and the driver; CPU of the whole scope): A 812 to
  818 MiB and 19.0 to 20.1 s; B 935 to 978 MiB and 21.0 to 22.5 s; C 971 to 1034 MiB and 22.6 to 24.3 s (Xvfb about
  69 MiB). Per three-page run, B adds about 130 MiB and 2.3 s, C about 160 MiB and 3.6 s; browser startup 0.40, 0.52
  and 0.56 s, without Xvfb's own start. Disk: headless shell 282 MiB, full build 414 MiB.
- CNN under B: the same 13-byte "Unknown Error" as A. The full build running headless brings no gain there, which
  removes the rationale for B as the simpler backend. C has been served only under earlier, non-equivalent settings.
- Sandbox: the sandbox check passed in all three, but B and C ran under an AppArmor label inherited from the launching
  session: no profile covers the full build's path, and on a host that restricts unprivileged user namespaces a server
  started from a service or remote login would most likely refuse to start (it fails closed; not tested).

*Reopened by D-244: B is evaluated again, for deployment reasons.*

**Status.** B is rejected. C is not adopted: it remains a candidate opt-in configuration (D-054), not a default,
pending one CNN load under C with the equivalent settings (needs authorization), a layer equivalence check on a
deterministic local page, an AppArmor profile for the full build (a system change), a server-managed Xvfb per session,
a preflight and sandbox check of the configured mode, and production code that sets the locale and time zone. A stays
the default.

**Follow-up (2026-12-17).** The operator keeps A as the default, rejects B (cost without a compatibility gain) and
continues evaluating C as an optional backend; hover and pointer settings are not pinned without a demonstrated need.
- Layers: fifteen deterministic fixed and sticky cases of the existing layer tests (local page server) give equal
  LAYER records (mode, bounds, clip, sticky and parent fields), children per layer, layer counters and fallbacks, and
  geometry in A and C. A digest of the whole object list differs in the eight cases from the three pages that contain
  links, and in none of the others; the two runs used different page-server ports. The port is the likely cause; it is
  not verified.
- CNN under C with the equivalent settings (locale `en-US`, UTC, minimal environment, `--hide-scrollbars`,
  `--mute-audio`): the regular page (HTTP 200, `text/html`, about 7.3 MB), converted without failure. One load; the
  factor the site reacts to remains unisolated, and the language is excluded as the only one.
- DuckDuckGo: the search was not performed (the test script did not find the search field); no evidence either way.
- A minimal AppArmor profile for the full build, of the same form as the headless shell's, a private Xvfb per session
  and the process containment were prepared and independently reviewed; nothing was installed. The review requires
  the authorization file to exist before the X server starts, no parent-death signal set from a thread-unsafe hook,
  a preflight and sandbox check of the configured mode, and a leftover check covering the X server.

## D-205 · 2026-12-17 · Chromium's D-Bus session address leads nowhere (containment)

**Decision.** The server starts Chromium with its own environment, unchanged except
`DBUS_SESSION_BUS_ADDRESS`, which names a socket in an empty private directory created for each
browser and removed when it closes. Language, time zone and every other variable stay as before.
Restricting the rest of Chromium's environment is a separate question, not decided here.

**Alternatives.** Removing the variable (libdbus then starts a bus of its own when a display is
set); a full environment allowlist (changes more than the containment needs; reviewed
separately); documenting that the server must be started without a session bus (the D8.5 test
configuration; easy to get wrong).

**Rationale.** With a desktop session bus in its environment, each Chromium moved itself into a
systemd unit of its own and left the server's memory limit (RUNNING.md 5.8, D8.5). With the address
leading nowhere it cannot ask for that unit: on the test host every Chromium process stays in the
server's cgroup with a session bus present, and the same check with the earlier environment finds
all of them outside. It is containment of benign behaviour, not a security boundary: a compromised
process of the same user can still reach the bus by its socket, and the system bus is unchanged.

**Follow-up (2026-12-18): no directory.** The address now names `/dev/null/splitweb-no-bus`
instead of a socket in a private directory. The earlier directory was removed only by an orderly
close; a server ended by a signal (SIGTERM from a test or a service manager, SIGKILL, the OOM
killer) left it behind, empty, in the temporary directory (ten were found after two runs of the
server test suite). A path whose parent is a character device cannot exist and cannot be
created by anyone, so connecting fails as before (ENOTDIR instead of ENOENT) and nothing remains
to create or remove. Alternatives: removing the directory on SIGTERM (does not cover SIGKILL or
the OOM killer); removing stale directories at startup (needs ownership and liveness checks for
a directory that serves no purpose). The containment check is unchanged and passes.


## D-206 · 2026-12-18 · Opt-in headed backend: full Chromium on a private X server in bubblewrap

**Decision.** `browse.py --browser headed` runs Playwright's full Chromium build with a window
(configuration C of D-204); `--browser shell`, the headless shell, stays the default and is
unchanged. Each session gets its own `Xvfb`, started inside `bwrap` with user, PID, network,
IPC and UTS namespaces of its own, a read-only system tree, a private `/tmp`, and only a 0700
private directory writable; `Xvfb` listens only on a filesystem socket in that directory, with a
fresh MIT-MAGIC-COOKIE-1 as its only authorization, and runs without TCP, abstract sockets,
MIT-SHM and XTEST. A guard inside the sandbox refuses to start it unless its socket directory is
the private one and no X11 socket is visible. Chromium runs outside the sandbox with its own
sandbox and reaches the server by the socket's full path, with `XAUTHORITY` always naming the
private cookie. Its environment is an allowlist (`HOME`, `PATH`, `LANG=C.UTF-8`, `TZ=UTC`, font
and XDG directory variables, `DISPLAY`, `XAUTHORITY`) with both D-Bus addresses and
`PULSE_SERVER` naming a path that cannot exist (D-205); it runs with `--hide-scrollbars`,
`--mute-audio`, `--disable-gpu` and `--ozone-platform=x11`.
Any missing piece (bubblewrap, `Xvfb`, the full build, a sound private directory) stops the
backend; there is no fallback to a shared X display. SIGTERM now takes the Ctrl+C path of the
shared `serve()` (the synthetic server's too): the listening socket closes and every session
closes its browser and X server before the process exits, within a 40 s limit (a session still
blocked then leaves its directory to the next start; a second signal ends the wait). Each private directory holds an owner
record (uid, server pid, its start time, boot id); at startup the server reports leftover X
server sandboxes and private directories, and removes a directory only when the record proves
that the server that made it no longer runs and its contents are exactly what the server
creates; anything else is reported and left alone.

**Alternatives.** `Xvfb` in the host's namespaces with `-displayfd` or a chosen display number
(an earlier test of this kind deleted the desktop display's socket file, probably because
`-displayfd` with `-nolisten local` leaves no way to detect a busy display; not verified against
the exact X server source); `xvfb-run` (same shared namespace); Chromium inside the same sandbox
(its own sandbox cannot run there); a shared X server for all sessions (sessions could observe
each other); keeping MIT-SHM with a shared IPC namespace (host SysV shared memory reachable);
leaving the system bus reachable (headed Chromium takes a logind shutdown-delay inhibitor);
keeping hardware GPU access (the GPU process opens the host's render device, while WebGL already
ran on the software renderer); leaving the sound server's address to libpulse's own lookup (an
audio page could reach the desktop's sound server; with the address leading nowhere, a page
playing audio left no connection outside the server); a custom User-Agent (deferred by D-204).

**Rationale.** The headless shell's identity is refused by some sites (D-204), while the headed
full build is served. Live validation on the development host: private socket, cookie accepted,
missing or wrong credentials refused explicitly by the X server, no host X11 file, lock or
abstract socket changed at any step (the only new host socket-table entries were the server ends
of the test's own connections, created in the connecting process's namespace with the listener's
name, gone after closing); no descriptor inherited by the sandbox beyond its allowlist; every
Chromium and X server process, the reparented crash handler included, inside the server's cgroup
and gone after closing; renderers sandboxed (seccomp, no_new_privs, own namespaces); fifteen
fixed-layer fixture pages produce byte-identical protocol objects under both backends on the
same port. Integrated checks: the D9 interaction tests pass under the headed backend; one
DuckDuckGo search through the protocol pipeline (its multi-line search field, Enter) navigated to
a results document; SIGTERM leaves the server's cgroup empty within a second and the private
directory removed (SIGTERM sent to the server process; a service manager signalling the whole
service was not tested); after SIGKILL the sandbox, Chromium and its crash handler end with the
server and the next start removes the directory left behind. An independent review found no
blocking defect; its robustness findings were applied (the sandbox's init is signalled only
through a pidfd taken after checking that it is bwrap's child; the guard fails explicitly when
it cannot read; the owner record is written first and removed last). Cost: about 160 MiB more per session
(D-204). Limits: verified on one host and one
Chromium build; same-user processes able to read the private directory can connect (directory
mode and cookie are the gates); 16 socket ownership checks of the live run stay inconclusive
(sockets of another network namespace, or peers in processes whose descriptor tables cannot be
read): a later run classified every socket by type (Chromium's Unix sockets passed between its
own namespaces, netlink route and uevent), which does not prove who holds their peers; the full
build needs its own AppArmor profile where unprivileged user namespaces are restricted
(RUNNING.md 5.9).

**Status.** Accepted by the operator (2026-12-18) as an opt-in feature; the headless shell stays
the default. The four integration choices (no system bus, software rendering, no sound-server
connection, explicit X11) and the validation limits above are accepted. This is no claim of
compatibility with every website, and deployment under SSH or a service manager is not verified.

## D-207 · 2026-12-18 · Interaction: one bounded capture after the document is replaced during the post-click capture

**Context.** A manual session on the headed backend (G10 backend C) found a click that ended FAILED although the page
had navigated. The log shows the page settled (913 ms), the capture started, and then
`internal error (Protocol error (Runtime.evaluate): Cannot find context with specified id)`, 1.35 s after receipt.
Step 6 of PROTOCOL.md §10.12 settles the page, checks once for a navigation (the requests the tab counted, or a new
page load), and otherwise captures the page again for the refresh comparison. A navigation that starts or commits
after that check replaces the document while the capture runs. The capture's JavaScript world (D-191) is created
once per capture and cached; its execution context ends with the document and no call is retried (the watchdog
relies on that). The exception reached the worker's handler, which answers FAILED for a dispatched interaction.

**Decision.** No wire-format change; PROTOCOL.md is unchanged (the outcome is NAVIGATED with a document of the new
page load, as §10.11 and §10.12 step 6 already say for a dispatch that leads to a navigation).
1. **Detection after the dispatch.** Only an error raised inside a capture of step 6 after the dispatch (the
   refresh, the page of a new load, the page of a window the click opened) is considered; an error anywhere else in
   step 6 (conversion outside the capture, waiting for the load, opening a window's address) stays FAILED as before.
   The server records, when each such capture begins, the page load and the count of navigation requests the tab
   made. The document may have been replaced if, when the capture fails, the page load differs from the recorded
   one, the count has grown, or the error says an execution context is gone or destroyed. A capture that returns
   while the page load is no longer the one it began with is treated the same way (it would otherwise be a
   mixture, or a document of the old page load shown after the navigation). Just before the same-page capture the
   server also looks once more for a navigation request or a changed page load. The paths before the dispatch
   (§10.12 steps 1 to 4, STALE) keep their behaviour.
2. **One recovery.** If no time is left before the latest moment a capture may start (the deadline less the
   reserve for converting it), the failure stands. Otherwise the server waits for the navigation as step 6 does
   (bounded by the deadline, with the document's load event and network idle), checks the time again, and captures
   once more: a document of the new page load (NAVIGATED, the page's usual history entry) if the page load differs
   from the one shown, else the same-page capture that step 6 would have made. If that capture fails, or there is
   no time, the result is FAILED as before; there is no second recovery. A stop (`Abandoned`) or a passed deadline
   (`Overdue`) is never recovered from: they propagate unchanged (no answer for a stop, FAILED for the deadline),
   and so does an error when the request is no longer the session's.
3. **No replay.** The click, the focus, the entered text and the key are never sent again: the dispatch is entered
   at most once per interaction, and never after a recovery (an assertion on the interaction, tested).
4. **Exactly once, in order.** The recovery's document is the interaction's only document: one result goes through
   the worker's single answer path; the session presents it once (one revision, then the interaction's result with
   that revision), and plans the one late recapture of §10.13 for the new page load as for any other. A session
   test with the late recapture enabled checks one result, the recovery document at revision 2, and any later
   document with a higher revision.
5. **Log.** One line when the recovery is used (the reasons: page load changed, a navigation started, context lost),
   one when it is not possible (no time left, or the page could not be examined). No URL, text or value is logged.

**Alternatives.** Event-based invalidation of the world's context (`Runtime.enable` and
`Runtime.executionContextDestroyed`): deferred; it would need a CDP event stream whose order against the watchdog
and against blocking `send` calls is not established, and the failure is handled without it. Unlimited retry:
rejected (the §10.12 deadline, and one document per interaction). Replaying the interaction on the new document:
rejected (a click or entered text would act twice, on a page the user has not seen). Treating the failure as
STALE: rejected (STALE means nothing was dispatched). Waiting longer before the first capture (a longer quiet
window): rejected (§10.12 fixes it, and a page can navigate at any time).

**Rationale.** The click was dispatched and the page did navigate, so the honest answer is NAVIGATED with the new
document, which the protocol already provides; FAILED told the client that the page did not settle. The recovery is
bounded by the existing deadline and by one capture, so the exactly-once and revision rules (§10.11) hold without
change. Verified by `server/tests/test_recover.py`. Deterministic: the lost-context error injected after the world's creation
(also for INPUT_TEXT with SUBMIT: one text entry, one Enter, one form submission), the page replaced after a
successful capture, no time left, a failing second capture, a stop and a passed deadline during the recovery, a
generic error in the capture and an error outside it (both stay FAILED), the click counted by the page server and at
the CDP level. End to end, not deterministic in which path finds the navigation: a page that navigates 700 ms after
the click, in-process and through the browsing server and the scripted client (NAVIGATED, one document, revision
up by one; again with the late recapture enabled). Limits: a navigation that
starts after the second capture, or after the result, is the next interaction's (§10.12 step 6); a document replaced
while a capture is still running without any of the three signs above is not detected.

## D-208 · 2026-12-18 · G10 browsing accepted with limitations; D8.8 plan prepared

**Context.** G10 (D-172) is the operator's acceptance after free browsing with the physical client. It was not
accepted in A1 (D-190). It was resumed after D9 and D-200 to D-203 (`docs/d/D9-INTERACTION.md` §10.1). Its first
session with the headed backend (D-206) ended at a 2 GiB test limit, and a click failed with a lost execution
context. The click failure was corrected by D-207. A bounded reproduction in a 3 GiB test scope was accepted with its
limitations. The operator then ran a manual session on CNN, DuckDuckGo, Google and G1 (`docs/d/D8-VALIDATION.md`
§11.19).

**Decision.**
1. G10 browsing is accepted, with the limitations recorded in `docs/d/D8-VALIDATION.md` §11.19:
   - the resource peak after CNN's cookie consent (about 2.15 GiB and 77 processes under the headed backend), which
     correlates with third-party frames and is not classified as a leak;
   - bot-verification and CAPTCHA controls that are neither shown nor operable;
   - navigation latency of tens of seconds on heavy pages.
2. Before the release: no Chromium memory optimization, no soak campaign and no further real-site campaign.
3. Headed G10 sessions run in a 3 GiB test scope after a host memory check, with the 0.5 s safeguards. This is a
   test environment, not a product requirement.
4. The deferred manual display checks (D-176) are not covered by this acceptance. They are item M of the D8.8 plan
   (§11.20), which awaits the operator's approval with the other D8.8 decisions.

**Alternatives.** Holding G10 until the resource peak or the challenge pages are addressed: not chosen. The peak is
bounded and released, and challenge pages are excluded by design (D-191, D-193, D-007). Making lifecycle management a
release requirement: deferred to the post-release roadmap (`docs/ROADMAP.md` section G).

**Rationale.** The browsing the release is meant for works on the operator's sites. The remaining issues come from
site behaviour, or are documented design limits, and none of them corrupts state or results.

## D-209 · 2026-12-18 · Release candidate: the hardware-tested executable, its revision and its one test address

**Context.** D8.8 (`docs/d/D8-VALIDATION.md` §11.20, §11.21) runs on the executable measured on the Pentium MMX 233
for D-203 (SHA-256 `1fccf132…`, linked 2026-12-16 21:17:51 UTC from the tree of `24762d3`, identical to `d229243`
in the client; packaged at `d229243`). Later commits changed the server,
documentation and host tools, not the client. A rebuild would carry a new linker time stamp, so it would not be the
measured file. The D8.8 host checks found two points for the release record. The release checklist forbids synthetic
fixture URLs in assets, and the executable holds one. The package's `BUILD.TXT` names `d229243`, not the final
commit.

**Decision.**
1. **The release executable is the measured file, unchanged.** It is not rebuilt for the release. Its record (the
   executable, the original link map with the same time stamp, the 84 objects, the package built from it, banners,
   check output and `SHA256SUMS`) is kept read-only outside Git. The release records two revisions separately:
   - the source revision of the executable (`d229243`), as `BUILD.TXT` states it;
   - the release commit of the repository, which differs from `d229243` only outside the client. The client,
     libsplitweb, the protocol, the reference client and `third_party` are unchanged, except the host tool
     `client-win32/tests/realsite.py`.
2. **Reproducibility.** A rebuild of `d229243` with the same toolchain produced an executable identical to the
   measured one, except for the linker time stamp: the PE TimeDateStamp field, of which 3 bytes differed. Its link
   map differs only in its creation and link-time lines. This shows the build is reproducible apart from linker time
   stamps, for this revision and this toolchain. It is not a general claim. The toolchain's provenance level stays a
   dated-release match.
3. **The `scene.invalid` exception.** The executable contains `http://scene.invalid/` once, as the prefix that the
   test-script command `typelen` writes into the address bar (`client-win32/src/test.c`). Only a test script run with
   `-t` reaches it. `.invalid` is reserved and never resolves, and the string reveals nothing about any machine or
   person. It is accepted in the executable only. `docs/RELEASING.md` §9 records the exception, and
   `check_package.py`'s binary-only exemption enforces it. Text assets stay free of it.
4. **The package is published unchanged.** Its text files are those made for the candidate, so `BUILD.TXT` keeps the
   line "Not a release: a release-candidate package built locally. Publication needs the maintainer's explicit
   approval", and `README.TXT` keeps "for Windows 95 and later". The release notes state both points, and the zip's
   SHA-256. Regenerating the text files would leave the executable unchanged but change `SHA256SUMS.TXT`, and the
   package would no longer be the one checked in D8.8.
   *Superseded by D-210: the text files are regenerated for the public preview; the executable stays unchanged.*

**Alternatives.** Rebuild at the release commit: rejected. It gives a different file, which would need new physical
validation. Remove the test command or its prefix: rejected, because that also changes the executable. Rewrite the
package's `BUILD.TXT` to name the release commit: rejected, because it would misstate the source of the executable.

**Rationale.** The file users get is the file that was tested. The record says exactly which source built it and how
far a rebuild matches.

## D-210 · 2026-12-18 · Public preview 0.5-A: the licence notice, the package, the backup deviation and the record gaps

**Context.** The final release review of D8.8 (`docs/d/D8-VALIDATION.md` §11.21) left four points to the maintainer:
- the open interpretation of D-132 and `docs/RELEASING.md` §4, whether a notice reachable from Help, About is
  "prominent" under OWPL §2.2(d);
- the explicit approval of a public preview (D-132);
- the independent backup (`docs/RELEASING.md` §7), which the maintainer deferred;
- the package's text files, made for the candidate. `BUILD.TXT` says "Not a release", and `README.TXT` says "for
  Windows 95 and later" without the protocol and display requirements.

Two block M records are also missing. The final runner identity check at 1024x768 did not run, because the runner
was stale after a reboot. The client log of the steps the operator ran by hand did not reach the host.

**Decision.**
1. **Preparation of the public preview 0.5-A is approved.** Publication itself needs a further explicit approval.
2. **The licence notice stays in Help, About.** It states that the runtime portions remain under the OWPL 1.0, and
   where and how their source code is obtained: from the public repository at the pinned commit, directory
   `bld/clib`, under that licence (`client-win32/src/main.c`, checked by `check_exe.py`). `NOTICE.TXT` repeats it and
   `README.TXT` points to it. No notice at startup is added, and the program is not changed.
3. **Only the complete package is distributed,** never the executable alone. The package carries `NOTICE.TXT` and
   `OWPL.TXT` next to the program.
4. **The deferred external backup is an accepted deviation** from `docs/RELEASING.md` §7 for this preview. The
   verified local build record stays in place (the executable, map, objects, packages, banners and `SHA256SUMS`,
   read-only).
5. **Repackaging without rebuilding.** The package is made again from the measured executable (SHA-256
   `1fccf132…`), unchanged, with `client-win32/release/mkpkg.py --source-rev d22924394a9d` at a clean release
   revision. Only the text files change:
   - `BUILD.TXT` names the executable's source revision and the revision the package was made at, and states
     the preview;
   - `README.TXT` states the exact protocol 0.5 match, the display requirements, the tested and untested
     configurations, and the plaintext presetting of `SPLITWEB.INI`;
   - `NOTICE.TXT` names Windows 9x in its title.
   The package is checked again with `check_package.py`, checksums, REUSE, ScanCode and the privacy scan.
6. **The record gaps are stated, not filled.** The release notes and §11.21 say that the 16-colour warning box in a
   client started by hand, the indicator clearing at 1024x768 and the resize and restore were observed by the
   operator. No client log of those steps and no final identity check exist.

**Alternatives.**
- Show the OWPL notice at startup: not chosen. The approval retains the About notice, and a startup notice would
  change the tested executable.
- Publish the executable alone: not chosen. The notices would then depend on separate assets staying together.
- Ship the candidate package unchanged (D-209 point 4): replaced. Its text files misstate the release status and
  omit requirements a user with only the zip needs.
- Delay the preview until the backup exists: not chosen by the maintainer. The local record is verified.

**Rationale.** The user gets the tested program with documentation that matches its status. The notices travel with
the program. Every deviation and gap in the record is written down.

## D-211 · 2026-12-18 · Publication of 0.5-A: canonical public URLs as a privacy exception

**Context.** The privacy rule keeps user names out of tracked files. The README's Quick start needs a direct link to the
client package and a clone address. Both contain the account name of the public repository.

**Decision.** The canonical public repository and release URLs (`https://github.com/thisab/splitweb`, its `/releases`
pages and the release's download addresses) are an explicit exception. They may appear in tracked files and release
assets. No other identifier is covered: local paths, host names, private addresses, share names and other accounts stay
excluded (`docs/RELEASING.md` §9).

A second exception, approved by the maintainer after the privacy check of the commits to be published, covers only
the hardware test runner's setup as written in `docs/d/D8-VALIDATION.md` (§4 multi-runner validation, D8.6 C3
procedure and configuration) and `docs/DECISIONS.md` (D8.6 C3 approval). It covers:
- the target names `pc1` and `PC2`;
- the description of the runners' nested roots in one share reached through a GVFS mount;
- the keys of the local targets file.
It covers nothing else. The share's name, host names, addresses and credentials stay excluded, and the exception does
not extend to new text. History is not rewritten.

**Alternatives.** Links relative to the GitHub page (`../../releases/...`): they work only on GitHub, and they give no
clone address. A placeholder for the owner: end users would have to find the address themselves.

**Rationale.** The repository's public address is not private infrastructure. End users need working links.

## D-212 · 2026-12-18 · Frames: content as bitmaps of Chromium's pixels, off by default; never clickable

**Context.** The server converted only the main document. A frame's box arrived as an empty area, at most with its
border, although earlier text (D-009 rule 8, D-024, the G1 analysis) described iframes as bitmap fallbacks. That
was never implemented (`docs/ROADMAP.md` section H). Local fixtures showed that:
- Chromium's own pixels contain the frame content in every case: same-origin, `srcdoc`, nested, cross-site in its
  own process, late and shown late;
- a cross-site frame under the headed backend is absent from the DOM snapshot;
- an iframe with `cursor: pointer` or `role="button"` was made a BUTTON region, so a click could act inside the
  frame, contrary to D-191 and D-193.
The independent review of 2026-12-18 required:
- a kind of its own for frames, planned after content images, with a per-document cap and a placeholder;
- a decision point per frame for later filtering (ROADMAP section I);
- a page-scoped diagnostic;
- no regions on frame hosts.

**Decision.**
1. **Frame bitmaps.** With `browse.py --frames show`, each visible `<iframe>` or `<frame>` box of the main document
   is a bitmap cropped from Chromium's pixels, kind `frame` (`server/browsing/convert.py`, `bitmaps.py`). This is
   the D-096 mechanism, with no protocol or client change: a 0.5-A client receives DRAW_IMAGE as before. The
   default is `off`, which keeps the previous behaviour, until frame-heavy pages are measured (point 6).
2. **Budgets.** Frame boxes are planned after every other bitmap, so content images keep the client's image budget,
   the C3 limit and the capture time first. At most `FRAME_MAX` (16) frames and `FRAME_PX_MAX` (2 Mpx) per
   document are captured; the rest are UNAVAILABLE placeholders, and so is a frame over `MAX_PAGE_SHARE`, as for
   `<img>`. Frame crops are never reduced (not in `RESIZABLE_KINDS`). These values are provisional.
3. **Decision point.** `Converter.frame_decision(info)` returns `show`, `placeholder` or `omit` for each visible
   frame. Its input is the tag, the host, the box, whether the frame's document is in the snapshot, whether the
   frame is in the first viewport, and `loading=lazy`. A later content filter decides here (ROADMAP section I).
   It never relaxes the network guard (D-092), which acts on requests.
4. **Never clickable.** `<iframe>`, `<frame>`, `<object>` and `<embed>` are never interactive regions (conversion
   and INTERACT_JS `kindOf`). The click check refuses a point where the element found is one of them and is not
   the target, for example a frame inside a block link, as STALE "a frame is at the point". This closes the
   deviation described above. Frame interaction remains excluded (D-191, D-193) until a decision of protocol
   0.6 (phase 2).
   *Superseded for clicks by D-214: protocol 0.5, unchanged on the wire, gains the optional §9.5.1. Frame
   hosts themselves are still never regions.*
5. **Diagnostic.** For every capture with frames, one log line lists:
   - the frame elements and what became of them (omitted, asked, placeholder, hidden, clipped, no box,
     not shown);
   - the frame documents in the snapshot, and the frames outside it (another process, or not loaded);
   - the outcomes of the frame bitmaps;
   - at most 20 elements, each with tag, host only, box, state, in the snapshot, in the first viewport, and
     `loading=lazy`.
   It uses only the snapshot already taken, so it is page-scoped. No URL is logged, only host names (10.12 step 8).
   The former count "frames not shown" is now "frame documents in the snapshot".
6. **Limits, documented.**
   - Pixels inside a frame can change without its box moving, and the layout check cannot detect that.
   - Animated frames make captures differ, so with `show` more interactions may end REFRESHED and the late
     recapture (10.13) may fire more often, resending frame bitmaps to a slow client. This is to be measured on
     frame-heavy pages before the default changes.
   - `<object>` and `<embed>` are not shown.
   - Frames inside frames are shown only within their parent's pixels.
   - Nothing inside a frame is converted to text or regions.

**Alternatives.**
- Adding IFRAME to `REPLACED`: rejected. It would plan frames among content images (advertising first), refuse
  large frames silently, make an iframe inside a block link a LINK target, and leave no place to filter.
- Converting frame documents into objects and regions: deferred. It is large, and needs per-frame sessions for
  cross-site frames.
- Default `show`: deferred until point 6 is measured.

**Rationale.** Frame content becomes visible as Chromium shows it, within the existing budgets, with no protocol
change and no new way to act inside a frame. The decision point leaves room for filtering, and the diagnostic gives
the evidence that the Google verification case lacked.

*Corrects D-009 rule 8, D-024 (as to `iframe`) and the G1 analysis: those described iframe bitmaps that were not
implemented before this decision.*

## D-214 · 2026-12-18 · Clicks inside frames, validated at every level of the frame chain; protocol 0.5 unchanged on the wire

**Context.** D-212 shows frame content as bitmaps, never clickable. The operator approved phase 2 after the
design (`docs/d/H-FRAME-INTERACTION.md`, revision 2) and its second independent review: genuine, user-driven
clicks on identifiable controls inside frames, with strict target validation and stale protection, compatible
with the released 0.5-A client, without solving challenges, changing identity or weakening browser security.
The operator also confirmed on the Pentium MMX 233 that phase 1 shows a verification checkbox that was blank
before.

**Decision.**
1. **Protocol.** PROTOCOL.md gains §9.5.1, an optional server extension (a MAY): regions for elements of
   frames drawn as images, and their validation in §10.12 step 4 item 4.4. The wire is unchanged: these are
   ordinary LINK, BUTTON and CHECKBOX regions; released 0.5 servers, which send none, stay conformant, and
   the 0.5-A client needs no change. §9.1 states that a navigation inside a frame is not a new page load and
   adds no history entry. No vector changes. This supersedes D-212 point 4 and the frame exclusions of D-191
   and D-193 for clicks; text entry inside frames stays excluded.
2. **Regions** (`server/browsing/frames.py`, `Converter.frame_regions`), with `--frames show` and
   INTERACTION only:
   - frames are read right after the snapshot, each in an isolated world of its own frame. A frame in the
     process of its parent is reached through its parent's CDP session. A frame in another process (cross-site
     under the headed backend) is reached through a session of its own (Playwright `new_cdp_session(frame)`),
     kept for the page load;
   - LINK, BUTTON and CHECKBOX by the D-195 rules; no TEXT_INPUT, so text and password fields inside frames
     get none;
   - none for a frame whose image was not drawn, in a viewport-fixed layer, moved since the snapshot, scaled,
     altered at any level (opacity below 1, filter, mask, clip path, blend mode, transform other than a
     translation, zoom, perspective), too large to read whole (`SCAN_NODES_MAX`), or whose visible state
     changed while its pixels were taken;
   - each region is placed at the frame element's paint order, clipped to every frame's content box, and cut
     by what the main document paints above the frame; an element covered at its centre inside the frame
     gets none;
   - `target_node` values are allocated by (frame, frame load, backendNodeId);
   - caps: 3 levels, 24 frame documents and 1.5 s per capture, 128 regions per frame, all within the 512
     regions of a document.
3. **Validation** (`Interaction.run_frame`), in this order, with nothing in between:
   - the main frame element as an owner: scroll restored, its content box as in the document, not altered;
   - at every level: the frame element still shows the same frame; the frame's load is the document's; the
     next frame element or the target is connected, rendered and of the same kind (disabled is REFUSED);
   - **the visible-state digest of every frame document equals the one captured**: the elements in its
     viewport, their boxes and own text, image sources, link targets, checked, pressed and disabled states,
     scroll offsets and the element count, as a CRC-32 that is never sent or logged;
   - the hit tests, innermost first, the main document last: the target or a descendant of it in the
     innermost frame; exactly the next frame element, with the point in its content box, elsewhere;
   - the dispatch at the main viewport point, which Chromium routes into the frame.

   The server never scrolls a frame. The session refuses a click (REFUSED) when the frame's image was a
   placeholder or the client refused it, failed to decode it or ran out of memory for it.
4. **Logs.** The frame line gains the outcome of the regions inside frames by reason. No text, value or URL is
   logged.

**Alternatives.**
- Element identity and the in-frame hit test alone: rejected by the second review, because a same-document
  change inside a frame (the same button relabelled) would pass, and the user has seen only pixels.
- Comparing a fresh screenshot of the frame before each click: rejected (D-214 design §5). Carets,
  animations and video would make most frames STALE on every click, frames partly off-screen would need a
  capture the page can observe, and every click would pay for a screenshot.
- A protocol 0.6 flag naming the frame's host for the client: deferred by the operator. It informs the user,
  but is not needed for safety.
- Text entry inside frames: deferred (`DOM.focus` does not reach frames in other processes).

**Limits.**
- Changes of pixels only (canvas, video, colours, generated content) are not in the digest. They show up as a
  refresh at the next comparison, not before a click.
- Frames whose text changes all the time have no regions, or end STALE on every click.
- The window between the checks and the dispatch is one CDP round trip per level. For a frame in another
  process, the browser routes the input asynchronously. A change seen afterwards is reported by the refresh
  of step 6.
- The occlusion test inside a frame at capture uses only the centre of each element. The click's hit test
  decides.

**Rationale.** The checks reproduce, level by level, what a user's own click would reach, and refuse when what
the frame shows is no longer what the user was sent. The wire stays 0.5, so the released client gains clicks
inside frames without a new build. Everything stays within the frame bitmaps and caps of D-212.

**Evidence (host).** `server/tests/test_frames_click.py`: 13 tests on the worker, on both backends (under the
headed backend, `#cross` and the frame inside `#nest` are out-of-process frames), plus one end-to-end run with
the scripted 0.5 client (0 problems).

## D-215 · 2026-12-18 · ARIA selection roles as CHECKBOX regions; frame-scan clipping; the frame diagnostic; a sandbox deviation

**Context.** On the Pentium MMX 233 the operator saw a verification checkbox inside a frame (D-212) that could
not be clicked. The server's log showed the frame read with no frame-level exclusion, 0 regions inside it, and
no click received, so nothing was refused. The live frame's DOM was not inspected: that would have meant
contacting the site again. Local fixtures showed two general causes, either of which may apply:
- an element with an ARIA selection role (`role="checkbox"` and the like) and no pointer cursor gets no region,
  in frames and in the main document, since D-195 knows only `role="button"` and the pointer cursor;
- the frame scan of D-214 took an inline or `display: contents` box whose computed overflow is not visible as a
  zero-size clip, which dropped the links inside it.

The operator approved the clipping correction and ARIA support for the selection roles (checkbox, switch,
radio, menuitemcheckbox, menuitemradio), with the existing visibility, hit-test and stale-target safeguards,
a bounded diagnostic, and no site-specific rule. Other ARIA roles are deferred.

**Decision.**
1. **One role table** (`server/browsing/roles.py`). The converter reads it from the snapshot's attributes. The
   frame scan and the click checks (`frames.LIB`, `interact.INTERACT_JS`) get the same table as script, so a
   region's kind and the kind checked at the click follow one rule. An element's role is the first token of
   its `role` attribute that names a WAI-ARIA role (1.2, with the roles of the 1.3 drafts and the `doc-` and
   `graphics-` module prefixes). Later tokens are fallbacks. Tokens and ARIA state values are compared in ASCII
   lower case, with ASCII white space ignored. Only an element without a kind of its own uses its role: links,
   form controls, buttons, summaries and frame elements keep theirs.
2. **Kinds.** This amends D-195 item 2 and `docs/d/D9-INTERACTION.md` §3.2:
   - `checkbox`, `switch`, `menuitemcheckbox`: CHECKBOX;
   - `radio`, `menuitemradio`: CHECKBOX with RADIO;
   - CHECKED is set when `aria-checked` is `true`. `false`, `mixed` or no value are sent unchecked: 0.5 has two
     states, and the image shows the third;
   - `button`: BUTTON, as before. Under the first-role rule, `role="presentation button"` is now no button.
   No other role gains a kind. The wire, the vectors and the client are unchanged.
3. **Exclusions and validation**, as for the other kinds:
   - none for `aria-disabled="true"`, inert, `pointer-events: none`, inside a link or a native control, not
     rendered, clipped or covered. One region per element; a pointer-cursor child of a widget gets none;
   - at the click, an element of a selection role that has `aria-disabled="true"` is REFUSED (main document and
     frames), as a `:disabled` control is;
   - a role changed since the document makes it another kind: STALE;
   - inside a frame, a changed `aria-checked` changes the frame's digest: STALE. In the main document the state
     is not compared, as for native checkboxes; the refresh after the click shows it.
4. **Frame-scan clipping** (D-214). Overflow clips only block, flex and grid containers, table cells and
   captions. Inline boxes, `display: contents`, ruby boxes and other table parts are skipped as clips.
5. **Diagnostic** (log only). After each frame scan, one line per frame document read, for at most 8
   documents per capture. Each line gives:
   - the depth, the viewport size and the count of elements with regions;
   - the elements that look like controls but were left out, counted by reason. Elements that look like
     controls have a `role`, a `tabindex` or a pointer cursor, or are a link or a form control;
   - the first 8 of them, those with a role or a `tabindex` first, described by tag, first role token,
     cursor, `aria-checked` value, `aria-disabled`, `tabindex`, box in frame pixels and reason.

   Every string is a bounded token, checked in the script and again in Python. No text, value or URL is logged.
6. **Deviation (recorded).** During the diagnosis on 2026-12-18, one local probe launched Chromium through
   Playwright's default launcher, which disables Chromium's sandbox. That is contrary to the project's rule
   that Chromium always runs sandboxed. The probe loaded only local static fixture pages and contacted no
   other host. It is not part of the repository. Every later probe and every test used the project's launcher
   (`server/browsing/chromium.py`), sandboxed. All subsequent tests must use the project's sandboxed launcher.

**Alternatives.**
- Further widget roles (`tab`, `menuitem`, `option`, `treeitem`, `link` without `href`) as BUTTON: proposed,
  deferred by the operator.
- A MIXED flag for CHECKBOX: needs a protocol change (0.5 defines bits 0 and 1 only); not needed to act on the
  element.
- Any token of the role attribute, as `role=button` was matched before: rejected, because ARIA gives the first
  recognised role and treats later ones as fallbacks.
- Treating `aria-disabled` as REFUSED for `role=button` as well: left as it was, outside the approved scope.
  Such an element still gets no region.

**Limits.**
- The cause on the operator's verification page is not confirmed. The diagnostic line will show it at the
  operator's next visit to such a page.
- The main document's converter still loses a positioned link inside an inline `overflow: hidden` box (the
  older form of point 4). It is to be corrected separately.

**Evidence (host).** `server/tests/test_frames_click.py`, fixtures `server/tests/pages/aria*.html`:
- regions (kind and flags) for checked, unchecked, mixed and disabled states, switch, radio and menu roles, the
  first-role rule and native precedence, in the main document and in a frame of another site;
- clicks that reach the page's handler;
- REFUSED after `aria-disabled`, STALE after a role change, and, inside a frame, STALE after `aria-checked`
  changed;
- the diagnostic line and the role helpers.

20 tests in the file. The frame tests pass on the shell and headed backends (27 tests with `test_frames`), and
the full suite on the shell backend (417 tests, 6 skipped).

## D-216 · 2026-12-19 · Chromium launch policy for untrusted pages

**Decision.** Keep Playwright Python 1.65.3, its bundled Core 1.65.2 and Chromium
159.0.8154.6. Remove the unsafe SwiftShader and IPC flooding protection overrides.
Disable WebGL on both backends. Preserve D-206's hardware GPU restriction. Restore
Chromium defaults for third-party storage partitioning, HTTPS upgrades and automatic
balanced HTTPS-First mode where implemented. Playwright filters complete arguments by
equality, so remove the exact combined disabled-feature argument and supply one replacement
containing every other entry. Keep the other reviewed defaults including the existing
popup policy. Check versions and the effective Linux browser arguments at every launch,
before navigation. Refuse drift, duplicates or unreadable arguments. Keep sandbox preflight,
the private pipe, separate browser instances, network guard, site isolation, native identity
and private X display.

**Rationale and alternatives.** A GPU device restriction alone left software WebGL
available. Chromium's SwiftShader documentation warns about JIT execution in the GPU
process on untrusted pages. Disabling all software rendering would threaten Canvas 2D
and screenshot capture. Discarding all Playwright defaults would also discard its profile
and transport configuration. Appending a second feature list would depend on switch order.
The reviewed inventory costs maintenance on upgrades. Sites requiring WebGL, shared
third-party state or plain HTTP may behave differently. WebGPU needs its own measurement.

**Host evidence.** The local launch policy, containment and network guard tests passed
on each backend (13 tests each). A secure loopback page returned no WebGL 1 or 2 context.
Canvas 2D readback and the captured screenshot agreed. Both exposed the WebGPU interface
but returned no adapter. This result is specific to the host and builds. No render-device
descriptor was observed in the headed GPU process during the check.

## D-217 · 2026-12-19 · Limit the HTTP retry to the original address request

**Decision.** Narrow D-085. Only a new address without a scheme can carry an HTTP
alternative, consumed at most once. Never cache permission by URL. History, reload,
resize, links with explicit schemes and subsequent requests carry no such permission.
Require a single main navigation request, Chromium reporting a tunnel or connection
failure and the guard recording only TCP refusals for that exact HTTPS authority.
Chromium may repeat CONNECT. No retry after a redirect, timeout, certificate, TLS,
integrity, policy or unclassified error. Explicit HTTP remains available subject to
the ordinary guard and browser rules.

**Rationale and costs.** A failed authenticated connection must not silently send the
request in cleartext. A general tunnel error alone says too little. Disallowing every
retry would lose the convenience of a bare name on a host with a closed HTTPS port.
This narrower exception still permits a network adversary to force a refusal for a bare
name. Use an explicit HTTPS address to require HTTPS for the initial request. Ambiguous
guard activity fails closed. HTTP-only services answering on the same port need an
explicit scheme. No change to server-client transport or the wire format.

## D-218 · 2026-12-19 · Measure startup on the Chromium worker

**Decision.** Have the worker log startup time, viewport and resident memory before
signalling readiness. Reuse the browser PID verified at launch for the watchdog.
The session waits for readiness and reads the startup error, if any.

**Rationale and costs.** Reading memory also queries CDP for process IDs. Running
that query on the session thread violated Playwright ownership and could silently
leave the count based on old process IDs. A lock would still run the call on the
wrong thread. Readiness now includes the measurement. The existing thread-safe guard
interrupt remains available to the session, including during a blocked navigation.

## D-219 · 2026-12-19 · Dispatch immediately after the final target check

**Decision.** Use the same dispatch path for main-document and frame clicks and
the same expiry check for text focus (PROTOCOL.md 10.12). Take the history snapshot
before the live checks. Keep frame state checks and the inner-to-outer hit order.
After the final successful check, consult only local navigation, cancellation and
deadline state before starting input. Release CDP object groups after input or an
aborted attempt. The navigation count from before focus is available even when
focus throws. A navigation during focus prevents text entry.

**Rationale and costs.** A history query or frame cleanup after the last hit test
left extra time for the page to change. Checking expiry before that hit could allow
a late click. The ten-second limit applies to starting dispatch. Once started, a
mouse press still needs its release and focus still needs the prescribed rechecks.
Never retry input. A history change during validation may now be observed during
completion. Separate Chromium commands cannot make a hit test and input atomic.
Targets that start navigating during a check may now yield STALE more often.

**Evidence.** Deterministic tests record the command order and cover expiry during
the last check, cancellation and a focus exception during navigation.

## D-220 · 2026-12-19 · Verify viewport coverage on both sides of tile capture

**Evidence.** Two headed runs of the moving-page fixture exposed different
conditions. All four owners could already have moved at resolution, leaving
four safe placeholders and no later owner measurements. In another run an
image had 37 white rows at the top. Moving the viewport down 37 CSS pixels
immediately before the screenshot, while leaving the owners fixed, reproduced
the same image key. The exact sequence of scroll events on the original page
was not recorded.

**Decision.** Extend D-192. Read the live viewport and the owners together
in the isolated world immediately before and after each screenshot. Require
the viewport to contain the entire tile and a fixed layer to keep its scroll
position. Treat a clipped tile as unreachable and retain the placeholder path.
Count these checks even when all owners were rejected at resolution, since
viewport coverage is still measured. Preserve the existing time and tile bounds.

**Rationale and costs.** Checking only document coordinates misses scrolling
after the last scroll readback. A larger screenshot would break the capture
bounds. This approach uses the existing calls for tiles with live owners and
adds coverage checks for the others. A page that keeps scrolling may show
more placeholders. Changes that reverse between measurements can still escape
detection. The local regression checks exact pixels with a stable viewport
and rejection of just the clipped image when scrolled before or during capture.

**Host validation of D-216 through D-220.** The full local server suite passed
on shell and headed, each with 424 passes and six opt-in Xvfb tests skipped.
Separate sandbox checks passed for both. Both reported software compositing.
Secure loopback probes obtained no WebGPU adapter, including explicit fallback
and compatibility requests. This measures these builds on this host only.

## D-221 · 2026-12-19 · Diagnostics for bitmaps, background images and blank captures

**Decision.** Add three log-only diagnostics to every capture line, with no change to
the protocol, the Page or any image budget or document limit.
D1: the lines of captures other than a load (refresh, interaction, relayout) also give
the bitmaps by kind, reused and not captured, and the boxes clipped out, as the load
line already did.
D2: a census of boxes with a computed `background-image`: boxes, those in the viewport,
pseudo-elements, layers by kind (`url()`, `image-set()` in both spellings, gradients of
every form, other functions), boxes inside their own bitmap (replaced elements and form
controls), boxes clipped to their text, and boxes not drawn, split into bare boxes and
boxes with painted content of their own over them (text, child boxes, pseudo-elements;
each painting entry is checked against its nearest such ancestor). Element names come
from a fixed set; all other names are counted as "other" or "other pseudo". The visible
area not drawn is summed. Hidden, transparent and clipped-out boxes are not counted.
D3: captured bitmaps of at least 8 px on each side whose pixels have one colour, by kind,
and whether the element or an ancestor is translucent, has a non-zero transition
duration or names an animation. Two computed properties, `transition-duration` and
`animation-name`, are added to the snapshot for this.

**Privacy and bounds.** No URL, host, query, class name, identifier or text reaches the
log: counts, a fixed set of names, areas and times only. Layer kinds are read from the
computed value once per distinct value; quoted strings are skipped with a search for the
closing quote, so a long `data:` URL costs one search. The foreground check is one pass
over the layout entries with memoised ancestor lookups, run only when some background
image is not drawn. The flatness check is one Pillow extrema pass per captured box.

**Alternatives.** Logging the URLs or selectors of the boxes would identify the images
but would put page content into records kept on disk. A separate diagnostic channel
would add a control surface to the server. Checking overlap with content painted later
but not inside the box would need a comparison of every pair of boxes. Detecting blank
captures by comparing with an earlier capture would need retained pixels.

**Costs.** Measured on this host, both backends, medians: the snapshot with and without
the two properties differed within noise on pages of 21 to 43 elements (-4.7 % to +1.9 %)
and by 1.0 % to 2.6 % (2 to 6 ms of about 250 ms) on a stress page of 4,522 elements with
3,000 background-image boxes. The census took 0.1 to 0.2 ms on the fixtures and 29 ms on
the stress page (6.3 % of its conversion). The flatness check took 6 ms for 12 large
gallery images (0.3 %). A box hidden by unrelated content painted later is still counted
as not drawn; a flat bitmap may be a legitimately uniform image.

## D-222 · 2026-12-19 · Regression fixtures for tile grids and CSS background images

**Decision.** Add `server/tests/pages/bgimg.html` and browser tests that compare
Chromium's viewport screenshot with the conversion drawn on the host, tile by tile
(mean absolute difference), rather than bitmap counts or encodings. A 3x3 grid of
96 px tiles in a fixed dialog with an instruction and a Submit button, as `<img>` (F1),
`<div>`, `<button>` and `<label>` boxes with background images (F2 to F4), `<img>`
tiles whose opacity transition has not progressed (F5), `<canvas>` (F6), `<img>`
clipped by its container (F7), background images under an opaque caption bar, text on
the image, a translucent bar, child boxes, a gradient with text, `image-set()` and a
`::before` image (F8), and a census page of every D-221 case. Images come from the
test page server; no request leaves the host.

**Expectations.** F1, F6 and F7 match Chromium within 3 per channel on average; F5 is
blank in both and reported as nine flat, translucent bitmaps with transitions; F2 to F4
and the image areas of F8 differ by at least 40, the known gap of D-091, asserted as
such so that a rendering of background images must change these tests deliberately.
Text, bars and child boxes of F8 are drawn natively once.

**Host evidence.** Both backends gave identical per-tile results. The full server suite
passed on shell and headed with D-221 and these fixtures (440 tests, 434 passes and six
opt-in skips each).

## D-223 · 2026-12-19 · CSS background images of bare boxes as bitmaps (phase 1)

**Decision.** Implement phase 1 of `docs/d/BG-IMAGES.md`, strategy B. A box with a computed
`background-image` (any layer kind) gets a `DRAW_IMAGE` of Chromium's pixels at its own paint
order, after its `RECT`, when no layout entry painted at or after it overlaps its visible box.
That covers its own content and any unrelated element, since a crop holds everything painted
there. Entries are counted after the converter's own visibility and clip state, so text clipped
to nothing and invisible children do not exclude a box. Entries of another viewport-fixed layer
are not counted, because they are faded while the box's tiles are taken. Equal paint orders count
as overlapping. Excluded: boxes with content over them, overlapped boxes,
`background-attachment: fixed` (one more snapshot property), root and body backgrounds, frame
hosts, boxes under 4 px on a side after clipping, and documents without paint orders. Boxes that
are their own bitmap and backgrounds clipped to text are unchanged. Every exclusion is counted
by reason in the log.

**Bounds, priority, budgets.** At most 256 background bitmaps and 1,500,000 px per document,
top to bottom. They may also make the capture visit at most four viewport heights that no other
bitmap needs. All three bounds are applied before any screenshot is taken. Background bitmaps
are planned after every other bitmap, and `MAX_PAGE_SHARE` applies. The client's negotiated
budgets and the document limits stay authoritative. A background refused by them, or not
captured or not verified, draws nothing: no placeholder, no `DRAW_IMAGE`, the box's colour as
before. Identical crops share one content key, as for every bitmap. No protocol change.

**Rationale and alternatives.** Drawing a crop under natively drawn content would paint text
twice on the client, whose fonts differ from Chromium's, and translucent children are blended
over white. Drawing whole boxes as pixels (strategy D) turns text into pixels. Both are left to
later phases. The capture bound was added after measuring: the count and pixel caps alone allowed
one screenshot tile per box on a long page.

**Measured costs** (host, both backends equal within noise, Win32 RGB555 session emulation with
the 0.5-A client's announced budget):

| Page | Drawn | Images | Smallest encoded | Decoded | Display records added | Conversion |
|---|---|---|---|---|---|---|
| F2 grid, 9 tiles | 9 | 9 | 21.9 KB | 166 KB | 9 | +107 ms |
| 300 identical small boxes | 256 | 5 | 4.4 KB | 12 KB | 256 (+17 KB) | +350 ms |
| 8 boxes of 600x400 | 6 (pixel cap) | 6 | 99 KB | 2.88 MB | 6 | +690 ms |
| 3,000-box stress page | 165 (capture cap) | 23 | 10.4 KB | 110 KB | 165 | +620 ms |
| gallery without backgrounds | 0 | 0 | 0 | 0 | 0 | within noise |

On a refresh, every background image was already held by the session; only the display records
are sent again. The cost is the capture of tiles that no other bitmap needed, about 100 ms each,
then verification and encoding. Pages without background images pay nothing measurable.

## D-224 · 2026-12-19 · A legibility fill for gradients under text

**Decision.** A box left out of the background bitmaps (D-223) because its own content is over
it, whose background image is a single gradient with every stop written as `rgb()` or `rgba()`,
is filled with the mean of its stops. Each stop is first blended over the colour the client shows
behind the box: the nearest filled box, blended over white as the RECTs are, else the document's
background. Only text standing directly on the box counts, meaning its nearest box with a colour
or a background image is this box. The fill is used only when the worst contrast ratio of that text
against what the client shows today is below 4.5 and the fill raises it by 0.5 at least. The box's
own RECT takes the fill (its borders stay); otherwise one RECT is added at the box's paint order.
Counted by reason: filled, adequate, no gain, no text on it, not one gradient, unparsed (another
colour space). A switch turns it off for tests and measurements.

**Not covered, and why.** `url()` and `image-set()` images and several layers: their colours are
known only from pixels. Pixels would need a screenshot of a box that phase 1 does not capture
(an extra capture pass), or decoding the page's image files on the server (untrusted input to a
decoder the server does not use today). Both are excluded by the requirements of this change. The
mean of the stops ignores their positions and the gradient's geometry. Contrast is computed from
the mean, not from the darkest or lightest part under each glyph, so the fill can improve the
measured worst case and still leave some text hard to read. It never replaces a colour that already
gives 4.5 or more, nor one the fill would not improve by 0.5.

**Costs.** Measured on this host, both backends: 0.1 to 0.2 ms on the fixtures, 27 to 32 ms on a
stress page with 1,500 candidates (about 3 % of its conversion). No capture, no image, no protocol
change; at most one RECT per filled box.

## D-225 · 2026-12-19 · Label activation for checkboxes, radio buttons and buttons

**Decision.** A `<label>` whose control is a checkbox, a radio button or a button (`<button>`,
`<input type=submit|button|reset|image>`) has a region of its control's kind and flags over the
label's own boxes, in the main document and in the frames shown (D-214). Many pages hide the
control and show only the label, often a picture; until now such a label had no region and the
user could not act on it. The region's target is the label; the control rides along with it in the
server's target table only (no protocol change).

**Association.** In a frame, the scan reads the browser's own `label.control`. In the main
document the converter predicts it from the DOM snapshot with HTML's rule: `for=` names the first
element with that id in the label's own tree (the document, or the shadow tree its host holds),
which must be labelable; without `for=`, the first labelable descendant in the same tree, read over
at most 256 nodes. Either way, before the click the live `label.control` must still be the control
the region was made for: a prediction that was wrong, or a page that changed, gives STALE, never a
click on something else.

**Checks before the click.** Both phases of the click check (D-200), and every level of a frame
chain, check the label and its control together: the label is a label, its `label.control` is the
same control, still of the region's kind; a disabled or inert control or label gives REFUSED. The
hit test must find the label or an element inside it, and no other interactive element (a link, a
form control, another label, a frame, an editable or role-bearing element) between that element
and the label, other than the control itself: STALE otherwise. Then the user's click is dispatched
once, at its own point, as for any region; the browser performs the label's activation itself.
The interaction is never dispatched twice or replayed (D-207).

**Kept.** A label of a disabled control (attribute or disabled fieldset) has no region, even with
`cursor: pointer`. A label of a text field, a select or nothing keeps the earlier rules (a role or
`cursor: pointer`). Controls inside a label keep their own regions, above the label's (they paint
after it). Elements with `opacity: 0` still get no region of their own: an invisible control is
reached only through a visible label that is its own. Script-only click handlers are deferred.

**Diagnostics.** Per capture, counters only (log): labels, labels with regions by kind, labels
without one by reason (no control, other control, disabled control, control not eligible, subtree
over the cap), checkboxes, radio buttons and buttons nobody can see (hidden, opacity 0, at most
4 px²), and the controls of labels with regions that cannot be seen; for the main document and for
the frames, which report the browser's own association.

**Invisible controls not reached by a label.** Left for a separate, constrained design: giving
regions to transparent elements would let a page put an invisible control over something else
the user believes they are clicking.

## D-226 · 2026-12-19 · The sandbox's own reason when its init exits while being identified

**Decision.** When the private X server's sandbox reports its init and the init is gone, or
another process, at the identity check after the pidfd was taken, the start is refused as before;
the reason reported is now the sandbox's own when it has exited meanwhile (its exit status and last
error line, as for the checks before the pidfd), else the identity message. A guard that refused at
once and was reaped by bwrap in that interval was reported as "the sandbox's init changed while it
was being identified", which hid the guard's reason; a test saw this once in a full run.

**Kept.** Fail closed: every path still raises and leaves nothing behind; the parent, start-time
and pidfd checks are unchanged; no signal by bare pid. Tests: the guard's refusal with a delay
after pidfd_open (fails without this change), and a sandbox still running whose init's start time
differs at the second reading (refused with the identity message).

## D-227 · 2026-12-19 · Diagnostic: drawn pictures without a region, and why

**Decision.** A log-only diagnostic for the pictures a user may try to click that have no region:
a click the client receives outside every region is never sent, so such a click leaves no trace
on the server. With INTERACTION, after each conversion (`browsing/noregion.py`):

- from the snapshot, every drawn picture (image, SVG, canvas, video, CSS background, small masked
  icon) at least 12 px a side whose centre lies in no region, counted by kind and by one reason:
  pointer-events none, inert, aria-disabled, disabled, a kind whose region lies elsewhere, a role
  without an action, a tabindex alone, an inline handler attribute alone, or no signal at all; with
  the share of the picture that regions cover, the regions inside it, its clipping and whether it
  lies outside the viewport;
- after the answer was posted, for the 12 largest, through CDP: the browser's hit test at the
  picture's centre (the element, something inside it, an ancestor, another element over it, or
  outside the viewport) and the click, mouse button, pointer button and touch listeners of the
  element, its ancestors, the document and the window (`DOMDebugger.getEventListeners` on the
  page's own objects), reported as the nearest place a listener sits and the event classes found.

**Bounds.** 512 pictures examined, 8 described per line, 12 checked live, 32 ancestors, 0.25 s and
160 CDP calls for the live part, at most 3 live parts per page load and once per set of pictures,
never while another request waits; its time and calls are logged.

**Privacy.** Counts, reasons from fixed sets, element names, roles and cursor keywords as bounded
tokens, sizes and positions only: never text, values, URLs, ids, classes or script locations.

**Not changed.** No region, no click and no protocol message changes. The live part reads only:
it runs no page script, does not scroll and dispatches nothing. A listener on an ancestor, the
document or the window shows that delegation is possible, not that the picture acts (pages listen
there for many reasons); the diagnostic is evidence for a later design of script-only click
targets, which stays deferred.

## D-228 · 2026-12-19 · Bounded capture recovery for frames that change while their pixels are taken

**Problem.** A frame whose visible state changes between its scan and the end of its pixel
capture loses all its regions (D-214, PROTOCOL.md 9.5.1 Coherence). After a click that starts a
short animation inside a frame (a tile that fades and is replaced), the refresh sent had no
regions in that frame, and nothing captured it again: the late recapture (10.13) is only for new
page loads. The user was left with a picture and nothing to click.

**Decision.** After an interaction's dispatch, when a frame that would have regions was left out
for that reason, the worker captures the whole page again (`Worker.frame_recovery`):

- at most 2 more captures per request, each after a 0.15 s wait, within one budget of 1 s
  counted from the end of the first capture, captures and conversions included: an attempt starts
  only if the last capture's duration plus the wait still fits, and only before the request's
  deadline less the capture reserve;
- one recovery per request: its state belongs to the request, so a second capture of the same
  request (D-207's recovery, a recapture because the page moved) starts none and the attempts do
  not multiply;
- a frame still changing when the recovery ends is remembered for the page load: later requests do
  not wait for it (a continuously animated frame costs one bounded recovery per page load, not one
  per click); it may be recovered again once a capture reads it unchanged;
- the recovery stops when the page load changes (the request's result is then what D-207 and step
  6 make of it), when the request is abandoned, and when its frames are gone.

**Kept.** Nothing is dispatched again: only the capture is repeated. D-214's checks are
unchanged: regions are sent only for frames read unchanged around their pixels; when the frames do
not settle, the last capture is sent as it is, with their regions left out. One result and one
document per request (the earlier captures are discarded, as for a recapture because the page
moved). Only interactions recover; loads and late recaptures do not.

**Whole page, not only the affected frames.** A frame's image is cut from the page's own pixels
and its regions are placed at the main document's paint order, clip and frame box from the same
snapshot; mixing a newer frame capture into an older document would break that consistency. The
recovery is therefore started only by the frames concerned, and repeats the whole capture.

**Diagnostics.** Log lines "frame recovery (D-228)": each attempt, then the outcome (read
unchanged, frames gone, or still changing with the reason: attempts, time budget, deadline,
request abandoned, another page load), the captures added and the latency added; the session's
counters (captures, recovered, exhausted, skipped, total latency added).

## D-229 · 2026-12-19 · Frame recovery waits for the frames to hold still before capturing

**Context.** In a manual session on the headed backend, D-228 recovered 12 of 17 frame changes
and gave up on 5. All 5 were frames whose animation lasted longer than D-228's budget of 1 s: two
captures 0.15 s apart, each about 0.35 s, read the frame still changing both times. The regions
of the frame were then left out, and later clicks of the same page load were not recovered.

**Decision.** D-228 is kept, with these changes (`Worker.frame_recovery`, `Worker.frame_settle`):

- Before each additional capture, the digests of the frames that changed (the visible state that
  D-214 reads) are read every 0.1 s. The capture starts once each of them has been read unchanged
  twice in a row, that is, has held still for 0.2 s. A frame that can no longer be read counts as
  still, so the capture finds it gone or navigated.
- Only the frames that changed and would have regions are read, never the main document or other
  frames, and nothing in the page is changed.
- The budget is 2.5 s from the end of the first capture. It covers the readings, the waits, the
  captures and the conversions. A reading is taken only while one more capture would still fit
  before that end, and before the request's deadline less the capture reserve.
- At most 2 additional captures, as before. A second capture is taken only if the frames
  changed again during the first.
- When some frames hold still and others do not by the end of the budget, one last capture is
  taken while there is room. The frames that held still get their regions, and the others are
  left out.
- A frame still changing at the end is remembered for the page load, as in D-228. Later requests
  neither read it nor wait for it.

**Kept.** D-228's guarantees are kept:

- Nothing is dispatched again.
- There is one recovery per request.
- Each request has one result and one document.
- D-214's check after each capture is unchanged, and D-207 is unchanged.
- The recovery stops on a stop, a new page load or the deadline. When stability cannot be
  established, the last capture is sent with the unstable frames' regions left out.

**Alternatives.**

- Raising D-228's budget and number of attempts: each capture costs about 0.35 s and repeats the
  whole page, while one reading of a frame's digest costs a few milliseconds.
- Waiting for every animation in the page: the main document and unrelated frames would add
  latency to every click.
- Capturing only the changed frame and merging it into the older document: rejected in D-228,
  because paint order, clip and frame box come from one snapshot.

**Costs.** A recovered click now waits at least 0.2 s of quiet before its capture, where D-228
waited a fixed 0.15 s. A frame that never holds still costs up to 2.5 s once per page load,
instead of about 1 s. Holding still for 0.2 s does not prove that an animation has ended: a pause
longer than that is followed by a capture that reads the frame changed, and then by the second
attempt.

**Diagnostics.** Log lines "frame recovery (D-229)":

- each attempt, with the time waited and how many of the frames held still;
- the outcome, with the captures and readings added and the latency added;
- the session's counters: captures, recovered, exhausted, skipped, readings and total latency
  added.

**Evidence.**

- `server/tests/test_frame_recovery.py`, on a fake clock: a frame already still, a 1.8 s change,
  continuous change, one frame still beside one that is not, only changed frames read, a frame
  gone while read, attempts, budget, slow captures, deadline, abandonment while reading, one
  recovery per request, and page loads.
- The same file, on local pages on both backends: a 1.8 s change in a same-origin and a
  cross-origin frame is recovered by one capture within 2.5 s. The D-228 cases also pass:
  temporary, delayed replacement, continuous, nested, two frames, frame removed, navigation and
  deadline. User input is counted by the page exactly once.

## D-230 · 2026-12-20 · Frames are exempt from the half-page bitmap rule

**Context.** `MAX_PAGE_SHARE` (0.5) refuses to capture any box that covers more than half the
page's area. D-212 applied it to frame bitmaps as to `<img>`. In a manual session on the headed
backend, a 388 × 568 challenge frame was sent as an UNAVAILABLE placeholder whenever the client's
window made the page smaller than twice its area. At a height of 630 px this happened at 695 px wide
or less, and the frame was shown at 711 px or more, although it fit on screen either way.

**Decision.** `MAX_PAGE_SHARE` no longer applies to frame bitmaps (`bitmaps.py`
`BitmapPlan.request`). The following still apply to them:

- `FRAME_MAX` and `FRAME_PX_MAX` per document;
- the client's negotiated image limits (C1, the planner's budget, `max_encoded` and `max_decoded`);
- the C3 limit per document;
- clipping, and the viewport tiles of D-191 C2;
- planning after every other bitmap;
- D-214's checks for regions inside frames.

Every other kind is unchanged: an `<img>` over half the page is still an UNAVAILABLE placeholder
(D-146), and the other kinds are still not drawn.

**Rationale.** The rule exists so that no element's box becomes a capture of the whole page. A
frame is one element, and what it shows is its own document. On a small page, a frame larger than
half of it is ordinary: a dialog, a challenge, a page that is one embedded document. The frame caps
already bound the pixels and the time spent on frames.

**Alternatives.**

- A higher threshold for frames: arbitrary, and the same failure at smaller windows.
- Comparing with the viewport instead of the page: the same failure on short pages.
- Capturing only the visible part: changes the capture policy for one kind.

**Costs.** A page that is mostly one frame now costs one frame bitmap, up to `FRAME_PX_MAX`,
where it used to cost a placeholder.

**Evidence.** `server/tests/test_frame_share.py`, on both backends, with the page exactly the
viewport:

- A frame one row below and one row above half the page, at 320 × 240, 512 × 384, 640 × 480 and
  800 × 600, is shown in every case.
- An `<img>` of the same sizes is shown below the threshold and refused above it.
- A frame over `FRAME_PX_MAX` is still a placeholder.
- A client budget too small for the frame still prevents it from being shown.
- A frame filling the whole viewport is shown.
- At 320 × 240 and 640 × 480, a frame above the old threshold keeps its regions inside, and a
  click there reaches its element once.

`test_frames.test_over_page_share` now expects the frame to be shown.


## D-231 · 2026-12-20 · Any capture that reads a frame unchanged makes it recoverable again

**Context.** D-228 marks a frame that kept changing through a recovery, so that later
interactions of the same page load do not spend the recovery budget on it again. The mark was
cleared only when an interaction's capture read the frame unchanged. In a manual session on the
headed backend, a challenge frame outlasted the 2.5 s budget once. A relayout then read it
unchanged and showed its regions again, but the mark stayed. Each later click that changed the
frame for a moment was answered without a recovery and without the frame's regions, so the frame
could be used only after another relayout.

**Decision.** `Worker.frame_recovery` updates the mark for every capture of the page load with
frames shown: a load's, a relayout's, a refresh's, a late recapture's or an interaction's. A frame
any of them reads unchanged is recoverable again. A capture other than an interaction's only
updates the mark: it reads no digests and starts no recovery. Clearing the mark that way is logged
as `frame recovery (D-231)`.

**Rationale.** The mark records that the frame was moving the last time it was looked at. Any
capture that reads its visible state unchanged contradicts that, whatever asked for the capture.

**Alternatives.**

- Expiring the mark after a fixed time: a guess at how long a page animates.
- Removing the mark: a frame that never stops changing would cost every interaction the whole
  budget.

**Costs.** None outside interactions. An interaction on a frame cleared that way may spend up to
the recovery budget again, as for any frame that is not marked.

**Evidence.** `server/tests/test_frame_recovery.py`, on both backends:

- `test_marker_cleared_by_any_capture` (fake clock): a relayout's capture clears the mark without
  reading digests; a capture that reads the frame changing keeps it; another page load forgets it
  without a note.
- `test_relayout_makes_recoverable_again` (`frec-settle.html`): a frame that keeps changing loses
  its regions after a click; it holds still later; a relayout reads it unchanged and its regions
  are back; the next click that makes it change for 0.8 s is recovered. Without the change, that
  click is answered with "no recovery", as in the manual session.

## D-232 · 2026-12-20 · Automatic refresh after an interaction (protocol 0.5, §10.13.2)

**Context.** After a click inside a frame, the frame can keep changing for seconds. D-214 leaves
out the regions of a frame that changed while its pixels were taken. D-228 and D-229 wait up to
2.5 s inside the request. In a manual session a challenge frame changed for 6 to 12 s, so the
client showed a frame without regions until the user resized the window to get a new capture.
Before this decision §10.13 let the server send an unrequested refresh only once, after a page
load.

**Decision.**

- **Protocol.** §10.13 becomes "Late recapture and automatic refresh". §10.13.2 is added to
  protocol 0.5 as a server-processing rule; the wire format is unchanged.
  - After an INTERACTION_RESULT with REFRESHED or NO_CHANGE, the server may send at most two
    SAME_PAGE refresh documents for that interaction.
  - Each one's BEGIN_DOCUMENT is sent within 15 s of the result.
  - Each one requires the same page load, a visible change, and TEXT_INPUT regions identical
    to the document shown.
  - The second requires a further change after the first.
  - Cancellation and "Begun" are as in §10.13.1. The server dispatches no input.
  - None is sent while a §10.13.1 recapture is planned, and none after STALE, REFUSED,
    SUPERSEDED, FAILED or NAVIGATED.
- **Trigger (worker, `settle_plan`).** It applies only with INTERACTION and `--frames show`.
  - Watched: frames that the interaction's last capture left without regions because they
    changed (D-214), provided they had regions in the document shown or contain the click's
    target.
  - Also watched, for 3 s: the click's own frames that the capture read unchanged, so that a
    change starting late is caught.
  - At most 4 frames per watch and 3 watches per page load.
  - A frame whose watch ended while it still changed is not watched again until a capture reads
    it unchanged (as D-231).
- **Watch (worker, `settle_watch`, soft job).** It runs only while the worker is idle. The
  session submits each turn and the worker yields as soon as another job is queued.
  - Readings: one digest per watched frame every 0.1 s, then every 0.25 s after 3 s.
  - A frame holds still after 0.3 s of unchanged readings.
  - A frame that has changed for 3 s without holding still no longer holds back the others.
  - When the frames hold still, one light capture (at most 4 captures per watch). It is
    discarded when the capture was incomplete, the frames moved during it, the page load
    changed, or a TEXT_INPUT region (target, action, flags, value) differs from the document
    shown.
  - It is sent as a refresh only when it differs from the document shown. Otherwise the
    reading continues.
  - The watch ends after 2 refreshes, when no watched frame is left, or at the end of the
    window.
- **Session (`browse.py`).** The watch starts when the result has been sent; its origin is that
  moment. Every request in `CANCELS_RECAPTURE` cancels it. A refresh is presented like a
  §10.13.1 recapture: `present(same_page=True, restore=True)`, with the session's next
  revision, after the result, and only if its generation is current and it is begun within 15 s.
- **Log.** The log has `settle watch (D-232)` lines: planned, not planned, and ended (why,
  refreshes, captures, readings, server CPU, session counters). It also has `automatic refresh
  (D-232)` lines: sent (revision, time after the result), cancelled, and not sent. No text or
  URLs are logged.

**Rationale.**

- **Why an amendment of 0.5.** The rule says *when* a server may send a document whose meaning
  §9.1 and §10.12 already define. It changes the meaning of no message, field or value, so §6.2
  does not require a minor version. The client obligations are those every 0.5 client already
  has for the §10.13.1 refresh.
- **The released 0.5-A client handles it unchanged:**
  - its decoder accepts a SAME_PAGE document that answers no request, as long as its revision
    increases;
  - a result must name the latest completed document, and the server sends the refresh only
    after the result;
  - RESTORE keeps local scrolling;
  - an open text entry whose field is unchanged is kept with the new revision;
  - a click that crosses a begun refresh is answered STALE, and the user retries.
- **Two refreshes.** An animation can pause longer than the quiet window in the middle: one
  refresh would leave the intermediate picture on the client. Two cover the common fade-out,
  load, fade-in sequence, and the bound stays small.
- **Text fields.** Text fields that differ from the document shown block the refresh. A refresh
  that changed one would close and reopen an entry the user may be typing in, or overwrite what
  the client shows as the field's value.
- **Nothing site-specific.** The trigger is the frame's own change after the user's click.
  Unrelated animated frames are not watched: frames that had no regions and are not on the
  click's chain are left alone.

**Alternatives.**

- A negotiated feature or protocol 0.6: the released client would not offer it, and with exact
  version matching it would refuse a 0.6 server. The user would gain nothing without a client
  rebuild.
- Waiting longer inside the request (a longer D-229 budget): the result, and with it the whole
  session, would be held for seconds; the client cannot be told the click was received.
- One refresh with a longer quiet window (1 s): slower for every interaction and still wrong
  for a pause longer than the window.
- General live updates (any change, any time): needs client opt-in and rate limits; left to a
  later protocol version.

**Costs.**

- At most 15 s of readings per interaction while the worker is idle.
- At most 4 captures and 2 documents per interaction.
- A click that crosses a refresh being sent is answered STALE (§10.13 Begun) and has to be
  repeated.
- 0.5-A clears its "loading" indicator at the end of any document, so a refresh that ends while
  a click is outstanding clears it early. This is cosmetic.
- A frame that changes without end costs one 15 s watch per page load, until a capture reads it
  unchanged.

**Evidence.**

- `server/tests/test_settle.py`, on both backends:
  - `SettleLogic` (19 tests, fake clock) covers:
    - a delayed change, two changes, and no third refresh;
    - a late start, a change after the arming time, and a continuous change;
    - a continuous frame that does not hold back another frame, and an unrelated frame;
    - a changed text field, and the document shown being the client's;
    - preemption, resumption and cancellation;
    - a frame that is gone, and a change during the capture;
    - no room left in the window, and the capture and plan bounds.
  - `SettleFrames` (8 tests) uses `settle.html`, whose buttons inside a frame change it after a
    trusted click with fixed timelines. The figures below are from the headed run:
    - a change that outlasts the in-request recovery (4 s): one refresh, 1.6 s after the
      result;
    - a change that starts 1.5 s after the click, after the result: one refresh, 4.1 s after
      the result;
    - two changes: refreshes 0.9 s and 4.7 s after the result;
    - a change after the arming time: none;
    - a text field changed by the page: none ("a text field differs");
    - no change: none;
    - a frame that never stops changing: no capture. The watch expired after 14.5 s with 76
      readings (201 ms) and 52 ms of server CPU.
    - Each refresh capture took 118 to 137 ms.
  - `SettleSession` (2 tests) runs through `browse.py` and the reference checker, with 0
    problems:
    - the refresh is the document after the result's, with SAME_PAGE and SCROLL_TO RESTORE,
      sent 1.5 to 1.6 s after the result; 5.0 KB against 5.8 KB for the result's document;
    - a RESIZE right after the result cancels the watch, and the relayout is the only document.
- Regression set (181 tests): `test_settle` plus the frame, interaction, stale, navigation,
  deadline, scroll, dispatch and conversion modules. OK on the shell backend (591 s) and on the
  headed backend (612 s).
  - The first run found that the worker's new watch attribute hid its watchdog method: the
    watchdog thread never ran, and `test_deadline` hung. The attribute was renamed before
    anything was committed.
- Released 0.5-A decoder, on the host:
  - `libsplitweb` `make test` passed.
  - The byte streams the server sent in `SettleSession`, recorded with `check.py --record` on
    both backends, were fed through `sw_describe_session` in three ways: whole, byte by byte,
    and in random pieces. All three gave identical output, with 0 problems: a REFRESHED result
    for revision 2, then the SAME_PAGE refresh, revision 3.
  - The same stream with the result moved after the refresh is rejected: "revision 2 is not the
    latest completed document (3)".
  - That confirms the ordering rule the server follows.
- The behaviour of 0.5-A's interface with an open text entry, local scrolling and a click that
  crosses a refresh comes from source review of the released revision (`ia.c`, `doc.c`,
  `interact.c`). The physical run on the P233 follows.
- Physical client (2026-12-22): the released 0.5-A executable, unchanged, on the P233 (Windows 98,
  64 MB), against a separate headed server with frames shown and the late recapture at its
  default, on the local `settle*.html` fixtures. No resize, reload or other action by the user.
  - A first job loaded the fixtures by an address without a scheme, which the server opens as
    https: every load failed and nothing could be clicked. The job tool was at fault; no result
    of it is counted.
  - Job 2:
    - a change that outlasts the in-request recovery: one refresh, 1.5 s after the result;
    - two changes: refreshes 1.0 s and 4.7 s after the result;
    - a change that starts late: one refresh, 4.1 s after the result;
    - a second click during the watch: the watch was cancelled, and the second click was
      answered and then refreshed 3.0 s after its result;
    - the page counted each click exactly once;
    - an entry dialog open on a text field when a refresh arrived stayed open: it was not
      closed, reopened or marked as changed.
    - Because of that, the test script, which cannot go on while a dialog it left open stays
      open, ended at its watchdog. That is a limit of the test mode, not of the client.
  - Job 3: all checks passed, with 0 failures:
    - a text field changed by the page: no refresh, and the field shown kept its value;
    - a RESIZE 0.5 s after the result: the watch was cancelled, and the relayout was the only
      document;
    - scrolled by 30 px: the refresh came 4.9 s after the click, the animation having ended
      4 s after it, and the scroll position stayed at 30 px;
    - a frame that never stops changing: no refresh, and the watch expired at 14.5 s;
    - a text entered 0.4 s after a result while that click's watch ran: the watch was
      cancelled, and the text was answered REFRESHED with the field showing it;
    - one CLICK or INPUT_TEXT reached the server per action;
    - revisions were in order, and the client reported no protocol error;
    - at exit, 0 bytes of the client's heap and 0 GDI objects were live.
  - Cost, measured on the server host for the server and its browser together: 11.3 % of a CPU
    core during a 14 s watch, against 9.9 % for the same animation without a watch. The extra
    1.4 % includes the server thread's 47 ms. The refresh document was 5.0 KB. The scope's
    memory peaked at 349 MiB. The client received 54.7 KB in the whole of job 3.
  - Host checks: Chromium and its X server stayed in the job's scope (575 scans, no violation),
    nothing was left after the stop, the ports were freed, and the live server was not touched.

## D-233 · 2026-12-20 · The per-page-load watch limit counts only watches that ended with frames still changing

**Context.** D-232 allowed at most 3 settle watches per page load and counted every watch it
planned. In a manual session on the headed backend, an image challenge was clicked tile after
tile. The next click cancelled each watch within about a second, at a cost of 10 to 30 ms of server
CPU. The first three clicks used up the limit. From the fourth click on, every click logged
"not planned, 3 watches in this page load already". Three tiles that changed for longer than the
in-request recovery were then left without regions, and the user had to resize the window. Once,
on a new page load, a watch sent the tile 6 s after the result, as intended.

**Decision.** `Worker.settle_plan` still refuses a watch once `SETTLE_PER_LOAD` (3) watches of
the page load have ended, but only watches that ended with frames still changing at the end of the
window count. `settle_end` counts them. A watch the client cancels, or one that ends because
nothing changed, after its refreshes, or for any other reason, does not count. The log line is now
`settle watch (D-233): not planned, 3 watches in this page load ended with frames still changing`.

**Rationale.** The limit exists to bound the cost of frames that never hold still. Each such
watch costs about 15 s of readings, and those frames are also kept from being watched again until a
capture reads them unchanged (D-231, D-232). A watch that a click cancels, or that finds nothing to
do, costs a few readings. There is at most one per interaction, so its cost follows the user's own
clicks.

**Alternatives.**

- A higher count: it only moves the point at which a long challenge stops being refreshed.
- A per-page-load budget of readings or CPU time: bounded in the same way, but harder to explain in
  the log, for no gain over counting the costly case.

**Costs.** A page load where the user clicks often can run one short watch per click. It never
runs more than one at a time, and only while the worker is idle.

**Evidence.**

- `test_settle.SettleLogic.test_many_clicks_in_one_page_load` (fake clock): 12 clicks in one page
  load, each watch cancelled or ended with nothing changed; all 12 are watched. Without the change
  the test fails at click 4, as in the manual session.
- `test_plan_bounds` now shows that three watches that end with frames still changing stop a
  fourth, and that a new page load starts again.
- Regression set (182 tests, as for D-232 plus the new test): OK on the shell backend (591 s) and
  on the headed backend (610 s).
- Manual session on the headed backend, released 0.5-A client on the physical P233, the same kind
  of image challenge:
  - 15 interactions: 13 REFRESHED and 2 NAVIGATED; no STALE, no internal errors, no watchdog.
  - 12 watches were planned and none was refused.
  - 10 tiles were left without regions after the in-request recovery. Each one was sent again
    by an automatic refresh 5.96 to 6.01 s after its result, with no resize.
  - Each watch cost 21 to 143 ms of server CPU.
  - The operator confirmed that the images updated by themselves.

## D-234 · 2026-12-22 · Third-party record corrected; the headed backend's browser is an open nonconformity, not an exception

**Context.** A licensing review of the server (2026-12-19, repeated on 2026-12-22) found
`THIRD_PARTY.md` inaccurate for the browsers. It listed both Playwright downloads as "Chromium …
BSD-3-Clause". They are Google's builds: chrome-headless-shell and Chrome for Testing, whose `ABOUT`
files name Google Chrome and Google's terms. Chrome for Testing also contains the Widevine module,
whose license is explicitly non-free. The record also lacked bubblewrap, Playwright Core, Node.js,
Playwright's FFmpeg build, and the native libraries bundled in the Pillow and NumPy wheels. It
still described the client runtime as never released, although release 0.5-A was published.
`docs/RUNNING.md` did not repeat Chromium's own security guidance on these builds.

**Decision.**

- `THIRD_PARTY.md` identifies each server dependency as installed, including the components
  bundled inside other packages. A new section separates what Splitweb redistributes (the
  repository and the 0.5-A client package) from external runtime dependencies, which the operator
  installs. A new "Browser builds" section records two open items and the AVC patent notice:
  - B1: the license of chrome-headless-shell is unresolved;
  - B2: Chrome for Testing and its Widevine module do not meet the policy.
- B2 is an open nonconformity, not an exception to the free-software policy. It stays confined to
  the optional, experimental headed backend, and it is to be resolved by the choice of a
  production browser. No package, image or service may include that archive.
- The AVC notice is quoted from Google's terms and read conservatively. Uses with remuneration are
  outside it. Personal use is within it. Non-remunerated organisational use and the
  licensed-provider condition are not treated as settled.
- The review's result is recorded as "no confirmed violations identified within the audited
  scope", with the open items listed.
- `docs/RUNNING.md` 5.2 quotes the Chrome Security FAQ on Chrome for Testing and
  chrome-headless-shell and states what it means for a browsing server. 5.9 and `README.md` point
  to it.

**Rationale.** What the project redistributes and what it depends on carry different
obligations, and the record has to say which is which. Recording B2 as an open item keeps the
policy intact while the headed backend remains useful for testing. A permanent exception would
decide the production-browser question before it has been investigated.

**Alternatives.**

- An exception for browser executables the operator installs: rejected at this stage.
- Removing the headed backend until a compliant browser is chosen: it would lose the compatibility
  measurements D-204 relies on, and it would gain nothing while nothing is redistributed.

**Costs.** None in code. The headed backend keeps a documented nonconformity until the browser
decision.

**Evidence.** Local checks on the development host on 2026-12-22, all on local pages:
- both builds answer "probably" to `canPlayType` for H.264 and AAC;
- `requestMediaKeySystemAccess("com.widevine.alpha")` succeeds in Chrome for Testing and fails in
  the headless shell;
- the wheels' license files and SBOMs;
- the SPDX license list of 2026-11-25 for the OSI flags.

## D-235 · 2026-12-23 · System browser for production; Debian stable is the reference deployment

**Status.** Accepted, with the amendments included below. Phases 0 to 2 of `docs/d/SYSTEM-BROWSER.md` are
authorized; the deployment itself is not yet accepted. Amended by D-241 (personal mode; Debian is the reference, not a
requirement), D-242 (Google Chrome, where the user provides and selects it) and D-243 (two version floors).

**Context.** The server runs the builds Playwright downloads. They do not update themselves, Chromium's
security FAQ limits them to trusted content, and their licensing is open (D-234, B1 and B2). For
159.0.8154.6, 525 CVEs were announced for desktop up to 159.0.8154.112. For 303 of them, the commits naming
the bug were found only after that build, within the revision ranges examined; for 219 they were found
before it. This does not prove that no equivalent fix is present under another identifier, and no exploit
was tested. Debian builds `chromium-headless-shell` and `chromium` from one source package in `main` and
updates both by security upload.

**Decision.**
- Production uses a browser installed and updated by the operating system: the *system* browser source.
  Debian stable is the reference deployment, first qualified in a virtual machine.
- `chromium-headless-shell` is the preferred backend; `chromium`, headed on the private X server
  (D-206), is the preferred headed backend.
- Playwright's builds remain the *pinned* source, for deterministic regression tests. The network guard limits
  it to local test pages, without an override.
- Playwright and CDP remain. The Playwright driver stays pinned exactly; the system browser does not.
- The core depends on no distribution. It needs an absolute executable path, system ownership and
  observable behaviour. Package queries and support dates belong to optional distribution profiles.
- A system browser is accepted by a floor version and by automatic checks, not by an exact version. A new
  major version is qualified at startup. There is no upper bound that would hold back an update.
- Failures of a security boundary stop the server or refuse the session. There is no fallback to the
  pinned source, to another backend or to an older browser.
- A known update may stay uninstalled for at most 7 days; new sessions are then refused. The record survives
  restarts, superseding releases and stale package lists, and ends only with the installation.
- After an update, new sessions use the new browser once it passes. Running sessions may keep the previous
  one for up to 24 hours and change at the next safe top-level navigation. Submissions are never repeated,
  interactions never interrupted, and pending input never discarded silently.
- Upstream versions (reported through CDP) and distribution package versions are compared separately.
- Widevine must be absent in the system source. The free-software policy is unchanged.

**Alternatives.**
- An exact version pin for the system browser: each weekly security upload would stop the server.
- Accepting any version unchecked: Playwright guarantees only its own build.
- Google Chrome Stable: maintained, but proprietary and with Widevine.
- Newer Playwright builds in production: still not updated between releases; B1 and B2 stay open.
- Debian packages on another distribution: unsupported mixing.
- A container first: nested namespaces and a masked `/proc` complicate both sandboxes; may follow later.
- Chromium's setuid sandbox helper: an extra setuid program, and the renderer check requires user namespaces.

**Costs.** On a host without a maintained Chromium the server serves only test pages. The system browser
changes under the server, so failures can appear without a Splitweb change. Debian follows Extended Stable, behind Playwright's pin. The Debian shell used about 7.5 MiB more private
memory per session than the pinned shell in the recorded probe. Replacing a browser in a session loses
its cookies. Debian builds with `is_cfi=false`, so that mitigation is absent.

**Consequences.** On acceptance of the deployment, B1 and B2 close for production only; both stay recorded
for the test builds. D-216's version check is split into driver, pinned browser and system browser rules;
its argument inventory is unchanged.

## D-236 · 2026-12-23 · WebRTC is limited under both names of the switch

**Context.** D-092 starts every browser with `--force-webrtc-ip-handling-policy=disable_non_proxied_udp`, so
that WebRTC cannot send UDP around the network guard. Only the headless shell reads that name. The full
Chromium build reads `--webrtc-ip-handling-policy` and ignores the other. On the headed backend (D-204,
D-206) a page could therefore make the browser send STUN and TURN packets by UDP to any address the server
reaches, private ones included. Chrome for Testing 159 and a distribution's Chromium 156 both did so in a
local test; the headless shell did not. The existing guard test counted TCP connections only. The
qualification checks written for D-235 found it.

**Decision.** The network guard passes the policy under both names, on both backends. A test counts the UDP
packets that reach a local socket, and the system browser's qualification repeats it at every start.

**Consequences.** With both switches no packet arrived, on the three builds tested. The published release 0.5-A
is affected where its optional `--browser headed` is used; its default, the headless shell, is not. A page
could learn the server's public address and send connection checks to UDP services in its network. Until a
corrected release exists, users of 0.5-A should not browse untrusted sites with the headed backend.
*Release 0.5-B corrects this and D-240's defect (`docs/RELEASE-NOTES-0.5-B.md`).*

The network guard also admits IPv6 only in the global unicast range, 2000::/3, without 6to4 and Teredo; a NAT64 address
is judged by the IPv4 address inside. Ranges on which Python versions differ are named.

## D-237 · 2026-12-23 · New sessions need security package lists less than 7 days old

**Context.** D-235 refuses new sessions when a known update has been outstanding for 7 days. An update is known
only from the package lists. If their refresh stopped, no update was ever seen, and the server only warned: a
browser could stay in service without limit.

**Status.** Accepted; holds for managed mode. D-241 sets other limits for personal mode.

**Decision.** With a package profile, new sessions and the server's start are refused when the newest security lists
seen were signed 7 days ago or longer, or when none were ever seen. The limit is fixed.
- The age counts from the date in the security suite's signed index. The package manager checked the signature, unless root
  marked the source as trusted without one.
- An index counts only if it names itself as the distribution's security archive and if that same source's list names every
  package of the browser, for this architecture. Another source with fresh lists does not hide that these are old.
- The newest date seen and its age are kept in the update record and follow its rules: the larger of what the wall clock
  and the boot clock say. Lists that disappear, or older ones put back, do not lower the age.
- Lists dated more than an hour after the system clock's time refuse the browser, because the clock is then wrong.
- A warning starts at 3 days, or as soon as the lists cannot be used.
- Open sessions continue. A refresh that brings newer lists ends the refusal without a restart.

**Alternatives.**
- The time of the last refresh (file times, the package manager's success stamp): both are renewed when a mirror
  serves the same old lists again.
- A setting for the limit: nothing asked for one. Lower values risk refusals between two signatures of the archive.
- The same rule for the generic profile: it has no lists, so the rule would end that profile. It keeps its warning, and
  the operator is responsible for updates there. The reference deployment does not use it.

**Costs.** A computer that was off for a week refuses sessions until its lists are refreshed. A wall clock that was
ahead and is then corrected leaves too high an age until newer lists arrive: early refusal, never a late one. An
update record written before this decision is kept, and the lists' age starts with the next look.

## D-238 · 2026-12-23 · The tests prove which browser they run

**Context.** The suites are to run on the system browser as well (`docs/d/SYSTEM-BROWSER.md`, section 10). A setting that is
misspelled, or a browser that is refused, must not lead to a run on the pinned build that looks like a pass. In addition, three
test modules failed at times on a busy computer.

**Decision.**
- `SPLITWEB_TEST_SOURCE` (`pinned`, `system`), `SPLITWEB_TEST_BROWSER` and, for the system source, `SPLITWEB_TEST_BROWSER_CONFIG`
  choose the browser. Wrong, unknown or incomplete settings end the run, and so does a system browser
  that cannot be found or whose updates are overdue. If its qualification fails, every test that needs a browser fails.
- With the system source the tests take the browser from the same code as a session: cleaned environment, updates, qualification.
- After every launch, in the tests' process and in each server they start, the process's own executable and command line, the
  backend and the network policy are compared with the request. A difference is an error. These launches are recorded, and each
  run ends with lines that name them. The qualification's own launches, in a separate process, are in the log only.
- Every test module that can start a browser imports these checks, so that it cannot be run by itself without them; a test
  looks for modules that do not.
- The network policy is always the one for local pages.
- Tests about Playwright's own build are skipped with the system source, with that reason.
- Tests do not measure the computer's speed. Time limits of the product are tested with a clock of the test's own; the tests of
  real pages get limits that only a fault reaches. Host-wide X11 connections, which other programs open, are compared only by the
  tests of a real X server.

**Alternatives.**
- A default configuration for the system source: it would guess the profile, and hide which file was used.
- Trusting `Browser.system`: it is what the launcher believes, not what runs.
- Repeating failed tests: it hides real faults.

## D-239 · 2026-12-23 · System browser: decisions for phases 3 to 5

**Status.** Accepted. Since D-241 the virtual machine, the service and the operating system's network containment belong to
the reference platform and to managed mode; they are no condition for personal mode.

**Context.** D-235 left open the platform's approval, the browser's own requests, forms not yet submitted at the 24-hour limit, and
how much the network guard alone may carry. D-236 showed that a browser option can fail without a message.

**Decision.**
- Debian stable is the reference platform, in a virtual machine with a dynamically allocated disk
  (`docs/d/SYSTEM-BROWSER-VM.md`). Creating it needs a separate approval, after the host's checks.
- An open session may keep a replaced browser for 24 hours, as in D-235. What happens then to a form that was not submitted
  is decided in phase 5.
- Phase 4 adds network containment by the operating system. It does not depend on the guard, the browser's options or its proxy.
- No domains are blocked wholesale. What a browser asks for on its own is measured first, and each request is judged by itself.

**Alternatives.**
- Blocking the browser vendor's domains in the guard: would also break sign-in and services that pages use, and mixes content
  decisions into a security boundary.
- The guard as the only layer: one failed option then opens the private network, as in D-236.

## D-240 · 2026-12-23 · The network guard refuses this computer's own addresses and networks

**Context.** The guard (D-092) refused destinations by range: private, loopback and other special addresses. A public
address was accepted even when it was the server's own, as on a rented server or with global IPv6 at home. A site
sees that address, can answer its own name with it, and the connection then stays inside the computer: services that
listen on all addresses were in reach of a page, although a router or an outside firewall protects them. Devices in the same
network with public addresses were in reach as well. Found by an independent review; no use of it is known.

**Decision.** Before each connection the guard reads the kernel's routes. Whatever its range, it refuses an address
- that is local to the computer;
- in a network that the computer reaches without a router, over an interface where devices find each other (Ethernet, Wi-Fi, bridges);
- in the network of the computer's own address on a tunnel, such as a VPN's.
If the routes cannot be read, the connection is refused. An IPv4 address inside a mapped or NAT64 address is judged in its place.

**Alternatives.**
- Comparing with a list of addresses read at the start: addresses change while the server runs, IPv6 ones daily.
- Every network routed into a tunnel: a VPN that carries all traffic, or a long list of public networks, would then stop
  normal browsing.

**Limits.** The guard cannot know, and an operator has to protect by a firewall or by passwords:
- the router's own public address, which some routers answer from inside;
- other networks of the same site that lie behind a router, and those behind a VPN, that use public addresses;
- the computer around a container or virtual machine in which the server runs: its public address is not local there;
- a NAT64 prefix that a network has chosen for itself.
- a directly attached network whose route names the computer's own address as its router, or that is reached over an interface
  without ARP other than by the computer's own address there: old or unusual configurations.

Two rare configurations lose public sites, because their routes do not name a router: nexthop objects with
`net.ipv4.nexthop_compat_mode` set to 0, and the whole internet routed directly to an Ethernet interface in two halves.
Independent containment by the operating system (D-239) will cover those that an operator can name.

## D-241 · 2026-12-23 · Portable server directory; personal and managed modes

**Context.** The server must run on the computer that a user already has. A dedicated machine, a virtual machine or another
operating system must not be a condition. D-235 to D-239 described one deployment only: Debian, with a service account.

**Decision.**
- The server is distributed for Linux as a portable directory: a relocatable CPython, the unmodified wheels of the pinned
  dependencies, the source files in their present layout, and a launcher.
- The first form is a small archive with the project's own files only. On its first start it fetches the interpreter and the
  wheels from their publishers and checks each against a SHA-256 in the archive. A complete archive for use without a
  network is deferred, and with it the question of redistributing OpenSSL inside CPython and Node.js.
- Two modes, stated in the browser configuration:

| | Personal | Managed |
|---|---|---|
| For | an ordinary desktop account | a dedicated account, service or machine |
| Sessions at once, by default | 1 | as today |
| Server files | may belong to the user | belong to root |
| Package lists without refresh (D-237) | warning from 7 days, refusal from 30, where they can be read | refusal from 7 days |
| Known update not installed (D-235) | refusal from 7 days | the same |
| System service, containment by the operating system (D-239) | not required | required on acceptance |

- The mode changes nothing else. The browser's sandbox, its isolation, the launch checks, qualification, temporary profiles, the
  ownership of the browser's files and the network guard are the same in both.
- Debian stays the reference platform. Its validation is no condition for a release in personal mode.

**Alternatives.** Full comparison in the project's records; in short:
- PyInstaller and Nuitka: no interpreter to start the qualification with, no source files for its key, and a library path that
  `clean_environment()` refuses. Changes in security code for no gain to the user.
- One file (onefile, AppImage): another path at each start, so a full qualification each time, or a weaker identity.
- Distribution packages: one build per distribution; possible later from the same directory.

**Costs in personal mode**, to be stated in the user's documentation:
- A profile without package data (generic) cannot tell that an update is pending. Only the version floors (D-243) and the age of the
  executable then speak, and an old copy of the server knows old floors only.
- With package data, lists that nobody refreshes can hide a pending update for up to 30 days.
- The network guard is the only layer that protects the local network. If it fails, as in D-236, none is behind it.
- Code that escapes the browser's sandbox runs as the user, and can change the server's files as well as the user's own.

## D-242 · 2026-12-23 · Browsers provided by the operator; Google Chrome as an option

**Context.** Ubuntu ships Chromium as a Snap only, which is outside the design (D-235). D-235 excluded Google Chrome because it is
proprietary and contains Widevine. A standard Ubuntu desktop then has no browser that the server accepts. The licence policy
did not distinguish what the project depends on or distributes from what users have on their computers.

**Decision.**
- New category, *operator-provided program*: a program that the user installed for themselves, from its publisher and under its
  terms, and that the server only starts. The project does not distribute, mirror, download or install it, does not need it, and
  states its licence. The licence rules for dependencies do not apply to it. It is named one by one, by a decision.
- Google Chrome is the first. It is used only where the user selects it explicitly. Its presence alone selects nothing.
- Chromium stays preferred and is the reference implementation. No function may exist for Chrome only.
- Every check of D-235 holds for Chrome: ownership, launch arguments, mapped code, sandbox, temporary profile, environment, network
  guard, qualification. One result differs: Widevine is reported, not refused, for this browser only. The server does not use it.
- Chrome's own requests to its publisher are measured and documented before it is offered.

**Alternatives.**
- A third-party Chromium archive on Ubuntu: works, but the project would recommend a publisher that it cannot vouch for.
- Playwright's builds: not updated between releases, and limited to test pages (D-235).
- Any installed browser: Edge and Brave number their versions differently, so the floors say nothing about them.

**Consequences.** This amends D-235, which rejected Chrome and required that Widevine be absent. B1 and B2 (Playwright's downloads)
are unchanged. Chrome is not supported until its profile exists and stage 1 (`docs/d/PORTABLE-TRIALS.md`) has passed.

## D-243 · 2026-12-23 · A security floor and a recommended floor for browser versions

**Context.** D-235 has one floor for each maintained major version. Distributions publish a fixed version days after its release. On
2026-12-23 the floor for 159 was already refusing Fedora's current stable package.

**Decision.** Each maintained major has two floors, each with the reason and date in the code.
- **Security floor**, absolute: below it a browser is refused, with no grace period and no setting to lower it.
- **Recommended floor**: below it there is a warning for 7 days from its publication, then refusal. The date is part of the data, so
  the refusal also comes in a copy that is not updated.
- A new upstream release normally raises the recommended floor. It raises the security floor at once when its publisher reports that a
  fixed defect is being exploited, or when the project finds that older versions break one of its boundaries.
- Single versions can be rejected explicitly. That is absolute too.
- A failed check of a security boundary is never subject to a grace period. Majors without support stay refused.

**Alternatives.** One floor with a general grace period: it would also delay the refusal of versions known to be attacked. No floor: a
profile without package data would then accept any age.

**Costs.** Up to 7 days in which a browser with published, not known to be exploited, defects is accepted. Each floor needs a
judgement when it is raised. A copy of the server knows only the floors it was published with.

## D-244 · 2026-12-23 · New headless is evaluated again, for deployment reasons

**Context.** D-204 rejected the full Chromium build in its headless mode (its configuration B), because it brought no gain in compatibility
over the headless shell. That comparison assumed a headless shell. Most distributions and Google Chrome have none. The headed
backend needs Xvfb and bubblewrap, and bubblewrap needs an AppArmor profile that Ubuntu 24.04 ships only as an extra.

**Decision.** Configuration B is evaluated experimentally, for deployment portability and fewer system packages. Compatibility with sites is
not its justification. Whether it becomes a backend, and whether in the first release, is decided after stage 1 has
measured compatibility, security and resources (`docs/d/PORTABLE-TRIALS.md`). Until then the launch policy keeps refusing it.

## D-245 · 2026-12-23 · New headless is a supported backend of the first portable release

**Context.** D-244 left the decision to the experiments. Chrome 159, 161 and 162 passed every boundary check in new headless mode under one fixed rule for the
switches that the browser adds. The suite passed, and the local test pages looked the same as in the headed backend. On Ubuntu 24.04 the headed backend does not start, because of
the system's `libxcb` (`docs/d/PORTABLE-TRIALS.md`, section 9).

**Decision.**
- New headless, `headless` in the configuration, becomes the third backend with the first portable release. This replaces the rejection of configuration B in D-204.
- The headless shell and the headed backend stay.
- For ordinary desktop users with a qualified full browser, new headless is the preferred backend.
- The browser is chosen explicitly. If the chosen browser or backend cannot be used, the server says so and stops; it never takes another one silently.
- The display workaround that served to measure the headed backend on Ubuntu 24.04 is not a supported configuration.

**Alternatives.** Headed only: needs an administrator's step and still does not work on Ubuntu 24.04. New headless only: would drop backends that are in use and tested.

**Costs.** The browser names itself `HeadlessChrome`, as the headless shell does; some sites treat it differently, and the server does not hide it. One more backend in every
full test run.

## D-246 · 2026-12-23 · Widevine in a Google Chrome that the operator installed

**Context.** Chrome contains Widevine, and D-242 reports it without refusing. The experiments showed that Chrome loads the module into its processes at every start,
before any page, and that a page can use it. When in use it ran in a process of its own, inside Chrome's sandbox.

**Decision.**
- Its presence is accepted in a Google Chrome that the operator installed and selected explicitly.
- SplitWeb neither distributes Widevine nor needs it.
- A session is not ended because a page loads the module.
- The documentation and the checks distinguish the module's presence, its loading, protected playback, and a real violation of a security boundary. Only the last one ends a session.
- Whether Chrome's own setting can turn protected content off in the temporary profile is investigated. The policy proposed on that basis is in `docs/d/PORTABLE-PLAN.md`,
  section 2, and needs its own approval.

**Alternatives.** Ending the session when the module is loaded: would end every session, and is no answer to a violation. Hiding the module's files: changes what Chrome's
package installed. Refusing Chrome: leaves ordinary Ubuntu desktops without a browser.

**Costs.** A closed-source component can process data from pages. The user's documentation states this.

## D-247 · 2026-12-23 · Administrative browser policies are respected, never overridden

**Context.** A policy file that an administrator writes takes effect in a running browser after about 5 seconds and can lead it around the network guard. This was measured with
Chrome; Chromium has the same mechanism with its own directory.

**Decision.** The server never changes, hides or outvotes an administrative policy. A browser whose policies are incompatible with the server's boundaries is not used, and
a policy that arrives during a session is detected and handled safely. The design, the remaining exposure and possible containment are proposed in
`docs/d/PORTABLE-PLAN.md`, section 3.

**Alternatives.** Checking at the start only: leaves the running session open. Hiding the policy directory from the browser: overrides the administrator.

**Costs.** On a computer that an organisation manages, the server may refuse the browser or end a session.

## D-248 · 2026-12-23 · A server release does not expire by its age

**Context.** The plan of the portable release proposed that a copy without package data warns 30 days after its own build date and refuses after 60. Long use without
maintenance matters to this project: its users keep old computers running for years, and nobody can promise releases at fixed intervals.

**Decision.**
- The server never refuses to work because of its own age alone, in either mode. There is no expiry date and no hidden equivalent of one.
- It warns, at the start and in the log: when its own release is old, and when it cannot learn whether the browser has an update.
- Four states are kept apart, in the code and in the messages:

| State | Reaction |
|---|---|
| This server release is old | warning |
| Nothing is known about updates of the browser (no package data, source missing or switched off) | warning |
| A known update of the browser is not installed | as in D-235 and D-241: refusal from 7 days |
| The browser is below a floor, rejected by version, of a major without support, or failed a check | refusal, as in D-235 and D-243 |

- Floors, the rule for known updates, integrity checks, qualification and the sandbox requirements stay as they are.
- The project takes on no duty to publish at intervals only to keep existing installations working.

**Alternatives.** An expiry with an override: users would learn to override warnings about security. A longer period: the same end, later.

**Costs.** An old copy knows only the floors that it was published with, and accepts a browser that newer data would refuse. The warning says so. What protects such an
installation is mainly that the browser itself is kept up to date.

## D-249 · 2026-12-23 · Protected content is switched off through the browser's own setting

**Context.** D-246 accepts Widevine in the operator's Chrome. Chrome has one preference that hides it from pages, and its settings page is the only supported way to change
it. Stage 0 (`docs/d/PORTABLE-TRIALS.md`, section 10) changed it there in 20 of 20 starts, and isolated contexts, cross-site frames and popups all followed.

**Decision.**
- For Google Chrome the server switches protected content off in each session's temporary profile, before the first page of the client.
- If that fails, for whatever reason, the browser works as usual and the log says so. It is a reduction of attack surface, not a boundary.
- That the module is present, loaded or used never ends a session.

**Alternatives.** Leaving it on: more code reachable by pages, for playback that the client cannot show. A header added to each response: works around one setting by
rewriting all traffic.

**Costs.** About 0.4 s per browser start. The settings page is not a documented interface, so a later Chrome may need another way; until then the fallback applies.

## D-250 · 2026-12-23 · Browsers with administrative policies are refused; the watch is no security boundary

**Context.** D-247 left the design open. The plan had counted on the 5 seconds that Chrome waits before it applies a changed policy file. The source shows that this wait is
conditional, and stage 0 measured direct connections 2 to 10 ms after the triggering event in four situations (`docs/d/PORTABLE-TRIALS.md`, 10.2).

**Decision.**
- The first release refuses a browser for which any administrative policy or enrolment token exists, without judging what it says.
- During a session the policy directories are watched by kernel notification, set up before the browser starts, and by a look once per second for what notification does not
  report. The first change ends the browser at once; the explanation follows.
- No text, test or design treats Chrome's wait as protection. The watch shortens the exposure; it does not exclude it. The documentation states what remains.
- Landlock counts as defence in depth. It restricts TCP ports, not addresses, and on current kernels not UDP.

**Alternatives.** A look once per second only: let connections through in every run of the unfavourable case. A list of harmless policies: possible later.

**Costs.** An administrator's harmless policy also refuses the browser. A policy that arrives while the server stands still is effective until it runs again.

## D-251 · 2026-12-24 · Frame recovery decides about its last capture before a reading, not after it

**Context.** When some frames hold still and others do not, D-229 takes one last capture near the end of the 2.5 s. The loop read the frames as long as the capture still
fitted *before* the reading. The reading itself takes time (on local test pages typically 5 ms, up to 33 ms under load), so the last one could use up the room, and the
capture was dropped. The frames that had held still were then also marked as frames that keep changing, for the whole page load. Adding the length of the previous reading to the condition
makes this rarer but leaves 0.4 to 2.9 % in the simulation, because the next reading may be longer.

**Decision.**
- As soon as a frame holds still there is a capture to lose. From then on another reading starts only if a reserve for it fits as well: 0.1 s, or twice the longer of the last
  two readings if that is more. Otherwise the capture is taken at once.
- While no frame holds still there is nothing to lose, and nothing is reserved.
- No capture starts unless its estimated time fits before the end, also when all the frames hold still.
- If a reading stalls beyond the reserve, the capture is given up as before, but only for this request.
- Marked as frames that keep changing are only those that were seen to: between two readings, or during a second capture. Not marked are frames that held still too late, or that were
  read too few times to tell; the log names both. That holds once: if the next recovery that cannot tell meets the frame again, it is marked, whatever other frames did in between. A request that was abandoned
  decides nothing, whatever it had seen until then.
- The budget, the deadline, the number of captures and the comparison of the frame's state before and after each capture (D-214) are unchanged.

**Alternatives.** Reserving the previous reading's length only: see above. Reserving twice the longest reading of the whole recovery: one slow reading at the start would end the recovery
early (found by the review). A longer budget or a capture past its end: weakens the bound on the answer's delay. Interrupting a reading: the browser's answer would still
arrive later, on the same connection. Relaxing the test: hides the defect.

**Costs.** With normal readings the last capture is taken up to about 0.2 s earlier, after slow ones earlier still. A frame that would have come to rest just then is left to the automatic refresh (D-232). A
page that blocks its own thread at the right moment can make each click wait for the budget; that was so before.

**Verification.** A simulated clock over 6,000 combinations of the moment of rest, the cost and the readings' length up to the reserve, with and without a frame that never rests: the capture is
taken exactly when a reading showed the frame at rest with the time left for it, and none ends past the budget. The previous code fails the same test. On real pages under load the previous
code failed 7 of 32 runs of the existing test, the corrected code none of 64. The assertions of the existing tests are unchanged.

## D-252 · 2026-12-24 · Playwright 1.66.1; Chromium's fullscreen protection stays on

**Context.** Playwright 1.65.3 contains Node.js 26.14.0, for which security fixes exist (26.15.0). 1.66.1 brings Node.js 26.15.1 and new pinned test builds, 161.0.8219.4.
Comparing the two drivers' default arguments showed two differences:

| New in 1.66.1 | Judgement |
|---|---|
| `SuppressFullscreenFromUnfocusedView` among the disabled features. Upstream reason: fullscreen should work with emulated focus | **left at Chromium's default.** It is one of Chromium's protections, and the old driver did not touch it. On both backends a click entered fullscreen in the page and in a cross-origin frame, with and without it |
| `--optimization-guide-performance-class=8`: skips a benchmark for models on the device | kept; it only saves work |

**Decision.**
- The pins, the reviewed argument list and `THIRD_PARTY.md` change together. The other Python dependencies keep their versions; Playwright's FFmpeg build is the same file.
- The floors for system browsers stay as they are; the new pinned build says nothing about them. No major counts as qualified in advance with the new driver.
- The tests take the pinned version from the launch policy, so an upgrade cannot leave an old number behind in them.

**Integrity.** The wheel has the SHA-256 published on PyPI. The browser archives, taken from Playwright's server, have the MD5 that Google's storage publishes for the same
files. That is a comparison of two sources, not a signature; Google publishes none for these archives. At
run time the check of the pinned source compares version numbers only, as before; it opens local test pages only. For a system browser the qualification's key covers every file of the driver.

**Alternatives.** Staying on 1.65.3 until the portable release: keeps the old Node.js and moves the review into a larger change. Accepting the driver's list as it is: switches a
protection off for no gain here.

**Costs.** The pinned builds are in new directories. Where AppArmor restricts user namespaces, the operator must put the new path into the profile (RUNNING.md 5.2).

## D-253 · 2026-12-24 · Personal mode: what is unknown warns, what is known refuses

**Context.** D-241 refused a browser when the package lists had not been refreshed for 30 days, while D-248 only warns when there are no lists at all. The stricter treatment of
the better-informed case made no sense.

**Decision,** for personal mode; it replaces the 30-day refusal of D-241:
- Package lists that are missing, switched off or old produce a warning, whatever their age.
- These refusals stay: a known update not installed for 7 days, a version below the security floor, a version below the recommended floor after its 7 days.
- A known update stays known until the installed version includes it. Missing or older lists, a restart of the server or of the computer, and a changed clock neither remove the
  record nor start its 7 days again.
- An old release of the server warns from six months on (D-248), at the start and in the log. It has no expiry, needs no request over the network, and forces no update.
- Managed mode is unchanged: new sessions need lists less than 7 days old (D-237).

**Alternatives.** Refusing for missing lists too: would stop computers whose lists are off for a harmless reason, such as an upgrade of Ubuntu.

**Costs.** A computer whose lists are never refreshed runs an old browser for as long as it stays above the floors. The warning at each start is the only remedy.

## D-254 · 2026-12-24 · Landlock as an optional extra layer in the first portable release

**Context.** Stage 0 found that Landlock works with Chrome and AppArmor on Ubuntu 24.04, and what it does not stop (`docs/d/PORTABLE-TRIALS.md`, section 10).

**Decision.**
- The first release uses it where the kernel offers it. The interface version is asked at run time, never derived from the kernel's or the distribution's version.
- Without it, or if it cannot be applied, the server works as usual. The log and `check_browser.py` state the version found and the protections really applied.
- The documentation lists for each interface version what is restricted and what is not: rules know ports, not addresses; UDP only from version 10.
- It is defence in depth only. No other check, refusal, sandbox requirement or rule of the network guard is relaxed or skipped because of it.

**Alternatives.** Making it a condition: excludes supported systems for a layer that is no boundary. Leaving it for later: gives up a tested protection for the case that the
proxy is lost.

**Costs.** One more small program in the browser's start, and results that differ between kernels.

## D-255 · 2026-12-24 · Pixels of protected video never leave the browser

**Context.** D-249 switches protected content off, but goes on normally where that fails. A page could then play protected video, and its decrypted picture could be sent
over the local network. The video element itself is only one way: the server cuts all bitmaps out of screenshots.

**Decision.**
- A video with media keys, or one that has reported encrypted data, becomes a placeholder.
- Its area is kept out of **every** bitmap: images, half-page bitmaps, frame bitmaps, backgrounds behind other elements, the headed backend's pictures, and refreshes. This happens
  at one place, on the decoded screenshot, before anything is cut out of it; not in each capture path.
- The state is read before and after the screenshot. If media keys appear in between, that screenshot is discarded.
- If a frame cannot be examined, its area is treated as protected, but only when protected content could not be switched off.
- The rest of the page is unaffected, and no session ends because of it.

**Alternatives.** A check in each capture path: one forgotten path is enough to fail. Relying on the browser to deliver black pictures: not documented for software decoding.

**Costs.** Controls or text drawn over such a video are covered as well. Copies that a page draws into a canvas have to be examined in stage 2.

## D-256 · 2026-12-24 · Tests and scripts have a home directory of their own, checked by code

**Context.** One trial script wrote a file into the tester's real home directory (`docs/d/PORTABLE-TRIALS.md`, 9.5). The rule against it existed as text only. The next work adds code that
stores choices, records and a menu entry in a home directory.

**Decision.**
- Importing the package `tests`, and starting any script that launches a server or a browser, first gives the process new, empty, temporary `HOME` and XDG directories
  (`server/tests/ownhome.py`). Everything the tests start inherits them.
- The run is refused if one of them is the account's real home, also through a link, contains it, or is one of its state, data, configuration or cache directories. The real home comes from the
  user database, not from `HOME`. A server started by the tests makes the same check.
- At the end the places where Splitweb would store something in the real home are compared with the state before; a difference fails the run.
- Playwright's builds are the one thing taken from the real home, through a link and for reading only.

**Alternatives.** A read-only mount of the home directory: stronger, used in addition for the project's own runs, but not possible on every system. Passing a directory to each test: one forgotten
place is enough.

**Costs.** A personal font configuration in the home directory no longer applies to test runs.

## D-257 · 2026-12-24 · New headless as a third backend; the launch rule also reads the browser's own command line

**Context.** D-245 made new headless the preferred backend of the portable release. In this mode the browser adds switches to its own command line. Chromium shows them in `/proc`, Google Chrome
does not (`docs/d/PORTABLE-TRIALS.md`, 9.5), so a rule that reads `/proc` only would not see what Google Chrome added.

**Decision.**
- Backend `headless`: the full browser in new headless mode, without an X server, with the same built environment as the headed backend and no display variables.
- The exact comparison of D-216 is made twice: on the process's command line, and on the line that the browser reports of itself. Switches that a mode adds are listed one by one, with their
  exact value and at most once each. For the headless shell three additions were found that way; they are listed for the inner line only.
- Switches from the browser's own settings page (`chrome://flags`) refuse the start.
- `shell` stays the default of the configuration file, so existing configurations behave as before. The portable server's own start prefers `headless`.

**Alternatives.** Accepting any addition in this mode: `--no-sandbox` would pass as well. Reading the reported line only: it comes from the process that is being checked.

**Costs.** A browser update that adds another switch is refused until the list has been reviewed.

## D-258 · 2026-12-24 · Update state in both modes: one table of floors, recorded dates, Google's archive

**Context.** D-243, D-248 and D-253 say what is refused and what only warns. Some details were open until the implementation.

**Decision.**
- `launch_policy.py` holds one table: security floor and recommended floor of each major, each with its date and reason, and versions rejected one by one. A test checks its form.
- `mode` in the configuration file is `managed` unless it says `personal`, so an existing configuration keeps the stricter rules. Personal mode serves one client at a time by default.
- A client that comes when all places are taken waits up to half a second, and up to 5 s while an earlier session is closing. Closing a browser takes about half a second, so a client that was
  restarted would otherwise be told that the server is busy.
- The age of a recommended floor follows the rule for updates: once its date has come, the age is recorded, and it grows on when the clock goes back.
- Lists signed later than the time the clock shows mean a wrong clock. Managed mode refuses, personal mode warns. The ages of known updates do not depend on it.
- A record of updates that is damaged still refuses in both modes: it may have held a known update. So does a clock that is behind the recorded time after a restart of the computer.
- A version counts as an update only from an index that names the archive's publisher as its origin, for this computer's architecture. Another publisher's version could never be installed and would refuse the
  browser for ever. An index that is there and cannot be read hides nothing: its versions count.
- Profile `chrome`: only the package `google-chrome-stable`, only at `/opt/google/chrome/chrome`, on any distribution with Debian packages. Its update state comes from lists whose index says
  that it is Google's stable archive. The generic profile refuses this path and names the profile to use.

**Alternatives.** `personal` as the default: would relax existing installations silently.

**Costs.** Google Chrome installed from an RPM package is not supported: there is no reader for its package lists.

## D-259 · 2026-12-24 · No OpenGL in any backend, so that the GPU process keeps its sandbox

**Context.** The new check of all child processes (D-260) found the GPU process of Chromium 156 without its system-call filter whenever the browser runs headless. This holds for Debian 13's headless
shell, which is the default of the system source, and for new headless in Debian's and another distribution's build. Chromium starts a software OpenGL (SwiftShader) there. Its GPU process then
already has several threads when the filter should be set, so Chromium goes on without the filter and reports `sandboxed: false` for itself. The state is older than this stage; the checks until now
covered renderers only. The pinned test build 161 and all headed browsers were not affected.

**Decision.** `--use-gl=disabled` and `--disable-gpu` are required arguments of every backend. Pages have no WebGL anyway (D-216), and nothing else was drawn with OpenGL.

**Addition, same day.** With a window (headed backend) and under load, the GPU process of the pinned build 161 started without its filter in 5 of 134 starts: Chromium set it only after
other threads were running, and went on without it. Two of Chromium's own switches are therefore required too: `--gpu-sandbox-start-early` sets the filter before that, and
`--gpu-sandbox-failures-fatal=yes` ends the GPU process where it cannot be set, instead of going on. With both, none of 144 starts under the same load failed.

**Consequences.**
- With `--use-gl=disabled` and `--disable-gpu` the GPU process of all examined builds is sandboxed, and the browser's own report agrees: Debian 13's 156.0.8078.159 as shell, headless and headed, another
  distribution's 156.0.8078.149 headless, and the pinned 161 on all three backends.
- Chromium no longer adds `--use-angle` and `--use-gl` by itself. The exceptions for such additions are removed from the launch rule. Without this change the rule of D-257 would have refused
  Debian 13's shell; the pinned build, on which that rule was tested, does not add them.

**Alternatives.** Checking renderers only, as before: leaves the finding open. Listing the additions of 156: accepts a GPU process without its sandbox.

**Costs.** None known. The Chromium builds of the published releases still run the GPU process of 156 without the filter until this change reaches them.

## D-260 · 2026-12-24 · One thread watches policies and child processes of a running browser

**Context.** D-250 decided what the policy watch does. The plan (`docs/d/PORTABLE-PLAN.md` 2.3 and 3.2) also asks for a check of all child processes, not only renderers.

**Decision.**
- Each browser has one watching thread, set up before the browser starts. It waits for kernel notification on the policy directories and those above them, and looks at everything once per second.
  Any event on a file in these directories counts, also if the file is gone again. If the kernel refuses the notification, the browser does not start.
- The profile names the policy directories and the browser's name for the message. The generic profile cannot know which directory its browser reads, so any of the three known ones counts.
- Every process of the browser is examined at the start, before a page of the client, and then once per second: no switch that takes a protection away; the program is the browser's own, or a
  file that only root can change (logged once); renderers have the full sandbox; the GPU process and the services have a system-call filter and `no_new_privs`. A new process gets 2 seconds to
  enter its sandbox.
- Chromium runs its network, audio and video capture services without a sandbox on Linux by its own design. Another service of that kind is logged, not refused.
- The thread kills the processes first and explains afterwards. The client gets the protocol's fatal `ERROR` 6 (`SERVER_BUSY`), the only fatal code that describes a server that cannot serve.
  A session whose browser cannot start now gets the same error with the reason instead of a closed connection. Reasons with internal details go to the log only: a client reads the words about a managed
  computer, versions and updates, and otherwise that a safety check failed.
- The browser's own process is held by a kernel handle (pidfd), so it can be ended when the server can open nothing more, and never a stranger that got its number. Messages are logged from another thread.
- A process must have a system-call filter of its own, more than the browser process has: in a container or a service all have an inherited one.
- A helper program found right stays right when a package update replaces its file while it runs.
- A browser that does not answer is ended after 90 s at its start and after 10 s at its end; Playwright alone would wait without a limit.
- If the browser's own process ends by itself, what it left behind is ended too, by the numbers and start times seen before. So is anything that is left 5 s after an ordinary end.
- The process that hosts the protected-content module is checked like the others and logged once. It never ends a session (D-249).

**Alternatives.** Watching once for the whole server: one session's end would depend on another's thread. A new protocol error code: old clients would show it the same way, and the protocol would change
for a text. Refusing unknown services without a sandbox: a browser update could end every session although nothing was attacked.

**Costs.** About 7 ms of processor time per second and session on a desktop with several hundred processes, almost all of it for listing them. A server that stood still for more than 3 seconds loses its sessions, although nothing may have happened. A computer that sleeps does not
count as standing still, because the browser sleeps too.

## D-261 · 2026-12-24 · Landlock is applied by a small starter in the browser's place

**Context.** D-254 decided to use Landlock where the kernel offers it. A process can only restrict itself and what it starts, so something between the server and the browser has to do it.

**Decision.**
- System source only, on every backend. The driver starts a fixed shell script; that becomes a small Python program of the server, which restricts itself and then becomes the browser: same process number,
  same pipes, same arguments. Its three variables are removed before that, so the browser's environment stays the one that the server checks.
- From interface version 4: TCP connections only to the port of the browser's own network guard, no TCP port of its own. From version 6 also: no abstract Unix sockets and no signals to programs outside.
- The program tries a forbidden connection after the restriction. Only if the kernel refuses it, the protection is reported as applied. The log of each session and `check_browser.py` name
  the version and what is applied.
- If the starter cannot run, the kernel has no such interface, or the rules fail, the browser starts without them, with the reason in the log.
- All checks of the browser itself come after it and are unchanged.

**Alternatives.** Restricting the server's own thread before it starts the driver: needs no program, but binds that thread for good, so the next browser started from it could not reach its own guard. A
starter written in C: a binary to build, ship and review.

**Costs.** About 30 ms at each start. Where a system has Landlock's audit messages switched on, refused attempts appear in its log.

## D-262 · 2026-12-24 · Protected pictures: the module's own process decides, one camera paints

**Context.** D-255 left open how videos under protection are recognised, and what happens to copies in a canvas. Looking for videos with media keys in every frame costs a look into each document at
each screenshot, and it misses a video that the page never puts into its document.

**Decision.**
- Chrome's Widevine module decrypts in a process of its own on Linux. Protected pictures can exist only while that process exists, or on a page that it was used on. The server looks for it before and
  after each run of screenshots; the rest is needed only if it is found, until the next page load. The watch of D-260 reports a process that came and went between two captures, unless it lived
  less than the second between two looks. A browser that has no such module is never asked.
- Then every video, canvas and embedded frame of the page is painted over, in the decoded screenshot and before anything is cut out of it. Positions are read before and after each
  screenshot, without asking anything that the page's scripts can answer; if they changed, it is taken again once and then painted over completely. So is everything when a filter or a reflection on the way up can put pixels elsewhere.
- A bitmap that is painted over by half or more is not sent; the client shows a placeholder.
- If the process appears while screenshots are taken, or an element is added, they are thrown away and taken again once.
- One class takes all screenshots of the server. A test searches the source for any other way.
- Protected content is switched off (D-249) for every system browser that has the module, not for a browser's name. The wait is limited to 2 s.

**Alternatives.** Media keys read in every frame, as D-255 had it: more precise for ordinary canvases and frames on such pages, slower on every page, and blind to videos outside the document.

**Not covered.** A page that copies such a video into a canvas and shows that as an image file, or that uses keys which the page itself holds in the clear (Clear Key): these are not protected content in
this sense. Pictures that leave the video's box through a filter inside a closed component of the page, through an element with a prefixed name, or during a view transition.
All this matters only where switching off failed.

**Costs.** About 12 ms per capture in browsers with the module. While a page uses the module, its other canvases and frames are placeholders too. That state occurs only if switching off failed.

## D-263 · 2026-12-24 · Finding browsers, explaining restrictions, and the server's own integrity

**Context.** The plan (`docs/d/PORTABLE-PLAN.md` 5.3, 5.4 and 2.5) asks for a list of the browsers that a user could choose, for clear text when the system prevents the sandbox, for a warning when a
release is old (D-248, D-253), and for the runtime's files in the qualification key.

**Decision.**
- `check_browser.py --list` looks at fixed places: the distribution's Chromium (new headless, then headless shell), then Google Chrome. Those that need no administrator come first, those that cannot
  be used last, with the reason; Snap, Flatpak and other Chrome channels are named so that a user knows why they do not count. It shows the settings that would choose each one. Nothing is chosen or started.
- Whether AppArmor allows a program its sandbox is estimated from the profile files that everybody can read; which profiles are loaded is known to root only. The estimate orders the list and chooses the
  text after a failure. It never permits or refuses anything: only the qualification does.
- After a failed start of the browser, and only then, the text looks for a known restriction. It names the restriction, its purpose, ways without an administrator, the exact file for one program, what it permits, how to check it and how to
  remove it. For a setting of the whole kernel no command is given, because no narrow exception exists. A path with unusual characters gets no command either.
- Splitweb never runs a command that needs an administrator. A test searches the server's source for such programs.
- A published release knows its date. From 6 months on, the server warns at its start, and an idle server when the time comes. It never refuses because of its age. The source tree has no date.
- If Python belongs to this copy of the server, every file of it is part of the qualification key, and the qualification writes no caches when the server writes none. For another Python the program file
  and the installed packages count, as before.
- Widevine is reported, not refused, with the `chrome` profile only (D-242, D-249). In a distribution's Chromium it still fails the qualification.

**Alternatives.** Starting each browser to see if it works: slow, and it would run programs that nobody chose. Testing user namespaces with a small program: AppArmor decides by program, so the result
would say nothing about the browser. Offering to run the command through a password dialog: privileged changes must stay a person's own act.

**Costs.** The estimate can be wrong when a profile was edited and not loaded. The runtime's files add their identities (not their contents) to each start of a portable copy.

## D-264 · 2026-12-24 · What the server may change on a user's computer

**Context.** The portable edition is for people without administrator rights: unpack, start, select the network, connect the old computer. The rules for what the server may touch were spread
over several decisions, and one of them was not kept: Playwright's full builds ran with the user's own home directory and left cache and settings files there. The first acceptance test of this decision found that.

**Decision.**
- **Ordinary rights only.** The server refuses to run as root or with capabilities, whichever browser it uses. It never asks for higher rights and never runs a command that needs them.
- **Never changed by the server:** system directories, security policies, firewall, kernel settings, services, system-wide packages, the user's browser profiles. Reading them is allowed.
- **State stays with the program where practical.** `state_dir` may be given relative to the configuration file, so that a portable directory keeps its state when it is moved. The portable edition uses that for the
  choice of browser, the qualification and the records of updates. Exceptions: private temporary directories, which are removed after use, and a menu entry that the user asked for.
  This replaces the place that the plan named before (`~/.local/state/splitweb`), which stays the default for a checkout without that setting.
- **Every browser but the pinned headless shell gets a private, temporary home directory,** as the system source already did (D-235).
- **Browsers that need no administrator are offered first** (D-263). The user's explicit choice always counts, and nothing replaces it silently.
- **A step by an administrator is optional and exceptional.** The text for it names the restriction, its purpose, the reason, the exact change, its cost and scope, the check, the way back, and the way
  without an administrator. It is for one program, never for the whole system. The sandbox, the network guard and the other checks are never given up instead.
- Profiles for Playwright's own builds are a matter of development and regression tests, not of the portable edition.
- The README says all this next to the Quick start and does not promise a start without configuration on systems where the step is needed. These points are criteria for the portable release (`docs/d/PORTABLE-PLAN.md` 7.1).

**Alternatives.** Keeping the state in the home directory: it would survive the deletion of the portable directory, and a second copy would share it; but two places have to be removed, and a directory moved to
another computer would lose it. A helper that installs the profile after asking for a password: a privileged change must stay a person's own act.

**Costs.** A new version in a new directory does not know since when an update has been known; the days start again, once. The user can copy the `state` directory. Fonts that only the user installed are not
seen by the pinned full builds any more, as with the system source; the server's own fonts are installed system-wide.
