# Proposal: coverage masks (protocol 1.2)

Status: **superseded by `PROTOCOL_1_2.md`** (the protocol 1.2 specification candidate,
D-106), which records the review's answers to §9; the Win32 notes of §5 moved to
`docs/clients/win32.md`, "Protocol 1.2". Kept as the record of the proposal. Nothing here
is implemented, and `PROTOCOL.md` is unchanged. After approval the text moves into `PROTOCOL.md`, with test vectors in
`protocol/vectors/`, before any code (AGENTS.md). The evidence is the closed feasibility
study, `MASK_STUDY.md` (§15 summarizes it), and D-099 to D-105.

## 1. Problem

Content the client cannot draw as text or rectangles is sent as an opaque image: math
formulas, symbols, icons, glyphs of unmapped fonts (D-096, D-098). Most of it is a single
color over its background:
- as RGB555 it costs 16 bits per pixel, and as PAL8 8 bits;
- the background is baked in, so the same shape over another background, or in another
  color, is another image.

The same content as a coverage mask costs 1 or 2 bits per pixel: 6.6 % and 12.7 % of
RGB555 on the study's workload. A mask is shared across colors and backgrounds. On
24- and 32-bit displays it is also faster to draw.

## 2. Proposed addition

A new minor version, **1.2**, adds:
- two features;
- two resource formats;
- one object message.

Feature 8 and opcode `0x0208` are already proposed for the scroll position
(`SCROLL_PROPOSAL.md`). The numbers below do not collide with them, so either proposal
can be adopted without the other.

**Features** (§5.9):

| id | Name | When enabled |
|---|---|---|
| 9 | MASKS (1.2) | the server may register MASK1 resources and send `DRAW_MASK` |
| 10 | MASKS_2BPP (1.2) | the server may also register MASK2 resources |

**Resource formats** (§4.1 registry). They are not session pixel formats:

| id | Name | Bits per pixel | Status |
|---|---|---|---|
| 8 | MASK1 | 1 | defined (1.2), feature 9 |
| 9 | MASK2 | 2 | defined (1.2), feature 10 |

**`DRAW_MASK`** (`0x0306`, S → C, feature 9): an object (§9.2), painted in paint order
like `DRAW_IMAGE`.

| Field | Type | Meaning |
|---|---|---|
| header | | §9.2 |
| image_id | `u32` | a registered MASK1 or MASK2 resource |
| color | `color` | §9.2: opaque, reserved byte 0 |
| dest | `fxrect` | MUST be `width × 64` by `height × 64` of the resource; never stretched |

The payload is 37 bytes, or 53 with HAS_CLIP.

## 3. Rules

### 3.1 Negotiation

- A client lists features 9 and 10 in `HELLO` only after a server preamble with status 0
  and minor ≥ 2. This is the rule of §5.9 for features of a later minor version.
- Feature 10 requires feature 9:
  - a client MUST NOT list 10 without 9;
  - a `HELLO_ACK` that enables 10 without 9 is a `PROTOCOL_VIOLATION`.
- The server enables any subset of what the client listed (§5.9). A server MAY leave both
  disabled, and the session is then exactly as without this proposal.
- Who lists what (informative; the measured basis is in §6):
  - feature 9: any client that can paint a 1-bit mask in a solid color as §3.4 requires;
  - feature 10: only a client that blends 2-bit coverage in its display's own pixel
    format. Palette displays do not list it.

### 3.2 Resource representation

- MASK1 and MASK2 resources use the existing resource messages unchanged:
  `REGISTER_IMAGE` with `format` 8 or 9, `IMAGE_DATA`, and `FREE_IMAGE`.
- Changed rule of §9.4: `REGISTER_IMAGE.format` is the session pixel format, or MASK1
  while feature 9 is enabled, or MASK2 while feature 10 is enabled. Any other value
  remains a `PROTOCOL_VIOLATION`.
- Layout (§4.2 applies):
  - rows top row first;
  - `stride = floor((width × bits_per_pixel + 31) / 32) × 4`, `data_size = stride × height`;
  - within a byte, the leftmost pixel occupies the most significant bit or bits;
  - unused bits after a row's last pixel, and padding bytes, MUST be sent as 0 and
    MUST be ignored.
- Values:
  - MASK1: 1 = covered, 0 = not covered.
  - MASK2: `v` in 0–3, coverage `v / 3`.
- A client MUST NOT list 8 or 9 in `PIXEL_FORMATS`. A server ignores them there.
- Masks share the image id space. Ids remain the server's choice, so it may keep one
  mask per content hash and draw it in several colors.

### 3.3 Storage accounting

