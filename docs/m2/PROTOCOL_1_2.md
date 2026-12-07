# Protocol 1.2: specification candidate

Status: **candidate, awaiting specification review. Not frozen.** `PROTOCOL.md` still
defines 1.1, and nothing here is implemented.

On approval:
1. this text is merged into `PROTOCOL.md` at the sections named below;
2. the vectors of §10 are added to `protocol/vectors/`;
3. the version is frozen;
4. only then does code change (AGENTS.md).

This candidate supersedes `SCROLL_PROPOSAL.md` and `MASK_PROPOSAL.md`. It records the
reviewer's answers to the mask proposal (D-106) and to its own open points (D-107, §11).
It is accepted in principle and still awaits the freeze (ROADMAP 1.2-F).

Normative text uses the keywords and conventions of `PROTOCOL.md` §0. It is
platform-independent: how a client meets it on a given system belongs in that system's
profile (for Win32, `docs/clients/win32.md`, "Protocol 1.2").

## 1. Scope

Protocol 1.2 is 1.1 plus three **optional, independently negotiated** features:

| id | Feature | Adds |
|---|---|---|
| 8 | SCROLL_POSITION | `SCROLL_TO`: a document's initial scroll position, and same-document fragment navigation (§4) |
| 9 | MASKS | MASK1 coverage resources and `DRAW_MASK` (§5) |
| 10 | MASKS_2BPP | MASK2 coverage resources; requires MASKS (§5) |

Nothing defined in 1.0 or 1.1 changes layout or meaning. All three features are guarded
(§6.2 of PROTOCOL.md), so a session that enables none of them is exactly a 1.1 session.

## 2. Registry additions and collision check

| Registry (PROTOCOL.md) | Value | Name | Previously |
|---|---|---|---|
| Features (§5.9) | 8 | SCROLL_POSITION (1.2) | reserved (8–0x6FFF) |
| Features (§5.9) | 9 | MASKS (1.2) | reserved |
| Features (§5.9) | 10 | MASKS_2BPP (1.2) | reserved |
| Pixel and resource formats (§4.1) | 8 | MASK1 | reserved (8–0x6F) |
| Pixel and resource formats (§4.1) | 9 | MASK2 | reserved |
| Opcodes (§7.3) | 0x0208 | SCROLL_TO (S → C, feature 8) | unassigned in 0x0200–0x02FF |
| Opcodes (§7.3) | 0x0306 | DRAW_MASK (S → C, feature 9) | unassigned in 0x0300–0x03FF |

No TLV type, error code, charset, layer mode or border style is added.

**Collision check.** Checked against:
- every registry of `PROTOCOL.md` (charsets, pixel formats, TLV types, features,
  opcodes, error codes);
- the vectors 01–36;
- the constants of `libsplitweb`, `refclient`, `server/swcore` and `tools/synthetic`.

None of these values is in use. One test uses 0x0306 as an example of an unknown
critical opcode: `refclient/tests/test_vectors.py`, `test_unknown_critical_fails`. When
1.2 is implemented it takes another unassigned value. A 1.2 receiver reports 0x0306 in a
session without MASKS as a message of a feature that is not enabled (§8), not as
unknown. Vector 19 uses the reserved MONO1 (5), which stays reserved.

The §4.1 registry gains a **kind** column:
- *pixel*: PAL8, RGB555, RGB565, RGB888, and the reserved MONO1, GRAY8, RGBA8888;
- *coverage*: MASK1, MASK2.

Only pixel formats can be the session pixel format.

## 3. Negotiation (changes to §5.9 and §6.4)

**Feature table.** The §5.9 table gains a "requires" column:

| id | Name | Requires | Defined in |
|---|---|---|---|
| 8 | SCROLL_POSITION | – | 1.2 |
| 9 | MASKS | – | 1.2 |
| 10 | MASKS_2BPP | 9 | 1.2 |

