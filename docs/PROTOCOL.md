# W9XB display protocol, version 0

This is the source of truth for the wire protocol between the server (modern machine,
Chromium) and the client (Windows 95/98/ME, or the Python reference client). Every protocol
change starts here and in `protocol/vectors/`, and only then goes into code.

Status: **v0 draft**, written in milestone 1. Rationale for the choices is in
`docs/DECISIONS.md` (D-010 onward).

---

## 1. Model

- The server is the authoritative owner of page state. The client holds a **retained display
  tree**: a flat list of drawing objects for the current document, which it repaints, scrolls
  and hit-tests locally.
- A **document** is the complete display tree of one page state. In v0 the server always sends
  whole documents (no patches). Each document has a **revision** that increases within a
  session.
- Coordinates are integer **CSS pixels** in **document space**: (0,0) is the top-left of the
  page, captured at scroll position 0. The client applies its own scroll offset. Objects
  inside a fixed or sticky layer are the exception (§8.2, `FIXED_LAYER`).
- Win9x GDI uses 16-bit coordinates. The protocol uses `i32`, so the client must subtract its
  scroll offset **before** calling GDI. Screen coordinates always fit in 16 bits.

## 2. Transport and networking

- **One persistent TCP connection per session**, opened by the client. All client requests,
  server documents and keepalives travel on this socket. No HTTP.
- **Port:** 8090 by default, configurable on both sides.
- **Server bind:** a configurable LAN interface address. The server never binds to `0.0.0.0`
  by default; the default is `127.0.0.1` until an interface is configured.
- **No encryption or authentication** in v0. Use it only on a trusted LAN.
- Both sides should set `TCP_NODELAY`: messages are small and latency matters more than
  throughput (to be verified on Winsock 1.1 in milestone 4).
- **Connection loss:** the client reconnects and starts a **new session** (preamble, `HELLO`,
  then `NAVIGATE` to the last URL). There is no session resume in v0.
- **Keepalive** is done at application level with `PING`/`PONG` (§5.3), never with TCP
  keepalive, which is a system-wide setting on Win9x.
- **Client configuration:** an INI file next to the executable, `W9XB.INI`:

  ```ini
  [server]
  host=192.168.0.10   ; hostname or dotted address (DNS or the Windows HOSTS file)
  port=8090
  ```

  On first run (no INI, or no `host`), the client shows a connect dialog and writes the INI.
  Hostnames are resolved with `gethostbyname` (Winsock 1.1).
- **Testing in a VM:** with SLiRP / user-mode networking in 86Box or QEMU, the guest reaches
  the host at `10.0.2.2`. The server must then bind to an address the VM's NAT forwards to:
  `127.0.0.1` works with QEMU user networking.

## 3. Encoding rules

- All integers are **little-endian**.
- Messages are serialized **field by field**, in the order listed. No implementation may
  read or write a message by copying a C struct (no dependence on padding, packing or
  alignment).
- Primitive types:

| Type | Size | Meaning |
|---|---|---|
| `u8` `u16` `u32` | 1, 2, 4 | unsigned |
| `i16` `i32` | 2, 4 | signed, two's complement |
| `color` | 4 | `u8 r, u8 g, u8 b, u8 reserved` (reserved = 0). Opaque: the server pre-blends alpha |
| `rect` | 16 | `i32 x, i32 y, i32 w, i32 h`, with `w ≥ 0`, `h ≥ 0` |
| `bstr8` | 1 + n | `u8 n`, then `n` bytes |
| `bstr16` | 2 + n | `u16 n`, then `n` bytes |

- **Text encodings.** Each string field states its encoding:
  - **cp:** the client's codepage, as given in `HELLO`. Used for page text, titles, font
    names and URLs typed by the user.
  - **ascii:** 7-bit ASCII. Used for URLs sent by the server (percent-encoded, IDNA host),
    error messages and program names. ASCII is valid in every supported codepage.
- **Supported codepages** in v0: single-byte Windows codepages only: 874 and 1250–1258.
  The server rejects any other value (`ERROR UNSUPPORTED_CAPABILITY`, fatal).

## 4. Framing

### 4.1 Preamble (unframed, once per connection)

The first 8 bytes in each direction are a fixed preamble, so a wrong peer or a version
mismatch fails immediately. The preamble format is **frozen**: it will not change in any
future version.

Client → server, 8 bytes:

| Field | Type | Value |
|---|---|---|
| magic | 4 bytes | `57 39 58 42` (`"W9XB"`) |
| version | `u16` | protocol version, **0** for this document |
| reserved | `u16` | 0 |

