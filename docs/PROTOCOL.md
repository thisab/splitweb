# Splitweb display protocol, version 0.5

This document is the normative specification of the wire protocol between a Splitweb
server, which runs a web engine and owns page state, and a Splitweb client, which draws a
retained display tree and handles scrolling and input locally. It is platform-neutral:
nothing here depends on a particular operating system, graphics API or font technology.
How a given platform implements the client is described in a client profile under
`docs/clients/`. A practical guide is in `docs/IMPLEMENTING_A_CLIENT.md`. The protocol is
carried by a channel defined in §6.1: in this version, plaintext TCP on a trusted network
(D-140); a future secure channel is described in `docs/SECURITY.md`.

Every protocol change starts in this document and in `protocol/vectors/`, and only then
goes into code. Design rationale is in `docs/DECISIONS.md` (D-026 onward; D-114 for the
0.x series; D-124 to D-129 for 0.4; D-191 to D-194 for 0.5, amended by D-200, D-214 and D-232).

**Status: experimental, version 0.5** (D-114 to D-116, D-124 to D-129; 0.4 frozen 2026-12-09; 0.5, page
interaction, D-191 to D-194, frozen 2026-12-16; amended before any release by D-200, a pre-release
correction of the server's processing that keeps the wire format and the version, with no backward
compatibility required). The client of release 0.5-A (2026-12-18) implements this version. Two later
additions keep the wire format, the version and that client's compatibility: regions inside frames
(§9.5.1 and the frame checks of §10.12 step 4, D-214) and the automatic refresh after an interaction
(§10.13.2, D-232). Both are server rules: a client that implements §9.5 and §10.13.1 needs
nothing more. While the major version is 0:
- this document describes one version, the current one;
- any change may break compatibility, and every change to the wire format or to the
  meaning of a message, field or value increments the minor version;
- peers speak exactly one version and refuse any other at the preamble (§6.2, §6.3).

Changes are still made here and in `protocol/vectors/` first, with their rationale in
`docs/DECISIONS.md`. Wire semantics never change silently, and the expected results in
`protocol/vectors/` are never adjusted merely to match an implementation.

**Earlier specifications** are kept in Git history, not as requirements:
- version 1.0 as of commit `88fec31`, and version 1.1 as of commit `b90ea85`;
- version 0.1 (the 0.x restart, without the scroll position) as of commit `e4794a8`;
- version 0.2 (scroll position; masks specified, not implemented) as of commit `32e2c5a`;
- the 1.2 candidate, `docs/m2/PROTOCOL_1_2.md`, as of commit `fd9d7cf`, merged here as
  §9.9 and §10.9;
- the scroll and mask proposals it superseded, `docs/m2/SCROLL_PROPOSAL.md` and
  `docs/m2/MASK_PROPOSAL.md`, as of commit `9391363`;
- version 0.3 (coverage masks implemented) as of commit `a29648b`;
- the 0.4 candidate, `docs/c1/PROTOCOL-0.4-CANDIDATE.md`, kept as a historical design
  reference and merged here as §4.3–§4.7, §5.6, §9.4, §9.10 and §10.5;
- version 0.4 as of commit `f53af09`;
- the 0.5 draft, `docs/d/D9-PROTOCOL-0.5.md`, kept as a historical design reference with its
  review, and merged here, with the final corrections of D-194, as §5.9 (feature 13), §9.1
  (SAME_PAGE), §9.5, §9.8, §10.3, §10.9 (RESTORE) and §10.10–§10.14.

**Implementation status (informative).** Scroll position (§10.9, feature 8) is
implemented as of 0.2. Coverage masks (§9.9, features 9 and 10) are implemented as of
0.3 by this repository's decoders (the Python reference and libsplitweb). The Win32
client draws them and lists them where its display allows (0.x-M2, D-117; accepted
2026-12-09 after host and physical validation); the servers do not enable them yet, since they produce no masks (§5.9;
`docs/ROADMAP.md`, checkpoint 0.x-M3).

**0.5 (page interaction, informative).** Version 0.5 adds feature 13 INTERACTION: buttons,
checkboxes and text fields as regions, `INPUT_TEXT`, `INTERACTION_RESULT`, refreshes of the
same page load (`BEGIN_DOCUMENT` SAME_PAGE, `SCROLL_TO` RESTORE) and one late recapture. The
`CLICK` layout changes in every session (§10.3). Design and rationale: `docs/d/D9-INTERACTION.md`.
Implementation proceeds in the order decoder, libsplitweb, server, Win32 client (D-194).

**0.4 clarifications.** §4.6.4 (D-145, 2026-12-11): the islow IDCT floor and the provisional
numerical bounds are removed; fidelity measures are informative. No wire change.

**0.4 implementation status (informative).** Image codecs, the image budget and image
placeholders (§4.3–§4.7, §5.6, §9.4, §9.10, §10.5) are frozen as of 2026-12-09. Checkpoint C2
implements them in phases. As of phase C2b, `protocol/vectors/`, the Python reference
(`refclient/`) and libsplitweb implement 0.4 (libsplitweb without image decoding, which arrives
in phase C2c). Phases C2c to C2f (accepted 2026-12-10) added decoding to libsplitweb and moved
the Win32 client to 0.4 (host-validated). In C2g the servers and the synthetic tools moved to
0.4, and the frozen 0.3 copies used during the migration were removed (phase g5); the
repository implements 0.4 only. The 0.3 reference remains available in Git history (commit
`a39a560`). The 0.4 Win32 client has been run on one physical machine (Pentium MMX 233,
Windows 98) against the synthetic server, with RAW, DEFLATE and JPEG images in RGB555 and PAL8
(2026-12-11); broader physical validation belongs to checkpoint D. 0.4 remains experimental. The client and server policies that sit on top of these wire rules (memory
budget constants, decoding schedule, encoding choice) are not part of this specification: they are in `docs/IMAGES.md`.

## 0. Conventions

The key words "MUST", "MUST NOT", "REQUIRED", "SHALL", "SHALL NOT", "SHOULD", "SHOULD NOT",
"RECOMMENDED", "NOT RECOMMENDED", "MAY" and "OPTIONAL" in this document are to be
interpreted as described in BCP 14 (RFC 2119, RFC 8174) when, and only when, they appear in
all capitals, as shown here.

"Peer" means either end of the connection. Hexadecimal numbers are written `0x…`. Sizes are
in bytes unless stated otherwise.

Primitive types: `u8`, `u16`, `u32`, `u64` (unsigned), `i32` (two's
complement); all multi-byte
integers are **little-endian**. Messages are serialized field by field, with no implicit
padding. `bstr8` is a `u8` length followed by that many bytes; `bstr16` likewise with a
`u16` length. `fx` and `ufx16` are defined in §2.2, `color` and `fxrect` in §9.2.

## 1. Model

- The server is the authoritative owner of page state, including layout. The client holds
  a **retained display tree**: a flat, ordered list of objects for the current document,
  which it repaints, scrolls and hit-tests locally.
- A **document** is the complete display tree of one page state. This version always sends
  whole documents. Each document has a **revision** that increases within a session.
- The display tree carries three independent kinds of content:
  - **visual** objects (rectangles, text runs, images), which say how the page looks;
  - **interactive regions**, which say where and how the user can act;
  - **semantic text** (optional), which carries the page's text for selection, search or
    accessibility, independently of how it is drawn.

  An element drawn as an image keeps its own interactive regions and semantic text.
- Coordinates are in **document space**: (0, 0) is the top-left corner of the page as laid
  out by the server with the viewport scrolled to the top. The client applies its own
  scroll offset, except for objects in fixed or sticky layers (§9.6).

## 2. Units, fixed-point values and rounding

### 2.1 Units

The unit of length is the **CSS pixel** of the server's layout. In this version one CSS pixel
equals one device pixel of the client.

### 2.2 The `fx` type

Coordinates, sizes, font sizes, font metrics, border widths and text advances are
transmitted as **`fx`**: a signed 32-bit integer in **26.6 fixed point**, representing
`v / 64` CSS pixels. 1 px = `64`, 0.5 px = `32`; the resolution is 1/64 px and the range is
about ±33,554,432 px. **`ufx16`** is an unsigned 16-bit integer with the same 26.6 meaning
(0 to 1023.984375 px).

### 2.3 Rounding

Where a client needs an integer device pixel, it MUST compute

```
round(v) = floor((v + 32) / 64)        integer arithmetic: (v + 32) >> 6, arithmetic shift
```

which rounds halves towards +∞ for both signs. Clients MUST round **edges**, not sizes, and
derive sizes from rounded edges:

- A rectangle `(x, y, w, h)` covers device columns `round(x)` (inclusive) to `round(x + w)`
  (exclusive), and rows `round(y)` to `round(y + h)`. It is empty if either range is empty.
- A border of width `b > 0` is drawn `max(1, round(b))` device pixels wide.
- Scrolling is in whole device pixels. A document position `p` appears on screen at
  `round(p) − scroll`.

### 2.4 Text positions

A `TEXT` object (§9.3) gives the origin `x` of its first character, a baseline `y` and one
advance `a[i]` per character. Character origins are **accumulated in `fx` before any
rounding**:

```
o[0]   = x
o[i+1] = o[i] + a[i]          exact integer arithmetic
```

Character `i` is drawn with its origin at device x `round(o[i])` and its baseline at device
y `round(y)`. A client that needs per-character device advances (for example a drawing API
that takes an array of distances) MUST use `d[i] = round(o[i+1]) − round(o[i])`. Because
rounding is applied to accumulated positions, the position error of any character never
exceeds 1/2 px, however long the run.

A server that derives positions in a finer or floating-point unit SHOULD quantize the
**positions** to `fx` and send each advance as the difference of consecutive quantized
positions, `a[i] = q(p[i+1]) − q(p[i])`. Quantizing each advance separately accumulates
the rounding error along the run: measured against Chromium, up to 0.33 px per line
(`docs/m2/README.md`, D-046).

The **baseline** is the alphabetic baseline. A glyph cell extends from `y − ascent` to
`y + descent`, using the client font's metrics (§5.7).

Text runs are drawn left to right, one glyph per character, at the given origins. The
server MUST NOT send as `TEXT` a run whose correct rendering needs more than that
(combining marks, ligatures, complex scripts, right-to-left text). Such runs are sent as
images.

## 3. Charsets

### 3.1 Registry

Text in `TEXT`, `SEMANTIC_TEXT`, document titles and `NAVIGATE` is encoded in the session
**charset**, negotiated in the handshake (§6.4) from this registry:

| id | Name | Bytes per character | Mapping |
|---|---|---|---|
| 1 | `windows-1252` | 1 | WHATWG Encoding Standard index `windows-1252`, except that bytes 0x81, 0x8D, 0x8F, 0x90 and 0x9D are **undefined** |
| 2 | `cp437` | 1 | IBM code page 437 as in the Unicode Consortium's `CP437.TXT` (bytes 0x20–0xFF) |
| 3 | `cp850` | 1 | IBM code page 850 as in `CP850.TXT` (bytes 0x20–0xFF) |
| 4 | `iso-8859-1` | 1 | byte value = code point |
| 5 | `iso-8859-15` | 1 | ISO/IEC 8859-15 |
| 6 | `utf-8` | 1–4 | RFC 3629; one character = one Unicode scalar value |
| 7–0x6FFF | reserved | | |
| 0x7000–0x7FFF | platform-specific | | |
| 0x8000–0xFFFE | experimental | | |

In every charset the server MUST NOT send control characters: U+0000–U+001F, U+007F and
U+0080–U+009F (in a single-byte charset, the bytes that map to them, such as 0x80–0x9F in
`iso-8859-1`). In single-byte charsets it MUST NOT send a byte whose mapping is undefined.
In `utf-8` it MUST NOT send ill-formed sequences (overlong forms, surrogates, truncated
sequences). The pictographic glyphs that code page 437 assigns to bytes 0x01–0x1F are not
used.

### 3.2 Characters and advances

- In **single-byte charsets**, a character is one byte. The `i`-th advance of a `TEXT`
  object belongs to its `i`-th byte, and a single-byte advance table (§5.7) is indexed by
  byte value.
- In **`utf-8`**, a character is one Unicode scalar value of 1–4 bytes. The `i`-th advance
  belongs to the `i`-th scalar value, not to the `i`-th byte. Advance tables are keyed by
  code point.
- The server converts page text to the session charset. A run containing a character that
  cannot be represented, or that the client cannot draw, is sent as an image, and MAY also
  be sent as `SEMANTIC_TEXT` with the LOSSY flag (§9.7).

## 4. Pixel formats

### 4.1 Registry

| id | Name | Bits per pixel | Kind | Status |
|---|---|---|---|---|
| 1 | PAL8 | 8 | pixel | defined |
| 2 | RGB555 | 16 | pixel | defined |
| 3 | RGB565 | 16 | pixel | defined |
| 4 | RGB888 | 24 | pixel | defined |
| 5 | MONO1 | 1 | pixel | reserved |
| 6 | GRAY8 | 8 | pixel | reserved |
| 7 | RGBA8888 | 32 | pixel | reserved |
| 8 | MASK1 | 1 | coverage | defined, feature 9 (§9.9) |
| 9 | MASK2 | 2 | coverage | defined, feature 10 (§9.9) |
| 10–0x6F | reserved | | | |
| 0x70–0x7F | platform-specific | | | |
| 0x80–0xFE | experimental | | | |

A peer MUST NOT send a format it has not negotiated. Reserved formats MUST NOT be sent.
Only a pixel format can be the session pixel format. Coverage formats are the mask
resources of §9.9, laid out as that section says.

### 4.2 Layout

Image data is a sequence of rows, **top row first**. Each row holds `width` pixels, left to
right, followed by padding up to the row **stride**:

```
stride    = floor((width × bits_per_pixel + 31) / 32) × 4
data_size = stride × height
```

Padding bytes MUST be sent as 0 and MUST be ignored by the receiver.

| Format | Bytes per pixel | One pixel |
|---|---|---|
| PAL8 | 1 | index into the session palette (§5.4); MUST be lower than its entry count |
| RGB555 | 2 | **little-endian** 16-bit word: bit 15 = 0 (MUST be sent as 0, MUST be ignored), bits 14–10 red, 9–5 green, 4–0 blue |
| RGB565 | 2 | **little-endian** 16-bit word: bits 15–11 red, 10–5 green, 4–0 blue |
| RGB888 | 3 | bytes in the order **blue, green, red** |

A channel value `c` of `n` bits represents intensity `c / (2ⁿ − 1)`. Images are opaque: the
server flattens any transparency onto what is painted behind the image.

### 4.3 Image sizes and costs

An image resource has a **decoded form** and an **encoded form** (§4.4). The decoded form
is laid out by §4.2 (pixel formats) or §9.9.1 (coverage formats); its size is

```
decoded_size = stride × height        (called data_size in §4.2 and §9.9.1)
```

The encoded form is the `encoded_size` bytes that `IMAGE_DATA` carries. The image budget
(§10.5) uses two costs:

```
encoded_cost = 64 + encoded_size
decoded_cost = 64 + decoded_size
```

The constant 64 stands for per-image bookkeeping. How a client stores an image is outside
this specification, but its limits (§5.6) MUST be declared in these units.

### 4.4 Transport codecs

The codec never changes the decoded format, and the decoded format never changes the
codec.

| id | Codec | Encoded form | Decoding | Enabled by |
|---|---|---|---|---|
| 0 | RAW | the decoded form itself; `encoded_size = decoded_size` | identity | always |
| 1 | DEFLATE | a zlib stream whose output is the decoded form (§4.5) | exact | feature 11 IMAGE_DEFLATE |
| 2 | JPEG | a baseline JPEG stream in the profile of §4.6 | lossy (§4.6.4) | feature 12 IMAGE_JPEG |
| 3–0x6F | reserved | | | |
| 0x70–0x7F | platform-specific | | | |
| 0x80–0xFE | experimental | | | |

