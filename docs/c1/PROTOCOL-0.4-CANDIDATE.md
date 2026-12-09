# Protocol 0.4: candidate specification (checkpoint C1)

**Status: candidate for review, not normative.** `docs/PROTOCOL.md` (0.3) stays the normative
text until this candidate is approved. It is then merged into `PROTOCOL.md`, section by section,
together with the vectors (`protocol/vectors/`), before any code changes. Design rationale and
the client cache architecture are in `IMAGES-AND-MEMORY.md`. The proposed decisions are
D-124 to D-129 (`docs/DECISIONS.md`).

This text lists only what changes from 0.3. Each item gives the 0.3 section it replaces or
extends. Every section not listed here stays as it is in 0.3. Key words follow §0.

Scope: compressed image transport, image limits, image placeholders and the image-resource
lifecycle. Nothing else changes, outside the version number.

---

## C.1 Version (§6.2)

This document defines **0.4**. The exact-match rule holds unchanged: a 0.4 peer refuses a 0.3
preamble, with a reason that names both versions. No compatibility with 0.3 is kept.

## C.2 Transport codecs (new §4.4)

An image resource has a **decoded form** and an **encoded form**:
- The decoded form is the image as 0.3 defines it: a pixel or coverage `format` (§4.1),
  `width`, `height`, and `decoded_size = stride × height` bytes in the layout of §4.2 or §9.9.1.
- The encoded form is the bytes that `IMAGE_DATA` carries: `encoded_size` bytes in a
  transport **codec**.

The codec never changes the decoded format, and the decoded format never changes the codec.

| id | Codec | Encoded form | Decoding | Enabled by |
|---|---|---|---|---|
| 0 | RAW | the decoded form itself; `encoded_size = decoded_size` | identity | always |
| 1 | DEFLATE | a zlib stream (RFC 1950) whose output is the decoded form (§C.3) | exact | feature 11 IMAGE_DEFLATE |
| 2 | JPEG | a baseline JPEG stream in the profile of §C.4 | lossy, within the tolerance of §C.4.4 | feature 12 IMAGE_JPEG |
| 3–0x6F | reserved | | | |
| 0x70–0x7F | platform-specific | | | |
| 0x80–0xFE | experimental | | | |

Allowed combinations:

| Codec | Pixel formats (session format) | Coverage formats (MASK1, MASK2) |
|---|---|---|
| RAW | yes | yes |
| DEFLATE | yes | yes |
| JPEG | PAL8, RGB555, RGB565, RGB888; width ≤ 4096 | **no**: masks are always lossless |

Any other combination is a `PROTOCOL_VIOLATION`. So are a codec that is not enabled, and a
reserved codec id.

## C.3 DEFLATE profile (new §4.5)

- **Stream.** The encoded form is exactly one zlib stream (RFC 1950) and nothing after it:
  - CMF: CM = 8 and CINFO ≤ 7;
  - FLG: `(CMF × 256 + FLG) mod 31 = 0`, and FDICT = 0;
  - then DEFLATE data (RFC 1951);
  - then the Adler-32 of the decoded form, big-endian.
- **Minimum size.** `encoded_size ≥ 7`.
- **Output.** The decompressed output is exactly `decoded_size` bytes. The rules of §4.2 and
  §9.9.1 apply to it: padding sent as 0, ignored by the receiver.
- **Checked at completion (§C.6).** The two header bytes, and nothing else.
- **Checked at decoding.** The receiver MUST stop and treat the image as failed (§C.6) when any
  of the following holds:
  - the data is invalid;
  - the output would exceed `decoded_size`;
  - the stream ends before `decoded_size` bytes;
  - input remains after the stream ends;
  - the Adler-32 does not match.

## C.4 JPEG profile (new §4.6)

### C.4.1 Structure

The encoded form is one baseline sequential DCT image (ITU-T T.81, process with 8-bit samples
and Huffman coding). It is held to this narrow profile:

1. The first two bytes are SOI (`FF D8`), and the last two bytes are EOI (`FF D9`). Nothing
   follows EOI.
2. Between SOI and SOS, only these segments appear:
   - APP0–APP15 and COM, each with a valid length. The receiver skips them and does not
     interpret them; colour is always as in §C.4.3.
   - DQT: Pq = 0 (8-bit), Tq 0–3, all 64 values from 1 to 255.
   - DHT: Tc 0 or 1, Th 0 or 1. The counts sum to at most 256. The code lengths form a valid
     prefix code (the Kraft sum is at most 1, and no code is all 1-bits). DC symbol values
     are at most 11.
   - Exactly one SOF0, with these values:
     - P = 8;
     - Y = `height` and X = `width` of `REGISTER_IMAGE` (Y ≠ 0, so DNL never occurs);
     - Nf = 1 or 3, with distinct component ids;
     - Nf = 1: H = V = 1;
     - Nf = 3: the first component has (H, V) ∈ {(1,1), (2,1), (2,2)} and the other two have
       (1,1);
     - each Tq refers to a table defined before the SOF0.
3. Exactly one SOS:
   - Ns = Nf, with the components in SOF0 order;
   - Td and Ta are 0 or 1, and refer to tables already defined;
   - Ss = 0, Se = 63, Ah = Al = 0.
4. Entropy-coded data runs from SOS to the final EOI:
   - every `FF` byte in it is followed by `00`;
   - a run of `FF` fill bytes may come only right before the final EOI.
5. Every other marker is a violation. That includes SOF1–SOF15, DRI, RST0–7, DNL, DHP, EXP,
   JPG, a second SOF or SOS, and any marker after SOS other than the final EOI.

### C.4.2 Validation split

- **At completion (§C.6), with no entropy decoding:** rules 1–5. The walk is linear in
  `encoded_size`. A failure is a `PROTOCOL_VIOLATION`.
- **At decoding:** invalid Huffman codes, coefficient overflow and premature end of the
  entropy-coded data. A decoder warning of any kind counts as a failure too. The image becomes
  FAILED (§C.6).

### C.4.3 Colour

- Nf = 3 is YCbCr as defined by JFIF (full-range BT.601).
- Nf = 1 is grey, with R = G = B = Y.
- The decoded samples are 8-bit R, G, B. They are converted to the session pixel format by
  §C.5.

### C.4.4 Accuracy (provisional)

- JPEG decoding is not bit-exact across decoders.
- A receiver's IDCT MUST meet the accuracy of the IJG "islow" integer method or better.
- Chroma upsampling may differ between decoders.
- Conformance is judged before format conversion, against the reference decoder of the test
  suite (`IMAGES-AND-MEMORY.md` §9). Every 8-bit channel stays within ±T of the reference.
- T is fixed at C2 from measurements. The proposed starting value is T = 8 at the 99.9th
  percentile of pixels, with a mean absolute error ≤ 1.

## C.5 Conversion of JPEG output to the session pixel format (new §4.7)

This applies only to JPEG. RAW and DEFLATE carry the server's exact pixels.

| Session format | Pixel from 8-bit (r, g, b) |
|---|---|
| RGB555 | `(r >> 3) << 10 \| (g >> 3) << 5 \| (b >> 3)` |
| RGB565 | `(r >> 3) << 11 \| (g >> 2) << 5 \| (b >> 3)` |
| RGB888 | bytes b, g, r |
| PAL8 | the PAL8 index chosen as described below |

PAL8 index: let `e(v) = (v << 3) \| (v >> 2)`. Take the entry of the session `PALETTE` nearest to
`(e(r >> 3), e(g >> 3), e(b >> 3))`. The distance is the sum of squared differences of the 8-bit
components. On a tie, the lowest index wins. Because the colour is first reduced to 15 bits, a
client can use a lookup table of 32 768 entries.

The truncating conversions match the server's existing conversion for RAW images. Dithering is
not applied.

## C.6 Image resources (replaces §9.4)