Server → client, 8 bytes, plus a reason string if refused:

| Field | Type | Value |
|---|---|---|
| magic | 4 bytes | `57 39 58 42` |
| version | `u16` | the server's protocol version |
| status | `u16` | 0 = OK, 1 = VERSION_UNSUPPORTED, 2 = SERVER_BUSY |
| reason | `bstr16` ascii | **only if status ≠ 0**; then the server closes the connection |

- If the client's magic is wrong, the server closes the socket without writing anything.
  The peer is not speaking this protocol. The server waits at most 10 s for the preamble.
- If the server's magic is wrong, the client reports "not a W9XB server" and closes.
- After two OK preambles, both directions carry only frames.

### 4.2 Frames

```
u32 length     payload length in bytes (excludes these 6 header bytes)
u16 opcode
u8  payload[length]
```

- **Maximum message size.** Each side declares the largest frame it accepts, counting
  header and payload (`6 + length`): the client in `HELLO`, the server in `HELLO_ACK`.
  The sender **must never** exceed the receiver's limit. Large content is split: image data into `IMAGE_DATA` chunks (§7.4), long text into several `TEXT` objects (§8.2).
  A receiver that gets a larger frame sends `ERROR MESSAGE_TOO_LARGE` (fatal) and closes.
- **Unknown opcodes** are skipped using `length`, and logged. Opcodes in the reserved ranges
  (§9) must not be sent by v0 implementations.
- A payload shorter than its fixed fields, or with trailing bytes the message does not
  define, is a protocol violation (`ERROR PROTOCOL_VIOLATION`, fatal). The one exception is
  `IMAGE_DATA`, whose trailing bytes are the data.

## 5. Session messages

### 5.1 `HELLO` (client → server) · `0x0101`

Must be the first frame from the client.

| Field | Type | Notes |
|---|---|---|
| viewport_w | `u16` | client area width in px, 160–4096 |
| viewport_h | `u16` | client area height in px, 120–4096 |
| color_depth | `u8` | 8, 16 or 24 |
| reserved | `u8` | 0 |
| cache_bytes | `u32` | memory the client gives the image cache (§7.4) |
| max_message | `u32` | largest frame the client accepts; ≥ 8192 |
| codepage | `u16` | e.g. 1252 |
| client_name | `bstr8` ascii | e.g. `"w9xb-win32 0.1"`; for logs |
| font_count | `u16` | |
| fonts | `bstr8` cp × font_count | installed face names usable with `CreateFont` |
| palette_count | `u16` | 256 if color_depth = 8, otherwise 0 |
| palette | (`u8 r, u8 g, u8 b`) × palette_count | the client's halftone palette |

In 8-bit mode the client sends the palette it will realize: the entries of its system's
halftone palette (`CreateHalftonePalette` + `GetPaletteEntries`). The server dithers every
8-bit image to exactly these 256 colors, so all images share one palette and the screen
never flashes between palettes. Whether `CreateHalftonePalette` exists on the original
Windows 95 is to be verified in milestone 4; if it does not, the client sends the palette
it realizes instead.

### 5.2 `HELLO_ACK` (server → client) · `0x0201`

| Field | Type | Notes |
|---|---|---|
| session_id | `u32` | for logs |
| max_message | `u32` | largest frame the server accepts |
| ping_interval | `u16` | seconds (§5.3); default 15 |
| server_name | `bstr8` ascii | e.g. `"w9xb-server 0.1"` |

After `HELLO_ACK` the client is idle until it sends `NAVIGATE`. The server never sends a
document on its own in v0.

### 5.3 `PING` · `0x0001` and `PONG` · `0x0002` (both directions)

| Field | Type |
|---|---|
| token | `u32` |

- A side that has **sent** nothing for `ping_interval` seconds sends `PING` with any token.
- The receiver answers `PONG` with the same token as soon as it reads the `PING`.
- A side that has **received** nothing (any frame counts) for `3 × ping_interval` seconds
  considers the connection dead and closes it. The client then reconnects (§2).
- `PING`/`PONG` may appear between any two frames, including inside a document.

### 5.4 `ERROR` (server → client) · `0x0204`

| Field | Type | Notes |
|---|---|---|
| code | `u16` | table below |
| fatal | `u8` | 1 = the server closes the connection after this frame |
| reserved | `u8` | 0 |
| message | `bstr16` ascii | human-readable; the client may show it |

