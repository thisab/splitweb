# Splitweb display protocol, version 1.0

This document is the normative specification of the wire protocol between a Splitweb
server, which runs a web engine and owns page state, and a Splitweb client, which draws a
retained display tree and handles scrolling and input locally. It is platform-neutral:
nothing here depends on a particular operating system, graphics API or font technology.
How a given platform implements the client is described in a client profile under
`docs/clients/`. A practical guide is in `docs/IMPLEMENTING_A_CLIENT.md`. The protocol is
carried by a secure channel whose boundary is defined in §6.1. The channel itself is
planned in `docs/SECURITY.md`.

Every protocol change starts in this document and in `protocol/vectors/`, and only then
goes into code. Design rationale is in `docs/DECISIONS.md` (D-026 onward for this version).

**Status: version 1.0 is frozen** (D-052). It is not changed for speculative reasons. A
correction is made only when implementation work demonstrates a concrete ambiguity, defect
or limitation, and the evidence and rationale are recorded in `docs/DECISIONS.md` first.
Wire semantics never change silently, and the expected results in `protocol/vectors/` are
never adjusted merely to match an implementation.

## 0. Conventions

The key words "MUST", "MUST NOT", "REQUIRED", "SHALL", "SHALL NOT", "SHOULD", "SHOULD NOT",
"RECOMMENDED", "NOT RECOMMENDED", "MAY" and "OPTIONAL" in this document are to be
interpreted as described in BCP 14 (RFC 2119, RFC 8174) when, and only when, they appear in
all capitals, as shown here.

"Peer" means either end of the connection. Hexadecimal numbers are written `0x…`. Sizes are
in bytes unless stated otherwise.

