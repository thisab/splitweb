# CSS background images: rendering design (proposal, for review)

Status: phase 1 (§3) implemented 2026-12-19 (D-223), with one bound added after measurement: at
most four viewport heights of capture that no other bitmap needs (§3.5). Later phases (§4) are
not implemented. Originally a proposal of the same day. Evidence: D-221 (diagnostics),
D-222 (fixtures `server/tests/pages/bgimg.html`), and a host simulation of the strategies
below on those fixtures. The protocol does not change: every strategy uses `DRAW_IMAGE`
with Chromium's pixels, as `<img>`, `<svg>`, `<canvas>` and frames already do (D-096, D-212).

## 1. Problem

The converter draws a box's background colour and borders but never its `background-image`
(D-091). Tiles, icons, sprites, hero images, card images and decorative gradients are blank.
White text over a missing dark image becomes invisible on white. Tile grids built from `div`,
`button` or `label` boxes (F2 to F4) are entirely blank, as is the grid on a verification page
seen in manual browsing; the conversion of `<img>`, `<canvas>` and clipped `<img>` tiles matches
Chromium exactly (F1, F6, F7: mean difference 0.0 per tile).

## 2. Strategies measured

Simulation on F8 (nine tiles: an opaque caption bar, text on the image, a translucent bar,
three child boxes, a gradient with text, `image-set()` and a `::before` image): Chromium's
pixels of each box inserted into the converted Page, drawn on the host (`tests/render.py`),
compared with Chromium's screenshot. Mean absolute difference per channel, 0 to 255. Both
backends gave identical numbers.

| Strategy | Bare tiles (2) | Tiles with content (7) | Text on image | Translucent bar |
|---|---|---|---|---|
| A: today, nothing drawn | 97 to 125 | 58 to 141 | 87.4 | 60.2 |
| B: bare boxes only, crop at the box's paint position | **0.0** | unchanged (58 to 141) | 87.4 | 60.2 |
| C: every box, crop under its natively drawn content | 0.0 | 0.0 to 13.8 | 0.6 (see note) | 60.2 |
| D: every box, crop drawn over its content | 0.0 | 0.0 | 0.0 | 0.0 |

Note on C: the host renderer draws Liberation glyphs, as Chromium does after the font mapping,
so the double-painted text nearly coincides here. The Windows 98 client draws Arial, Times New
Roman and Courier New with GDI: native text over a crop that already holds Chromium's text will
show both, offset and differently shaped. 0.6 is a lower bound, not a client measurement.
The translucent bar stays wrong in C because partially transparent colours are blended over
white (D-091): the native bar is opaque and hides the image under it.

## 3. Recommendation

**Phase 1 (proposed for implementation after review): strategy B, bare boxes only.** A box
with a background image gets a bitmap of Chromium's pixels when nothing else paints over it.
No double painting by construction; exact where it applies.

### 3.1 Eligibility (all must hold)

1. The computed `background-image` has at least one layer (any kind: `url()`, `image-set()`,
   gradients, other functions), the box is visible, not clipped out, and not itself a bitmap
   (replaced element, form control, frame) nor clipped to its text.
2. No painting descendant overlaps it. D-221 already computes this; phase 1 refines it with the
   converter's own visibility and clip state, so screen-reader-only text (clipped to nothing)
   and transparent children no longer count as content.
3. No box painted later that is not a descendant overlaps it (a sibling positioned over it, a
   badge, a dropdown). A uniform grid over the painting layout entries (128 px cells) keeps the
   check near linear: each candidate tests only the entries of its cells with a higher paint order.
4. `background-attachment` is not `fixed` (the image stays with the viewport; a crop would scroll
   with the document). This needs one more computed property in the snapshot.
5. Root and body backgrounds (the canvas) are excluded: page-sized, and covered by everything.
6. At least 4 px on each side after clipping.

### 3.2 Paint order

The bitmap is emitted at the box's own paint order, phase 0, immediately after the box's `RECT`
(background colour and borders), so the box's later-painted descendants (none, by rule 2) and
later boxes (none overlapping, by rule 3) stay above it. The crop is the composite Chromium
painted, so it already contains the background colour, borders inside it, rounded corners,
`background-size`, `-position`, `-repeat`, `-origin`, `-clip`, blend modes, filters and
transforms; the client needs no CSS background logic.

### 3.3 Clipping

The crop box is the box rounded to device pixels, intersected with the ancestor overflow clip
(as for every bitmap: `pixel_box`), the document, and, inside a viewport-fixed layer, taken with
the layer shown (`LBox`). Rounded corners and transparent image areas show what was behind the
box at the capture; that is drawn natively below it in paint order, so the overlap repeats the
same pixels.