| Codec | Pixel formats (the session format) | Coverage formats (MASK1, MASK2) |
|---|---|---|
| RAW | yes | yes |
| DEFLATE | yes | yes |
| JPEG | PAL8, RGB555, RGB565, RGB888, with `width ≤ 4096` | **no**: masks are always lossless |

Any other combination is a `PROTOCOL_VIOLATION`. So are a codec that is not enabled for the
session, and a reserved or unimplemented codec id.

### 4.5 DEFLATE profile

- **Stream.** The encoded form is exactly one zlib stream (RFC 1950) and nothing after it:
  - CMF: CM = 8 and CINFO ≤ 7;
  - FLG: `(CMF × 256 + FLG) mod 31 = 0`, and FDICT = 0;
  - then DEFLATE data (RFC 1951);
  - then the Adler-32 of the decoded form, big-endian.
- **Minimum size.** `encoded_size ≥ 7`.
- **Output.** The output is exactly `decoded_size` bytes, laid out by §4.2 or §9.9.1.
  Padding is sent as 0 and ignored by the receiver.
- **Checked at completion (§9.4).** The two header bytes.
- **Checked at decoding.** Decoding fails (§9.4) when any of the following holds:
  - the data is invalid;
  - the output would exceed `decoded_size`;
  - the stream ends before `decoded_size` bytes;
  - input remains after the end of the stream;
  - the Adler-32 does not match.

  A receiver MUST give the decompressor exactly the remaining part of the decoded form as
  its output space, so no stream can write past it.

### 4.6 JPEG profile

#### 4.6.1 Structure

The encoded form is one baseline sequential DCT image (ITU-T T.81: 8-bit samples, Huffman
coding), held to this profile:

1. The first two bytes are SOI (`FF D8`) and the last two are EOI (`FF D9`). Nothing follows
   EOI.
2. Between SOI and SOS, only these segments appear:
   - APP0–APP15 and COM, each with a valid length. They are skipped and never interpreted.
     No metadata changes the colour interpretation of §4.6.3 or the image geometry. That
     covers JFIF and JFXX density and thumbnails, the Adobe APP14 colour transform flag,
     EXIF orientation, ICC profiles, and the component ids of SOF0. A decoder MUST be
     configured so that such segments have no effect. For example, a decoder that guesses
     the colour space from markers is told explicitly that Nf = 3 is YCbCr and Nf = 1 is
     grey.
   - DQT: Pq = 0, Tq 0–3, all 64 values from 1 to 255.
   - DHT: Tc 0 or 1, Th 0 or 1. The counts sum to at most 256. The code lengths form a valid
     prefix code (the Kraft sum is at most 1, and no code consists of 1-bits only). DC symbol
     values are at most 11.
   - Exactly one SOF0, with these values:
     - P = 8;
     - Y = `height` and X = `width` of `REGISTER_IMAGE`;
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

#### 4.6.2 Validation split

- **At completion (§9.4).** Rules 1–5, by a walk that is linear in `encoded_size`, with no
  entropy decoding. A failure is a `PROTOCOL_VIOLATION`.
- **At decoding.** Invalid Huffman codes, coefficient overflow, premature end of the
  entropy-coded data, and any condition the decoder reports as a warning. All of them make
  decoding fail (§9.4).

#### 4.6.3 Colour

- Nf = 3 is YCbCr as defined by JFIF (full-range BT.601).
- Nf = 1 is grey, with R = G = B = Y.
- Decoding yields 8-bit R, G, B samples. They are converted by §4.7.

#### 4.6.4 Accuracy

- JPEG decoding is not bit-exact across decoders. A receiver may use any IDCT, chroma
  upsampling and intermediate rounding that decodes the image of §4.6.1 with the colour
  semantics of §4.6.3. It is not required to reproduce the output of a particular decoder,
  and this specification sets no numerical bound on the difference.
- Every receiver keeps the structure rules (§4.6.1), the failure rules (§4.6.2), the colour
  semantics (§4.6.3), an output of exactly `width` × `height` pixels of 8-bit R, G and B
  samples, the conversion of §4.7 applied to those samples, and the resource limits of §10.5.
- An implementation documents its decoder configuration (library, IDCT method, chroma
  upsampling).
- Fidelity is evaluated, not bounded. The measures below compare a decoder's 8-bit R, G and B
  samples, before §4.7, with those of a reference decoder for the same stream, with
  `e = |c − c_ref|` for every sample of every channel of every pixel. Together with PSNR and
  SSIM against the source image (`docs/IMAGES.md`), they are engineering measurements used to
  evaluate decoder configurations jointly with speed, memory use and usability. They are
  informative.

| Measure (informative) | Definition |
|---|---|
| maximum error `E_max` | the largest `e` |
| percentile error `E_p999` | the 99.9th percentile of `e` |
| mean absolute error `E_mean` | the mean of `e` |

### 4.7 Conversion of JPEG output

This applies to JPEG only. RAW and DEFLATE carry the server's exact pixels.

| Session format | Pixel from 8-bit (r, g, b) |
|---|---|
| RGB555 | `(r >> 3) << 10 \| (g >> 3) << 5 \| (b >> 3)` |
| RGB565 | `(r >> 3) << 11 \| (g >> 2) << 5 \| (b >> 3)` |
| RGB888 | bytes b, g, r |
| PAL8 | the PAL8 index chosen as described below |

PAL8 index: let `e(v) = (v << 3) \| (v >> 2)`. Take the entry of the session `PALETTE` (§5.4)
nearest to `(e(r >> 3), e(g >> 3), e(b >> 3))`. The distance is the sum of squared differences
of the 8-bit components. On a tie, the lowest index wins. No dithering is applied. Because the
colour is first reduced to 15 bits, a client can use a lookup table of 32 768 entries.

## 5. Capabilities

### 5.1 TLV encoding

Capabilities are a list of **TLV** entries:

```
u16 type
u32 length       length of value, in bytes
u8  value[length]
```

A TLV list fills the rest of its message payload: entries follow each other until the
payload ends exactly. An entry whose length runs past the end of the payload is a protocol
violation. Inside a known entry, a value shorter or longer than its fields is a protocol violation.

| Type range | Use |
|---|---|
| 0x0000, 0xFFFF | invalid |
| 0x0001–0x6FFF | standard (this table) |
| 0x7000–0x7FFF | platform-specific, defined by client profiles |
| 0x8000–0xFFFE | experimental |

An entry of a standard type that this table does not define is a protocol violation.
Platform-specific and experimental entries (0x7000–0xFFFE) are permitted: a receiver that
does not implement such a type ignores the entry. An entry not marked repeatable MUST
appear at most once.

| Type | Name | Sent in | Repeatable | Required |
|---|---|---|---|---|
| 0x0001 | VIEWPORT | HELLO | no | yes |
| 0x0002 | PIXEL_FORMATS | HELLO | no | yes |
| 0x0003 | PALETTE | HELLO | no | if PIXEL_FORMATS lists PAL8 |
| 0x0004 | CHARSETS | HELLO | no | yes |
| 0x0005 | LIMITS | HELLO | no | yes |
| 0x0006 | FONT | HELLO | yes | no |
| 0x0007 | PEER_INFO | HELLO, HELLO_ACK | no | no |
| 0x0008 | FEATURES | HELLO, HELLO_ACK | no | no |

### 5.2 VIEWPORT

`u16 width`, `u16 height`: the client's drawing area in device pixels; width 64–8192,
height 48–8192.

### 5.3 PIXEL_FORMATS

`u8 count` (≥ 1), then `count` × `u8 format` (§4.1), in order of preference.

### 5.4 PALETTE

`u16 count` (1–256), then `count` × (`u8 r`, `u8 g`, `u8 b`): the colors the client
displays for PAL8 indices 0 … count − 1. The server MUST dither PAL8 images to these colors
only. The client SHOULD send the palette exactly as its display realizes it.

### 5.5 CHARSETS

`u8 count` (≥ 1), then `count` × `u16 charset` (§3.1), in order of preference.

### 5.6 LIMITS

| Field | Type | Meaning |
|---|---|---|
| max_message | `u32` | largest frame the client accepts, header included; ≥ 8192 |
| document_budget | `u32` | document memory budget, in document-cost units (§9.8); 0 = not declared |
| max_images | `u32` | the most images registered at once; ≥ 1 |
| image_budget | `u32` | **A**: the ceiling for all image storage, encoded and decoded, in cost units (§4.3) |
| decode_reserve | `u32` | **R**: room kept for decoded images; `R ≤ A` |
| max_encoded | `u32` | the largest `encoded_size` of one image; `max_encoded ≤ A − R` |
| max_decoded | `u32` | the largest `decoded_cost` of one image that needs decoding (codec ≠ RAW); `max_decoded ≤ A` |

- **Bounds.** `max_message` bounds one frame. `document_budget` bounds the display tree of one
  document. The image fields bound the images held across documents (§10.5).
- **Relations.** Values that break the relations above make the server answer with a fatal
  `UNSUPPORTED_CAPABILITY`.
- **Zero budget.** `image_budget = 0` is valid. It means the client cannot hold images, and
  every image is then sent as an `IMAGE_PLACEHOLDER` (§9.10).
- **How the values are chosen.** How a client computes its values is its own policy and is
  outside this specification. It SHOULD choose them so that holding A of images never depends
  on the operating system swapping.

### 5.7 FONT (repeatable)

Declares one font face the client can draw, with metrics the server uses to assess text
compatibility (§8.3). Fonts are optional; a client that declares none receives all text as
images.

| Field | Type | Meaning |
|---|---|---|
| face_id | `u16` | chosen by the client, ≥ 1, unique among its FONT entries |
| style | `u8` | bit 0 bold, bit 1 italic; other bits 0 |
| flags | `u8` | bit 0 SCALABLE (any whole-pixel size can be drawn); other bits 0 |
| charset | `u16` | the charset that this face's advance tables are keyed by |
| family | `bstr8` (ascii) | family name, for matching, e.g. `"Arial"` |
| strike_count | `u16` | number of strikes that follow; ≥ 1 unless SCALABLE |
| strikes | | `strike_count` × strike |

Each **strike** describes one size:

| Field | Type | Meaning |
|---|---|---|
| size | `u16` | em size in whole pixels, ≥ 1, unique within the face |
| ascent | `fx` | baseline to top of the cell, > 0 |
| descent | `fx` | baseline to bottom of the cell, ≥ 0 |
| table | `u8` | 0 none; 1 single-byte; 2 sparse |
| advances | | table 1: 256 × `ufx16` indexed by byte value, `0xFFFF` = no glyph. Table 2: `u16 n`, then `n` × (`u32 code_point`, `ufx16 advance`), strictly ascending by code point |

- A **bitmap-only** client declares faces without SCALABLE, with one strike per available
  size. Servers MUST support clients that have only such faces.
- A SCALABLE face MAY declare sample strikes; for other sizes the server scales the metrics
  of the nearest strike linearly, as an approximation.
- Table 1 is valid only when `charset` is single-byte, table 2 only for `utf-8`.

### 5.8 PEER_INFO

`bstr8 name`, `bstr8 platform` (both ascii), for logs only.

### 5.9 FEATURES

`u16 count`, then `count` × `u16 feature`. In `HELLO`: the features the client supports. In
`HELLO_ACK`: the subset the server enables for the session; absent means none. A peer MUST
NOT use a feature that is not enabled.

| id | Name | When enabled |
|---|---|---|
| 1 | SEMANTIC_TEXT | the server may send `SEMANTIC_TEXT` (§9.7) |
| 2 | STICKY_LAYERS | the server may send `LAYER` with mode STICKY (§9.6) |
| 3 | IMAGE_STRETCH | a `DRAW_IMAGE` destination may differ from the image size (§9.3) |
| 4 | IMPLICIT_ADVANCES | `TEXT` may omit advances and refer to the client's advance table (§9.3) |
| 5 | DEGRADED_TEXT | the client accepts degraded rendering of incompatible text (§8.3) |
| 6 | reserved | formerly NAVIGATION_CONTROLS; the navigation controls are part of every session (§10.7) |
| 7 | DOWNLOADS | the server may offer downloads; both peers send the download messages (§10.8) |
| 8 | SCROLL_POSITION | the server may send `SCROLL_TO` (§10.9) |
| 9 | MASKS | MASK1 resources and `DRAW_MASK` (§9.9) |
| 10 | MASKS_2BPP | MASK2 resources (§9.9); requires 9 |
| 11 | IMAGE_DEFLATE | the server may register images with codec DEFLATE (§4.5) |
| 12 | IMAGE_JPEG | the server may register pixel images with codec JPEG (§4.6) |
| 13 | INTERACTION | §9.5 regions of every kind; `INPUT_TEXT` (§10.10); `INTERACTION_RESULT` (§10.11); interaction processing (§10.12); the late recapture (§10.13); `BEGIN_DOCUMENT` SAME_PAGE (§9.1); `SCROLL_TO` RESTORE (§10.9); requires 8 |
| 14–0x6FFF | reserved | |
| 0x7000–0x7FFF | platform-specific | |
| 0x8000–0xFFFE | experimental | |

- A `HELLO_ACK` that enables a feature the client did not list in `HELLO` is a
  `PROTOCOL_VIOLATION`.
- A feature id that appears twice in one list is a `PROTOCOL_VIOLATION`.
- **Dependencies.** A list that contains a feature without the feature it requires (10
  without 9, 13 without 8) is a `PROTOCOL_VIOLATION`, in `HELLO` and in `HELLO_ACK`. The receiver
  checks this when it decodes the list, before any other use of it.
- Features are otherwise independent. The server enables any subset of the client's list
  that it implements and that satisfies the dependencies; enabling none is valid.
- A client lists a feature only if it implements it. For MASKS and MASKS_2BPP that means
  meeting §9.9.5 for MASK1, and for MASK2 on its display. For IMAGE_DEFLATE and IMAGE_JPEG
  it means being able to decode any conforming stream of that codec whose `decoded_cost` is
  at most `max_decoded`, with the decoding workspace it sets aside for this.
- **INTERACTION requires SCROLL_POSITION** because a refresh keeps the user's scroll
  position through `SCROLL_TO` RESTORE. Without INTERACTION a session behaves as in 0.4:
  LINK regions only, and `CLICK` follows links, with the 0.5 `CLICK` layout (§10.3).

### 5.10 Unknown and unimplemented capability values

- **Defined values only.** Every value in `PIXEL_FORMATS`, `CHARSETS` and `FEATURES` MUST
  be defined in this document, or lie in the platform-specific or experimental range of
  its registry. A reserved or invalid value is a `PROTOCOL_VIOLATION`. That includes
  feature 6, the reserved pixel formats 5–7, and the coverage formats 8 and 9 in
  `PIXEL_FORMATS`.
- **Unimplemented values are not errors.** A defined, platform-specific or experimental
  value that the receiver does not implement is skipped:
  - the server selects the first charset and the first pixel format it supports;
  - it never enables a feature it does not implement.
- **Listing.** A peer lists or enables only the features it implements (§5.9). A
  client whose decoder accepts masks but which cannot draw them by §9.9.5 does not list
  MASKS; a server that does not produce masks does not enable it.
- **Other unknown content.** Unknown TLV types follow §5.1, and unknown messages §7.1.

## 6. Connection, versions and handshake

### 6.1 Channel and transport

The application protocol (the preambles of §6.3 and the frames of §7) is an ordered byte
stream in each direction, carried by a **channel** over one TCP connection:

```
application protocol    preambles and frames (this document)
channel                 plaintext (this version); a secure channel in a later version
TCP
```

The application protocol is independent of the channel. No message, field or rule in this
document depends on which channel carries it, and implementing this document needs no
cryptographic code.