Primitive types: `u8`, `u16`, `u32` (unsigned), `i32` (two's complement); all multi-byte
integers are **little-endian**. Messages are serialized field by field, with no implicit
padding. `bstr8` is a `u8` length followed by that many bytes; `bstr16` likewise with a
`u16` length. `fx` and `ufx16` are defined in §2.2, `color` and `fxrect` in §9.2.

## 1. Model

- The server is the authoritative owner of page state, including layout. The client holds
  a **retained display tree**: a flat, ordered list of objects for the current document,
  which it repaints, scrolls and hit-tests locally.
- A **document** is the complete display tree of one page state. Version 1.0 always sends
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

The unit of length is the **CSS pixel** of the server's layout. In version 1.0 one CSS pixel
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

| id | Name | Bits per pixel | Status |
|---|---|---|---|
| 1 | PAL8 | 8 | defined |
| 2 | RGB555 | 16 | defined |
| 3 | RGB565 | 16 | defined |
| 4 | RGB888 | 24 | defined |
| 5 | MONO1 | 1 | reserved for a future version |
| 6 | GRAY8 | 8 | reserved for a future version |
| 7 | RGBA8888 | 32 | reserved for a future version |
| 8–0x6F | reserved | | |
| 0x70–0x7F | platform-specific | | |
| 0x80–0xFE | experimental | | |

A peer MUST NOT send a format it has not negotiated. Reserved formats MUST NOT be sent.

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

### 4.3 Image cost

The cost of an image, used for the image cache budget (§10.5), is

```
image_cost = 64 + data_size
```

The constant 64 stands for per-image bookkeeping. How a client stores an image is outside
this specification, but its image cache budget MUST be declared in these units.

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
violation. Inside a known entry, a value shorter than its fields is a protocol violation;
bytes after the defined fields MUST be ignored (later minor versions MAY append fields).

| Type range | Use |
|---|---|
| 0x0000, 0xFFFF | invalid |
| 0x0001–0x6FFF | standard (this table) |
| 0x7000–0x7FFF | platform-specific, defined by client profiles |
| 0x8000–0xFFFE | experimental |

Receivers MUST ignore entries of unknown type. An entry not marked repeatable MUST appear at
most once.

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
| image_cache | `u32` | image cache budget, in image-cost units (§4.3) |
| document_budget | `u32` | document memory budget, in document-cost units (§9.8); 0 = not declared |

The three limits are independent. `max_message` bounds one frame, `image_cache` bounds the
images held across documents, `document_budget` bounds the display tree of one document.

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
| 6–0x6FFF | reserved | |
| 0x7000–0x7FFF | platform-specific | |
| 0x8000–0xFFFE | experimental | |

## 6. Connection, versions and handshake

### 6.1 Channel and transport

The application protocol (the preambles of §6.3 and the frames of §7) is an ordered byte
stream in each direction, carried by a **channel** over one TCP connection:

```
application protocol    preambles and frames (this document)
channel                 secure channel, or development plaintext
TCP
```

The application protocol is independent of the channel. No message, field or rule in this
document depends on which channel carries it, and implementing this document needs no
cryptographic code.

**Secure channel.** Every production connection MUST use a secure channel that provides:

1. authenticated encryption (confidentiality and integrity) of every application byte in
   both directions, starting with the first byte of the client preamble;
2. mutual authentication: each peer proves possession of a credential the other accepts,
   before any application byte is sent;
3. per-client credentials that can be revoked one at a time without affecting other
   clients;
4. delivery of exactly the byte stream that was sent, in order, without replay; any
   deviation fails the channel.

The following rules apply to every secure channel:

- A peer MUST NOT send application bytes before the channel handshake has completed with
  both peers authenticated. A peer MUST NOT accept application data sent before that point
  (no early data, also known as 0-RTT).
- A receiver MUST NOT pass any byte to the protocol decoder before the channel has
  authenticated it.
- If establishing or using the secure channel fails, the connection ends. Peers MUST NOT
  fall back to another channel, and in particular not to plaintext. Channel failures are
  reported by the channel, never with `ERROR` or `CLIENT_ERROR`.

The concrete secure channel is chosen by a security evaluation (`docs/SECURITY.md`). The
candidates are TLS 1.3 with an external pre-shared key and the cipher suite
`TLS_CHACHA20_POLY1305_SHA256`, and a Noise protocol pattern with a pre-shared key
(D-055). Until the evaluation is complete, this version defines no secure channel profile,
and only the development channel exists.

**Development plaintext channel.** Application bytes are sent directly over TCP. This
channel provides none of the properties above.

- It MUST only be used for isolated development testing.
- It MUST be enabled by explicit configuration at both ends, and MUST NOT be selected
  automatically.
- Its default port is **8091**, distinct from the secure default **8090**.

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

The protocol version is `major.minor`. This document defines **1.0**.

- A **minor** version MAY add optional messages, TLV types, TLV fields at the end of an
  entry, features, error codes and values in ranges marked reserved. It MUST NOT change the
  layout or meaning of anything defined by an earlier minor version of the same major.
  Additions that a receiver could not skip (critical messages, new fields in existing
  messages, new values in existing fields) MUST be guarded by a feature (§5.9).
- A **major** version MAY change anything except the preamble (§6.3).
- The **negotiated version** of a session is the client's major and
  `min(client minor, server minor)`. Neither peer may use anything defined after the
  negotiated version.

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
| major | `u8` | status 0: the client's major. Otherwise: the highest major the server supports |
| minor | `u8` | status 0: the negotiated minor. Otherwise: the server's minor for that major |
| status | `u16` | 0 OK, 1 VERSION_UNSUPPORTED, 2 SERVER_BUSY |
| reason | `bstr16` (ascii) | **only if status ≠ 0**; the server then closes the connection |

- A server that receives a wrong magic MUST close the connection without sending anything.
  It SHOULD close a connection whose preamble has not arrived within 10 seconds.
- A client that receives a wrong magic MUST close the connection and report that the peer
  is not a Splitweb server.
- After both preambles with status 0, each direction carries only frames.

### 6.4 HELLO and HELLO_ACK

The first frame from the client MUST be `HELLO`. The server answers `HELLO_ACK`, or a fatal
`ERROR UNSUPPORTED_CAPABILITY` if a required capability is missing or unusable (for
example, no charset or pixel format in common).

**HELLO** (`0x0101`, C → S): the payload is a TLV list (§5).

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

All images of the session use the session pixel format.

## 7. Framing and message classes

### 7.1 Frames

After the preambles, every message is a frame:

```
u32 length     payload length, excluding these 6 bytes
u16 opcode
u8  payload[length]
```

- **Bit 15 of the opcode** gives the message class. 0: **critical**; a receiver that does
  not know the opcode MUST fail the connection with `UNSUPPORTED_MESSAGE` (fatal, subject =
  opcode). 1: **optional**; a receiver that does not know the opcode MUST skip it using
  `length` and continue.
- The frame size `6 + length` MUST NOT exceed the receiver's `max_message`. A receiver that
  gets a larger frame MUST report `MESSAGE_TOO_LARGE` (fatal) and close.
- A payload shorter than its message's fields, or longer (except where the last field
  extends to the end of the payload), is a `PROTOCOL_VIOLATION` (fatal).