**REGISTER_IMAGE** (`0x0402`), payload of exactly 20 bytes:

| Field | Type | Meaning |
|---|---|---|
| image_id | `u32` | ≠ 0, not currently registered |
| width | `u16` | ≥ 1 |
| height | `u16` | ≥ 1 |
| format | `u8` | the session pixel format, or a coverage format with its feature (§9.9.2) |
| codec | `u8` | §C.2 |
| reserved | `u16` | 0 |
| decoded_size | `u32` | equal to `stride × height` of `format` (§4.2, §9.9.1) |
| encoded_size | `u32` | the number of `IMAGE_DATA` bytes that follow; = `decoded_size` for RAW |

**IMAGE_DATA** (`0x0403`) and **FREE_IMAGE** (`0x0404`): unchanged, except that the chunks cover
`encoded_size` bytes.

**Lifecycle.** The receiver holds every registered image in one of these states:

| State | Entered by | Drawable | Counts against `image_budget` |
|---|---|---|---|
| RECEIVING | `REGISTER_IMAGE` accepted | no: a `DRAW_IMAGE` or `DRAW_MASK` that refers to it is a `PROTOCOL_VIOLATION` (as in 0.3) | encoded cost |
| AVAILABLE | the last byte arrived and the completion checks passed | yes; decoded on demand (§C.9) | encoded cost; a decoded copy is the client's own business (§C.9) |
| FAILED | decoding failed (§C.3, §C.4.2) | as the placeholder "Image decoding failed" | encoded cost, until freed |

`FREE_IMAGE` removes the image from any state. A FAILED image is not decoded again in the
session.

**Validation, in order:**

1. **At `REGISTER_IMAGE`.** Each of the following is a `PROTOCOL_VIOLATION`:
   - the field rules above;
   - the combinations of §C.2;
   - `decoded_size ≠ stride × height` (computed per §11.1);
   - RAW with `encoded_size ≠ decoded_size`;
   - DEFLATE with `encoded_size < 7`;
   - `encoded_size > max_encoded`;
   - a codec other than RAW with `64 + decoded_size > max_decoded` (§C.8).

   Then come the budget and allocation checks of §C.8. They refuse non-fatally.
2. **At `IMAGE_DATA`.** As in 0.3: chunks in order, contiguous, and inside `encoded_size`.
3. **At completion** (the chunk that reaches `encoded_size`). RAW: none. DEFLATE: the header
   (§C.3). JPEG: the structure (§C.4.1). A failure is a `PROTOCOL_VIOLATION`.
4. **At first decoding.** The checks of §C.3 and §C.4.2. A failure makes the image FAILED and
   is reported once with `CLIENT_ERROR DECODE_FAILED`. It is not a protocol violation, because
   it can be found long after the document that carried the image.

Every allocation made for an image is sized from `decoded_size` and `encoded_size` only, after
these fields have passed step 1. Nothing in the encoded data sizes an allocation: not JPEG
header fields, and not DEFLATE lengths.

Images persist across documents for the whole session, as in 0.3.

## C.7 IMAGE_PLACEHOLDER object (new §9.10, opcode `0x0307`)

The server sends `IMAGE_PLACEHOLDER` in place of a `DRAW_IMAGE` when it does not send the
image.

| Field | Type | Meaning |
|---|---|---|
| header | | §9.2 (`object_id`, `parent_id`, `paint_order`, `header_flags`, `clip`) |
| dest | `fxrect` | the destination the image would have had |
| reason | `u8` | 1 TOO_LARGE, 2 CACHE_FULL, 3 UNAVAILABLE, 4 DECODING_FAILED |
| reserved | `u8` | 0 |

- **Reasons:**
  - TOO_LARGE: the image exceeds `max_encoded`, `max_decoded`, or the JPEG width limit under
    every codec the server could use.
  - CACHE_FULL: the image does not fit the budget of §C.8 together with the document's other
    images.
  - UNAVAILABLE: the server could not capture or encode the image.
  - DECODING_FAILED: the client earlier reported `DECODE_FAILED` for the same pixels in this
    session.