- **Image cache.** `image_cost = 64 + data_size` (§4.3), in the same image cache, with
  the same rules (§10.5). That includes refusal with `CACHE_OVERFLOW` or
  `OUT_OF_MEMORY` and a placeholder where the mask is used. No new budget or capability
  is needed.
- **Document cost.** `DRAW_MASK` costs 32 (§9.8, "any object").
- **Data size.** For a 300 × 100 item: MASK1 is 4 000 bytes (stride 40); MASK2 is 7 600
  (stride 76); PAL8 is 30 000 (stride 300); RGB555 is 60 000 (stride 600).

### 3.4 Drawing semantics

The device rectangle is computed from `dest` exactly as for `DRAW_IMAGE` (§2.3, §9.3),
under the object's clip and layer. For each pixel of the mask, with coverage `a`:
- `a = 0`: the pixel MUST be left unchanged.
- `a = 1`: the pixel MUST be painted exactly as the same client paints a solid fill
  of `color` (a `RECT` with HAS_FILL). A client MUST NOT dither it: it uses the display's
  own representation of the color. Masks and fills of one color then look identical.
- `0 < a < 1` (MASK2 only): the result is `a × color + (1 − a) × destination` per
  channel, computed from the pixel already drawn.
  - The client SHOULD stay within one display level per channel of the exact result.
  - Blending in the display's linear pixel values is sufficient. No gamma correction is
    required.

**Wrong kinds and missing resources:**
- `DRAW_MASK` referencing an image the client does not hold (never registered, freed or
  refused) draws the placeholder of §10.5, as `DRAW_IMAGE` does.
- `DRAW_MASK` referencing a held resource that is not a mask is a `PROTOCOL_VIOLATION`.
  So is `DRAW_IMAGE` referencing a held mask.
- A `dest` whose size differs from the mask's size is a `PROTOCOL_VIOLATION`. The
  decoder checks it when the mask is held, as for `DRAW_IMAGE` without IMAGE_STRETCH.

### 3.5 Server rules

- The server sends a mask only for content that is one color over its background. The
  coverage MUST be measured from the browser's rendering (the study's extraction:
  visibility isolation and background override, `MASK_STUDY.md` §2), never inferred
  from pixels.
- A MASK2 coverage is sent only if feature 10 is enabled. Otherwise the server sends the
  MASK1 threshold: covered where coverage ≥ 1/2. This is the rounding the study's
  extractor uses.
- Whether an item goes as a mask or as an opaque image (RGB555, PAL8) is the server's
  choice per item (informative):
  - masks are always smaller;
  - they are faster to draw only on 24- and 32-bit displays;
  - the server may prefer images for a client whose cache is not under pressure.

## 4. Negotiation and compatibility

- **1.0 and 1.1 sessions, and 1.2 sessions without feature 9:** unchanged. No mask
  format or `DRAW_MASK` appears, and every image is in the session pixel format.
- **Existing layouts:** none changed. `REGISTER_IMAGE`'s `format` gains two values,
  which §6.2 permits because the features guard them. `DRAW_IMAGE` is unchanged; color
  travels in the new message.
- **Older decoders:** the new values and opcode reach only peers that enabled the
  features. A 1.1 peer never negotiates 1.2.
- **Decoder limits:**
  - `DRAW_MASK` has a fixed length (37 or 53 bytes);
  - mask resources are bounded like images (`width`, `height` ≥ 1, `data_size` checked
    against the formula, the image cache);
  - no new allocation pattern.
- **Clients without masks keep working against servers with masks.** The server simply
  does not enable the features, and sends opaque images as today.

## 5. Client implementation notes (Win32, informative)

From the study (`MASK_STUDY.md` §13–15, D-101 to D-105):
- **1-bpp.** Draw the mask with `StretchDIBits`, a 1-bit DIB and ROP `0xE20746`, with the
  color in the selected brush. No GDI bitmap is held per mask.
  - 16, 24 and 32 bits: the brush color is `GetNearestColor` of the color, cached per
    color.
  - 8 bits: a `PALETTERGB` brush, or `PALETTEINDEX` with the index looked up once
    (`GetNearestPaletteIndex` costs 68 µs on the Pentium 233). This needs the identity
    palette (ROADMAP 2.5e). Plain brushes are dithered at 16 and 8 bits.
- **2-bpp.** Composed in software into a band that is a DIB section in the display's
  detected format: 32-bit BGRX, 24-bit BGR, 16-bit 5-6-5 or 5-5-5, from the raw pixels
  of a probe, not from the bit count.
  - The full-coverage pixel word is taken from the device: one pixel of the
    `GetNearestColor` color, drawn and read back once per color. That satisfies §3.4's
    "as a solid fill".
  - Partial pixels are blended from it.
  - The band is created once. Other formats only declare feature 9.
