# Implementing a Splitweb client

A practical guide to writing a client for protocol 0.3 on a new platform. `PROTOCOL.md` is
normative: section numbers (§) refer to it, and where this guide and the spec differ, the
spec wins. `docs/clients/win32.md` is a worked example for one platform.

## 1. What a client does

The server lays out the page and sends a flat list of objects. The client:

- stores the objects of the current document;
- draws them at the given positions, applying its own scroll offset;
- turns clicks inside interactive regions into `CLICK` messages;
- sends navigation requests.

It never lays out text and never runs page scripts.

A native client is best structured as `docs/ARCHITECTURE.md` describes: the portable
protocol library (`libsplitweb`), a transport layer, and a platform backend. This
guide describes what the protocol part must do.

A minimal client needs: a TCP socket, the plaintext channel (§6.1), a way to fill rectangles, draw text at given
character positions, and draw a pixel array, and enough memory for one document plus an
image cache.

## 2. Connection and handshake (§6)

1. Connect over TCP and establish the channel (§6.1). This version defines one channel, plaintext TCP
   (default port 8091), for a trusted network isolated by its operator. It has no
   confidentiality, authentication or integrity beyond TCP checksums; it must never be
   exposed to untrusted networks, and it must be enabled explicitly, never selected
   automatically. Port 8090 is reserved for a possible later secure channel. Validate every
   received byte structurally before use.
   Let the user set the server's address and port (the defaults are only defaults, and
   several servers may run on different ports); this is the Splitweb server's endpoint,
   not a website's. Report connection failures with the endpoint and the reason
   (`docs/clients/win32.md`, "Network mode", is an example).
   Then send the 8-byte preamble
   `53 50 57 42 00 01 00 00` ("SPWB", major 0, minor 1).
2. Send `HELLO` at once, without waiting for the server: a TLV list (§5) with at least
   VIEWPORT, PIXEL_FORMATS, CHARSETS and LIMITS, plus PALETTE if you offer PAL8. Add FONT
   entries for the faces you can draw (without fonts, all text arrives as images), and
   FEATURES with every feature you implement.
3. Read 8 bytes. Check the magic. If `status` ≠ 0, read the `bstr16` reason, show it and
   stop: status 1 means the server speaks another version, and the reason names both.
   With status 0 the version must be exactly yours (0.3); otherwise close. Versions are
   not negotiated (§6.2): client and server are built from the same protocol version.
4. Read `HELLO_ACK`. It fixes the session charset and pixel format, which are the first of
   yours that the server supports, and the features enabled. Use only those.

Choose what you offer:

| You have | Offer |
|---|---|
| 256-color display | PAL8 with the palette exactly as displayed (§5.4) |
| 15/16-bit display | RGB555 or RGB565, whichever your graphics API takes without conversion |
| true color | RGB888 |
| Latin-1 text engine | windows-1252 or iso-8859-1/-15 |
| DOS text mode or an OEM font | cp437 or cp850 |
| Unicode text engine | utf-8 |

## 3. Framing (§7)

Every message is `u32 length`, `u16 opcode`, then `length` bytes of payload, all
little-endian. Read field by field; never map a C struct onto the bytes.

- An opcode this version does not define: send `CLIENT_ERROR UNSUPPORTED_MESSAGE`
  (fatal, subject = opcode) and close. The only exception is 0xF000–0xFFFF (platform and
  experimental messages): skip `length` bytes and continue.
- A message of a feature you did not enable (for example `SCROLL_TO` without feature 8,
  or `DRAW_MASK` without feature 9): `PROTOCOL_VIOLATION` (fatal). List MASKS and
  MASKS_2BPP only when your renderer meets §9.9.5 on the current display; libsplitweb
  decodes and stores masks, but drawing them is the client's (`sw_mask_value`,
  `sw_mask_mix`; one way to do it: `docs/clients/win32.md`, "Coverage masks").
- A frame larger than your `max_message`: send `MESSAGE_TOO_LARGE` (fatal) and close.
- A payload too short for its fields: `PROTOCOL_VIOLATION` (fatal).

In TLV lists, a standard type this version does not define, and bytes after the fields
of a known entry, are `PROTOCOL_VIOLATION`s. Platform-specific and experimental types
(0x7000–0xFFFE) are ignored. In `HELLO_ACK`'s FEATURES, a feature you did not offer, a
repeated id or a reserved id (6) is a violation (§5.9, §5.10).

## 4. Messages you must handle

| From the server | What to do |
|---|---|
| PING | answer PONG with the same token |
| PONG | nothing (it proves the server is alive) |
| ERROR | show non-fatal ones; close on fatal ones |
| BEGIN_DOCUMENT | start a new document; allocate from `cost` if you like |
| DEFINE_FONT | create a font for the id; keep it for the whole session |
| REGISTER_IMAGE, IMAGE_DATA | allocate and fill the image; refuse it if over budget (§10.5) |
| FREE_IMAGE | release the image |
| RECT, TEXT, DRAW_IMAGE, INTERACTIVE_REGION, LAYER | append to the document |
| END_DOCUMENT | switch to the new document and repaint |