- A known message sent in the wrong direction, or in the wrong state (§9.1), is a
  `PROTOCOL_VIOLATION`.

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
| 0x8000–0x89FF | optional | optional counterparts of 0x0000–0x09FF, same split |
| 0x8A00–0xEFFF | optional | reserved |
| 0xF000–0xFFFF | optional | platform-specific and experimental |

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
| 0x0201 | HELLO_ACK | S → C | §6.4 |
| 0x0202 | BEGIN_DOCUMENT | S → C | §9.1 |
| 0x0203 | END_DOCUMENT | S → C | §9.1 |
| 0x0204 | ERROR | S → C | §10.6 |
| 0x0301 | RECT | S → C | §9.3 |
| 0x0302 | TEXT | S → C | §9.3 |
| 0x0303 | DRAW_IMAGE | S → C | §9.3 |
| 0x0304 | INTERACTIVE_REGION | S → C | §9.5 |
| 0x0305 | LAYER | S → C | §9.6 |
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
- Objects (`0x03xx` and `0x83xx`) MUST be sent in non-decreasing `paint_order`; clients MAY
  rely on this and append without sorting.
- Outside a document the server sends only `HELLO_ACK`, `ERROR`, `PING`, `PONG`,
  `FREE_IMAGE` and optional messages. Inside a document only the frames above, `PING`,
  `PONG`, optional messages and a fatal `ERROR` may appear. Documents do not nest.
- The client MAY keep showing the previous document until `END_DOCUMENT`, or render
  progressively; after `END_DOCUMENT` it MUST show exactly the new document. A connection
  that closes inside a document leaves that document incomplete.

**BEGIN_DOCUMENT** (`0x0202`):

| Field | Type | Meaning |
|---|---|---|
| revision | `u32` | strictly increasing within the session |
| width | `fx` | document width; in 1.0 at most the viewport width (wider pages are clamped) |
| height | `fx` | document height |
| background | `color` | canvas color |
| flags | `u16` | bit 0 WIDTH_CLAMPED, bit 1 TRUNCATED (§9.8); others 0 |
| cost | `u32` | the document cost (§9.8) of the objects that follow |
| url | `bstr16` (ascii) | final URL: non-ASCII characters percent-encoded, host in IDNA form |
| title | `bstr16` (charset) | unrepresentable characters replaced by `?` |