**Deployment requirement (D-140, D-142).** This version defines one channel, the plaintext
channel below, and it is the normal channel of a deployment on a **trusted network**: a LAN
isolated by its operator, on which every connected host is trusted. Network isolation is the
operator's responsibility. A cryptographic channel is not a prerequisite of this version or of
a release; one may be defined by a later version.

**Plaintext channel.** Application bytes are sent directly over TCP.

- It provides **no confidentiality**: anyone able to observe the network can read everything
  the session carries, including page text, images, addresses typed by the user and anything
  typed into pages.
- It provides **no authentication**: neither peer can tell that the other is the intended
  client or server; any host that can reach the server's port can open a session, and a host
  on the path can impersonate either peer.
- It provides **no integrity** beyond TCP's own checksums: a host on the path can modify,
  inject, drop or replay application bytes undetected.
- It MUST only be used on a trusted network. It MUST NOT be exposed to untrusted networks
  (for example the internet or a shared public network).
- It MUST be enabled by explicit configuration at both ends, and MUST NOT be selected
  automatically.
- Its default port is **8091**.
- These limitations do not relax any rule of this document: every received byte is still
  validated as §6.3 to §11 require, and a malformed or hostile stream is handled as those
  sections say, whatever the channel.

**Secure channel (not defined in this version).** The requirements of a future secure channel
are kept as the reference for that work (`docs/SECURITY.md`; D-055 candidates: TLS 1.3 with an
external pre-shared key, or a Noise pattern with a pre-shared key). Such a channel would provide
authenticated encryption of every application byte from the first byte of the preamble, mutual
authentication, per-client revocable credentials and in-order delivery without replay; no
application byte would be sent or passed to the decoder before the channel authenticated it; no
early data; and a failing secure channel would end the connection without falling back to
plaintext. The default secure port **8090** stays reserved for it.

**TCP.**

- One persistent connection per session, opened by the client, carries all requests,
  documents and keepalives. Both sides MUST allow the port to be configured.
- A server MUST NOT listen on all interfaces (`0.0.0.0`, `::`) unless explicitly configured
  to. (The reference server listens on `127.0.0.1` by default: **clients on other machines
  cannot connect until it is configured with its LAN address.**)
- Peers SHOULD disable Nagle's algorithm.
- After a lost connection the client MAY reconnect, which starts a new channel and a new
  session: no state (fonts, images, documents) survives.

### 6.2 Versions

The protocol version is `major.minor`. This document defines **0.5**.

- **While the major is 0, any change may break compatibility** with every earlier
  version, except the preamble (§6.3). Every change to the wire format, or to the meaning
  of a message, field or value, increments the minor version.
- **Exact match.** A session runs at exactly one version:
  - a server accepts a client preamble only with its own major and minor;
  - a client accepts a server preamble with status 0 only with its own major and minor.

  There is no negotiation of a lower version, and no rule for older peers.
- **Capabilities** are negotiated in `HELLO` and `HELLO_ACK` (§5, §6.4), independently of
  the version.
- **Freezing.** A later major version that freezes the protocol may define compatible
  minor versions again. Until then, builds of different versions refuse each other at
  the preamble, with a reason that names both versions.

### 6.3 Preamble (frozen)

Each direction starts with an unframed preamble. Its format is **frozen**: it MUST NOT
change in any version.

Client → server, 8 bytes:

| Field | Type | Value |
|---|---|---|
| magic | 4 bytes | `53 50 57 42` (`"SPWB"`) |
| major | `u8` | client major version |
| minor | `u8` | client minor version |
| reserved | `u16` | 0 |

Server → client, 8 bytes, plus a reason when refusing:

| Field | Type | Value |
|---|---|---|
| magic | 4 bytes | `53 50 57 42` |
| major | `u8` | the server's major version (with status 0, equal to the client's) |
| minor | `u8` | the server's minor version (with status 0, equal to the client's) |
| status | `u16` | 0 OK, 1 VERSION_UNSUPPORTED, 2 SERVER_BUSY |
| reason | `bstr16` (ascii) | **only if status ≠ 0**; the server then closes the connection |

- A server that receives a wrong magic MUST close the connection without sending anything.
  It SHOULD close a connection whose preamble has not arrived within 10 seconds.
- A client that receives a wrong magic MUST close the connection and report that the peer
  is not a Splitweb server.
- A server that receives a preamble with another major or minor version answers status
  1 `VERSION_UNSUPPORTED`, with a reason that names both versions (for example
  `client 0.3 not supported; server speaks 0.4`), and closes the connection. It decodes
  nothing after the client preamble. Because the client may already have sent `HELLO`
  (§6.4), the server SHOULD first shut down its sending side and discard what arrives
  until the client closes, for a bounded time: closing with unread input can reset the
  connection, and the client can then lose the refusal. The same applies to
  `SERVER_BUSY`.
- A client that receives status 0 with a major or minor other than its own MUST close
  the connection: the server accepted a version the client did not offer.
- A client that receives status 1 SHOULD show the reason to the user: it names the
  versions to match.
- After both preambles with status 0, each direction carries only frames.

### 6.4 HELLO and HELLO_ACK

The first frame from the client MUST be `HELLO`. The server answers `HELLO_ACK`, or a fatal
`ERROR UNSUPPORTED_CAPABILITY` if a required capability is missing or unusable (for
example, no charset or pixel format in common).

**HELLO** (`0x0101`, C → S): the payload is a TLV list (§5).

The client SHOULD send `HELLO` right after its preamble, without waiting for the server
preamble, and lists every feature it implements. The version is fixed by the preamble
(§6.2), so nothing in `HELLO` depends on the server's answer. If the server refuses the
preamble, it closes the connection without reading `HELLO`.

**HELLO_ACK** (`0x0201`, S → C):

| Field | Type | Meaning |
|---|---|---|
| session_id | `u32` | for logs |
| max_message | `u32` | largest frame the server accepts; ≥ 8192 |
| ping_interval | `u16` | seconds, ≥ 1 (§10.1) |
| charset | `u16` | the first entry of the client's CHARSETS that the server supports |
| pixel_format | `u8` | the first entry of PIXEL_FORMATS that the server supports |
| reserved | `u8` | 0 |
| tlvs | TLV list | FEATURES (enabled subset), PEER_INFO, others |

All pixel images of the session use the session pixel format. Coverage resources (§9.9)
use a coverage format, only with its feature.

### 6.5 Capabilities for the session's lifetime

Capabilities and features are fixed for the session. There is no renegotiation message.
- **The client remains bound by every enabled feature.** If its display changes (depth,
  format, palette), it MAY switch to another drawing implementation, but only one that
  still meets every enabled feature's semantics, including the MASK2 tolerance of §9.9.5.
- **If it cannot**, it MUST end the session and open a new one, which renegotiates its
  features (below).
  - It MUST NOT reduce MASK2 to two levels, or otherwise draw outside §9.9.5, in the
    meantime.
  - Until the new session shows a document, it MAY keep the pixels already on screen. It
    MAY also leave masks it can no longer draw correctly undrawn.
- **MASK1, `color`, and solid fills** stay well-defined on any display, since §9.9.5 rule
  2 ties masks to the client's own fills.
- **PAL8 sessions:** if the displayed palette no longer matches the declared `PALETTE`,
  PAL8 colours may shift. This is accepted, with no renegotiation.
- **Renegotiation.** A client that wants different capabilities closes the connection
  and opens a new session, which sends a new `HELLO`.
  - The server treats it as any new session: empty cache, no shared state (§10.5).
  - The client may then request its current URL again with `NAVIGATE`.
- **Viewport size** changes keep using `RESIZE` (§10.4).

## 7. Framing and message classes

### 7.1 Frames

After the preambles, every message is a frame:

```
u32 length     payload length, excluding these 6 bytes
u16 opcode
u8  payload[length]
```

- **Unknown opcodes.** A receiver that gets an opcode this document does not define
  MUST fail the connection with `UNSUPPORTED_MESSAGE` (fatal, subject = opcode). The one
  exception is the range 0xF000–0xFFFF (optional platform-specific and experimental
  messages): a receiver that does not implement such an opcode MUST skip it using
  `length` and continue. Opcodes 0x7000–0x7FFF are used only after a feature that enables
  them has been negotiated.
- **Bit 15 of the opcode** marks the **optional** class. A defined optional message
  (`SEMANTIC_TEXT`) is decoded and checked like any other; a receiver that does not use
  its content MAY then ignore it.
- The frame size `6 + length` MUST NOT exceed the receiver's `max_message`. A receiver that
  gets a larger frame MUST report `MESSAGE_TOO_LARGE` (fatal) and close.
- A payload shorter than its message's fields, or longer (except where the last field
  extends to the end of the payload), is a `PROTOCOL_VIOLATION` (fatal).
- A known message sent in the wrong direction, or in the wrong state (§9.1), is a
  `PROTOCOL_VIOLATION`.
- A message of a feature that the session has not enabled is a message in the wrong
  state: a fatal `PROTOCOL_VIOLATION`. That includes `SCROLL_TO` without SCROLL_POSITION
  and `DRAW_MASK` without MASKS.

### 7.2 Opcode ranges

| Range | Class | Use |
|---|---|---|
| 0x0000 | | invalid |
| 0x0001–0x00FF | critical | session, both directions |
| 0x0100–0x01FF | critical | client → server requests |
| 0x0200–0x02FF | critical | server → client session and document control |
| 0x0300–0x03FF | critical | objects |
| 0x0400–0x04FF | critical | resources |
| 0x0500–0x09FF | critical | **reserved**: 0x05 patches, 0x06 form controls, 0x07 scroll events and overscan, 0x08 local interactions, 0x09 status |
| 0x0A00–0x6FFF | critical | reserved |
| 0x7000–0x7FFF | critical | platform-specific and experimental; only after a feature that enables them is negotiated |
| 0x8000–0x89FF | optional | optional counterparts of 0x0000–0x09FF, same split; only the messages of §7.3 |
| 0x8A00–0xEFFF | optional | reserved |
| 0xF000–0xFFFF | optional | platform-specific and experimental; skipped when not implemented (§7.1) |

### 7.3 Message table

| Opcode | Name | Direction | Section |
|---|---|---|---|
| 0x0001 | PING | both | §10.1 |
| 0x0002 | PONG | both | §10.1 |
| 0x0101 | HELLO | C → S | §6.4 |
| 0x0102 | NAVIGATE | C → S | §10.2 |
| 0x0103 | CLICK | C → S | §10.3 |
| 0x0104 | RESIZE | C → S | §10.4 |
| 0x0105 | BACK | C → S | §10.4 |
| 0x0106 | CLIENT_ERROR | C → S | §10.6 |
| 0x0107 | FORWARD | C → S | §10.7 |
| 0x0108 | RELOAD | C → S | §10.7 |
| 0x0109 | STOP | C → S | §10.7 |
| 0x010A | DOWNLOAD_ACCEPT | C → S, feature 7 | §10.8 |
| 0x010B | DOWNLOAD_CREDIT | C → S, feature 7 | §10.8 |
| 0x010C | DOWNLOAD_CANCEL | C → S, feature 7 | §10.8 |
| 0x010D | INPUT_TEXT | C → S, feature 13 | §10.10 |
| 0x0201 | HELLO_ACK | S → C | §6.4 |
| 0x0202 | BEGIN_DOCUMENT | S → C | §9.1 |
| 0x0203 | END_DOCUMENT | S → C | §9.1 |
| 0x0204 | ERROR | S → C | §10.6 |
| 0x0205 | DOWNLOAD_OFFER | S → C, feature 7 | §10.8 |
| 0x0206 | DOWNLOAD_DATA | S → C, feature 7 | §10.8 |
| 0x0207 | DOWNLOAD_END | S → C, feature 7 | §10.8 |
| 0x0208 | SCROLL_TO | S → C, feature 8 | §10.9 |
| 0x0209 | INTERACTION_RESULT | S → C, feature 13 | §10.11 |
| 0x0301 | RECT | S → C | §9.3 |
| 0x0302 | TEXT | S → C | §9.3 |
| 0x0303 | DRAW_IMAGE | S → C | §9.3 |
| 0x0304 | INTERACTIVE_REGION | S → C | §9.5 |
| 0x0305 | LAYER | S → C | §9.6 |
| 0x0306 | DRAW_MASK | S → C, feature 9 | §9.9 |
| 0x0307 | IMAGE_PLACEHOLDER | S → C | §9.10 |
| 0x0401 | DEFINE_FONT | S → C | §8.2 |
| 0x0402 | REGISTER_IMAGE | S → C | §9.4 |
| 0x0403 | IMAGE_DATA | S → C | §9.4 |
| 0x0404 | FREE_IMAGE | S → C | §9.4 |
| 0x8301 | SEMANTIC_TEXT | S → C, optional, feature 1 | §9.7 |

## 8. Fonts and text compatibility

### 8.1 Layout authority

The server's web engine is authoritative for layout. Every `TEXT` object carries the
positions the engine computed (§2.4), whatever fonts the client has. Client font metrics
are used **only** to choose fonts and to assess how faithfully the client can draw a run.
They never change the page's layout.

### 8.2 DEFINE_FONT (`0x0401`, S → C)

| Field | Type | Meaning |
|---|---|---|
| font_id | `u16` | 1–64 |
| face_id | `u16` | a face the client declared (§5.7) |
| size | `fx` | em size used by the page |
| strike | `u16` | the `size` of the declared strike the server matched, or 0 for a SCALABLE face drawn at `round(size)` |
| decoration | `u8` | bit 0 underline, bit 1 strikeout; others 0 |

- Font ids are scoped to the **session**: an id keeps its meaning until the connection
  closes and MUST NOT be redefined. `DEFINE_FONT` is sent inside a document (§9.1), before
  the first `TEXT` that uses it.
- At most 64 font ids per session. The server SHOULD reuse an id whenever face, strike,
  size and decoration match.

### 8.3 Compatibility assessment

For each run, the server compares the engine's character origins with those the client
would produce, using the advance table that the client declared for the matched strike.
The **drift** of a run is the largest difference over its characters. A run is
**compatible** when the drift is at most 1/2 px and the table has an entry for every
character of the run. Otherwise it is **incompatible**.

- Metric compatibility is established only by advance tables. Equal family names, sizes
  or declared ascent and descent are not evidence of it: hinting, rounding and font
  versions change advances.
- The server MAY omit the advances (IMPLICIT, §9.3) only for a compatible run, and only if
  IMPLICIT_ADVANCES is enabled. A strike without an advance table can never be used with
  IMPLICIT.
- When the client declared no advance table for the matched strike, compatibility cannot
  be assessed. The server sends explicit advances. It MAY treat such a run as compatible
  under a documented server policy based on measurement (for example, faces designed to be
  metrically compatible with the engine's fonts).

For an incompatible run, the client still draws each glyph at the engine's origin with the
glyph's own width. Glyphs may then **overlap** (client glyph wider than the engine's
advance) or leave **gaps** (narrower). The server chooses per run:

1. **Bitmap fallback** (the default): the run is sent as an image, optionally with
   `SEMANTIC_TEXT`. The server SHOULD use it for every incompatible run whose glyphs would
   overlap or become illegible.
2. **Degraded rendering**: the run is sent as `TEXT`, accepting overlap and gaps. The
   server MUST NOT use it for an incompatible run unless the client enabled
   DEGRADED_TEXT, which expresses an explicit client policy (for example, a user who
   prefers selectable text to exact appearance on a slow link).

A client MAY reduce overlap by clipping each glyph to its advance cell. It MUST NOT move
glyphs.

## 9. Documents and objects

### 9.1 Document structure

```
BEGIN_DOCUMENT
  ( DEFINE_FONT | REGISTER_IMAGE | IMAGE_DATA | FREE_IMAGE | object )*
END_DOCUMENT
```

- Resources MUST be defined before an object uses them. All `IMAGE_DATA` of an image MUST
  arrive before the first `DRAW_IMAGE` referencing it. A `LAYER` MUST arrive before its
  children.