**Rules:**
1. **When a client may list them.** A client MUST NOT list a 1.2 feature in `HELLO`
   unless it has received a server preamble with status 0 and minor ≥ 2. This
   generalizes the 1.1 rule: a feature may be listed only once the server preamble shows
   a minor version that defines it.
2. **Independence.** Features 8 and 9 are independent of each other and of every
   earlier feature. A peer MUST accept any combination that satisfies the "requires"
   column.
3. **Dependencies:**
   - A `HELLO` that lists a feature without the features it requires is a
     `PROTOCOL_VIOLATION`: MASKS_2BPP without MASKS.
   - A `HELLO_ACK` that enables a feature without enabling what it requires is a
     `PROTOCOL_VIOLATION`.
   - The receiver checks this when it decodes `FEATURES`, before any other use of the
     list.
4. **Versions.** A server MUST NOT enable a feature defined after the negotiated version
   (existing rule). A `HELLO` that lists one is a `PROTOCOL_VIOLATION` (vector 26 and 28
   behaviour, unchanged).
5. **Repeats.** A feature id that appears twice in one `FEATURES` list is a
   `PROTOCOL_VIOLATION` in a session whose negotiated version is 1.2 or later.
   - 1.0 and 1.1 left this unspecified, and those sessions keep their current
     behaviour: the repeat is accepted and has no effect, as the existing decoders do.
   - In `HELLO`, the negotiated version is the minor of the server preamble already
     received, so the receiver knows which rule applies when it decodes the list.
6. **Server choice.** The server enables any subset of the client's list that satisfies
   rule 3. Enabling none of the 1.2 features is valid.
7. **What a client may list.** A client lists MASKS only if it can meet §5.5 for MASK1.
   It lists MASKS_2BPP only if it can meet §5.5 for MASK2 on its display. Which
   displays qualify is a matter for the client profile.

## 4. Scroll position (feature 8)

### 4.1 SCROLL_TO (`0x0208`, S → C)

| Field | Type | Meaning |
|---|---|---|
| revision | `u32` | the document it applies to |
| x | `fx` | horizontal scroll position in document coordinates, ≥ 0 |
| y | `fx` | vertical scroll position in document coordinates, ≥ 0 |
| reason | `u8` | 0 INITIAL, 1 FRAGMENT; 2 RESTORE is reserved for a later version; others reserved |
| flags | `u8` | bit 0 URL_ONLY; others 0 |
| url | `bstr16` (ascii) | the new URL to show; empty = unchanged. Encoded as `BEGIN_DOCUMENT.url`, at most 1024 bytes |

The payload is 14 bytes plus `url`.

### 4.2 Rules

**Placement:**
- **INITIAL** appears only inside a document (between `BEGIN_DOCUMENT` and
  `END_DOCUMENT`), with `revision` equal to that document's.
  - `flags` and `url` MUST be 0 and empty.
  - At most one per document.
  - The client applies it at `END_DOCUMENT`, instead of the top; a client that renders
    progressively MAY apply it earlier.
- **FRAGMENT** appears only outside a document.
  - If `revision` equals the last completed document's, the client scrolls to `(x, y)`
    without changing the document. With URL_ONLY it keeps its scroll position and only
    shows `url`.
  - A non-empty `url` replaces the URL shown.
- A `SCROLL_TO` of any other revision (older, incomplete or not yet seen) is ignored
  without error.
- §9.1's grammar and its "outside a document" list gain `SCROLL_TO` (feature 8).

**Document identity.**
- `SCROLL_TO` creates no revision and changes no object or region.
- A `CLICK` sent before or after it stays valid.
- It is not an object: it has no paint order and no document cost.

**Clamping.**
- The client clamps `y` to `[0, max(0, height − viewport height)]`, and `x` likewise,
  with the dimensions of the document as received.
- Clamping is not an error: a `RESIZE` may be in transit.
- Scroll positions are applied in whole device pixels (§2.3).