**END_DOCUMENT** (`0x0203`): `u32 revision` (equal to BEGIN's), `u32 object_count`
(number of objects sent in the document, optional ones included), `u32 build_ms`.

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
placeholder for an image it does not hold (§10.5).

### 9.4 Images

**REGISTER_IMAGE** (`0x0402`): `u32 image_id` (≠ 0, not currently registered),
`u16 width` (≥ 1), `u16 height` (≥ 1), `u8 format` (the session pixel format),
`u8 reserved`, `u32 data_size` (equal to `stride × height`, §4.2).

**IMAGE_DATA** (`0x0403`): `u32 image_id`, `u32 offset`, then data to the end of the
payload (at least 1 byte). Chunks MUST arrive in order and contiguous until `data_size`
bytes are covered.

**FREE_IMAGE** (`0x0404`): `u32 image_id` (currently registered).

Images persist across documents for the whole session.

### 9.5 Interactive regions

**INTERACTIVE_REGION** (`0x0304`): an invisible area the user can act on, independent of
how the element is drawn.

| Field | Type | Meaning |
|---|---|---|
| header | | §9.2 |
| bounds | `fxrect` | one rectangle; an element that wraps sends one region per line box |
| kind | `u8` | 1 LINK, 2 BUTTON, 3 TEXT_INPUT, 4 CHECKBOX, 5 SELECT; 0 invalid; 6–0x7F reserved; 0x80–0xFF experimental |
| action | `u8` | 1 REMOTE_CLICK; 0 invalid; 2–0xFF reserved |
| flags | `u16` | per-kind state; 0 in 1.0 |
| target_node | `u32` | the server's id for the element, opaque to the client; 0 = none |
| href | `bstr16` (ascii) | LINK: the URL for display, at most 1024 bytes. Other kinds: empty |

- In 1.0 the server emits LINK regions only. Clients MUST accept every defined kind and
  MAY treat any REMOTE_CLICK region like a link.
- REMOTE_CLICK: a click inside the region is sent as `CLICK` (§10.3); nothing else happens
  locally.
- When an element is drawn as an image, its regions and its descendants' regions are still
  sent, above the image in paint order.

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

Horizontal positions never scroll in 1.0. Without STICKY_LAYERS the server sends sticky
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
| INTERACTIVE_REGION | + length of `href` |
| SEMANTIC_TEXT | + length of `text` |

Fonts and images are not counted: fonts are bounded by §8.2, images by the image cache.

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

## 10. Session messages

### 10.1 PING (`0x0001`) and PONG (`0x0002`)

`u32 token`. A peer that has sent nothing for `ping_interval` seconds MUST send `PING`. A
peer that receives `PING` MUST answer `PONG` with the same token. A peer that has received
nothing for `3 × ping_interval` seconds SHOULD consider the connection lost.

### 10.2 NAVIGATE (`0x0102`)

`bstr16 url` (charset). The server MAY add a missing scheme. The answer is a new document
or a non-fatal `ERROR`.

### 10.3 CLICK (`0x0103`)

| Field | Type | Meaning |
|---|---|---|
| revision | `u32` | the document the user clicked on |
| layer_id | `u32` | 0 = document, or the `LAYER` hit |
| x, y | `fx`, `fx` | the point in document space, computed with that layer's mapping (§9.6) |
| button | `u8` | 0 primary; others reserved |
| reserved | `u8` | 0 |

The server MUST ignore a click whose revision is not the latest document it sent. Otherwise
it replays the click in its engine and, if a navigation results, sends the new document.

### 10.4 RESIZE (`0x0104`) and BACK (`0x0105`)

`RESIZE`: `u16 width`, `u16 height` (VIEWPORT ranges); the server lays the page out again
and sends a new document. `BACK`: empty payload; session history back, ignored when there
is no previous entry.

### 10.5 Image cache

The server manages the client's image cache:

- The sum of `image_cost` over registered images MUST NOT exceed `image_cache`. The server
  frees images with `FREE_IMAGE` before registering more.
- The client MUST keep every image until it is freed and MUST NOT evict on its own.
- If a `REGISTER_IMAGE` would exceed the budget, the client MUST refuse it: it does not
  store the image, sends `CLIENT_ERROR CACHE_OVERFLOW` (non-fatal, subject = image_id),
  ignores that image's `IMAGE_DATA` and draws a placeholder wherever it is used. If
  allocation fails within the budget, it does the same with `OUT_OF_MEMORY`. The server
  MUST then consider the image not registered.
- A new session starts with an empty cache on both sides.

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

A non-fatal `ERROR` MUST NOT appear inside a document. Receivers MUST handle unknown codes
according to `fatal`.

## 11. Conformance

`protocol/vectors/` holds byte streams with their expected decoding. Each vector `NN_name`
has a source (`.vec`, assembled by `protocol/tools/vecasm.py`, which knows only primitive
encodings), the bytes (`.bin`) and the expected canonical description (`.txt`). The source's
first line gives the direction, whether the stream starts with a preamble, and the
receiver's session parameters (limits, charset, pixel format, features, palette size).

A decoder conforms when its canonical description of every `.bin` equals the `.txt`.
Negative vectors list the problems a conforming checker reports. A conforming client also
meets every MUST in this document; the vectors do not test rendering.