- **Storage.** The mask bits as received, or turned bottom-up as images are (D-035),
  with `image_cost` accounting unchanged.

## 6. Measured basis (summary)

| Display (machine) | RGB555 | PAL8 | 1-bpp | 2-bpp, display format |
|---|---|---|---|---|
| 32 bpp (Pentium III) | 196 | – | 134 | 144 |
| 24 bpp (Pentium 233) | 3 372 | – | 3 120 | 3 031 |
| 16 bpp, 5-6-5 (Pentium 233) | 1 947 | – | 2 263–2 280 | 2 280 |
| 8 bpp, palette (Pentium 233) | 1 188 | 916 | 1 476–1 485 | not offered |

µs per 16-row band of a mask-dense page. Bytes: 1-bpp 6.6 %, 2-bpp 12.7 %, PAL8 50 % of
RGB555. All runs were validated in memory, with no uncovered pixel ever changed.

## 7. Vectors to add before code

1. Negotiation:
   - a 1.2 client lists 9 and 10 and the server enables both;
   - the server enables 9 only;
   - a 1.1 server never enables them;
   - `HELLO_ACK` with 10 and without 9 is a violation.
2. MASK1 `REGISTER_IMAGE` + `IMAGE_DATA` (odd width, so a row has unused bits) +
   `DRAW_MASK`; then `FREE_IMAGE`.
3. MASK2 with all four coverage values, and `DRAW_MASK` in two colors from one resource.
4. `DRAW_MASK` with HAS_CLIP inside a `LAYER`.
5. MASK1 without feature 9, and MASK2 without feature 10: violation.
6. `DRAW_MASK` of an opaque image, and `DRAW_IMAGE` of a mask: violation.
7. `DRAW_MASK` of an unknown or freed id: placeholder, no error.
8. A wrong `dest` size: violation.
9. `data_size` not matching the formula, a truncated `DRAW_MASK`, or a nonzero
   reserved color byte: as for the corresponding existing checks.
10. The image cache: masks and images together reach `image_cache` exactly. One more
    is refused with `CACHE_OVERFLOW`.
11. Document cost including `DRAW_MASK` objects.

Each vector gets the expected decoder output (`.txt`) and, for vectors 2–4, a
reference rendering by the Python reference client, exact for MASK1. For MASK2 the
blend is computed by the reference formula.

## 8. Alternatives considered

| Alternative | Why not |
|---|---|
| Masks as a session pixel format (`MONO1`, reserved id 5) | a session has one pixel format for every image; masks coexist with opaque images |
| The color in `REGISTER_IMAGE` | one resource per color; the same glyph or symbol in two colors would be sent twice |
| A color field added to `DRAW_IMAGE` | changes a frozen layout (§6.2) |
| Separate mask resource messages | would duplicate the chunking, ordering and cache rules that `REGISTER_IMAGE` and `IMAGE_DATA` already define |
| Stretching masks with IMAGE_STRETCH | scaled coverage needs resampling rules; the server sends masks at device size |
| 4-bpp coverage | costs more to compose than 2-bpp, with a fidelity gain not visible at these sizes (§7 of the study) |
| Masks inferred from opaque pixels | not faithful over gradients and anti-aliasing (§2 of the study) |
| 2-bpp mandatory | slow on palette displays, and pointless where composition is not in the display's format |
| Software rendering of all content on the client | rejected by D-102: GDI stays the renderer |

## 9. Questions for the reviewer

1. Should 1.2 carry both proposals (scroll position and masks), or masks alone?
2. Feature and format numbers 9 and 10, and 8 and 9, as above?
3. Is the MASK1 threshold (coverage ≥ 1/2) a SHOULD, or left to the server?
4. Is "within one display level" for MASK2 blending normative enough? An alternative is
   exact weights `{0, 85, 171, 256} / 256`, which the study's reference uses.
5. Should a server be required to prefer masks for eligible content, or is the choice
   left to it as proposed?

## 10. After approval (not authorized)

In order, each step reviewed:
1. `PROTOCOL.md` and the vectors;
2. the Python reference (decode and render);
3. libsplitweb (decoder, session, image table);
4. the synthetic server;
5. the browsing server's extraction pass (checkpoint 3.4);
6. the Win32 client: 1-bpp, then 2-bpp.

The 8-bit palette correction (ROADMAP 2.5e) is independent, and precedes masks on
palette displays.