- Any other reason value is a `PROTOCOL_VIOLATION`. So is `dest.w = 0` or `dest.h = 0`.
- **Cost:** 32 (§9.8). It is an object, so the paint-order and parent rules of §9.1 and §9.2
  apply to it.
- **Images are never omitted silently.** A server that does not send an image it would have
  drawn MUST send an `IMAGE_PLACEHOLDER` with the same header and destination. The rule
  covers pixel images. For masks, §9.9.2 is unchanged.

### C.7.1 Drawing a placeholder (replaces the placeholder sentence of §9.3)

A client draws a placeholder in these cases:
- for an `IMAGE_PLACEHOLDER`, with its reason;
- for a `DRAW_IMAGE` it cannot draw, with a local reason:
  - "Image unavailable": not held, or refused without a recorded cause;
  - "Image cache full": refused for budget or memory, or no decoding memory at paint time;
  - "Image decoding failed": FAILED.

Requirements:
- It MUST paint the whole of `dest ∩ clip` opaquely, so the area is never left unpainted.
- It MUST show the English text of the reason:
  - "Image too large";
  - "Image cache full";
  - "Image unavailable";
  - "Image decoding failed".
- It SHOULD repeat that text down the area, at fixed document-space intervals of at most 256
  px, so that any visible slice of a tall placeholder carries the text. The positions are fixed
  in document space, not in viewport space, so that scrolled pixels stay correct.
- When the area is too small for the text, the fill and the border suffice.
- Interactive regions, clipping, layers and scrolling are unaffected. Links over a placeholder
  keep working, because they are separate objects (§9.5).

A missing **mask** still draws nothing (§9.9.2).

## C.8 Image budget (replaces §5.6 LIMITS and §10.5)

**LIMITS** (TLV `0x0005`), payload of exactly 28 bytes:

| Field | Type | Meaning |
|---|---|---|
| max_message | `u32` | as 0.3 |
| document_budget | `u32` | as 0.3 |
| max_images | `u32` | ≥ 1; the most images registered at once |
| image_budget | `u32` | **A**: the aggregate image-memory ceiling, in cost units |
| decode_reserve | `u32` | **R**: the room kept for decoded images; R ≤ A |
| max_encoded | `u32` | the largest `encoded_size` of one image; ≤ A − R |
| max_decoded | `u32` | the largest `64 + decoded_size` of one image that needs decoding; ≤ A |

Values that break these relations are an `UNSUPPORTED_CAPABILITY` (fatal) from the server.

**Costs** (replaces §4.3):
- `encoded_cost = 64 + encoded_size`;
- `decoded_cost = 64 + decoded_size`.

RAW images need no decoding. Their encoded form is their drawable form.

**Server obligations:**
- The server manages the encoded resources, as in 0.3. Let:
  - U = Σ `encoded_cost` over the registered images;
  - D = the largest `decoded_cost` among the non-RAW images that the document being sent (from
    `BEGIN_DOCUMENT`) refers to. Outside a document, the last document. D = 0 when there are
    none.
- At every point of the stream, the server MUST keep **U ≤ A − max(R, D)**.
- It MUST respect `max_images`, `max_encoded` and `max_decoded`.
- It frees images with `FREE_IMAGE` to make room. It MUST NOT free an image that the document
  being sent has referred to, or will refer to. Outside a document, that means the last
  document.
- An image that cannot be fitted under these rules is not sent. The server sends an
  `IMAGE_PLACEHOLDER` with TOO_LARGE or CACHE_FULL in its place.

**Client obligations:**
- The client MUST keep every encoded resource until it is freed. It MUST NOT evict one on its
  own.
- Decoded copies are local. The client MAY discard them at any time.
- It keeps (encoded resources held) + (decoded copies held) ≤ A, in cost units. The server's
  rule leaves room for at least max(R, D) of decoded copies, so the largest image of the current
  document can always be decoded on its own.