**Violations:**
- `x < 0` or `y < 0`;
- a reserved `reason` (including 2);
- reserved `flags` bits;
- INITIAL outside a document, or FRAGMENT inside one;
- INITIAL with URL_ONLY or a non-empty `url`;
- a second INITIAL in one document;
- `url` longer than 1024 bytes, or not ASCII;
- a truncated or over-long payload;
- `SCROLL_TO` in a session without feature 8.

**Interactions:**
- A new document (including after `RESIZE`) starts at its top unless it carries an
  INITIAL.
- `STOP` does not withdraw a `SCROLL_TO` already sent.

**Server policy (informative):**
- the position is taken from the browser after the fragment navigation, at the client's
  viewport size;
- when the fragment names no element, the server sends no INITIAL for a new document,
  and FRAGMENT with URL_ONLY for the same document.

## 5. Coverage masks (features 9 and 10)

### 5.1 Resource formats and layout (additions to §4.1–4.2)

| id | Name | Bits per pixel | Kind | Value of a pixel |
|---|---|---|---|---|
| 8 | MASK1 | 1 | coverage | `v` ∈ {0, 1}; coverage `v` |
| 9 | MASK2 | 2 | coverage | `v` ∈ {0, 1, 2, 3}; coverage `v / 3` |

**Layout** (the §4.2 rules, completed for sub-byte pixels):
- rows top row first;
- `stride = floor((width × bpp + 31) / 32) × 4`, `data_size = stride × height`;
- MASK1: pixel `x` of a row is bit `7 − (x mod 8)` of byte `floor(x / 8)` (the most
  significant bit is the leftmost pixel);
- MASK2: pixel `x` is bits `7 − 2·(x mod 4)` (high) and `6 − 2·(x mod 4)` (low) of byte
  `floor(x / 4)`, value = high × 2 + low;
- the bits after a row's last pixel, and the padding bytes up to the stride, MUST be
  sent as 0 and MUST be ignored by the receiver (not checked).

Sizes for width `w` and height `h`:

| Format | stride | Largest data_size (`w = h = 65535`) |
|---|---|---|
| MASK1 | `floor((w + 31) / 32) × 4` | 8 192 × 65 535 = 536 862 720 |
| MASK2 | `floor((2w + 31) / 32) × 4` | 16 384 × 65 535 = 1 073 725 440 |

Both fit in 31 bits, so the mask formulas cannot overflow a 32-bit unsigned computation
(§6).

### 5.2 Registration and resource rules (changes to §9.1, §9.4)

- **`REGISTER_IMAGE.format`.** It MUST be one of:
  - the session pixel format;
  - MASK1, while MASKS is enabled;
  - MASK2, while MASKS_2BPP is enabled.

  Any other value is a `PROTOCOL_VIOLATION`. §6.4's "All images of the session use the
  session pixel format" becomes "All pixel images of the session use the session pixel
  format".
- **Messages.** `IMAGE_DATA` and `FREE_IMAGE` apply to masks unchanged: chunking, order,
  completeness, and the image id space (§9.4).
- **`PIXEL_FORMATS`.** A client MUST NOT list a coverage format there. A server never
  selects one as the session pixel format; it skips them like any format it does not
  support.
- **Kind of reference.** A resource's kind is fixed by its `REGISTER_IMAGE`.
  - `DRAW_IMAGE` referencing a held coverage resource is a `PROTOCOL_VIOLATION`.
  - `DRAW_MASK` referencing a held pixel image is a `PROTOCOL_VIOLATION`.
- **Missing resources.** `DRAW_MASK` referencing an id the client does not hold
  (never registered, freed, or refused under §10.5) is not an error.
  - The client MUST draw nothing for it: every destination pixel stays unchanged. No
    placeholder is drawn, since masks often stand for text-like content.
  - The client SHOULD record a local diagnostic (a log line or a counter). It sends
    nothing to the server.
  - This rule covers only ids the client does not hold. It does not relax any other
    check:
    - a held pixel image named by `DRAW_MASK` stays a kind violation;
    - a mask whose data is incomplete stays a violation;
    - a malformed message stays a violation;
    - a `dest` size other than the resource's stays a violation.
  - Pixel images keep the client-chosen placeholder of §10.5.