- Every image registered inside a document MUST be complete or freed before that document's
  `END_DOCUMENT`. Outside a document, no image is in state RECEIVING (§9.4).
- Objects (`0x03xx` and `0x83xx`) MUST be sent in non-decreasing `paint_order`; clients MAY
  rely on this and append without sorting.
- Outside a document the server sends only `HELLO_ACK`, `ERROR`, `PING`, `PONG`,
  `FREE_IMAGE`, optional messages, with INTERACTION `INTERACTION_RESULT`, and, with DOWNLOADS, `DOWNLOAD_OFFER`,
  `DOWNLOAD_DATA` and `DOWNLOAD_END`. Download messages never appear inside a document. Inside a document only the frames above, `PING`,
  `PONG`, optional messages and a fatal `ERROR` may appear. Documents do not nest.
- With SCROLL_POSITION, `SCROLL_TO` appears inside or outside a document as §10.9 says.
  With MASKS, `DRAW_MASK` is an object, and all `IMAGE_DATA` of a mask MUST arrive before
  the first `DRAW_MASK` referencing it.
- The client MAY keep showing the previous document until `END_DOCUMENT`, or render
  progressively; after `END_DOCUMENT` it MUST show exactly the new document. A connection
  that closes inside a document leaves that document incomplete.

**BEGIN_DOCUMENT** (`0x0202`):

| Field | Type | Meaning |
|---|---|---|
| revision | `u32` | strictly increasing within the session |
| width | `fx` | document width; at most the viewport width (wider pages are clamped) |
| height | `fx` | document height |
| background | `color` | canvas color |
| flags | `u16` | bit 0 WIDTH_CLAMPED, bit 1 TRUNCATED (§9.8), bit 2 SAME_PAGE (feature 13, below); others 0 |
| cost | `u32` | the document cost (§9.8) of the objects that follow |
| url | `bstr16` (ascii) | final URL: non-ASCII characters percent-encoded, host in IDNA form |
| title | `bstr16` (charset) | unrepresentable characters replaced by `?` |