- If a `REGISTER_IMAGE` would make U exceed A − R, or exceed `max_images`, the client MUST
  refuse it:
  - it does not store the image;
  - it sends `CLIENT_ERROR CACHE_OVERFLOW` (non-fatal, subject = `image_id`);
  - it ignores that image's `IMAGE_DATA`;
  - it draws "Image cache full" wherever the image is used.
- If allocating the encoded form fails, it does the same with `OUT_OF_MEMORY`.
- The server MUST then consider the image not registered. It MAY reuse the id later.
- **Decoding memory.** When the client cannot get the memory to decode an AVAILABLE image at
  paint time, it draws "Image cache full". It MAY report `CLIENT_ERROR DECODE_NO_MEMORY` (once
  per image per document revision). The image stays registered and AVAILABLE.
- A new session starts with an empty cache on both sides.

## C.9 Decoded copies (new, informative)

The protocol does not define how a client stores decoded images. It defines only the room the
server leaves for them (§C.8). The Win32 design (a client-local least-recently-used cache of
decoded images, decoded before the bands are painted) is in `IMAGES-AND-MEMORY.md`.

## C.10 Errors (extends §10.6)

| Code | Name | Sent by | Fatal |
|---|---|---|---|
| 12 | DECODE_FAILED | client | no; subject = image_id. The image stays registered and FAILED. The server SHOULD free it, and SHOULD send DECODING_FAILED placeholders for the same pixels for the rest of the session |
| 13 | DECODE_NO_MEMORY | client | no; subject = image_id. The image stays registered and AVAILABLE; it was shown as a placeholder for lack of decoding memory |

The 0.3 codes CACHE_OVERFLOW (8) and OUT_OF_MEMORY (11) keep their meaning: the registration
was refused.

## C.11 Features (extends §5.9)

| id | Name | When enabled |
|---|---|---|
| 11 | IMAGE_DEFLATE | the server may register images with codec DEFLATE |
| 12 | IMAGE_JPEG | the server may register pixel images with codec JPEG |

They have no dependencies. A client lists one only if it can decode any conforming stream of
that codec within its `max_decoded`, plus the workspace it reserves for decoding.

## C.12 Messages and document rules (extends §7.3, §9.1, §9.8, §9.9.2)

- §7.3: add `0x0307 IMAGE_PLACEHOLDER, S → C, §9.10`.
- §9.1: `IMAGE_PLACEHOLDER` is an object. The rule that all `IMAGE_DATA` arrives before the
  first reference applies to encoded data.
- §9.9.2: a mask's codec is RAW or DEFLATE. JPEG is a `PROTOCOL_VIOLATION` (§C.2).

## C.13 Integer arithmetic (extends §11.1)

| Quantity | Check |
|---|---|
| `stride × height` | as 0.3, now compared with `decoded_size` |
| `64 + encoded_size`, `64 + decoded_size`, running U, U + new cost, `A − max(R, D)` | without wrapping; an overflow means the limit is exceeded |
| `IMAGE_DATA` offset + length | within `encoded_size`, without wrapping |
| JPEG segment lengths, the walk position | within `encoded_size`, without wrapping |
| DEFLATE output position | never past `decoded_size`; the decoder's output space is exactly the remaining bytes |
| JPEG output | rows ≤ `height`, columns = `width`; a decoded scanline longer than `width` is a failure |

## C.14 Vectors (extends §11)

All existing vectors are regenerated for 0.4: the preamble version, the `LIMITS` layout and the
`REGISTER_IMAGE` layout change. New vectors are planned in `IMAGES-AND-MEMORY.md` §9, phase C2a.
Every new rule above has one positive vector and, where it can fail, one negative vector.

For DEFLATE, the canonical description includes the SHA-256 of the decoded form, since the
decoding is exact. For JPEG, the vectors test structure only. Pixels are tested by the codec
test corpus, against the tolerance of §C.4.4.