- **Completeness.** All `IMAGE_DATA` of a mask MUST arrive before the first `DRAW_MASK`
  referencing it (§9.1, extended).

### 5.3 DRAW_MASK (`0x0306`, S → C, feature 9)

| Field | Type | Meaning |
|---|---|---|
| header | | §9.2 |
| image_id | `u32` | a coverage resource |
| color | `color` | opaque; reserved byte 0 (§9.2) |
| dest | `fxrect` | `dest.w` = `width × 64` and `dest.h` = `height × 64` of the resource, always |

- The payload is 37 bytes, or 53 with HAS_CLIP.
- Masks are never stretched, whether or not IMAGE_STRETCH is enabled.
- A `dest` whose size differs from the held resource's is a `PROTOCOL_VIOLATION`.
- `dest.x + dest.w` and `dest.y + dest.h` MUST lie within the `fx` range. A receiver
  that finds otherwise reports a `PROTOCOL_VIOLATION`.

### 5.4 Placement, alignment, clipping and order

- **Device rectangle.** With `x0 = round(dest.x)` and `y0 = round(dest.y)` (§2.3), the
  mask covers columns `x0 … x0 + width − 1` and rows `y0 … y0 + height − 1`. Because
  `dest.w` is a whole number of pixels, `round(dest.x + dest.w) = x0 + width`.
- **Alignment.** Source pixel `(i, j)` (row `j` from the top) maps to device pixel
  `(x0 + i, y0 + j)`. No resampling, no filtering, no sub-pixel offset.
- **Clipping.** Only device pixels inside the object's clip are changed: its clip if
  HAS_CLIP, its layer's, and the area the client is painting. A pixel's result depends
  only on its own coverage, `color` and destination pixel. So drawing a mask in parts
  (bands, tiles, scrolled regions) MUST give the same pixels as drawing it whole.
- **Order.** `DRAW_MASK` is an object. It is painted in paint order with all other
  objects of its layer, and composed with layers as §9.6 defines. Its destination pixel
  is the result of painting everything below it.

### 5.5 Drawing semantics

For a pixel with coverage value `v`, mask maximum `m` (1 for MASK1, 3 for MASK2), and
mask `color` C:
1. **`v = 0`:** the destination pixel MUST be left unchanged, bit for bit.
2. **`v = m`:** the pixel MUST be painted exactly as this client paints a solid fill of
   C at that pixel (a `RECT` with HAS_FILL and fill C). Masks and fills of one color are
   then indistinguishable.
3. **`0 < v < m`** (MASK2, `v` = 1 or 2): the **reference value** of each 8-bit channel
   is

   ```
   R = floor((v × c + (3 − v) × d + 1) / 3)        integer arithmetic
   ```

   - `c` is the channel of C and `d` the channel of the destination pixel, both on 8
     bits.
   - The weights are exactly 0, 1/3, 2/3 and 1. The `+ 1` rounds to the nearest
     integer; the numerator over 3 never ends in exactly one half.
   - `d` is the destination as the client represents it, widened to 8 bits as §4.2 reads
     channel values: an `n`-bit level `q` stands for `round(q × 255 / (2ⁿ − 1))`. For an
     indexed display, `d` is the displayed entry's color.

**Tolerance for partial coverage:**
- **Direct-color display** with `n`-bit channels: let `q_ref` be `R` quantized to the
  display, `floor(R × (2ⁿ − 1) / 255 + 1/2)`. The stored level `q` of each channel MUST
  satisfy `|q − q_ref| ≤ 1`: one native quantization level.
- **Indexed display:** the displayed color MUST be the color the client would show for a
  solid fill of the reference color `(R_r, R_g, R_b)`.