**END_DOCUMENT** (`0x0203`): `u32 revision` (equal to BEGIN's), `u32 object_count`
(number of objects sent in the document, optional ones included), `u32 build_ms`.

**Page loads and SAME_PAGE (feature 13).**
- A **page load** is the browser document the server shows, from the navigation that created
  it until the next. Such a navigation is a `NAVIGATE`, `BACK`, `FORWARD` or `RELOAD`, a link
  or form followed, or a navigation the page started. Every document of the session shows one
  page load.
- **SAME_PAGE** says that this document shows the same page load as the previous document of
  the session. Every `target_node` the two documents share names the same element. The server
  sets it for the refreshes of §10.12 step 6 and §10.13, and for a relayout of the same page
  load after `RESIZE`. A document of a new page load never has it; neither does a reload.
- A navigation inside a frame (§9.5.1) does not start a new page load: the main document is
  the same, and the next document is a refresh with SAME_PAGE. It adds no entry to the
  session history, so `BACK` and `FORWARD` move between main documents, each of them a new
  page load.
- Violations: SAME_PAGE without INTERACTION; SAME_PAGE on the first document of the session.

### 9.2 Common object header and types

| Field | Type | Meaning |
|---|---|---|
| object_id | `u32` | ≠ 0, unique within the document |
| parent_id | `u32` | 0 = document, or the id of a `LAYER` |
| paint_order | `u32` | non-decreasing in send order |
| header_flags | `u8` | bit 0 HAS_CLIP; others 0 |
| clip | `fxrect` | only if HAS_CLIP; in document space |

`fxrect` is `fx x, fx y, fx w, fx h`, with `w ≥ 0` and `h ≥ 0`. `color` is
`u8 r, u8 g, u8 b, u8 reserved` (reserved = 0); colors are opaque.

### 9.3 Visual objects

**RECT** (`0x0301`): a rectangle with optional fill and borders.

| Field | Type | Meaning |
|---|---|---|
| header | | §9.2 |
| bounds | `fxrect` | border box |
| flags | `u8` | bit 0 HAS_FILL |
| fill | `color` | ignored without HAS_FILL |
| borders | 4 × (`ufx16 width`, `u8 style`, `u8 reserved`, `color`) | top, right, bottom, left. Style 0 none, 1 solid, 2 dashed, 3 dotted; drawn inside `bounds`. A client MAY draw dashed and dotted as solid |

**TEXT** (`0x0302`): one line fragment in one font and color.

| Field | Type | Meaning |
|---|---|---|
| header | | §9.2 |
| font_id | `u16` | a defined font id |
| color | `color` | |
| x | `fx` | origin of the first character |
| baseline | `fx` | y of the alphabetic baseline |
| flags | `u8` | bit 0 IMPLICIT (no advances), bit 1 WIDE (advances are `fx`, otherwise `ufx16`) |
| char_count | `u16` | number of characters (§3.2), ≥ 1 |
| byte_count | `u16` | text length; equal to `char_count` in single-byte charsets |
| text | `byte_count` bytes | session charset |
| advances | `char_count` × `ufx16` or `fx` | absent if IMPLICIT |

- The server SHOULD use `ufx16` unless an advance is negative or above 1023.984375 px.
- IMPLICIT MAY be set only if IMPLICIT_ADVANCES is enabled and the font's matched strike
  has an advance table with an entry for every character of the run; the advances are then
  those entries.
- Runs that would not fit in the client's `max_message` are split into several `TEXT`
  objects.

**DRAW_IMAGE** (`0x0303`): `header`, `u32 image_id`, `fxrect dest`. Without IMAGE_STRETCH,
`dest.w` MUST be `width × 64` and `dest.h` MUST be `height × 64`. The client draws a
placeholder (§9.10.2) for an image it does not hold or cannot draw.

### 9.4 Images

**REGISTER_IMAGE** (`0x0402`), payload of exactly 20 bytes:

| Field | Type | Meaning |
|---|---|---|
| image_id | `u32` | ≠ 0; greater than the `image_id` of every earlier `REGISTER_IMAGE` of the session, accepted or refused (§9.4.5) |
| width | `u16` | ≥ 1 |
| height | `u16` | ≥ 1 |
| format | `u8` | the session pixel format, or a coverage format with its feature (§9.9.2) |
| codec | `u8` | §4.4 |
| reserved | `u16` | 0 |
| decoded_size | `u32` | equal to `stride × height` of `format` (§4.2, §9.9.1) |
| encoded_size | `u32` | the number of `IMAGE_DATA` bytes that follow; equal to `decoded_size` for RAW |

**IMAGE_DATA** (`0x0403`): `u32 image_id`, `u32 offset`, then data to the end of the payload
(at least 1 byte). Chunks MUST arrive in order and contiguous until `encoded_size` bytes are
covered.

**FREE_IMAGE** (`0x0404`): `u32 image_id` (currently registered, in any state; §9.4.5 for other ids).

Images persist across documents for the whole session.

#### 9.4.1 States

| State | Entered by | Drawable | Budget |
|---|---|---|---|
| RECEIVING | `REGISTER_IMAGE` accepted | no: a `DRAW_IMAGE` or `DRAW_MASK` that refers to it is a `PROTOCOL_VIOLATION` | `encoded_cost` |
| AVAILABLE | the last byte arrived and the completion checks passed | yes; decoded when the client needs it | `encoded_cost`; decoded copies within §10.5 |
| FAILED | decoding failed (§4.5, §4.6.2) | as the placeholder "Image decoding failed" | `encoded_cost`, until freed |

An image that is not registered has no state. Refused registrations (§10.5) are not
registered.

#### 9.4.2 Validation

1. **At `REGISTER_IMAGE`.** Each of the following is a `PROTOCOL_VIOLATION`:
   - the field rules above, including an `image_id` that is currently registered in any state;
   - a combination that §4.4 does not allow;
   - `decoded_size ≠ stride × height` (§11.1);
   - RAW with `encoded_size ≠ decoded_size`;
   - DEFLATE with `encoded_size < 7`;
   - JPEG with `encoded_size < 136`, the size of the shortest stream that §4.6.1 allows
     (SOI, one DQT, one SOF0 with one component, one DHT segment with one DC and one AC
     table, one SOS and EOI). A JPEG registration with `encoded_size` 0 is therefore refused
     here, without waiting for any `IMAGE_DATA`;
   - `encoded_size > max_encoded`;
   - a codec other than RAW with `decoded_cost > max_decoded`.

   Then come the budget and allocation checks of §10.5. They refuse non-fatally.

   **Violation or refusal.** The two outcomes do not overlap. A registration that fails a
   step 1 check is a `PROTOCOL_VIOLATION`: it is never refused, no `CLIENT_ERROR` is sent
   for it, and no refusal is recorded. Only a registration that passes every step 1 check
   can be refused (§10.5). Registration is atomic: when it is refused, or an allocation for
   it fails, the client keeps nothing of the image except the refusal record (§10.5) and the
   highest id (§9.4.5). `width` or `height` 0 is a violation for every format and codec.
2. **At `IMAGE_DATA`.** For a registered image, it MUST be RECEIVING, and the chunk starts
   where the previous one ended and ends within `encoded_size`. A chunk for an image that is
   no longer RECEIVING is a `PROTOCOL_VIOLATION`. For an id that is not registered, see
   §9.4.5.
3. **At completion** (the chunk that reaches `encoded_size`). RAW: no further check. DEFLATE:
   the header (§4.5). JPEG: the structure (§4.6.1). A failure is a `PROTOCOL_VIOLATION`.
4. **At decoding** (the first time the client needs the decoded form). The checks of §4.5 and
   §4.6.2. A failure makes the image FAILED and is reported once with
   `CLIENT_ERROR DECODE_FAILED` (§10.6).

#### 9.4.3 Decoding failure is not a protocol error

- A decoding failure concerns only the image's own data, which was carried by a valid
  stream of frames.
- Frame decoding, the document and every other resource continue unchanged. The session
  stays consistent.
- The FAILED image stays registered under its id:
  - it keeps its `encoded_cost`;
  - a `DRAW_IMAGE` that refers to it draws "Image decoding failed" and is not an error;
  - it is never decoded again;
  - a `REGISTER_IMAGE` of the same id is a `PROTOCOL_VIOLATION`.
- `FREE_IMAGE` removes it. Its id is never registered again (§9.4.5); a later image takes a new,
  higher id.
- The server SHOULD free a FAILED image when it receives `DECODE_FAILED`. It SHOULD NOT send
  the same encoded bytes again in the session. Where it would have drawn them, it sends
  `IMAGE_PLACEHOLDER` with DECODING_FAILED.

#### 9.4.4 Allocation

Every allocation for an image is sized from `decoded_size` and `encoded_size` after step 1 has
accepted them, and from nothing in the encoded data. A failure to allocate is never a
protocol error: it is handled as §10.5 says.

#### 9.4.5 Image identifier lifetime

- **No reuse.** Image ids are never reused within a session. Each `REGISTER_IMAGE` carries an
  id greater than every id registered before it, including refused ones (§9.4).
  - A client checks this against one number: the highest id registered so far.
  - A server that reaches id `0xFFFFFFFF` registers nothing more in that session.
- **What no reuse guarantees:**
  - an object of an earlier document never draws an image registered later;
  - a freed or refused id never names a new resource;
  - a `CLIENT_ERROR` whose subject is an image id always concerns the image registered under
    that id, however late it arrives.
- **Messages for ids that are not registered.**
  - The server MAY have sent `IMAGE_DATA` or `FREE_IMAGE` for an image before it learned that
    the image was refused. A client therefore ignores both messages for an id that is not
    registered but is at most the highest id registered so far.
  - The same messages for an id above that highest id are a `PROTOCOL_VIOLATION`.
  - A server MUST NOT send `IMAGE_DATA` or `FREE_IMAGE` for an image that it freed, or that it
    knows was refused.
  - Ignoring is the whole of the client's behaviour: no state changes and no `CLIENT_ERROR`
    is sent. A client that has forgotten a refusal (its record is bounded, §10.5) cannot
    tell a refused id from a freed one, and treats both alike.
- **Id 0.** `image_id` 0 is never registered. In `REGISTER_IMAGE`, `IMAGE_DATA` and
  `FREE_IMAGE` it is a `PROTOCOL_VIOLATION`. A `DRAW_IMAGE` or `DRAW_MASK` that names it names
  an id that is not held.
- **Drawing an id that is not held.** This is never a `PROTOCOL_VIOLATION` for the client,
  which cannot always tell a freed id from a refused one.
  - A `DRAW_IMAGE` that names such an id draws "Image cache full" if the client recorded a
    refusal for it, and "Image unavailable" otherwise (§9.10.2).
  - A `DRAW_MASK` draws nothing (§9.9.2).
  - The server MUST NOT refer to an image it has freed (§10.5), so in a document that is still
    arriving this only happens for refused images. A checker that sees the whole stream
    reports a reference to a freed id as a server error; the previous document's references
    to images freed during a transition (§10.5) are not references made after the free.

### 9.5 Interactive regions

**INTERACTIVE_REGION** (`0x0304`): an invisible area the user can act on, independent of
how the element is drawn.

| Field | Type | Meaning |
|---|---|---|
| header | | §9.2 |
| bounds | `fxrect` | one rectangle; an element that wraps sends one region per line box |
| kind | `u8` | 1 LINK, 2 BUTTON, 3 TEXT_INPUT, 4 CHECKBOX, 5 SELECT; 0 invalid; 6–0x7F reserved; 0x80–0xFF experimental |
| action | `u8` | 1 REMOTE_CLICK, 2 TEXT_ENTRY; 0 invalid; 3–0xFF reserved |
| flags | `u16` | per kind, below |
| target_node | `u32` | the element's id (below); 0 = none |
| text | `bstr16` | per kind, below. Called `href` in 0.4 |

**Per kind** (flag bits not listed are 0):

| kind | action | flags | text |
|---|---|---|---|
| LINK | REMOTE_CLICK | none | the URL for display, ascii, at most 1024 bytes |
| BUTTON | REMOTE_CLICK | bit 0 SUBMIT: the button submits a form (informative) | empty |
| CHECKBOX | REMOTE_CLICK | bit 0 CHECKED; bit 1 RADIO | empty |
| TEXT_INPUT | TEXT_ENTRY | bit 0 MULTILINE; bit 1 PASSWORD; bit 2 TRUNCATED; bit 3 LOSSY | the field's current value in the session charset, at most 1024 bytes; **empty if PASSWORD** |
| SELECT | REMOTE_CLICK | none | empty. Not sent by 0.5 servers; accepted by clients |

An experimental kind (0x80–0xFF) has any action, any flags and an ascii `text` of at most
1024 bytes; clients without a use for it ignore it.

**target_node:**
- With INTERACTION, every region has a non-zero `target_node`. Without it, `target_node` is
  opaque and may be 0, as in 0.4.
- A value names one element of one page load (§9.1). Documents with SAME_PAGE keep the value
  for the same element. The server never reuses a value for another element within the
  session.
- Every region of one element (several line boxes) has the same `target_node`.
- Values have no meaning outside the session: a new connection starts afresh.

**TEXT_INPUT values:**
- **Encoding.** The text follows §3.1 for the session charset: no control character
  (U+0000–U+001F, U+007F, U+0080–U+009F, or the bytes that map to them); in a single-byte
  charset, no byte whose mapping is undefined; in `utf-8`, only well-formed sequences. One
  exception: with MULTILINE, a line break is the pair CR LF (0x0D 0x0A). A CR or LF outside
  such a pair, or any line break without MULTILINE, is not allowed.
- **LOSSY:** the value had characters the session charset cannot represent, or other control
  characters. The server replaces them with `?` (control characters, such as a tab, with a
  space).
- **TRUNCATED:** `text` holds only the beginning of the value, possibly nothing. The server
  cuts at a character boundary, so that `text` is at most 1024 bytes; in `utf-8` the result
  may be shorter. The values of one document total at most 16384 bytes; beyond that, the
  server sends empty values with TRUNCATED set.
- **PASSWORD:** `text` MUST be empty. A password field's value is never transmitted in any
  form: not as region text, not as `TEXT` or `SEMANTIC_TEXT`. Its pixels show only the
  browser's masking characters.

**Violations:**
- a reserved kind, action or flag bit;
- an action that does not match the kind as the table says (except experimental kinds);
- non-empty `text` for BUTTON, CHECKBOX or SELECT, or with PASSWORD;
- more than 1024 bytes of `text`;
- LINK or experimental `text` that is not ascii;
- TEXT_INPUT `text` that breaks the encoding rules above;
- TEXT_INPUT values of one document totalling more than 16384 bytes;
- with INTERACTION, `target_node` 0;
- without INTERACTION, a kind other than LINK.

**Other rules:**
- Clients MUST accept every defined kind.
- REMOTE_CLICK: a click inside the region is sent as `CLICK` (§10.3); nothing else happens
  locally.
- TEXT_ENTRY: a click opens the client's text entry (§10.14). It is never sent as `CLICK`.
- When an element is drawn as an image, its regions and its descendants' regions are still
  sent, above the image in paint order.

#### 9.5.1 Regions inside frames (optional, server side)

A server MAY send regions for elements of the documents of frames (`<iframe>`, `<frame>`) whose
content it draws as an image. Nothing changes on the wire or for clients: these are ordinary
LINK, BUTTON and CHECKBOX regions. A server that sends them MUST follow these rules (D-214):
- **No text entry.** No TEXT_INPUT region inside a frame.
- **Identity.** A `target_node` names one element of one frame document: the frame elements
  that contain it, each frame's document (its load), and the element. A new load of a frame
  gives its elements new values.
- **Only frames the user sees as they are.** None for a frame whose image is a placeholder,
  and none when the frame element, or any of its ancestors at any level, is made partly
  transparent or visually altered (opacity below 1, filters, masks, clip paths, blend modes)
  or is transformed other than by a translation, zoomed, or given a perspective.
- **Coherence.** The regions of a frame match the image sent for it: when the frame's visible
  state (§10.12 step 4, item 4.4, sub-item 4) changed between the reading of its regions and
  the taking of its pixels, the frame gets no regions.
- **Paint order.** A frame's regions take the paint order of the frame element: what the main
  document paints above the frame covers them, as it covers the image.

### 9.6 Layers

**LAYER** (`0x0305`): a group of objects that does not scroll with the document.

| Field | Type | Meaning |
|---|---|---|
| header | | §9.2; `parent_id` MUST be 0 |
| bounds | `fxrect` | the layer's area in document space |
| mode | `u8` | 1 FIXED, 2 STICKY (only with STICKY_LAYERS) |
| reserved | `u8` | 0 |
| sticky_top | `fx` | STICKY: viewport offset at which it sticks. FIXED: 0 |
| limit_bottom | `fx` | STICKY: bottom edge of the containing block. FIXED: 0 |

A layer draws nothing. Its children use document coordinates. With a scroll position of
`sy` device pixels, `B = round(bounds.y)` and `H = round(bounds.y + bounds.h) − B`, a child
at document y `p` is drawn at device y:

| Parent | Device y |
|---|---|
| document (0) | `round(p) − sy` |
| FIXED | `round(p)` |
| STICKY | `round(p) − sy + shift`, `shift = clamp(sy + round(sticky_top) − B, 0, max(0, round(limit_bottom) − (B + H)))` |

Horizontal positions never scroll in this version. Without STICKY_LAYERS the server sends sticky
content as ordinary document content. Hit testing gives priority to the layer with the
highest `paint_order` whose on-screen bounds contain the point.

### 9.7 Semantic text (optional)

**SEMANTIC_TEXT** (`0x8301`, optional, only with the SEMANTIC_TEXT feature):

| Field | Type | Meaning |
|---|---|---|
| header | | §9.2 |
| bounds | `fxrect` | area of the text |
| flags | `u8` | bit 0 LOSSY (characters replaced by `?`) |
| reserved | `u8` | 0 |
| visual_id | `u32` | the visual object showing this text (`TEXT` or `DRAW_IMAGE`), or 0 |
| text | `bstr16` (charset) | |

It draws nothing.

### 9.8 Document cost, budget and truncation

The **cost** of a document is the sum of its objects' costs:

| Object | Cost |
|---|---|
| any object | 32 |
| TEXT | + `byte_count`, + 4 × `char_count` unless IMPLICIT |
| INTERACTIVE_REGION | + length of `text` (a TEXT_INPUT value therefore counts like text) |
| SEMANTIC_TEXT | + length of `text` |

Fonts and images are not counted: fonts are bounded by §8.2, images by the image budget (§10.5).

This cost model is **provisional**. Its units are abstract and independent of any
client's actual heap use: a client chooses `document_budget` from its own measurements of
what a unit costs it, with margin. The constants may be revised by a later version after
measurement on real clients.
`BEGIN_DOCUMENT.cost` MUST equal the cost of the objects that follow. Clients MAY use it to
allocate storage once.

- If the client declared a `document_budget`, the server MUST NOT send a document whose
  cost exceeds it. It reduces the page by dropping objects from the bottom and setting
  TRUNCATED with the reduced `height`, by replacing parts with images, or by other means.
- If `BEGIN_DOCUMENT.cost` exceeds the client's budget, or the objects received exceed the
  announced cost, the client MUST send `CLIENT_ERROR DOCUMENT_OVERFLOW` (non-fatal,
  subject = revision) once per document and discard the objects beyond what it can store.
- If the client cannot allocate memory for a document within its budget, it MUST send
  `CLIENT_ERROR OUT_OF_MEMORY` (non-fatal, subject = revision) once per document, keep what
  it could store and show the document as incomplete. The server SHOULD then use half of
  its previous budget for the rest of the session, and MAY resend the document.

### 9.9 Coverage masks (features 9 and 10)

#### 9.9.1 Resource formats and layout

| id | Name | Bits per pixel | Value of a pixel |
|---|---|---|---|
| 8 | MASK1 | 1 | `v` ∈ {0, 1}; coverage `v` |
| 9 | MASK2 | 2 | `v` ∈ {0, 1, 2, 3}; coverage `v / 3` |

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
(§11.1).

#### 9.9.2 Registration and resource rules

- **Codec.** A coverage resource's codec MUST be RAW or DEFLATE (§4.4). JPEG is a
  `PROTOCOL_VIOLATION`.
- **`REGISTER_IMAGE.format`.** It MUST be one of:
  - the session pixel format;
  - MASK1, while MASKS is enabled;
  - MASK2, while MASKS_2BPP is enabled.

  Any other value is a `PROTOCOL_VIOLATION`.
- **Messages.** `IMAGE_DATA` and `FREE_IMAGE` apply to masks unchanged: chunking, order,
  completeness, and the image id space (§9.4).
- **`PIXEL_FORMATS`.** A client MUST NOT list a coverage format there (§5.10).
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
  - Pixel images get the placeholder of §9.10.2.
- **Completeness.** All `IMAGE_DATA` of a mask MUST arrive before the first `DRAW_MASK`
  referencing it (§9.1).

#### 9.9.3 DRAW_MASK (`0x0306`, S → C, feature 9)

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

#### 9.9.4 Placement, alignment, clipping and order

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

#### 9.9.5 Drawing semantics

For a pixel with coverage value `v`, mask maximum `m` (1 for MASK1, 3 for MASK2), and
mask `color` C:
1. **`v = 0`:** the destination pixel MUST be left unchanged, bit for bit.
2. **`v = m`:** the pixel MUST be painted exactly as this client paints a solid fill of
   C at that pixel (a `RECT` with HAS_FILL and fill C). Masks and fills of one colour are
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
     indexed display, `d` is the displayed entry's colour.

**Tolerance for partial coverage:**
- **Direct-colour display** with `n`-bit channels: let `q_ref` be `R` quantized to the
  display, `floor(R × (2ⁿ − 1) / 255 + 1/2)`. The stored level `q` of each channel MUST
  satisfy `|q − q_ref| ≤ 1`: one native quantization level.
- **Indexed display:** the displayed colour MUST be the colour the client would show for
  a solid fill of the reference colour `(R_r, R_g, R_b)`.

Clients that cannot meet this MUST NOT list MASKS_2BPP.

**MASK1** has no partial values. Its pixels follow rules 1 and 2 only.

#### 9.9.6 Storage accounting

- **Image budget (§4.3, §10.5).** Masks and pixel images share the one image budget and its
  rules: server-managed encoded resources, no client eviction of them, `CACHE_OVERFLOW` and
  `OUT_OF_MEMORY` refusal, and the missing-resource rules (§9.9.2 for masks, §9.10 for pixel
  images). A DEFLATE mask is decoded like any image; its `decoded_size` is the compact size of
  §9.9.1.
- **Client storage.** A client MAY store a mask in any representation. Its limits are declared
  in cost units, so a client that expands masks (to its display depth, say) must allow for it
  when choosing them. Keeping masks at their compact size is RECOMMENDED.
- **Document cost (§9.8).** `DRAW_MASK` costs 32, as any object.
- **Server bookkeeping (informative).** One mask resource may be drawn in any number of
  colours and places. A server may keep one id per content hash.

#### 9.9.7 Server policy (informative)

- **Eligibility.** Masks are for content that is one colour over its background, with
  coverage measured from the browser's rendering, never inferred from opaque pixels.
- **Threshold.** How a MASK2 coverage becomes MASK1 when only MASKS is enabled is server
  policy. The study used coverage ≥ 1/2.
- **Preference.** A server SHOULD prefer masks where they are beneficial, but is not
  required to use them. Choosing a mask or an opaque image per item is server policy:
  - masks are always smaller;
  - on some displays they draw slower than opaque images (`docs/m2/MASK_STUDY.md` §15).

### 9.10 Image placeholders

#### 9.10.1 IMAGE_PLACEHOLDER (`0x0307`, S → C)

The server sends `IMAGE_PLACEHOLDER` in place of a `DRAW_IMAGE` when it does not send the
image.

| Field | Type | Meaning |
|---|---|---|
| header | | §9.2 |
| dest | `fxrect` | the destination the image would have had; `w > 0`, `h > 0` |
| reason | `u8` | 1 TOO_LARGE, 2 CACHE_FULL, 3 UNAVAILABLE, 4 DECODING_FAILED |
| reserved | `u8` | 0 |

- **Reasons:**
  - TOO_LARGE: the image exceeds `max_encoded`, `max_decoded`, or the JPEG width limit under
    every codec the server could use. This includes `image_budget = 0`.
  - CACHE_FULL: the image does not fit the budget of §10.5 together with the document's other
    images.
  - UNAVAILABLE: the server could not capture or encode the image.
  - DECODING_FAILED: the client reported `DECODE_FAILED` for the same pixels earlier in the
    session.
- Any other reason, `w = 0` or `h = 0` is a `PROTOCOL_VIOLATION`.
- **Cost:** 32, as any object (§9.8).
- **Pixel images are never omitted silently.** A server that does not send a pixel image it
  would have drawn MUST send an `IMAGE_PLACEHOLDER` with the same header and destination.
  Masks keep §9.9.2.

#### 9.10.2 Drawing placeholders

A client draws a placeholder in these cases:
- for an `IMAGE_PLACEHOLDER`, with its reason;
- for a `DRAW_IMAGE` it cannot draw, with a local reason:
  - "Image unavailable": not held, and no refusal recorded;
  - "Image cache full": registration refused (`CACHE_OVERFLOW`, `OUT_OF_MEMORY`), or no
    memory to decode it now;
  - "Image decoding failed": FAILED.

Requirements:
- It MUST paint the whole of `dest ∩ clip` opaquely.
- It MUST show the English text of the reason:
  - "Image too large";
  - "Image cache full";
  - "Image unavailable";
  - "Image decoding failed".
- It SHOULD repeat that text down the area, at fixed document-space intervals of at most 256
  px, so that any visible part of a tall placeholder carries it. Positions fixed in viewport
  space are wrong, because scrolled pixels would carry stale labels.
- When the area is too small for the text, the fill and a border suffice.
- Clipping, layers, interactive regions and scrolling are unaffected. Links over the area keep
  working, because they are separate objects (§9.5).

## 10. Session messages

### 10.1 PING (`0x0001`) and PONG (`0x0002`)

`u32 token`. A peer that has sent nothing for `ping_interval` seconds MUST send `PING`. A
peer that receives `PING` MUST answer `PONG` with the same token. A peer that has received
nothing for `3 × ping_interval` seconds SHOULD consider the connection lost.

### 10.2 NAVIGATE (`0x0102`)

`bstr16 url` (charset). The server MAY add a missing scheme. The answer is a new document
or a non-fatal `ERROR`.

### 10.3 CLICK (`0x0103`)

**CLICK** (C → S), 34 bytes:

| Field | Type | Meaning |
|---|---|---|
| revision | `u32` | the document the user clicked on |
| layer_id | `u32` | 0 = document, or the `LAYER` hit |
| x, y | `fx`, `fx` | the point in document space, computed with that layer's mapping (§9.6) |
| button | `u8` | 0 primary; others reserved |
| flags | `u8` | 0 |
| seq | `u32` | with INTERACTION: the interaction's number (§10.11); without it, 0 |
| target_node | `u32` | with INTERACTION: the `target_node` of the region hit; without it, 0 |
| scroll_x, scroll_y | `fx`, `fx` | the client's scroll position of the document when the user clicked, ≥ 0 |

**Violations:**
- a reserved button or flag bit;
- negative scroll;
- with INTERACTION: `seq` that is 0, or not greater than the `seq` of the previous `CLICK`
  or `INPUT_TEXT` of the session; `target_node` 0 (clicks outside regions are not sent);
- without INTERACTION, a non-zero `seq` or `target_node`;
- a truncated or over-long payload.

**Without INTERACTION:** the server MUST ignore a click whose revision is not the latest
document it sent. Otherwise it replays the click in its engine and, if a navigation
results, sends the new document.

**With INTERACTION:** §10.11 and §10.12.

### 10.4 RESIZE (`0x0104`) and BACK (`0x0105`)

`RESIZE`: `u16 width`, `u16 height` (VIEWPORT ranges); the server lays the page out again
and sends a new document. With INTERACTION, that document shows the same page load and has
SAME_PAGE (§9.1). `BACK`: empty payload; session history back, ignored when there
is no previous entry.

### 10.5 Image budget

**Encoded resources are server-managed.** Let:
- U = Σ `encoded_cost` over the registered images (every state);
- the **paintable documents** be the last document that ended with `END_DOCUMENT`, and, while
  one is being sent, the document after its `BEGIN_DOCUMENT`;
- D = the largest `decoded_cost` among the registered non-RAW images referred to by a
  paintable document. D = 0 when there are none.

Server obligations:
- At every point of the stream, the server MUST keep **U ≤ A − max(R, D)**, and at most
  `max_images` images registered. It MUST respect `max_encoded` and `max_decoded`
  (§9.4.2).
- It frees images with `FREE_IMAGE` to make room.
- It MUST NOT free an image that the document being sent has referred to, or will refer to.
- Outside a document, it MUST NOT free an image that the last document refers to, except to
  make room for the next document after its `BEGIN_DOCUMENT`.
- An image it cannot fit under these rules is not sent. It sends an `IMAGE_PLACEHOLDER`
  (TOO_LARGE or CACHE_FULL) instead (§9.10.1).

**Document transitions.** While a new document is being sent, the client may still paint the
previous one (§9.1):
- Both documents' images count in U, and both documents' images count in D.
- To make room, the server may free images that only the previous document refers to. The
  client then draws them as "Image unavailable" until `END_DOCUMENT`. This is the bounded
  fallback: the previous document stays paintable, never above the budget, with its freed
  images shown as placeholders.
- Cancellation (`STOP`) and load failures end the document with `END_DOCUMENT` as usual
  (§10.7). The same rules apply.
- If the connection closes, the session's images are gone (§6.5).

**Client obligations:**
- The client MUST keep every encoded resource until it is freed. It MUST NOT evict one on its
  own.
- Decoded copies are the client's own. It MAY discard them at any time.
- At every point, it MUST keep (encoded resources held) + (decoded copies held) ≤ A, in cost
  units. In particular, before it stores the encoded form of a new registration, it discards
  decoded copies as needed. The server's rule leaves room for max(R, D) of decoded copies, so
  any one image of a paintable document can be decoded when the client has discarded every
  other copy.
- Decoding workspace is outside A. A client accounts for it separately, and SHOULD bound it
  independently of the image size.
- **Refusal.** If a `REGISTER_IMAGE` would make U exceed A − R, or exceed `max_images`, the
  client MUST refuse it:
  - it does not store the image;
  - it sends `CLIENT_ERROR CACHE_OVERFLOW` (non-fatal, subject = `image_id`);
  - it ignores that image's `IMAGE_DATA`;
  - it draws "Image cache full" wherever the image is used.

  If allocating the encoded form fails, it does the same with `OUT_OF_MEMORY`.
- **After a refusal.** The server MUST consider the refused image not registered. It does not
  register the same id again (§9.4.5): it registers the image again under a new id, or sends
  an `IMAGE_PLACEHOLDER`.
- **Decoding memory.** When the client lacks the memory to decode an AVAILABLE image at the
  time it needs it, it draws "Image cache full", and MAY send `CLIENT_ERROR DECODE_NO_MEMORY`
  (at most once per image per document revision). The image stays registered and AVAILABLE.
- A new session starts with an empty cache on both sides.

**Enforcement points.** The budget has two parts, checked at different times:
- **The storage ceiling A is enforced by the client before every allocation**, at every point
  of the session. The refusal test (U + `encoded_cost` ≤ A − R, and the image count) runs at
  each `REGISTER_IMAGE`, before anything is stored, and accounts for the whole
  `encoded_size`: `IMAGE_DATA` never makes U grow. Every other allocation for images (decoded
  copies, decoding output) is checked against A, after discarding decoded copies, before it
  is made; if it would not fit, the client does not make it. This guarantee does not depend
  on the server keeping its own obligations, and never waits for the end of a document.
- **The decode reserve rule U ≤ A − max(R, D) is the server's obligation.** D depends on the
  images that the paintable documents refer to, and the references of the document being
  sent are known only when it ends. A checker that sees the whole stream therefore evaluates
  this rule at `END_DOCUMENT`, over every point of the document, and again while an excess
  carried into the next document lasts. A client does not evaluate it. If the server breaks
  it, the client still keeps within A: it may lack the memory to decode an image, and then
  handles it as "Decoding memory" above says.
- End-of-document checks never replace the client's checks before each allocation.

**Frees of referenced images.** This paragraph makes precise the two free rules of the server
obligations above, and what a client may do when it sees one broken. It changes no message.
- A **reference** is a `DRAW_IMAGE` or `DRAW_MASK` object of a document that names an image
  registered and not freed at that point. It counts whatever else holds for the object: its
  visibility, clipping, layer, whether it is ever painted, whether its kind matches the image,
  and whether the client stored it (objects dropped after `DOCUMENT_OVERFLOW` or a memory
  failure still refer). An id that is not held names no image and makes no reference.
- The **document being sent** is the one between a `BEGIN_DOCUMENT` and its `END_DOCUMENT`. Its
  `END_DOCUMENT` makes it the **last document**, whatever problems it had; the last document
  stays so until the next `END_DOCUMENT`. A `BEGIN_DOCUMENT` inside a document (a violation)
  abandons the open one: its references are discarded and the last document does not change.
  An `END_DOCUMENT` outside a document changes nothing. The session's end discards both.
- A client can detect a `FREE_IMAGE` that breaks either rule for references it has already
  received: inside a document, the image was referred to earlier in the same document;
  outside a document, the last document refers to it. Inside a document, a reference of the
  last document alone does not count (document transitions, above). A free followed by a
  reference later in the same document ("will refer to") is visible only to a checker that
  sees the whole stream (§9.4.5).
- Such a free is a server error, never a `PROTOCOL_VIOLATION` for the client. A client that
  detects it MAY record a local diagnostic. It MUST NOT close the session or send a
  `CLIENT_ERROR` for it, and it handles the message exactly as any other `FREE_IMAGE`: it
  releases the image, and later references draw as for any id that is not held (§9.4.5).

### 10.6 ERROR (`0x0204`, S → C) and CLIENT_ERROR (`0x0106`, C → S)

| Field | Type | Meaning |
|---|---|---|
| code | `u16` | table below |
| fatal | `u8` | 1 = the sender closes the connection after this frame; else 0 |
| reserved | `u8` | 0 |
| subject | `u32` | image id, revision or opcode concerned, or 0 |
| message | `bstr16` (ascii) | human-readable |

| Code | Name | Sent by | Fatal |
|---|---|---|---|
| 1 | PROTOCOL_VIOLATION | both | yes |
| 2 | MESSAGE_TOO_LARGE | both | yes |
| 3 | UNSUPPORTED_CAPABILITY | server | yes |
| 4 | NAVIGATION_FAILED | server | no |
| 5 | LOAD_TIMEOUT | server | no; a document of what loaded follows |
| 6 | SERVER_BUSY | server | yes |
| 7 | INTERNAL | server | no |
| 8 | CACHE_OVERFLOW | client | no; subject = image_id |
| 9 | UNSUPPORTED_MESSAGE | both | yes; subject = opcode |
| 10 | DOCUMENT_OVERFLOW | client | no; subject = revision |
| 11 | OUT_OF_MEMORY | client | no; subject = image_id or revision |
| 12 | DECODE_FAILED | client | no; subject = image_id; the image is FAILED (§9.4.3) |
| 13 | DECODE_NO_MEMORY | client | no; subject = image_id; the image stays AVAILABLE (§10.5) |

A non-fatal `ERROR` MUST NOT appear inside a document. Receivers MUST handle unknown codes
according to `fatal`.

### 10.7 Navigation controls

Part of every session: a client MAY send these messages, and a server MUST handle them.
All three have an empty payload.

The server owns the session history. `NAVIGATE`, and navigations that follow a `CLICK` or
that the page starts itself, create entries; a new entry made from an entry that is not
the last drops the entries after it. The client keeps no history.

- **FORWARD** (`0x0107`): session history forward, the counterpart of `BACK` (§10.4). The
  answer is a new document or a non-fatal `ERROR`. It is ignored when there is no next
  entry.
- **RELOAD** (`0x0108`): the server loads and lays out again the history entry of the
  latest document it has sent, without creating an entry. A navigation in progress is
  abandoned first. The answer is a new document, whose `url` is the effective URL (it
  may differ after a redirect), or a non-fatal `ERROR`. It is ignored when no document
  has been sent.
- **STOP** (`0x0109`): the server stops loading and abandons every request it has not
  yet answered.
  - A document whose `BEGIN_DOCUMENT` has been sent is always completed with
    `END_DOCUMENT`: its cost is announced and its frames cannot be withdrawn.
  - A document not yet begun is not sent, with one exception: if the state the server
    would display now differs from the last document it sent (a navigation committed and
    partly loaded, or a layout for another viewport width), it sends one document of
    that state, as after `LOAD_TIMEOUT`. Otherwise `STOP` has no answer.
  - It is ignored when nothing is in progress.

The client processes every frame that arrives after `STOP`, `RELOAD` or a navigation
request; nothing in transit is discarded. A `CLICK` on a document that has since been
replaced is ignored by its revision (§10.3); with INTERACTION it is answered STALE
(§10.12). With INTERACTION, these requests also end an interaction that has no document yet
(§10.12 step 7). The URL a client shows as the current one is
the `url` of the document it shows; a client MUST NOT present a URL it requested as the
current one before a document with that URL arrives.

None of the navigation messages, nor the replacement of a document, affects a download
(§10.8).

### 10.8 Downloads

Only with the DOWNLOADS feature. The server's browser obtains the file; the client never
contacts the web site. The transfer shares the session's connection with documents, and
the client controls it with byte credits.

#### 10.8.1 Messages

**DOWNLOAD_OFFER** (`0x0205`, S → C):

| Field | Type | Meaning |
|---|---|---|
| download_id | `u32` | ≠ 0, greater than every earlier `download_id` of the session |
| flags | `u8` | bit 0 SIZE_KNOWN; others 0 |
| reserved | `u8` | 0 |
| size | `u64` | the file size in bytes if SIZE_KNOWN, else 0 |
| filename | `bstr16` (charset) | suggested file name, at most 255 bytes, may be empty; unrepresentable characters replaced by `?` |
| url | `bstr16` (ascii) | the file's URL, for display only, at most 1024 bytes, encoded as `BEGIN_DOCUMENT.url` |

**DOWNLOAD_ACCEPT** (`0x010A`, C → S): `u32 download_id`, `u32 credit` (≥ 1),
`u64 max_size` (the largest file the client accepts).

**DOWNLOAD_CREDIT** (`0x010B`, C → S): `u32 download_id`, `u32 credit` (≥ 1).

**DOWNLOAD_CANCEL** (`0x010C`, C → S): `u32 download_id`, `u8 reason`, `u8 reserved`.
Reasons: 1 REJECTED (the offer was declined), 2 USER (cancelled by the user),
3 WRITE_FAILED, 4 TOO_LARGE, 5 OTHER; 0 is invalid; 6–0xFF are reserved and are treated
as OTHER. The reason is for logs; the server acts the same for every reason.

**DOWNLOAD_DATA** (`0x0206`, S → C): `u32 download_id`, `u64 offset`, then data to the
end of the payload (at least 1 byte). A frame holds at most `max_message − 18` bytes of
data (§7.1); the server SHOULD send at most 8192.

**DOWNLOAD_END** (`0x0207`, S → C):

| Field | Type | Meaning |
|---|---|---|
| download_id | `u32` | the open download |
| status | `u8` | 0 COMPLETE, 1 CANCELLED, 2 FAILED, 3 TOO_LARGE; 4–0xFF reserved, treated as FAILED |
| reserved | `u8` | 0 |
| total | `u64` | bytes sent in `DOWNLOAD_DATA` for this download |
| message | `bstr16` (ascii) | human-readable reason, at most 256 bytes, may be empty |

FAILED covers every failure on the server's side, including an offer that expired.
TOO_LARGE means the file would exceed `max_size`.

#### 10.8.2 Ordering

- A download is **open** from its `DOWNLOAD_OFFER` until its `DOWNLOAD_END`. At most one
  download is open at a time: the server sends an offer only after the `DOWNLOAD_END` of
  the previous one. Every offer is closed by exactly one `DOWNLOAD_END`, also when the
  client declines it.
- Download messages from the server appear only outside documents (§9.1). The client may
  send its download messages at any time after `HELLO_ACK`.
- `DOWNLOAD_DATA` frames of a download arrive in order and contiguous from offset 0, and
  all of them before its `DOWNLOAD_END`. `download_id` values are never reused in a
  session, so no frame of a closed download can be taken for a later one.
- The client sends `DOWNLOAD_ACCEPT` at most once per download, before any
  `DOWNLOAD_CREDIT`, and `DOWNLOAD_CANCEL` at most once. It sends nothing for a download
  after receiving its `DOWNLOAD_END`, and no `DOWNLOAD_CREDIT` after its
  `DOWNLOAD_CANCEL`.
- A lost connection ends the download on both sides. There is no resume; a new session
  starts with no download.

#### 10.8.3 Flow control

For the open download, let **G** be the sum of the credits granted (`DOWNLOAD_ACCEPT` and
every `DOWNLOAD_CREDIT`) and **R** the number of data bytes sent in `DOWNLOAD_DATA`, as
seen by each peer. Both are 64-bit quantities, computed exactly.

- The server MUST NOT send data beyond the credit: always R ≤ G.
- The client MUST NOT grant a credit that makes G − R exceed 2³² − 1, or G exceed
  2⁶⁴ − 1. The server MUST treat such a credit as a `PROTOCOL_VIOLATION`.
- The credit of `DOWNLOAD_ACCEPT` is the only credit not backed by data. The client
  grants `DOWNLOAD_CREDIT` only for bytes it has stored (for example, written to disk), so
  G − R never exceeds the initial credit.
- R never exceeds `size` when SIZE_KNOWN is set, nor `max_size`. The client MUST NOT
  accept an offer whose known `size` exceeds its `max_size`. When the file turns out
  larger than `max_size` (its size unknown, or wrongly announced), the server sends no
  data beyond `max_size` and closes the download with TOO_LARGE. When the data differs
  from a known `size` in any other way, it closes it with FAILED.

**Transmission.** The server gives interactive frames (documents, `PING`, `PONG`,
`ERROR`) priority over download data: it builds a `DOWNLOAD_DATA` frame only when no
other frame is waiting to be sent, so a document waits behind at most one queued data
frame. The data it holds queued is bounded by G − R. Frames are never split or
interleaved. This bounds the queue but does not remove head-of-line blocking in TCP:
data already in socket buffers or on the network arrives before a later document, and
G − R bounds that amount. The client chooses its credit with this in mind.

**Scheduling.** Sending download messages only between documents is a deliberate
simplification, with these consequences:
- A document is never held back by a download. Waiting for credit stops only
  `DOWNLOAD_DATA`; documents, `PING`, `PONG` and `ERROR` are sent regardless.
- A download pauses while a document is being sent and resumes after its
  `END_DOCUMENT`. Documents are bounded by the client's limits, so the pause is bounded.
- Requests (`NAVIGATE`, `CLICK`, `RESIZE`, `BACK`, `FORWARD`, `RELOAD`, `STOP`) are handled
  while a download is open and do not close it; the download continues across document
  replacement.
- `STOP` and `DOWNLOAD_CANCEL` are independent: neither waits for the other, for credit
  or for a document, and neither withdraws a document already begun. The server waits
  for the client only for credit, and the client never waits for download data before
  answering or sending anything, so no circular wait can arise.
- A larger credit makes a transfer faster and lets more download data sit in the
  connection ahead of a later document.

**Offers.** The server SHOULD keep an offer that the client has not answered open for at
least 5 minutes, since the user chooses a destination meanwhile.

#### 10.8.4 States

The client's state for the open download:

| State | Event | Next state |
|---|---|---|
| IDLE | `DOWNLOAD_OFFER` | OFFERED |
| OFFERED | `DOWNLOAD_ACCEPT` sent | ACTIVE |
| OFFERED | `DOWNLOAD_CANCEL` sent | CANCELLING |
| OFFERED | `DOWNLOAD_END`, any status, `total` = 0 (the server withdrew the offer) | IDLE |
| ACTIVE | `DOWNLOAD_DATA` | ACTIVE: the data is stored, then credit is granted |
| ACTIVE | `DOWNLOAD_CANCEL` sent (by the user, after a write failure, or at a limit) | CANCELLING |
| ACTIVE | `DOWNLOAD_END` COMPLETE | IDLE: the file is complete |
| ACTIVE | `DOWNLOAD_END`, other status | IDLE: the transfer failed |
| CANCELLING | `DOWNLOAD_DATA` | CANCELLING: checked, then discarded; no credit |
| CANCELLING | `DOWNLOAD_END`, **any status** | IDLE: the cancellation is complete |
| any | connection lost | IDLE: the transfer failed |

A `DOWNLOAD_END` that crosses a `DOWNLOAD_CANCEL` is a valid end, whatever its status:
the server may have finished, failed or cancelled before the cancellation reached it. The
client completes its cancellation in every case, because it discarded the data that
arrived after it.

The server's state for a download is OFFERED, ACTIVE or CLOSED:
- `DOWNLOAD_ACCEPT` for the open offer makes it ACTIVE. If SIZE_KNOWN is set and `size`
  exceeds `max_size`, the server closes it with TOO_LARGE.
- `DOWNLOAD_CANCEL` for the open download closes it: the server stops, discards the
  download frames queued and not yet written to the connection, and sends
  `DOWNLOAD_END` CANCELLED with the bytes actually sent as `total`.
- The server may close a download with FAILED at any time.
- `DOWNLOAD_ACCEPT`, `DOWNLOAD_CREDIT` and `DOWNLOAD_CANCEL` for a closed download are
  ignored: they crossed its `DOWNLOAD_END`. A `download_id` that is 0 or was never
  offered, a second `DOWNLOAD_ACCEPT`, and a `DOWNLOAD_CREDIT` before `DOWNLOAD_ACCEPT`
  are `PROTOCOL_VIOLATION`s.

#### 10.8.5 Validation by the client

Each of these is a `PROTOCOL_VIOLATION`:
- `DOWNLOAD_OFFER` while a download is open, or with a `download_id` that is 0 or not
  greater than every earlier one; reserved bits set; SIZE_KNOWN clear and `size` ≠ 0;
  `filename` or `url` over its length limit;
- `DOWNLOAD_DATA` when no download is ACTIVE or CANCELLING, with another `download_id`,
  with `offset` ≠ R, or that would make R exceed G, `size` (if known) or `max_size`;
- `DOWNLOAD_END` when no download is open, with another `download_id`, with `total` ≠ R,
  or with status COMPLETE, SIZE_KNOWN and `total` ≠ `size`; in OFFERED, `total` ≠ 0.

Because all data of a download precedes its `DOWNLOAD_END` on one ordered stream,
`total` equals R in every state, including CANCELLING.

A client MAY decline any offer, for example one whose known `size` it cannot store
(`DOWNLOAD_CANCEL` TOO_LARGE); that is not an error.

#### 10.8.6 Files

- The suggested `filename` is untrusted. A client MUST NOT use it as a path, and MUST let
  the user choose or confirm the destination before it stores anything.
- A client MUST NOT open or execute a file because it was downloaded.
- The server passes the file on as it obtained it, and does not inspect its content.

How a client stores files is described in its profile (`docs/clients/`).

### 10.9 Scroll position (feature 8)

**SCROLL_TO** (`0x0208`, S → C):

| Field | Type | Meaning |
|---|---|---|
| revision | `u32` | the document it applies to |
| x | `fx` | horizontal scroll position in document coordinates, ≥ 0 |
| y | `fx` | vertical scroll position in document coordinates, ≥ 0 |
| reason | `u8` | 0 INITIAL, 1 FRAGMENT, 2 RESTORE (feature 13); others reserved |
| flags | `u8` | bit 0 URL_ONLY; others 0 |
| url | `bstr16` (ascii) | the new URL to show; empty = unchanged. Encoded as `BEGIN_DOCUMENT.url`, at most 1024 bytes |

The payload is 16 bytes plus the length of `url`.

**Placement:**
- **INITIAL** appears only inside a document (between `BEGIN_DOCUMENT` and
  `END_DOCUMENT`), with `revision` equal to that document's.
  - `flags` and `url` MUST be 0 and empty.
  - At most one per document.
  - The client applies it at `END_DOCUMENT`, instead of the top; a client that renders
    progressively MAY apply it earlier. A document stopped or abandoned before its
    `END_DOCUMENT` applies nothing.
- **RESTORE** (feature 13) appears only inside a document with SAME_PAGE (§9.1), with
  `revision` equal to that document's.
  - `x` = `y` = 0; `flags` 0 and `url` empty.
  - The client applies it at `END_DOCUMENT`: it keeps the scroll position it had, clamped
    to the new document as below, instead of going to the top. A client that renders
    progressively MAY apply it earlier.
  - Servers send it only in refreshes (§10.12 step 6, §10.13).
- **At most one `SCROLL_TO` of any reason per document**: INITIAL and RESTORE exclude each
  other.
- **FRAGMENT** appears only outside a document.
  - If `revision` equals the last completed document's, the client scrolls to `(x, y)`
    without changing the document. With URL_ONLY it keeps its scroll position and only
    shows `url`.
  - A non-empty `url` replaces the URL shown.
- A `SCROLL_TO` of any other revision (older, incomplete or not yet seen) is ignored
  without error.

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
- a reserved `reason`;
- reserved `flags` bits;
- INITIAL outside a document, or FRAGMENT inside one;
- INITIAL or RESTORE whose `revision` is not that of the document it appears in;
- INITIAL with URL_ONLY or a non-empty `url`;
- a second `SCROLL_TO` in one document;
- RESTORE without INTERACTION, outside a document, or in a document without SAME_PAGE;
- RESTORE with a non-zero `x` or `y`, with flags, or with a `url`;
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

### 10.10 INPUT_TEXT (`0x010D`, C → S, feature 13)

Text entered for one TEXT_INPUT region. The payload is 16 bytes plus the length of `text`.

| Field | Type | Meaning |
|---|---|---|
| revision | `u32` | the document whose region the user edited (§10.14: the latest one in which the field was unchanged) |
| seq | `u32` | the interaction's number (§10.11) |
| target_node | `u32` | that region's `target_node` |
| flags | `u8` | bit 0 SUBMIT: submit the field's form after the text (§10.12) |
| reserved | `u8` | 0 |
| text | `bstr16` (charset) | the field's new value, at most 1024 bytes |

**text** follows §3.1 for the session charset: no control character (U+0000–U+001F, U+007F,
U+0080–U+009F, or the bytes that map to them); in a single-byte charset, no byte whose
mapping is undefined; in `utf-8`, only well-formed sequences. One exception: a line break is
the pair CR LF (0x0D 0x0A); a CR without LF, or an LF without CR, is not allowed. Whether the
field accepts line breaks is checked by the server (§10.12 step 4), not by the decoder.

**Violations:**
- `text` over 1024 bytes, or breaking the rules above;
- reserved flag bits or a non-zero reserved byte;
- `seq` that is 0, or not greater than the `seq` of the previous `CLICK` or `INPUT_TEXT` of
  the session;
- `target_node` 0;
- a truncated or over-long payload;
- the message without INTERACTION.

### 10.11 INTERACTION_RESULT (`0x0209`, S → C, feature 13)

The end of one interaction. 10 bytes.

| Field | Type | Meaning |
|---|---|---|
| seq | `u32` | the `seq` of the `CLICK` or `INPUT_TEXT` it ends |
| outcome | `u8` | below |
| flags | `u8` | bit 0 NOT_SUBMITTED (below); others 0 |
| revision | `u32` | the revision of the latest document completed when the result is sent; 0 if none |

| outcome | Name | Meaning |
|---|---|---|
| 0 | NO_CHANGE | dispatched; the page settled, and nothing visible differs from the document shown |
| 1 | REFRESHED | dispatched; a refresh of the same page was sent (a SAME_PAGE document) |
| 2 | NAVIGATED | dispatched; it led to a navigation: its document was sent, or, for a fragment of the same document, a `SCROLL_TO` FRAGMENT |
| 3 | STALE | not dispatched: nothing was clicked or entered. The target is not as the client showed it, or the interaction expired before its dispatch (§10.12). A document may precede: a refresh, or the page after it navigated by itself. For an `INPUT_TEXT`, the element may have received focus (§10.12 step 5) |
| 4 | REFUSED | not dispatched: the target does not accept it (a password field, a disabled or read-only control, a kind that does not match, a point outside the target, a line break for a single-line field, SUBMIT with a line break in the text) |
| 5 | SUPERSEDED | ended by a later `NAVIGATE`, `BACK`, `FORWARD`, `RELOAD` or `STOP` before any document of it was begun; it may have been dispatched |
| 6 | FAILED | dispatched; the page did not settle, or its document could not be begun, within the deadline (§10.12). A non-fatal `ERROR` may precede |

7–0xFF are reserved.

**NOT_SUBMITTED** (flag bit 0): the result of an `INPUT_TEXT` with SUBMIT whose text was
entered, but whose Enter key was not sent because the field no longer qualified after the
text was entered (§10.12 step 5). It is set only with NO_CHANGE, REFRESHED, NAVIGATED or
FAILED.

**Session rules (both peers):**
- **One at a time.**
  - A client has at most one interaction outstanding, from sending its `CLICK` or
    `INPUT_TEXT` until it receives the result.
  - A server that receives a `CLICK` or `INPUT_TEXT` before it has sent the result of the
    previous one has received a `PROTOCOL_VIOLATION`. A conforming client sends its next
    interaction only after the result arrived, so it reaches the server after the server
    sent that result.
  - The server therefore holds at most one interaction, and never stores results waiting to
    be sent.
- **Exactly once.** Every `CLICK` and `INPUT_TEXT` of a session with INTERACTION receives
  exactly one `INTERACTION_RESULT`, unless the connection ends first. A request that is a
  violation receives none: the connection ends. When the connection ends, both peers drop
  the outstanding interaction; nothing is resent on a new connection (§10.14).
- **After its documents.** The result is sent after everything the interaction produced:
  its document's `END_DOCUMENT`, a `SCROLL_TO` FRAGMENT, a non-fatal `ERROR`, download offers
  (§10.8). It never appears inside a document.
- **Bounded time.** It is sent within the interaction deadline (§10.12, "Deadlines").
- **seq.** It restarts with each session. A client starts at any value ≥ 1 and increases it
  with every interaction. A client that has used 0xFFFFFFFF sends no further interaction in
  that session.

**Violations (checked by the decoder, from the server's stream alone):**
- an `INTERACTION_RESULT` inside a document;
- a reserved outcome or flag bit;
- NOT_SUBMITTED with STALE, REFUSED or SUPERSEDED;
- `seq` 0, or not greater than the `seq` of the previous result of the session;
- `revision` other than that of the latest completed document (0 if none);
- REFRESHED unless a document completed since the previous result (or since the session
  started), and the latest one has SAME_PAGE;
- NAVIGATED without a document completed, or a `SCROLL_TO` FRAGMENT, since the previous
  result;
- the message without INTERACTION.

**Checked by the client only:** a result whose `seq` is not that of its outstanding
interaction, a result while none is outstanding, or NOT_SUBMITTED on the result of anything
but an `INPUT_TEXT` with SUBMIT, is a `PROTOCOL_VIOLATION`.

### 10.12 Interaction processing (server, normative)

The server handles requests one at a time, in the order received. With INTERACTION, a
`CLICK` or `INPUT_TEXT` is processed as follows.

**Deadlines.** The values are normative maxima; a server MAY use shorter ones.
- **Origin.** An interaction's time runs from its receipt: the moment the server has read its
  whole frame.
- **Waiting.** The interaction waits behind the requests received before it (step 1), and
  that wait counts against its deadlines. Requests received after it wait behind it, except
  those of step 7.
- **Expiry before dispatch.** The server MUST NOT begin the dispatch (step 5) later than
  **10 s** after the origin. It checks this immediately before the dispatch, after step 4. An
  interaction past that point is not dispatched: the answer is STALE, with no refresh of its
  own.
- **Completion.** The result is sent at most **60 s** after the origin. When the deadline
  passes during step 6, the server stops waiting: a document not yet begun is not sent, and
  the answer is FAILED. A document begun before then is completed first (§10.7), so its
  result follows its `END_DOCUMENT`.

**1. Admission.**
- A `CLICK` or `INPUT_TEXT` waits for the requests received before it. It never abandons
  them. A load in progress ends first, and the interaction then finds a newer document (step
  2).
- A late recapture (§10.13) that has not begun its document is cancelled. A begun document
  is completed first, as every document is (§10.7).

**2. Revision.**
- A `CLICK` MUST name the latest completed document. Otherwise the answer is STALE, with no
  refresh: a newer document was already sent.
- An `INPUT_TEXT` MAY name an older document of the same page load: one followed only by
  SAME_PAGE documents. The target is then checked against the latest document: it must have a
  TEXT_INPUT region with that `target_node`, **whose value and flags have not changed since
  the named document**. The server compares the whole value, not only the region's possibly
  shortened `text`.
  - Otherwise the answer is STALE, with no refresh: the client has the newer document.
  - A revision of another page load is always STALE, with no refresh.

**3. Target, against the document.**
- `target_node` MUST name a region of that document, of a kind the message suits: for `CLICK`,
  LINK, BUTTON or CHECKBOX; for `INPUT_TEXT`, TEXT_INPUT without PASSWORD.
- For a `CLICK`, the point MUST lie inside one of that element's regions, in the layer given.
- Otherwise the answer is REFUSED.

**4. Target, against the live page, then the actual hit target**, in this order, with no
other work in between, and immediately before the dispatch. One exception, for a `CLICK`:
after the scroll of item 4.1 the server MAY let the page react to it (its scroll handlers and
the layout changes they make) for a bounded time, at most two animation frames and then
300 ms without layout or DOM change, at most 1 s in all as the server measures it (a page
that takes longer to answer makes the interaction STALE). After such a wait it checks again,
from item 1, the page load (a navigation the page has started meanwhile, even one not yet
committed, ends the interaction STALE without a click, with a document of the new page load
if there is one), the element, its state and the scroll; the scroll, restored again, must not
move (else the page scrolled by itself: STALE). Then it runs the hit test; the dispatch follows
the hit test immediately. The server never moves the user's point: a target that is no longer
at the point is STALE (D-200).
1. The browser still shows the page load of the latest document. If the page navigated by
   itself since, the server sends a document of the page as it is now (a new page load: no
   SAME_PAGE), and the answer is STALE.
2. The element still exists, is connected, is rendered (it has a box, and is not
   `visibility: hidden`), and has the same kind. A checkbox is still a checkbox.
3. The element is not disabled. For `INPUT_TEXT` it is not read-only, and it is **not a
   password field at this moment**, whatever its region said. Otherwise the answer is
   REFUSED.
4. *`CLICK` only:*
   1. The browser is scrolled to the client's `scroll_x`, `scroll_y`, and the scroll actually
      reached is read back. If it differs by more than 1 px on either axis, the answer is
      STALE.
   2. The viewport point is computed from the layer, the point and the scroll actually
      reached. It must lie inside the viewport.
   3. **Hit test.** The browser's own hit test at that viewport point (the topmost element
      that receives pointer events) MUST be the target element or a descendant of it, in the
      composed tree. A target that has merely the point inside its box, but is covered by
      another element, fails.
   4. **Frames** (only for a target inside a frame, §9.5.1). Items 1 to 3 apply to the frame
      chain, level by level, as follows. Every state check comes first, at every level, then the
      hit tests, innermost first and the main document last, then the dispatch, with nothing in
      between.
      1. Every frame element of the chain still exists, is connected and rendered, still shows
         the same frame, and still meets the conditions of §9.5.1. Its content box is within
         1 px of the one the document was built with.
      2. Every frame's document is still the load the document was built with. A frame that
         navigated by itself is STALE.
      3. The server never scrolls a frame.
      4. **Visible state.** Every frame's visible state is the one captured for the document:
         what it shows inside its viewport (the elements, their boxes and their own text, the
         images and their sources, the scroll offsets, the element count). Otherwise the
         answer is STALE: the frame changed although its element did not move.
      5. **Hit tests.** At the viewport point, mapped into each frame through the content boxes
         of its frame elements: in the innermost frame, the target or a descendant of it, as
         item 3; in every other document, exactly the next frame element of the chain, with the
         point inside its content box. Any other frame element at the point fails.
      6. If the client refused the frame's image or reported it DECODE_FAILED, the user has not
         seen the frame: the answer is REFUSED.
5. *`INPUT_TEXT` only:* with a line break, the element MUST be multi-line; with SUBMIT, the
   text MUST contain no line break (a single-line element, or a multi-line one such as a
   search box written as a `textarea`; D-200). Otherwise the answer is REFUSED.
6. *`INPUT_TEXT` only:* the element's current value MUST still be the value captured for the
   latest document (the whole value), and its single- or multi-line state unchanged. The
   server never overwrites a value the user has not seen.
- Any other failure in this step is STALE. The server first sends a refresh of the page as it
  is (step 6), so that the client sees it.

**5. Dispatch.**
- `CLICK`: a primary button press and release at the viewport point.
- `INPUT_TEXT`, in this order, each part only if the previous one succeeded:
  1. **Focus** the element. The dispatch begins here: focusing may run page code.
  2. **Check again** that the element still qualifies, as step 4 items 1 to 3, 5 and 6 say,
     and that it is now the focused element (the active element of its document, in the
     composed tree). Otherwise nothing is entered: the answer is STALE, preceded, as step 4
     says, by a document of the page as it is (a new page load after a navigation; otherwise a
     refresh, if anything visible differs).
  3. **Enter** the text: replace the element's whole value with `text`, firing the input
     events a user's typing fires.
  4. **With SUBMIT, check before Enter** that no navigation has started since the focus, and
     that the element is still connected, rendered, the focused element, of the same single-
     or multi-line state, not disabled, not read-only and not a password field. Only then send
     an Enter key press and release, as a user's key; what the page does with it (submit,
     insert a line break, nothing) is the page's, and the result reports the page as it then
     is (step 6): the server neither undoes a line break the key inserted nor infers from the
     absence of a navigation that nothing was submitted. Otherwise no key is sent; the
     interaction continues with step 6, and its result has NOT_SUBMITTED. The server never
     sends Enter to any other element, and never after the page has replaced or moved focus
     away from the target.