| To the server | When |
|---|---|
| NAVIGATE | the user enters an address |
| CLICK | the user clicks inside a region |
| RESIZE | the drawing area changes size |
| BACK, FORWARD, RELOAD, STOP | the user presses those buttons (always available, §10.7) |
| PING | you have sent nothing for `ping_interval` seconds |
| CLIENT_ERROR | cache overflow, document overflow, out of memory, protocol errors |

SEMANTIC_TEXT is optional and only sent if you enable the feature. The download messages
(§10.8) are used only with the DOWNLOADS feature; offer it only if you can save files.

## 5. Resources and memory

- **Fonts:** at most 64 ids per session, never redefined (§8.2). Ids 1–64 can index a
  fixed table.
- **Images:** the server manages your image cache (§10.5). Keep every image until
  `FREE_IMAGE`; never evict on your own. If a registration would exceed your declared
  `image_cache`, or allocation fails, refuse the image, send `CACHE_OVERFLOW` or
  `OUT_OF_MEMORY`, and draw a placeholder where it is used.
- **Documents:** declare a `document_budget` if memory is tight (§9.8). Cost units are
  abstract: measure what a unit costs in your client, and declare the budget with margin. The server will
  truncate pages to fit. If a document still does not fit, send `DOCUMENT_OVERFLOW` or
  `OUT_OF_MEMORY` and show what you could store.
- **JPEG decoding:** the IDCT, chroma upsampling and rounding are your choice (PROTOCOL.md
  §4.6.4, D-145); keep the structure and failure rules, exact `width` × `height` output and
  the §4.7 conversion. Document your decoder configuration. Test by deterministic
  regression per configuration (fixed inputs, recorded output hashes); a new configuration
  gets explicitly generated and reviewed references. Measure fidelity (§4.6.4 measures,
  PSNR, SSIM) as an engineering evaluation together with speed and memory.
- Images use the session pixel format (§4): rows top-down, each padded to a multiple of 4
  bytes. Convert to your platform's layout while receiving if needed.

## 6. Rendering (§2, §9)

- All positions are `fx` (1/64 px). Convert with `round(v) = (v + 32) >> 6` (arithmetic
  shift). Round edges, not sizes: a rectangle spans `round(x)` to `round(x + w)`.
- **Text:** accumulate character origins in `fx`, then round each origin:
  `o[i+1] = o[i] + a[i]`, character `i` at `round(o[i])`, baseline at `round(y)`. If your
  API takes per-character distances, use `round(o[i+1]) − round(o[i])`. Never round
  advances one by one.
- Draw in the order received; it is already paint order.
- Clip each object to its clip rectangle, if it has one.
- Layers (§9.6): children of a FIXED layer ignore the scroll offset. STICKY layers shift by
  the formula in §9.6.
- With bitmap-only fonts, your glyphs may be wider or narrower than the page's. Still draw
  each glyph at the given position; you may clip each glyph to its advance cell to limit
  overlap (§8.3). The server sends text your fonts cannot match as images, unless you
  enable DEGRADED_TEXT.
- Declare advance tables for your fonts: they are the only evidence of compatibility the
  server accepts (§8.3). A family name and size are not enough.

## 7. Input

- Hit-test interactive regions from the highest paint order down. Regions in a fixed or
  sticky layer are tested at their on-screen position.
- On a hit, send `CLICK` with the current revision, the region's layer (0 for the
  document), and the point in document space (§10.3). The server does the rest.

## 8. Errors and reconnection

- On a fatal error from either side, close the connection.
- After a disconnect, reconnect from the preamble. A new session starts empty: fonts,
  images and documents from the old session are gone, and the server sends the page again
  after a `NAVIGATE`.

## 9. Conformance

- `protocol/vectors/` has byte streams (`.bin`) and their expected decoding (`.txt`).
  Positive vectors show correct streams in both directions; negative ones show what a
  receiver must detect. Feed the `.bin` files to your parser:
  - it must accept every positive vector;
  - on every negative vector it must stop, or report a problem, at the same frame.
- `refclient/decode.py` prints the canonical decoding of any stream. Use it to inspect
  captures from your client:
  `python3 refclient/decode.py capture.bin --direction c2s --preamble`.
- Useful vectors to start with: `01_client_handshake` (what to send), `02_server_handshake`
  (what you receive), `07_document` (rounding of text positions; the `device:` lines show
  the expected pixel positions), `08`–`11` (one per pixel format), `17_unknown_messages`
  (skipping and failing), `25_tlv_rules` and `26_feature_rules` (strict capability rules).