Clients that cannot meet this MUST NOT list MASKS_2BPP.

**MASK1** has no partial values. Its pixels follow rules 1 and 2 only.

### 5.6 Storage accounting

- **Image cache (§4.3, §10.5).** `image_cost = 64 + data_size`, with `data_size` the
  compact size of §5.1. Masks and pixel images share the one `image_cache` budget and
  its rules: server-managed, no client eviction, `CACHE_OVERFLOW` and `OUT_OF_MEMORY`
  refusal, and the missing-resource rules (§5.2 for masks, §10.5 for pixel images).
- **Client storage.** A client MAY store a mask in any representation. Its
  `image_cache` is declared in image-cost units, so a client that expands masks (to its
  display depth, say) must allow for it when choosing `image_cache`. Keeping masks at
  their compact size is RECOMMENDED.
- **Document cost (§9.8).** `DRAW_MASK` costs 32, as any object. `SCROLL_TO` is not an
  object and costs nothing.
- **Server bookkeeping (informative).** One mask resource may be drawn in any number of
  colors and places. A server may keep one id per content hash.

### 5.7 Server policy (informative)

- **Eligibility.** Masks are for content that is one color over its background, with
  coverage measured from the browser's rendering, never inferred from opaque pixels.
- **Threshold.** How a MASK2 coverage becomes MASK1 when only MASKS is enabled is server
  policy. The study used coverage ≥ 1/2.
- **Preference.** A server SHOULD prefer masks where they are beneficial, but is not
  required to use them. Choosing a mask or an opaque image per item is server policy:
  - masks are always smaller;
  - on some displays they draw slower than opaque images (`MASK_STUDY.md` §15).

## 6. Integer arithmetic and validation (additions to §11)

A receiver MUST compute these without overflow: in 64-bit arithmetic, or with checked
32-bit operations that treat overflow as failure.

| Quantity | Check |
|---|---|
| `stride × height` (all formats) | equal to `data_size`. A product above 2³² − 1 cannot be equal, so it is a `PROTOCOL_VIOLATION`. This applies in every session, whatever its version, to the existing formats too (RGB888 can exceed 32 bits) |
| sum of `IMAGE_DATA` offsets and lengths | within `data_size` (existing rule), computed without wrapping |
| `64 + data_size` and the running cache total | compared with `image_cache` without wrapping; an overflow means the budget is exceeded |
| `dest.x + dest.w`, `dest.y + dest.h` (DRAW_MASK) | within the `fx` range (§5.3) |
| device coordinates `x0 + i`, `y0 + j` | computed in at least 32 bits; pixels outside the painted area are clipped, never wrapped |
| `SCROLL_TO` x, y | ≥ 0; clamping (§4.2) is done after validation |
| reference value `R` | at most `3 × 255 + 1 = 766` before division |

Summary of new `PROTOCOL_VIOLATION` cases:
- a dependency missing in `FEATURES`;
- a repeated feature id (1.2 sessions);
- a coverage format without its feature;
- a wrong resource kind;
- a mask `dest` size other than the resource's;
- a `dest` outside the `fx` range;
- `DRAW_MASK` before its data is complete;
- the `SCROLL_TO` violations of §4.2;
- `DRAW_MASK` or `SCROLL_TO` without their feature.

Not errors:
- missing masks (nothing drawn, local diagnostic);
- stale `SCROLL_TO` revisions (ignored);
- nonzero padding bits (ignored).

## 7. Display changes during a session

Capabilities and features are fixed for the session. 1.2 has no renegotiation message.
- **The client remains bound by every enabled feature.** If its display changes
  (depth, format, palette), it MAY switch to another drawing implementation, but only one
  that still meets every enabled feature's semantics, including the MASK2 tolerance of
  §5.5.