| Code | Name | Fatal | When |
|---|---|---|---|
| 1 | PROTOCOL_VIOLATION | yes | malformed frame, wrong order, `HELLO` missing |
| 2 | MESSAGE_TOO_LARGE | yes | frame above the declared limit |
| 3 | UNSUPPORTED_CAPABILITY | yes | codepage, color depth or viewport out of range |
| 4 | NAVIGATION_FAILED | no | DNS, TLS, HTTP error, page crash. The current document stays |
| 5 | LOAD_TIMEOUT | no | load did not finish in time. A document of what loaded **follows** |
| 6 | SERVER_BUSY | yes | no capacity for another session |
| 7 | INTERNAL | no | unexpected server error. The current document stays |

`ERROR` may appear between any two frames. A non-fatal error never interrupts a document
that is being sent: it comes before `BEGIN_DOCUMENT` or after `END_DOCUMENT`.

## 6. Client → server requests

### 6.1 `NAVIGATE` · `0x0102`

| Field | Type |
|---|---|
| url | `bstr16` cp |

The server adds `http://` if no scheme is given. The reply is either a new document or a
non-fatal `ERROR`.

### 6.2 `CLICK` · `0x0103`

| Field | Type | Notes |
|---|---|---|
| revision | `u32` | revision of the document the user clicked on |
| layer_id | `u32` | 0 = document; otherwise the `FIXED_LAYER` hit (§8.2) |
| x, y | `i32`, `i32` | in that layer's coordinate space (§8.2, `FIXED_LAYER`) |
| button | `u8` | 0 = left (only value in v0) |
| reserved | `u8` | 0 |

- The server ignores clicks whose revision is not the latest document it sent.
- The server forwards the click to Chromium as a real mouse click
  (`Input.dispatchMouseEvent`). It scrolls its page as needed so that the point is inside
  its viewport. If the click causes a navigation, the server waits for the load and sends
  the new document. Otherwise it sends nothing in v0.
- The client sends `CLICK` for clicks on link regions. Sending it for other clicks is
  optional in v0. The refclient and the Win32 client send it only on links.

### 6.3 `RESIZE` · `0x0104`

| Field | Type |
|---|---|
| viewport_w | `u16` |
| viewport_h | `u16` |

The server re-lays out the page at the new viewport and sends a new document.

### 6.4 `BACK` · `0x0105`

No payload. Session history back. If there is no previous entry the server ignores it.

## 7. Server → client documents

### 7.1 Order of frames

```
BEGIN_DOCUMENT
  ( DEFINE_FONT | REGISTER_IMAGE | IMAGE_DATA | FREE_IMAGE | object )*
END_DOCUMENT
```

- A font or image is defined before any object uses it. All of an image's `IMAGE_DATA`
  arrive before the first `DRAW_IMAGE` that references it. A `FIXED_LAYER` arrives before
  its children.
- Objects arrive in **ascending `paint_order`**. The client may append them to its list
  without sorting.
- Outside a document, the server sends only `HELLO_ACK`, `ERROR`, `PING`, `PONG` and
  `FREE_IMAGE`. Inside a document, besides the frames above, only `PING`, `PONG` and a
  fatal `ERROR` may appear. The server never interleaves two documents.
- The client keeps showing the previous document until `END_DOCUMENT`, then switches,
  or it renders progressively. After `END_DOCUMENT`, the display must be exactly the new
  document.

### 7.2 `BEGIN_DOCUMENT` · `0x0202`

| Field | Type | Notes |
|---|---|---|
| revision | `u32` | increases by at least 1 per document within a session |
| width | `i32` | document width; ≤ viewport width in v0 (clamped) |
| height | `i32` | document height (scroll range = height − viewport_h) |
| background | `color` | canvas color behind everything |
| flags | `u16` | bit 0 = WIDTH_CLAMPED (page was wider than the viewport); others 0 |
| url | `bstr16` ascii | final URL after redirects |
| title | `bstr16` cp | characters missing from the codepage become `?` |

`BEGIN_DOCUMENT` discards all font ids. Font ids are scoped to one document. Images are
**not** discarded (§7.4).

### 7.3 `END_DOCUMENT` · `0x0203`

| Field | Type | Notes |
|---|---|---|
| revision | `u32` | same as `BEGIN_DOCUMENT` |
| object_count | `u32` | number of object frames sent; the client checks it |
| build_ms | `u32` | server time spent producing this document (for benchmarks) |

### 7.4 Fonts and images

**`DEFINE_FONT` · `0x0401`**

| Field | Type | Notes |
|---|---|---|
| font_id | `u16` | unique within the document |
| face | `bstr8` cp | one of the face names the client sent in `HELLO` |
| size | `u16` | em size in px. The client uses `CreateFont(-size, …)` |
| weight | `u16` | 100–900 (`FW_*` values) |
| flags | `u8` | bit 0 italic, bit 1 underline, bit 2 strikeout |