**6. Completion.**
- **Navigation.** If the dispatch starts a navigation, the answer is a document of the new
  page load (no SAME_PAGE; its usual history entry; INITIAL or top), then NAVIGATED. A
  navigation to a fragment of the same document sends `SCROLL_TO` FRAGMENT (§10.9) instead,
  then NAVIGATED.
- **Otherwise, the page settles:** no layout or DOM change for 500 ms, at most 5 s. A page
  that has not settled after 5 s is captured as it is.
- **Refresh.** The page is then captured again and compared with the document shown. If
  anything visible differs, the server sends a **refresh**, then REFRESHED. A refresh is:
  - a full document of the same page load, with a new revision and SAME_PAGE;
  - the same `target_node` values for the same elements;
  - a `SCROLL_TO` RESTORE inside it;
  - no new history entry, unless the page itself added one (`history.pushState`), which
    `BEGIN_DOCUMENT.url` then shows.
- **No change.** If nothing visible differs, nothing is sent, then NO_CHANGE.
- A navigation the page starts after the result has been sent is not followed by a document
  until the next request. The next interaction then finds it (step 4 item 1).
- **Bounds.** At most one document is sent per interaction. The server never refreshes
  continuously.

**7. Superseding.**
- A `NAVIGATE`, `BACK`, `FORWARD`, `RELOAD` or `STOP` received while an interaction has no
  result yet ends it:
  - If no document of the interaction has begun, the answer is SUPERSEDED. It is sent before
    anything the later request produces.
  - If its document has begun, the document is completed (§10.7), its result is sent as
    usual, and the later request is processed after it.