- **If it cannot**, it MUST end the session and open a new one, which renegotiates its
  features (below).
  - It MUST NOT reduce MASK2 to two levels, or otherwise draw outside §5.5, in the
    meantime.
  - Until the new session shows a document, it MAY keep the pixels already on screen. It
    MAY also leave masks it can no longer draw correctly undrawn.
- **MASK1, `color`, and solid fills** stay well-defined on any display, since rule 2
  ties masks to the client's own fills.
- **PAL8 sessions:** if the displayed palette no longer matches the declared PALETTE,
  PAL8 colors may shift, as in 1.0 and 1.1 (accepted, no renegotiation).
- **Renegotiation.** A client that wants different capabilities closes the connection
  and opens a new session, which sends a new `HELLO`.
  - The server treats it as any new session: empty cache, no shared state (§10.5).
  - The client may then request its current URL again with `NAVIGATE`.
- **Viewport size** changes keep using `RESIZE` (§10.4), unchanged.

## 8. Backward compatibility

- **1.0 and 1.1 sessions, whatever the implementations' versions.** Nothing changes: no
  feature 8–10, no coverage format, no `SCROLL_TO` or `DRAW_MASK`.
  - A 1.2 receiver treats `SCROLL_TO` or `DRAW_MASK` in such a session as a message of a
    feature that is not enabled: a fatal `PROTOCOL_VIOLATION`.
  - A 1.0 or 1.1 receiver reports `UNSUPPORTED_MESSAGE`, also fatal (§7.1, as for 1.1
    messages).
  - Format 8 or 9 in `REGISTER_IMAGE` is not the session pixel format, so it is a
    violation in any version.
- **Mixed versions:**

  | Client | Server | Negotiated version | Effect |
  |---|---|---|---|
  | 1.2 | 1.1 | 1.1 | the server preamble shows minor 1, so the client never lists 1.2 features |
  | 1.1 | 1.2 | 1.1 | the server never enables 1.2 features |
  | 1.2 | 1.2, no 1.2 feature enabled | 1.2 | exactly 1.1 behaviour |
  | 1.2 | 1.2, any subset of 8, 9, 10 enabled | 1.2 | only the enabled features |

- **Layouts.** No existing message, TLV or field changes. `REGISTER_IMAGE.format` gains
  two values, which §6.2 allows because features guard them.
- **Preamble.** It is unchanged (frozen). 1.2 peers send minor 2.

## 9. Conformance (additions to §11)

- **A 1.2 decoder:**
  - validates §3, §4.2, §5.2–5.3 and §6;
  - decodes `SCROLL_TO` and `DRAW_MASK` only with their features;
  - treats coverage resources in the image table with their kind.
- **A client that enables SCROLL_POSITION** applies INITIAL, FRAGMENT and URL_ONLY, and
  clamps as §4.2 requires.
- **A client that enables MASKS** paints MASK1 by §5.4–5.5. **MASKS_2BPP** adds MASK2
  within the tolerance of §5.5, also after a display change (§7).
- **A server that enables MASKS** sends only coverage resources and `DRAW_MASK` that
  satisfy §5. Its choice of when to use them is free (§5.7).

## 10. Test vectors (to add before code)

Numbered after the existing 36. Each `.vec` gets its `.bin` and expected `.txt`, decoded
identically by the Python reference and libsplitweb.

**Negotiation (both extensions):**
- 37: `v12_client_handshake`: a 1.2 client after a minor-2 server preamble lists 8, 9
  and 10.
- 38: `v12_server_subsets`: separate sessions enabling {8}, {9}, {9, 10}, {8, 9, 10}
  and {}.
- 39: `v12_dependency`: `HELLO` with 10 without 9, and `HELLO_ACK` enabling 10 without
  9. Both are violations.
- 40: `v12_repeated_feature`:
  - a repeated id in a 1.2 `FEATURES` list (`HELLO` and `HELLO_ACK`): a violation;
  - the same repetition in a 1.1 session: accepted, with no effect, as today.