**`REGISTER_IMAGE` · `0x0402`**

| Field | Type | Notes |
|---|---|---|
| image_id | `u32` | unique within the session; never 0 |
| width, height | `u16`, `u16` | pixels |
| format | `u8` | 1 = PAL8, 2 = RGB555, 3 = BGR24 |
| reserved | `u8` | 0 |
| data_size | `u32` | = stride × height |

Pixel data is a Windows DIB bitmap body: rows **bottom-up**, each row padded to a multiple
of 4 bytes (`stride = ((width × bpp + 31) / 32) × 4`). The client builds its own
`BITMAPINFOHEADER` (`BI_RGB`) and passes the bytes to `SetDIBitsToDevice` or
`StretchDIBits` as they are.
- PAL8: 1 byte per pixel, an index into the palette from `HELLO`.
- RGB555: 2 bytes, `u16` little-endian `0RRRRRGGGGGBBBBB`, the default 16-bit DIB layout.
- BGR24: 3 bytes, blue first.

The server sends the format that matches the client's depth: 8 → PAL8, 16 → RGB555,
24 → BGR24. Images are opaque; the server flattens transparency onto what is behind them.

**`IMAGE_DATA` · `0x0403`**

| Field | Type | Notes |
|---|---|---|
| image_id | `u32` | |
| offset | `u32` | byte offset of this chunk in the image data |
| data | rest of the payload | `length − 8` bytes |

Chunks arrive in order, contiguous and non-overlapping, until `data_size` bytes are covered.

**`FREE_IMAGE` · `0x0404`**

| Field | Type |
|---|---|
| image_id | `u32` |

**Image cache.** Images persist across documents for the whole session, so they can be
reused without being sent again. **The server manages the cache.** It keeps the sum of
`data_size` over registered images at or below the client's `cache_bytes`, sending
`FREE_IMAGE` (least recently used first) before registering more. The client keeps every
image until it is freed, and never evicts on its own. Registering when the limit would be
exceeded is a server bug; the client logs it and drops the new image (drawing a gray
placeholder where it is used).

### 7.5 Character advances

The client draws text with `ExtTextOut(hdc, x, baseline, 0, clip, bytes, count, dx)`, with
the text alignment set to `TA_BASELINE | TA_LEFT`.

- `dx[i]` is the distance in px from the origin of character `i` to the origin of character
  `i + 1`. `dx[count − 1]` is the advance of the last character.
- The server computes exact (fractional) positions `p[0..count]` and sends
  `dx[i] = round(p[i+1]) − round(p[i])`, rounding the cumulative positions. Rounding errors
  therefore never accumulate along a line.

## 8. Objects

### 8.1 Common header

Every object frame (opcodes `0x03xx`) starts with:

| Field | Type | Notes |
|---|---|---|
| object_id | `u32` | ≠ 0, unique within the document; persistent ids are kept for future patches |
| parent_id | `u32` | 0 = document root, or the id of a `FIXED_LAYER` |
| paint_order | `u32` | ascending in send order |
| header_flags | `u8` | bit 0 = HAS_CLIP |
| clip | `rect` | **only if HAS_CLIP**; in the parent's coordinate space |

When present, the clip rectangle limits where the object is drawn: `IntersectClipRect`, or
the `lprc` of `ExtTextOut` with `ETO_CLIPPED`.

### 8.2 Object types

**`RECT` · `0x0301`**: a filled rectangle with an optional border on each side.

| Field | Type | Notes |
|---|---|---|
| header | | §8.1 |
| bounds | `rect` | border box |
| flags | `u8` | bit 0 = HAS_FILL |
| fill | `color` | ignored without HAS_FILL |
| border × 4 | (`u8 width`, `u8 style`, `color`) | order: top, right, bottom, left. Style: 0 none, 1 solid, 2 dashed, 3 dotted |

Borders are drawn inside `bounds`. The client may draw dashed and dotted borders as solid.

**`TEXT` · `0x0302`**: one line fragment of text in a single font and color.

| Field | Type | Notes |
|---|---|---|
| header | | §8.1 |
| font_id | `u16` | |
| color | `color` | |
| x | `i32` | origin of the first character |
| baseline | `i32` | y of the baseline |
| flags | `u8` | bit 0 = DX_U16 (advances are `u16`; otherwise `u8`) |
| count | `u16` | number of bytes = number of characters (single-byte codepages) |
| text | `count` bytes, cp | |
| dx | `count` × (`u8` or `u16`) | §7.5 |