- `RESIZE` does not supersede an interaction: it waits its turn.
- **Disconnect.** When the connection closes, the interaction is abandoned at whatever step it
  is. Nothing is sent, and nothing carries over to a new connection.

**8. Logging.** Neither peer records any of the following in a log, trace or diagnostic:
- the `text` of an `INPUT_TEXT`, or a TEXT_INPUT value;
- **the query or fragment of a URL.** A form submitted with GET carries its entered values in
  the next URL's query, so a logged URL would reveal them. This applies to every URL of the
  session, typed or followed: a URL is recorded as its scheme, host and path only; whether it
  had a query, and its length, may be recorded.

The length of a text, `seq`, `target_node` and the outcome may be recorded. The URLs sent in
the protocol itself (`BEGIN_DOCUMENT.url`, `SCROLL_TO.url`) are not logs: the client shows them.

### 10.13 Late recapture and automatic refresh (feature 13)

The server MAY send a refresh (§10.12 step 6: SAME_PAGE, RESTORE) that no request asked for,
in the two cases below and in no other. Both are server behaviour within protocol 0.5: no
message, field or value changes, and a client handles such a refresh as every refresh of the
same page load (§9.1, §10.9 RESTORE, §10.14).

#### 10.13.1 After a page load

After a document of a new page load, the server MAY check the page **once** and send one
refresh.