- 41: `v11_session_v12_features`: a 1.1 session in which the client lists 8 and the
  server enables 9. Violations, as vectors 26 and 28.

**Scroll position:**
- 42: `scroll_initial`: INITIAL inside a document, applied at `END_DOCUMENT`.
- 43: `scroll_fragment`: FRAGMENT with a new URL; URL_ONLY; a stale revision, ignored.
- 44: `scroll_invalid`:
  - negative `y`, reason 2, a reserved flag;
  - INITIAL outside a document, FRAGMENT inside one;
  - two INITIALs;
  - INITIAL with a URL;
  - a 1025-byte URL, a truncated payload;
  - `SCROLL_TO` without feature 8.
- 45: `scroll_clamp` (Python reference rendering check): a position beyond the document,
  clamped.

**Masks:**
- 46: `mask1_basic`: MASK1 with width 13 (a row with unused bits, padded with zeros), in
  two `IMAGE_DATA` chunks, drawn with `DRAW_MASK`, then `FREE_IMAGE`.
- 47: `mask1_padding_ignored`: the same mask with nonzero padding bits. Decoded the same,
  with no error.
- 48: `mask2_values`: MASK2 with all four values in one row, drawn in two colors from
  one resource.
- 49: `mask_clip_layer`: `DRAW_MASK` with HAS_CLIP inside a STICKY `LAYER`, and a
  fractional `dest.x` (rounding of §5.4).
- 50: `mask_feature_gates`: MASK1 without feature 9, MASK2 with 9 but without 10, and
  `DRAW_MASK` without 9. Violations.
- 51: `mask_kinds`: `DRAW_MASK` of a held pixel image, `DRAW_IMAGE` of a held mask.
  Violations.
- 52: `mask_missing`: `DRAW_MASK` of an unknown id and of a freed id. No error.
  Nothing is drawn: the reference rendering leaves the background unchanged, and the
  decoder reports a diagnostic, not a problem.
- 53: `mask_dest_invalid`: a `dest` size not equal to the mask's; `dest.x + dest.w` past
  the `fx` range. Violations.
- 54: `mask_incomplete`: `DRAW_MASK` before the last `IMAGE_DATA`. A violation.
- 55: `mask_sizes`: the largest MASK2 `data_size` (declared, not sent), and a mismatching
  `data_size`. A violation, computed without overflow.
- 56: `mask_cache`: masks and pixel images filling `image_cache` exactly, then one more
  refused with `CACHE_OVERFLOW`.
- 57: `mask_document_cost`: a document whose `cost` includes `DRAW_MASK` objects, and the
  overflow case.

**Existing formats (all versions):**
- 58: `image_size_overflow`, in a 1.0 session:
  - RGB888 with `stride × height` above 2³² − 1 and `data_size` equal to the product
    modulo 2³²: a violation;
  - the largest RGB888 image whose product fits in 32 bits: accepted, so no valid legacy
    stream is refused.

**Rendering references** (Python reference client, not wire vectors):
- vectors 46–49 rendered over a known background;
- MASK1 exact;
- MASK2 equal to the reference formula of §5.5 (the reference renderer computes `R`
  exactly, with no tolerance);
- the part-drawing rule of §5.4 checked by rendering in 16-row bands and whole.

## 11. Review outcome

The four points left open were settled on 2026-12-07 (D-107):
1. **Repeated feature ids:** a violation in 1.2 sessions only. 1.0 and 1.1 keep their
   behaviour (§3, rule 5).
2. **Missing masks:** nothing is drawn, with a local diagnostic. Validation of malformed
   messages and resource kinds is unchanged (§5.2).
3. **Display changes:** another drawing implementation is allowed only if it still meets
   the negotiated semantics. Otherwise the client reconnects. MASK2 is never reduced to
   two levels (§7).
4. **Overflow validation:** applies to every image format in every version, and
   invalidates no valid legacy stream (§6, vector 58).

The candidate is still not frozen. The freeze is checkpoint 1.2-F.