### 3.4 Capture verification

Owners as for other bitmaps (D-191 R1, D-192, D-220): the box's node, or a pseudo-element's
element; not strong, since a box may move. A tile with a moved or clipped owner yields no image.

### 3.5 Budgets, priority and placeholders

- Planned after `<img>`, glyph and frame bitmaps, so a background image never displaces content.
- A per-document cap like D-212's frames: at most `BG_MAX` = 256 bitmaps and `BG_PX_MAX` =
  1,500,000 px (about 3 MB at 16 bpp in the client before deduplication).
- A capture bound (D-223): at most `BG_NEW_BANDS` = 4 viewport heights that no other bitmap
  needs, so that boxes spread down a long page cannot each cost a screenshot tile.
- `MAX_PAGE_SHARE` (half the page) applies unchanged.
- **No placeholder.** A background image refused by any budget or not captured produces no
  `DRAW_IMAGE`; the box keeps its colour, as today. A frame of "image unavailable" over every
  decorative background would be worse than nothing. This is a converter rule, not a protocol
  change (no object is sent).
- Client budgets, decode reserve, document limits and the existing planner are unchanged.

### 3.6 Deduplication and memory

Crops are content-keyed (`pixel_key`) like every bitmap: identical boxes share one image within a
document and across refreshes of the session store. On the stress fixture, 300 bare boxes gave
25 distinct images (720,000 px; 1.44 MB at 16 bpp without deduplication, about 0.12 MB with it).
Sprites (one image, many offsets) give one image per offset, which is correct. A large repeating
pattern is one large crop, bounded by the caps. Expected client cost per typical case at 16 bpp:
a 3x3 grid of 96 px tiles 166 KB; a 1280x500 hero image 1.28 MB; icons a few KB each.

Server cost: crops come from the viewport tiles already taken; boxes below the fold may add tiles
(one screenshot each). Encoding follows §11 of IMAGES.md (DEFLATE or JPEG by content). The D-221
census measured 29 ms for 3,000 background boxes; eligibility adds the overlap grid, of the same order.

### 3.7 What phase 1 covers, and its limits

Covered: tile grids of bare boxes (F2 to F4, the verification-page grid if its tiles are bare),
`::before`/`::after` images, icons and sprites without text, `image-set()`, bare gradients.

Not covered: boxes with content over the image, which F8 shows to be common (7 of 9): captioned
tiles, buttons with a label over an image, hero images with a headline, cards, text on gradients.
Their white text stays invisible on white. Animated backgrounds (CSS animation, animated GIF) are
one frame, as `<img>` is. A box covered at the capture by an unrelated overlay that is not in the
snapshot's paint order (a late popup) is caught only by the owner checks.

## 4. Later phases (decisions needed)

- **1b. Legibility for boxes with content (cheap).** Implemented for single gradients only
  (D-224): the mean of the computed stops, used only where the text standing on the box gains
  0.5 in contrast ratio from below 4.5. `url()` images are deferred: their colour needs pixels,
  either an extra capture or decoding the page's image files on the server.
- **2a. Strategy D for small boxes.** The crop drawn over the box's content for boxes up to a
  size limit (for example 160x160 px): exact (F8: 0.0), but the box's text becomes pixels in
  Chromium's font, and memory follows the box area. Regions stay separate objects, so clicks work.
- **2b. Background-only capture.** Hide the box's content for one extra screenshot (the fixed-layer
  tile code already hides elements during capture), then draw the clean background under native
  content (strategy C without double text). Costs: an extra capture pass, a visible change of the
  live page during it, page scripts may observe it; translucent children remain inexact (blended
  over white). Needs its own decision on modifying the page during capture.
- **Rejected: strategy C as is.** Double text on the real client, and translucent children wrong.

## 5. Tests that would change

Phase 1 turns F2 to F4 and the two bare F8 tiles into matches (mean difference at most 3) and adds
fixtures for rules 3 to 6 (an overlapping sibling, `background-attachment: fixed`, a body image,
tiny boxes), a cap test past `BG_MAX`, and a refusal test with no placeholder. F8's boxes with
content keep the current expectation until a later phase is decided.

## 6. Questions for review

1. Phase 1 as above (bare boxes, lowest planner priority, caps, no placeholders)?
2. Phase 1b (mean-colour fill for boxes with content) together with phase 1, or later?
3. For boxes with content: 2a (pixels for small boxes), 2b (background-only capture), or neither yet?
4. The two new snapshot properties (`background-attachment`; D-221 added two for D3): acceptable?