- **Origin:** the moment the server has sent that document's `END_DOCUMENT`.
- **Timing.** The check (its capture of the page) begins at most 5 s after the origin. If the
  refresh's `BEGIN_DOCUMENT` has not been sent 10 s after the origin, the recapture is
  abandoned and sends nothing.
- **Condition.** The refresh is sent only if the page changed visibly, for example images that
  loaded since, or text added.
- **Cancellation.** Any `NAVIGATE`, `CLICK`, `INPUT_TEXT`, `RESIZE`, `BACK`, `FORWARD`,
  `RELOAD` or `STOP` received before the refresh's `BEGIN_DOCUMENT` has been sent cancels it:
  nothing of it is sent, it is not retried, and the request is handled at once, as if no
  recapture had been planned. `PING`, `PONG`, `CLIENT_ERROR` and the download messages do not
  cancel it.
- **Begun.** Once its `BEGIN_DOCUMENT` has been sent, the refresh is completed (§10.7) before
  any later request is handled. That request then finds a newer document: a `CLICK` naming the
  previous revision is STALE, with no refresh; an `INPUT_TEXT` stays valid if its field did not
  change (§10.12 step 2).
- **No result message.** It is not an interaction: no `INTERACTION_RESULT` is sent for it.
- **At most one** per page load, and none once any of the requests listed above has been
  received during that page load.

#### 10.13.2 After an interaction

After the `INTERACTION_RESULT` of an interaction answered REFRESHED or NO_CHANGE, the page can
still change visibly, for example a picture that fades out and another that fades in. The
server MAY watch the page and send **at most two** refreshes. Which changes it watches for is
its own choice; this section bounds what it sends.

- **Origin:** the moment the server has sent that `INTERACTION_RESULT`.
- **Timing.** Each refresh's `BEGIN_DOCUMENT` is sent at most **15 s** after the origin;
  afterwards nothing more is sent for that interaction.
- **Condition.** A refresh is sent only if:
  - the page load is the one of the latest document;
  - the page changed visibly since the latest document;
  - every TEXT_INPUT region of the latest document is present in the refresh with the same
    `target_node`, action, flags and `text`, and the refresh has no other TEXT_INPUT region. An
    open text entry (§10.14) is then kept, with its own copy.
- **The second refresh** follows a further change after the first.
- **Cancellation, Begun, No result message:** as §10.13.1. Any request listed there that is
  received before a refresh's `BEGIN_DOCUMENT` has been sent ends the watch: nothing more is
  sent for that interaction.
- **No input.** The server never repeats or adds input for it: no click, key, text or form
  submission. Only the page as it is is captured.
- **No two at once.** None while a §10.13.1 recapture is planned, and none for an interaction
  answered STALE, REFUSED, SUPERSEDED, FAILED or NAVIGATED.

### 10.14 Client behaviour for interaction (normative where marked)

**Text entry.**
- The client opens a modal text entry for a TEXT_ENTRY region, showing:
  - the region's `text`;
  - when the session uses the plaintext transport (§6.1), a visible notice, every time the
    entry opens, that the text is sent **unencrypted** to the Splitweb server (MUST);
  - when TRUNCATED or LOSSY, a notice that sending replaces the whole value, including what
    could not be shown (MUST).
- **Password fields.** For PASSWORD, the client MUST NOT open the entry, and MUST NOT send
  `INPUT_TEXT`. It says that password fields are not supported.
- **Encoding.** The client sends only text that is valid for `INPUT_TEXT` in the session
  charset, at most 1024 bytes. Characters it cannot convert are not replaced silently: it
  tells the user, and sends nothing until the text can be converted. Single-line entries
  accept no line break.
- **Own copy.** The entry keeps its own copy of the value and of the region's `revision`,
  `target_node` and flags. It never refers to the document's storage, which a new document
  replaces.
- **Invalidation (MUST).** The client closes an open entry without sending anything, and tells
  the user that the text was not sent, when:
  - a document without SAME_PAGE begins: another page load;
  - a SAME_PAGE document completes in which that `target_node` has no TEXT_INPUT region, or
    has one with PASSWORD;
  - the connection closes.
- **A changed field (MUST).** When a SAME_PAGE document completes in which the region still
  exists without PASSWORD:
  - if its `text` and flags equal the entry's copy, the entry takes that document's revision;
  - otherwise the field changed on the page while the entry was open. The client takes the new
    value, flags and revision into its copy, shows the user that the field changed together
    with its new value, and sends nothing until the user confirms again with that notice
    shown. A changed MULTILINE flag applies at once to the line-break rule. The client never
    sends text that would replace a value the user has not been shown.
- **Sending.** When the user confirms, the client sends `INPUT_TEXT` with the entry's revision.
  If an interaction is outstanding, the confirmed entry waits for that result, and is then
  sent at once. While it waits, the rules above still apply to it: another page load, a
  disconnect or a vanished field drops it, and a changed field returns it to the user for
  confirmation; in each case nothing is sent and the user is told.
- **No resend.** A client MUST NOT send again, on its own, a `CLICK` or `INPUT_TEXT` that was
  outstanding when the connection closed. The page may already have acted on it, such as a
  form submitted.

**Outstanding interaction.**
- The client shows that an interaction is outstanding (its status text), and does not send
  another one until the result arrives.
- `NAVIGATE`, `BACK`, `FORWARD`, `RELOAD` and `STOP` remain available. `STOP` ends a pending
  interaction with SUPERSEDED (§10.12 step 7).
- A result with NOT_SUBMITTED is reported to the user: the text was entered, but the form was
  not submitted.

**Logging.** The client records no entered text, no TEXT_INPUT value, and no query or fragment
of a URL (§10.12 step 8).

**Memory accounting.**
- A region keeps its `flags` and `target_node`: 6 more bytes per region in the reference
  client. Its `text` is in the document cost (§9.8), so `document_budget` bounds it as before.
- The interaction state is bounded independently of any document:
  - one outstanding interaction (`seq`, kind, revision, flags);
  - one text entry: its copy of the value (1024 bytes), the edited text (1024 bytes), the
    conversion buffer, and the dialog's own resources;
  - at most one `INPUT_TEXT` waiting to be sent (16 + 1024 bytes).
  - The client counts this fixed amount in the overhead it subtracts before choosing
    `document_budget`.
- Without INTERACTION, none of this exists.

## 11. Conformance

`protocol/vectors/` holds byte streams with their expected decoding. Each vector `NN_name`
has a source (`.vec`, assembled by `protocol/tools/vecasm.py`, which knows only primitive
encodings), the bytes (`.bin`) and the expected canonical description (`.txt`). The source's
first line gives the direction, whether the stream starts with a preamble, and the
receiver's session parameters (limits, charset, pixel format, features, palette size).

The metadata of a download vector in the server-to-client direction also gives the
credit the client granted, which the stream itself does not carry. Vectors are for the
current version only; a stream whose preamble has another version is refused (§6.3).

A decoder conforms when its canonical description of every `.bin` equals the `.txt`.
Negative vectors list the problems a conforming checker reports. A conforming client also
meets every MUST in this document; the vectors do not test rendering.

### 11.1 Integer arithmetic

A receiver MUST compute these without overflow: in 64-bit arithmetic, or with checked
32-bit operations that treat overflow as failure.

| Quantity | Check |
|---|---|
| `stride × height` (every format) | equal to `decoded_size`. A product above 2³² − 1 cannot be equal, so it is a `PROTOCOL_VIOLATION` (RGB888 can exceed 32 bits) |
| sum of `IMAGE_DATA` offsets and lengths | within `encoded_size`, computed without wrapping |
| `64 + encoded_size`, `64 + decoded_size`, the running total U and U + a new cost, `A − R`, `A − max(R, D)` | without wrapping; an overflow means the limit is exceeded |
| JPEG segment lengths and the walk position (§4.6.1) | within `encoded_size`, without wrapping |
| decoder output position | never past `decoded_size`; JPEG rows ≤ `height`, each exactly `width` samples |
| `dest.x + dest.w`, `dest.y + dest.h` (`DRAW_MASK`) | within the `fx` range (§9.9.3) |
| device coordinates `x0 + i`, `y0 + j` (`DRAW_MASK`) | computed in at least 32 bits; pixels outside the painted area are clipped, never wrapped |
| `SCROLL_TO` x, y | ≥ 0; clamping (§10.9) is done after validation |
| mask reference value `R` | at most `3 × 255 + 1 = 766` before division |

### 11.2 Scroll position

- **A decoder** decodes `SCROLL_TO` only with SCROLL_POSITION and validates §10.9 and
  §11.1. Its canonical description says whether the message applies (INITIAL to the
  open document, FRAGMENT to the last completed one) or is ignored (§10.9).
- **A client that enables SCROLL_POSITION** applies INITIAL, FRAGMENT and URL_ONLY, and
  clamps as §10.9 requires.
- **A server that enables SCROLL_POSITION** sends `SCROLL_TO` only as §10.9 places it.

### 11.3 Coverage masks

An implementation that supports masks meets the following:
- **its decoder** validates §5.9 (dependencies), §9.9.2–9.9.3 and §11.1, decodes
  `DRAW_MASK` only with MASKS, and treats coverage resources in the image table with
  their kind;
- **a client that enables MASKS** paints MASK1 by §9.9.4–9.9.5. **MASKS_2BPP** adds MASK2
  within the tolerance of §9.9.5, also after a display change (§6.5);
- **a server that enables MASKS** sends only coverage resources and `DRAW_MASK` that
  satisfy §9.9. Its choice of when to use them is free (§9.9.7).

Vectors 45–58 cover the decoder's part.

### 11.4 Image codecs and placeholders

An implementation of 0.4 meets the following:
- **its decoder** validates §4.4–§4.6.1, §9.4.2 steps 1–3, §9.10.1 and §11.1, and keeps the
  states of §9.4.1. Vectors give, for DEFLATE images, the SHA-256 of the decoded form, since
  decoding is exact. For JPEG they test structure only.
- **a client** decodes within §4.5 and §4.6.2–§4.6.4, converts by §4.7, keeps §10.5, and
  draws placeholders by §9.10.2. JPEG decoding is tested for structure, failure behaviour and
  output geometry; its pixels are tested by deterministic regression of each decoder
  configuration (fixed inputs, recorded outputs) and evaluated against a reference decoder as
  an engineering measurement (§4.6.4).
- **a server** sends only the combinations of §4.4, keeps §10.5, and never omits a pixel
  image without an `IMAGE_PLACEHOLDER`.

### 11.5 Interaction

An implementation of 0.5 with INTERACTION meets the following:
- **its decoder** validates §9.1 (SAME_PAGE), §9.5, §10.3, §10.9 (RESTORE), §10.10 and
  §10.11, from one direction of one session. As for every vector, a stream may contain several
  faults: the checker reports each one and continues, ignoring the faulty frame for the checks
  of later frames (it does not raise the last `seq`, and it counts as neither a result nor a
  document). A real peer stops at the first fault, since every violation is fatal.
- **a server** processes interactions as §10.12 and §10.13 say;
- **a client** meets §10.14.

The rules that need both directions or the browser's state (one interaction at a time, the
result answering the outstanding `seq`, exactly once, ordering after documents, superseding,
deadlines, staleness and the hit test, revalidation before entry and before Enter,
text-entry invalidation and changed fields, no resend, nothing confidential in logs) cannot be
shown by a single-direction vector; they are tested by host tests of the server and the client.