The server uses `u8` advances whenever every value fits in 0–255. A run that would exceed
the client's `max_message` is split into several `TEXT` objects.

**`DRAW_IMAGE` · `0x0303`**

| Field | Type | Notes |
|---|---|---|
| header | | §8.1 |
| image_id | `u32` | registered earlier |
| dest | `rect` | if its size differs from the image's, the client stretches |

**`LINK` · `0x0304`**: an invisible clickable region.

| Field | Type | Notes |
|---|---|---|
| header | | §8.1 |
| bounds | `rect` | one rectangle; a link that wraps across lines sends one `LINK` per line |
| href | `bstr16` ascii | for the status bar only; may be truncated to 1024 bytes |

The client shows the hand cursor over link regions. A click inside one sends `CLICK`.

**`FIXED_LAYER` · `0x0305`**: a group of objects that does not scroll with the document.

| Field | Type | Notes |
|---|---|---|
| header | | §8.1; `parent_id` must be 0 (no nested layers in v0) |
| bounds | `rect` | the layer's area, in document space at scroll 0 |
| mode | `u8` | 1 = FIXED, 2 = STICKY |
| reserved | `u8` | 0 |
| sticky_top | `i32` | STICKY: distance from the viewport top at which it sticks. FIXED: 0 |
| limit_bottom | `i32` | STICKY: bottom of the containing block in document space. FIXED: 0 |

A layer draws nothing itself. Its children have `parent_id` = the layer's id, and their
coordinates are in document space at scroll 0 (as extracted). For a scroll position
`(0, sy)`, the client maps them to the screen like this:

| Parent | screen = |
|---|---|
| document (0) | `(x, y − sy)` |
| FIXED layer | `(x, y)`: never scrolls |
| STICKY layer | `(x, y − sy + shift)`, with `shift = clamp(sy + sticky_top − bounds.y, 0, max(0, limit_bottom − (bounds.y + bounds.h)))` |

The layer's own `paint_order` is its position for **hit testing**. A click is attributed to
the layer with the highest `paint_order` whose on-screen bounds contain the point.
Otherwise it goes to the document (`layer_id` = 0). `CLICK` then carries coordinates in that
layer's space: the screen point mapped back with the inverse of the table above.

Only vertical stickiness (`top`) is supported in v0. Since the document width is clamped to
the viewport, there is no horizontal scroll.

## 9. Opcode table

| Range | Use |
|---|---|
| `0x0000` | invalid |
| `0x0001`–`0x00FF` | both directions: `0x0001` PING, `0x0002` PONG |
| `0x0100`–`0x01FF` | client → server: `0x0101` HELLO, `0x0102` NAVIGATE, `0x0103` CLICK, `0x0104` RESIZE, `0x0105` BACK |
| `0x0200`–`0x02FF` | server → client session: `0x0201` HELLO_ACK, `0x0202` BEGIN_DOCUMENT, `0x0203` END_DOCUMENT, `0x0204` ERROR |
| `0x0300`–`0x03FF` | objects: `0x0301` RECT, `0x0302` TEXT, `0x0303` DRAW_IMAGE, `0x0304` LINK, `0x0305` FIXED_LAYER |
| `0x0400`–`0x04FF` | resources: `0x0401` DEFINE_FONT, `0x0402` REGISTER_IMAGE, `0x0403` IMAGE_DATA, `0x0404` FREE_IMAGE |
| `0x0500`–`0x05FF` | **reserved**: incremental patches |
| `0x0600`–`0x06FF` | **reserved**: form controls |
| `0x0700`–`0x07FF` | **reserved**: scroll events and overscan |
| `0x0800`–`0x08FF` | **reserved**: local interactions (hover, focus, speculative actions) |
| `0x0900`–`0x09FF` | **reserved**: status and progress (loading indicator) |
| `0xF000`–`0xFFFF` | **reserved**: debugging and experiments, never sent by default |

## 10. Test vectors

`protocol/vectors/` holds sample byte streams. Each vector `NN_name` has three files:

- `NN_name.vec`: the source. It is written in a small assembly language that knows only
  primitive types (`u8`, `u16`, `u32`, `i32`, strings, hex, frames with automatic length),
  not message meanings. See `protocol/tools/vecasm.py`.
- `NN_name.bin`: the assembled bytes.
- `NN_name.txt`: the expected decoding, written by hand from this document.

The first line of each `.vec` gives the direction (`c2s` or `s2c`), whether the stream
starts with a preamble, and the receiver's `max_message`. A decoder conforms when its
canonical description of every `.bin` equals the `.txt`.
