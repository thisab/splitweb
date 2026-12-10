# C2f: Win32 client integration (architecture review and implementation plan)

Status: proposed 2026-12-09; **accepted 2026-12-09** (D-135 F1–F8, with the implementation
requirements recorded there). Implemented in f1–f6 (`0d80889`, `1fe1e88`, `6edcea9`, `28d5523`,
`26c2b9f`, `39647b0`, `c6b7296`; review corrections `d152607`, `e8f6b95`, `8f5b26d`,
`75066fc`). Complete and formally accepted 2026-12-10; host validation passed; hardware
validation (D) pending. Decision records: D-135, D-136.

Inputs:
- `docs/IMAGES.md` §2–§6, §4.5–§4.8, §8.2–§8.3 and the C2f row of §10;
- D-131 (sink and image table), D-132 (Open Watcom runtime notices), D-133 (codec adapters),
  D-134 (image store, as accepted, with its corrections);
- libsplitweb (0.4) as of `936f0d8`;
- the Win32 client as of the same commit: it implements protocol 0.3 against the frozen copy
  `libsplitweb/v03/`.

C2f moves the Win32 client from the frozen 0.3 library to the active 0.4 library and applies
the image budget, the store and the codecs on Win32. The renderer architecture (banded GDI
drawing, `SetDIBitsToDevice` / `StretchDIBits`, the identity palette, masks) is kept. The
server (C2g), the refclient placeholders (C2h) and the integration measurements (C2j) are
outside C2f. No protocol, cap, codec, cache or vendored-file change is part of it.

Contents:
1. Findings of the review
2. Mapping of the client to the 0.4 interfaces
3. Resource ownership and lifecycle
4. Memory budget on Win32
5. Rendering, reports and responsiveness
6. Compatibility and the mixed-version state
7. Licensing and notices
8. Files and interfaces
9. Implementation checkpoints
10. Host regression coverage
11. Deferred physical validation
12. Decisions for review (D-135)

## 1. Findings of the review

Evidence is from the client sources; line numbers are as of `936f0d8`.

| # | Finding | Consequence for C2f |
|---|---|---|
| G1 | The client builds the frozen library: `LIBDIR = ../libsplitweb/v03` (`Makefile`), seven library modules. The host tests `maskpx` and `mask` also link `v03/src/sw_util.c`. | The build switches to `libsplitweb/src` with the store, codec and vendored modules (§8). |
| G2 | One session per connection, or per fixture file (`doc.c` `session_new`, `session_reset`). Documents never recreate it; `END_DOCUMENT` only counts (`doc.c`). Reconnect (`net_close`, then `doc_open_net`) and shutdown (`net_shutdown`) release it. | Already the lifetime the store needs (L1 survives documents, M8 at release). No change of structure. |
| G3 | The session is created **before** `HELLO` is built. `send_hello` (`net.c`) chooses the pixel format and the palette, and then writes `G.s->dec.prm.offered` directly into the live decoder. | 0.4 needs the palette (`palette_rgb`, E7) and the offered features and formats at `sw_session_init`. The capabilities are computed once, before the session, and used by both (§2.2). No write into library internals remains. |
| G4 | `HELLO` offers exactly one pixel format: PAL8 when the profile is 2 MiB or the display has at most 8 bits per pixel, else RGB555. The palette is the realized identity palette when it is active, else the stand-in (D-108). | `offered_formats` is that one bit; `dec.pixel_format` is that format (D-135 F2). |
| G5 | The 0.3 sink stores every image as a bottom-up block (`doc.c` `sink_create`, `sink_write` by row and x); the renderer draws `im->handle` as a DIB (`draw.c` `draw_image`, `tmask.c`). The 0.4 sink writes by linear offset and must also `read`, and DEFLATE and JPEG blocks hold encoded bytes. | A new sink (§2.3): RAW keeps the bottom-up layout, encoded forms are linear. Decoded copies come from the copy operations, in the same bottom-up layout. |
| G6 | Images are plain blocks from the client's private heap, never GDI objects. GDI objects are the band (a DIB section, else a compatible bitmap), the shadow DC, regions and brushes, counted by `gdi_new`/`gdi_delete`. | Decoded copies stay plain heap blocks: no per-image `HBITMAP` or DIB section (D-135 F1). The GDI count is unchanged by images. |
| G7 | Paint: `view.c` `paint` runs `pal_paint_begin`, `draw_paint` (visible list, band loop, `BitBlt`), `pal_paint_end`. There is no message pump inside: the only loop is `GetMessageA` in `main.c`. Feeds happen only from `doc_feed` (fixtures, `WM_APP_FEED`) and `doc_net_input` (`WSAAsyncSelect`), and from two script commands that call `doc_feed` and then `UpdateWindow`, outside any paint. | The paint pre-pass and release wrap `draw_paint` (§5). `SW_EV_BUSY` cannot happen in correct operation; it is handled as an internal error (§5.4). |
| G8 | Profiles 2, 4, 8 (`main.c`) carry `cache_kib` and an `allot_kib` that includes it; the default profile is 8 regardless of RAM; `-m` selects. `GlobalMemoryStatus` is read only for logs. There is no "Insufficient memory" text. | Budget computation of IMAGES.md §4.1–§4.2, automatic profile, overrides, the status text (§4). |
| G9 | The test script (`test.c`) is compiled into the executable. It reads library state directly in four places (memory, images, documents). Fixture and network script generators use the 0.3 encoders: `gen_scenes.py`, `gen_maskref.py` (refclient/v03), `gen_net.py` and `tools/synthetic` (the server's 0.3 session code). | Fixture generators move to 0.4 with the client; network scripts and the synthetic server stay 0.3 until C2g (§6). |
| G10 | `check_exe.py` checks imports, the 486/387 instruction set, and three notices (runtime copyright, OWPL notice, pinned source URL). Help, About shows only the Open Watcom notice. | IJG and zlib notices are added to About and to the check (§7). |

## 2. Mapping of the client to the 0.4 interfaces

### 2.1 Library build

The client compiles `libsplitweb/src` (decoder, session, document, rendering helpers,
encoders, image, store, codec adapters, inflate and JPEG adapters, `jmem`) and the vendored
subsets in `third_party/` with the existing library flags (`-4r -fpc -ox -za`, C89). The
vendored files are built unchanged, with their C2c/C2d configuration headers. `v03/` is no
longer referenced by the client; it stays in the tree until the end of C2 for the server
and tools.

### 2.2 Capabilities before the session (`caps`)

A new portable module computes, once per connection and before `sw_session_init`:
- P and V (`GlobalMemoryStatus`, V read once here), the profile (§4.2), A, R, max_encoded,
  max_decoded and the codec list (IMAGES.md §4.1–§4.2, overrides §4.6);
- the pixel format and the palette (G4), unchanged in their rules;
- the offered features: the existing set (sticky layers, image stretch, downloads, scroll
  position, masks by `mask_caps`) plus `IMAGE_DEFLATE` and `IMAGE_JPEG` as the budget allows.

`session_new` fills `sw_session_params` from it (`dec.offered`, `dec.offered_formats`,
`dec.pixel_format`, `palette`, `palette_rgb`, `image_budget`, `decode_reserve`,
`dec.max_encoded`, `dec.max_decoded`, `max_images`, `store = 1`, the copy operations when a
codec is offered, `ws_max`, `mem_limit`), and `send_hello` writes `PIXEL_FORMATS`,
`PALETTE`, `LIMITS` (0.4 layout, `sw_tlv_limits` with `sw_limits_valid` checked first) and
`FEATURES` from the same structure. The two can no longer disagree, and the client never
writes into `G.s->dec`.

Fixture mode (no network) uses the same computation, with the fixture's own `HELLO_ACK`
deciding what is enabled.

### 2.3 Image sink (encoded and RAW forms, L2)

| Operation | RAW (pixels and masks) | DEFLATE, JPEG |
|---|---|---|
| `create` | one block of `decoded_size` from `mem` (the session's accounting allocator): bottom-up DIB layout, as in 0.3 | one block of `encoded_size` from `mem` |
| `write(offset, p, n)` | the span is split at row ends; row y = offset / stride goes to (height − 1 − y) × stride | `memcpy` at offset |
| `read(offset, &n)` | as `write`, mapped (not called for RAW by the 0.4 library; kept correct) | pointer at offset, n = the rest of the block |
| `destroy` | `mem->free` | `mem->free` |

The sink's handle is what `sw_paint_get` returns for a RAW image, so RAW drawing keeps its
0.3 path (`draw_image` reads a bottom-up block).

### 2.4 Decoded copies (L1): `sw_copy_ops`

Set only when DEFLATE or JPEG is offered (D-134 rule); a RAW-only session leaves them NULL.

| Operation | Win32 |
|---|---|
| `create(info)` | swap guard first (§4.5); then one block of `decoded_size` from `mem`, bottom-up DIB layout of `info->stride` (the format's DIB stride: rows padded to 4 bytes, as for RAW). NULL on refusal: a memory failure, handled by the store |
| `row(copy, y)` | `copy + (height − 1 − y) × stride`: the decoders write the final row in place (IMAGES.md §8.2); no full-size intermediate image exists |
| `destroy(copy)` | `mem->free` |
| `decoding(info)` | the wait cursor; the status text "Decoding image W×H" when `decoded_cost` > 256 KiB (§5.3) |

The JPEG and inflate adapters already write row by row through `row` (C2d); the PAL8 table
and the RGB888 row buffer are in W. Compressed masks (MASK1, MASK2 with DEFLATE) are copies
like any other image and are drawn by the existing mask code from the copy.

### 2.5 Drawing lookups

`draw_image` and the mask paths (`draw.c`, `mask.c`, `tmask.c`) stop calling
`sw_session_image` for pixels. They call `sw_paint_get`, which returns either pixels (the
sink handle for RAW, the copy for DEFLATE and JPEG, both bottom-up) or a placeholder reason.
The record walk, clipping, stretching, colour tables (`draw_pal8_table`) and mask drawing are
unchanged.

## 3. Resource ownership and lifecycle

| Resource | Owner | Created | Destroyed |
|---|---|---|---|
| `sw_session` structure | client (`mem_alloc`, outside `mem_limit`) | `session_new` | `doc_release` |
| Image table, refusal records, palette copy, decoder buffers, documents | libsplitweb, through the accounting allocator | `sw_session_init` / as received | `sw_session_release` |
| Encoded and RAW blocks (L2) | client heap, through the sink | `REGISTER_IMAGE` | `FREE_IMAGE`, release |
| Decoded copies (L1) | client heap, through the copy operations; policy in libsplitweb | paint pre-pass | eviction, `FREE_IMAGE`, release, failed decode |
| Decoder workspace (W) | libsplitweb codec adapters | one decode | end of that decode, every exit |
| Declared palette (`PALETTE`) | caps (client), copied into the session at init | caps | the session's copy at release |
| Realized palette (`HPALETTE`), band, shadow DC, regions | client GDI code, unchanged | as today | as today |
| Pending reports | libsplitweb until drained; then the client report queue | paint | sent, or dropped at session release |

Rules:
- **R1.** No GDI object is created per image. GDI counts and peaks are unchanged by images,
  and `gdi_live` returns to its 0.3 value after a paint.
- **R2.** Pins and pixel pointers from `sw_paint_get` are used only between `sw_paint_begin`
  and `sw_paint_end` of the same paint. Nothing keeps them across paints.
- **R3.** Every path that draws images (window paint, `shot`/`wshot`, the mask verifier in
  `tmask.c`) goes through one wrapper (§5.1). No path reads pixels by `sw_session_image`.
- **R4.** The declared palette is fixed for the session. `WM_PALETTECHANGED`,
  `WM_QUERYNEWPALETTE` and `WM_DISPLAYCHANGE` change only the realized palette and the band, as
  today. Decoded PAL8 copies are never re-mapped; they are drawn through the existing colour
  table like RAW PAL8 pixels (IMAGES.md §2).
- **R5.** Session release (reconnect, a new fixture, shutdown, fatal error) frees L1, then L2,
  then the metadata (D-134 M8). It may run during a paint only through
  `sw_session_release`, which ends the paint first; the client calls it only from the message
  loop.
- **R6.** At exit: the library's live bytes, the client heap's live count and `gdi_live` are 0
  (existing checks, extended to the copy counters).
- **R7.** A display change keeps the session (as today). It reconnects only when the declared
  capabilities can no longer be drawn (`net_check_caps`, masks); the new session recomputes
  the caps, and the old one is released first, so no copy outlives its palette.

## 4. Memory budget on Win32

### 4.1 What is counted where

| Category | Contents | Accounted by | Bound |
|---|---|---|---|
| Session metadata | `sw_session` (client; it contains the font table), image table (`max_images` + 16 entries, 80 B each on 32-bit, the refusal records among them), palette copy (≤ 768 B), decoder frame buffer (≤ `max_message`) | `sw_session` by the client heap counter; the rest by the library allocator (`mem_limit`) | fixed at init: M_meta (§4.3) |
| Documents | the shown document and the one being received (`keep_previous` keeps two) | library allocator | `doc_bytes_max` each |
| Encoded and RAW images (U) | L2 blocks | store, in cost units; library allocator in bytes | U ≤ A − R at registration |
| Decoded copies (L) | L1 blocks | store, cost units; library allocator in bytes | U + L ≤ A |
| Decoder workspace (W) | one decode | codec adapter, charged | W ≤ W_max |
| GDI | band bitmap (`draw_cap`), shadow DC, palette, regions, fonts | client GDI counters | profile (`draw_cap`), O |
| Network | input buffer (4 KiB), output buffer (8 KiB), the frame buffer (above) | static and session | fixed |
| Rendering temporaries | the visible list (static), text advance pieces, clip regions | static or GDI | fixed |
| Platform overhead | `HeapAlloc` headers and rounding, the heap's own growth, GDI heap | modelled by `mem_granule` 8 and `mem_overhead` 8 (D-131); **not measured on Windows 98** | O's slack |

The library charges each block as round_up(n, 8) + 8 before allocating, so one image block
of n bytes charges less than its cost (n + 64): in allocator bytes, images never exceed A
(C2e plan §5.1).

### 4.2 Profile and budget (IMAGES.md §4.1–§4.2, §4.5–§4.6, unchanged)

- Profile from P: P < 12 MiB → 2, P < 24 MiB → 4, else 8; `-m` overrides. Each profile keeps
  `max_message`, the document budget, `draw_cap` and `max_images`; `cache_kib` is removed and
  `allot_kib` is no longer a profile constant (§4.3).
- O per profile as IMAGES.md §4.5 ([M]: to be measured in D).
- A_safe = min(0.30 P, V − O − W_max − H, manual), H = max(2 MiB, P/16); the three tiers of
  §4.2 with A_min = 128 KiB decide the codecs; A = 0 offers no codec and shows "Insufficient
  memory for images" once in the status strip, with the values logged.
- R = A/6, max_encoded = A − R, max_decoded = min(15A/16, 16 MiB); overrides only lower
  them, and the §5.6 relations are re-established in the order of §4.6. `sw_limits_valid`
  must hold before `HELLO` is sent. Implementation note (C2f review): the computed values
  satisfy it by construction (R ≤ A, max_encoded ≤ A − R and max_decoded ≤ A are restored
  after every override; tier 0 sets all four to 0), so no fallback is implemented. If that
  assumption ever failed, nothing would be masked: `sw_session_init` refuses R > A
  (`SW_E_PARAM`, the session does not start and the connection is closed), and the LIMITS
  encoder refuses the other relations (`HELLO` is not sent, a log line says so, and the
  handshake timeout closes the connection); no image can be received in either case.
- `ws_max` = 384 KiB with JPEG, 48 KiB with DEFLATE only. A RAW-only session sets 48 KiB
  (the store requires a value; nothing is decoded).
- All arithmetic is in 32-bit unsigned with explicit saturation; P and V above 4 GiB cannot
  occur on Windows 9x (`MEMORYSTATUS` is 32-bit).

Note (accepted consequence, not reopened): with A = 0, RAW images and masks are refused like
any image and arrive as placeholders. A profile-2 machine that drew masks from the 0.3 cache
of 640 KiB will not in 0.4 unless A_safe ≥ A_min.

### 4.3 The library's `mem_limit`

`mem_limit` = M_meta + D_docs + A + W_max, where:
- M_meta = the table ((`max_images` + 16) × `sizeof(sw_image)`), the palette copy and the
  decoder frame buffer (`max_message`), each as the library charges the block (rounded up to
  8, plus 8), computed from `sizeof` and the parameters (not from host measurements), plus the
  explicit 16 KiB margin of D-136 (c). The font table is part of `sw_session` (client heap),
  not a library allocation;
- D_docs = `doc_bytes_max` × (1 + `keep_previous`). `doc_bytes_max` already counts each
  document's charged bytes (header with URL and title, blocks, layer table, object-id maps),
  so nothing is added per category.

Implementation note (C2f memory-accounting review, 2026-12-10): the library has no
allocation outside these categories (the only other buffer, the preamble refusal reason,
exists only in a refused session, which stops). The 16 KiB margin is therefore not needed by
the current bound. `test_caps` ("pressure") checks this with the limit computed without the
margin: the client's parameters (profile 4, 15.6 MiB, 6 MiB available, `Codecs = deflate`),
a PAL8 session, input in fixed 4 KiB pieces, a 65 032-byte frame in the frame buffer, two
documents (the shown one, whose object-id maps were freed at its end, and one being received
with a 65 000-byte title), U at A − R, L until U + L reaches A, and DEFLATE decodes. Every
charged byte belongs to a category, the peak is live bytes plus the workspace peak, nothing
is refused, and everything is freed. The theoretical maxima cannot coexist (U + L ≤ A,
U ≤ A − R, W only during one decode, the shown document without its maps, the title inside
the document limit, 16 KiB document blocks); on a 64-bit host the run reported a peak of
3 255 656 bytes against a limit of 3 612 952 without the margin. That headroom (357 296
bytes) is exactly the distance of each category from its own bound: documents 327 648,
frame-buffer rounding 504, U + L cost versus charged bytes 19 936, W below W_max 9 208. The
test adds evidence to the inspection-based bound; it does not replace it.

Invariants:
- **I1.** For images, the store's checks (U + L ≤ A, W ≤ W_max) bind before `mem_limit`: a
  host test feeds image streams at the edge of A with the client's parameters and finds no
  failure caused by `mem_limit` while the store's accounts allow the allocation.
- **I2.** `mem_limit` ≤ V − H − (client-side O): the library can never be granted more than
  the budget computation left, so a heap refusal is the only way past it (handled as a memory
  failure, never as a crash).
- **I3.** The library's live bytes after init ≤ M_meta (host test).

### 4.4 Heap

Blocks come from the existing private heap (`HeapCreate`, growable). Single blocks up to
max_decoded (16 MiB at most) are assumed to be granted when memory is available (IMAGES.md
§8.3 item 6, **unverified on Windows 98**). A refusal is a memory failure. A `VirtualAlloc`
path for large blocks is not added in C2f; it is reconsidered only if D measures refusals
(D-135 F7).

### 4.5 Swap guard

In `copy.create`, for `decoded_size` ≥ 1 MiB: `GlobalMemoryStatus` again; if
`dwAvailPhys − size < H`, return NULL (a memory failure, IMAGES.md §4.8). It runs before the
allocation and is counted (`guard` in `imgstat`).

## 5. Rendering, reports and responsiveness

### 5.1 The paint wrapper

`paint` (`view.c`) and the other drawing paths call:

```
pal_paint_begin
img_paint_begin   sw_paint_begin; walk the records that the band loop will draw (the visible
                  list, or the document walk when the list overflowed), clipped to the paint
                  rectangle; sw_paint_want for each DRAW_IMAGE and DRAW_MASK, in paint order;
                  sw_paint_prepare
draw_paint        unchanged band loop; images by sw_paint_get; nothing decodes here
img_paint_end     sw_paint_end; drain sw_paint_report into the client report queue
pal_paint_end
```

`img_paint_end` runs on every exit (GDI failure, early return), as `pal_paint_end` does.
Decoding happens once per paint, before the first band: banding cannot cause repeated decodes,
and pinned copies cannot be evicted while the bands draw them (C2e).

### 5.2 Reports

- Drained right after `sw_paint_end`, in the same function, so `sw_paint_begin` never meets
  undrained reports.
- The client queue holds at most one report per wanted image of one paint: `max_images`
  entries of 6 bytes, allocated once per session and counted in O.
- Sent from the message loop: `img_paint_end` posts `WM_APP_REPORTS`; `doc_net_input` and
  `doc_feed` flush the queue before feeding, so a report always precedes the next feed's
  answers (C2e contract). Nothing is sent inside `WM_PAINT` (D-135 F5).
- With no connection (fixture mode, closed socket) the reports are logged and dropped.

### 5.3 Decoding feedback

`decoding()` sets the wait cursor and, above 256 KiB, writes "Decoding image W×H" in the
status strip by drawing it directly (`GetDC` / `ReleaseDC` on the strip), because a message
would only be handled after the decode (D-135 F6). It dispatches no message and touches no
session state. The cursor is restored in `img_paint_end`.

### 5.4 `SW_EV_BUSY`

No feed path can run during a paint (G7). If `sw_session_feed` returns `SW_EV_BUSY` anyway,
the client logs an internal error, consumes nothing, and retries the same bytes from the next
posted feed message (fixtures) or socket event (network), with no loop inside the call. Host
builds assert it never happens.

### 5.5 Responsiveness risks (synchronous decoding, U5; no threads, no incremental decoding)

- A paint that decodes holds the message loop for the sum of its decodes. Estimates of
  IMAGES.md §5 (1–3 s for the G1 image on the P233; tens of seconds on a 486DX-33) are
  unmeasured.
- During that time the client reads no frames and answers no `PING`; a decode longer than
  3 × `ping_interval` may let the server drop the connection (§8.3 item 9). C2f logs the
  duration of each decode and of each prepare; the measurement against `ping_interval` needs
  a 0.4 server (§6) and is part of D.
- A scroll that exposes several images decodes them in one paint. The cost is bounded by
  the visible images; the L1 cache prevents repeats on the return pass.
- Mitigations in scope: feedback (§5.3), at most one decode per image per paint, no
  speculative decoding, the retry rule. Anything else (incremental decoding) is proposed only
  after measurement.

### 5.6 Placeholders and diagnostics

- The existing grey placeholder (fill 192, border 128) with the texts of PROTOCOL.md §9.10,
  centred, repeated at document y = dest.y + 8 + k × 256; solid colours only.
- Log `placeholder server:<reason>` / `placeholder local:<reason>` once per image and document.
- Script commands: `imgstat` (U, L, A, R, W peak, counts of hits, misses, decodes, evictions,
  memory failures, pin-blocks, FAILED, guard refusals) and forced failures (`imgfail`: the
  next n copy creations or decodes fail; test builds only, IMAGES.md §10). Existing commands
  that read library internals (`mem`, `info`, images, documents) are ported to 0.4 fields.

## 6. Compatibility and the mixed-version state

- **Preserved:** navigation, address bar, history, scrolling, downloads (a client-side feature
  on 0.4 messages, unchanged in meaning), masks, palette management, connection handling,
  settings, the user interface strings and the script commands.
- **Mixed versions after C2f:** the client speaks 0.4; the browsing server, the synthetic
  server and the network script generator still speak 0.3 (they use the server's session
  code, whose migration is C2g). A 0.4 client and a 0.3 server refuse each other at the
  preamble. Therefore, between C2f and C2g:
  - the client is exercised by host tests and 0.4 fixture files;
  - network scripts (`gen_net.py`) are not run against it;
  - the existing 0.3 executable and its manual package are kept as they are (not replaced),
    and the 0.3 client sources stay in Git history; no dual build is maintained (D-135 F3).
- **Migrated with the client:** `gen_scenes.py` and `gen_maskref.py` (refclient 0.4 encoders;
  fixtures gain DEFLATE and JPEG images and compressed masks, with Pillow for JPEG as in
  C2d), the `maskpx`/`mask` host tests (0.4 `sw_util.c`), and the script commands above.
- **Not migrated in C2f:** `server/`, `tools/synthetic/`, `gen_net.py`, `other_version.py`
  (C2g).
- **Instruction baseline:** `check_exe.py` must report only 486/387 instructions for the new
  executable. Its known limitation (linear disassembly can lose alignment on padding before a
  symbol and report an instruction that is not there; C2e plan §13) applies: any report is
  verified from the linker map with `objdump --start-address`, recorded, and neither
  suppressed nor excepted; the check itself is not changed in C2f.
- **Size:** the codecs add about 120 KiB (C2d); the new size is recorded.

## 7. Licensing and notices

- Help, About gains "This software is based in part on the work of the Independent JPEG
  Group." and the zlib notice (zlib 1.3.2, © Jean-loup Gailly and Mark Adler, Zlib licence),
  next to the existing Open Watcom notice.
- `check_exe.py` additionally requires the IJG sentence and the zlib notice line in the
  executable; the existing checks (runtime copyright, OWPL notice, pinned source URL, imports,
  instructions) stay as they are.
- `client-win32/README.md` gets the same notices; `THIRD_PARTY.md` changes zlib and libjpeg
  from "linked into libsplitweb" to "linked into libsplitweb and the client".
- Open Watcom source availability (D-132) and the release package contents (`NOTICE.TXT`,
  `OWPL.TXT`, RELEASING.md §4–§5) are unchanged; the zlib and IJG texts in `NOTICE.TXT` are
  due at the first release with codecs (E), not in C2f. No binary is published.

## 8. Files and interfaces

| File | Change |
|---|---|
| `client-win32/Makefile` | `LIBDIR` → `libsplitweb`; library and vendored sources; `hosttest` links the 0.4 `sw_util.c`; new host tests |
| `src/caps.c`, `src/caps.h` (new, portable) | profile, budget, codecs, format, palette choice, features: pure functions of (P, V, display, settings) |
| `src/imgmem.c` (new, portable) | the sink and the copy operations (bottom-up mapping), the swap guard through a callback |
| `src/doc.c` | `session_new` from caps; report queue; flush before feed; `SW_EV_BUSY` handling |
| `src/net.c` | `send_hello` from caps (0.4 LIMITS, PIXEL_FORMATS, PALETTE, FEATURES); no write into `G.s->dec` |
| `src/view.c`, `src/draw.c`, `src/mask.c`, `src/tmask.c` | the paint wrapper; `sw_paint_get`; placeholder texts and repetition |
| `src/main.c` | automatic profile, removal of `cache_kib`, status "Insufficient memory for images", About notices, `WM_APP_REPORTS` |
| `src/settings.c` | overrides `ImageBudgetKiB`, `DecodeReserveKiB`, `MaxEncodedKiB`, `MaxDecodedKiB`, `Codecs` |
| `src/test.c` | 0.4 fields; `imgstat`, `imgfail` |
| `tests/check_exe.py` | the two notices |
| `tests/gen_scenes.py`, `tests/gen_maskref.py` | refclient 0.4 |
| `tests/test_caps.c`, `tests/test_imgmem.c`, `tests/test_prepass.c` (new) | §10 |
| `docs/clients/win32.md`, `client-win32/README.md`, `THIRD_PARTY.md`, `docs/RUNNING.md` | protocol 0.4, budget, notices, overrides |

No change to `libsplitweb/src`, `include/splitweb.h`, `third_party/`, `protocol/`, `refclient/`
or `server/` is planned. If the integration finds that the library needs a change, it stops
and reports it.

## 9. Implementation checkpoints

Each ends with its host tests passing, `make check` (including `check_exe.py`), and a local
commit.

| Step | Content | Done when |
|---|---|---|
| f1 | Build on 0.4: Makefile, library and vendored modules, API port of the existing code (sink with the bottom-up mapping, `sw_tlv_limits`, field renames), RAW only: `store = 1`, no codec offered, no copy operations, `offered_formats` explicit; the paint wrapper with `sw_paint_get` | the executable builds; all existing host tests pass; check_exe 486/387; size recorded |
| f2 | `caps`: profile, budget, overrides, codecs, format, palette and features before the session; `mem_limit` (§4.3); status text for A = 0 | `test_caps` (tiers, A_min, overrides only lower, §5.6 relations, IMAGES.md §4.7 rows, saturation, 0.3-identical format and palette choice) |
| f3 | Copy operations and codecs on: `imgmem`, swap guard, compressed masks, `decoding()` feedback | `test_imgmem` (bottom-up mapping for every format and stride, spans across rows, guard, every allocation failing in turn, counters back to 0) |
| f4 | Pre-pass collection, reports queue and flush, `SW_EV_BUSY` handling, placeholders and logs | `test_prepass` (want list equals the records drawn, each id once, paint order; reports drained before the next feed; release on every exit path; no pins outside a paint) |
| f5 | Fixtures at 0.4 (`gen_scenes`, `gen_maskref`) with DEFLATE, JPEG, RAW, compressed masks, placeholders; `imgstat`, `imgfail`; ported script commands | fixtures decoded by refclient 0.4 and libsplitweb with matching descriptions; scripts prepared for D, not run |
| f6 | Notices (About, README, check_exe, THIRD_PARTY), client documentation | `check_exe.py` passes with the new notices; docs reviewed |

## 10. Host regression coverage

- Existing client host tests (`dlname`, `cfgcheck`, `uitext`, `palcore`, `pal`, `maskpx`, `mask`)
  pass unchanged in meaning; `maskpx` and `mask` on the 0.4 `sw_util.c`.
- New: `test_caps`, `test_imgmem`, `test_prepass` (portable code, with the existing Win32 mocks
  where a header is needed), each run under the host compiler and, where possible, with the
  sanitizers.
- The client's `HELLO` for each profile and display depth, built by the client code on the
  host and decoded by refclient 0.4: valid, its LIMITS satisfy §5.6, its formats and features
  are what caps chose.
- Fixture streams decoded by refclient 0.4 and by libsplitweb with the client's parameters:
  the store's accounts stay within A, `mem_limit` never binds first (I1), M8 at release.
- libsplitweb's own suites (`test`, `clang`, `sanitize`, `s390x-run`, `differential`) are not
  affected by C2f and are rerun once at the end as a check.
- `check_exe.py` on the final executable: imports, 486/387, notices.

## 11. Deferred physical validation (D, separate authorization)

None of this is done in C2f, and host results do not stand in for it:
- 0.4 fixture scripts on the Pentium MMX 233 (Windows 98, 8 bpp display, 64 MB): RAW,
  DEFLATE, JPEG to PAL8 and RGB555, compressed masks, placeholders; screenshots compared with
  `check_shots.py` (no BMP-heavy runs without approval; P233 storage precautions);
- heap behaviour of large blocks (IMAGES.md §8.3 item 6), V, O and allocator overhead on
  Windows 98 (§8.3 item 8);
- decode latency per megapixel and the longest prepare; the window's unresponsive time;
  PING against a 0.4 server (after C2g);
- heap, library and GDI counters back to 0 at exit; no GDI growth across repaints;
- what a Windows 98 run does not establish: Windows 95, 486, 16-bit runtime or low-memory
  (8–16 MiB) compatibility. These remain unverified until run on such machines.

## 12. Decisions for review (D-135, proposed)

- **F1. Image storage.** Encoded, RAW and decoded forms are plain blocks from the client's
  private heap in bottom-up DIB layout, drawn with `SetDIBitsToDevice` / `StretchDIBits` as
  today. No `HBITMAP` or DIB section per image. Alternative: a DIB section per decoded copy
  (faster `BitBlt` on some drivers, but one GDI object per image on the Windows 9x GDI heap,
  and a second allocator outside the account).
- **F2. Offered pixel formats.** Exactly the one format the 0.3 client offered (PAL8 on
  palette displays or profile 2, else RGB555); `offered_formats` is that bit and
  `dec.pixel_format` that format; `palette_rgb` is the declared palette when PAL8 is offered.
  Alternative: also offer RGB888 on 24/32-bit displays (more memory per image, a change of
  behaviour outside C2f's purpose).
- **F3. Mixed-version window.** From f1 until C2g the client is 0.4-only and is validated
  with host tests and 0.4 fixtures; it cannot browse through the 0.3 server. The 0.3
  executable and its manual package stay as they are. Alternative: a dual 0.3/0.4 client build
  (two library APIs in one source tree for a temporary period).
- **F4. Network validation.** Physical network runs of the 0.4 client wait for C2g's 0.4
  synthetic server. Alternative: a minimal 0.4 replay peer written for C2f (test-only code
  that C2g would supersede).
- **F5. Report delivery.** Drained at the end of every paint into a bounded client queue,
  sent from the message loop, and flushed before every feed. Alternative: sending inside
  `WM_PAINT` (a blocking `send` in a paint).
- **F6. Decoding feedback.** The status strip is drawn directly from `decoding()` (no
  message dispatch). Alternative: `SetWindowText`, whose repaint would appear only after the
  decode.
- **F7. Large blocks.** `HeapAlloc` on the private heap for every image block; no
  `VirtualAlloc` path unless D measures refusals.
- **F8. `mem_limit`.** Computed as §4.3 from the parameters, so the store's accounts bind
  first for images (I1–I3); `allot_kib` stops being a profile constant.

## 13. Implementation notes (f1-f6)

What was built, per step (host only; no hardware run was done for C2f):

- **f1** (`0d80889`, build fix `1fe1e88`): the client builds on the 0.4 library: `imgmem` sink
  in bottom-up DIB layout, pre-pass in every paint, report queue, codec sources linked; no
  OpenWatcom error files for the vendored sources.
- **f2** (`6edcea9`): `caps.c`: automatic memory profile from physical memory P (below 12 MiB
  profile 2, below 24 MiB profile 4, else 8; `-m` overrides); image budget A per IMAGES.md
  §4.1-§4.6; `[images]` INI keys; `mem_limit` per D-135 F8.
- **f3** (`28d5523`): decoded copies through the `imgmem` copy operations;
  `IMAGE_DEFLATE`/`IMAGE_JPEG` offered as the budget tier allows (none when A = 0); swap
  guard (before a copy of 1 MiB or more, `GlobalMemoryStatus` is read again and the copy is a
  memory failure if `dwAvailPhys` - size < H); decoding feedback (wait cursor and, above 256
  KiB decoded, "Decoding image WxH ..." drawn directly on the status strip, no message
  dispatch, restored at paint end); decode and prepare durations logged.
- **f4** (`26c2b9f`): portable `prepass.c` (`pp_begin`/`pp_end`/`pp_flush`); report queue;
  placeholders for `IMAGE_PLACEHOLDER` records and local reasons with the PROTOCOL.md §9.10
  texts, centred and repeated at document rows dest.y + top + k x 256 (top = 8 or less in a
  short area; text left out when it does not fit); "placeholder server:<reason>" and
  "placeholder local:<reason> (image N)" logged once per image or record and document, first
  64 per document.
- **f5** (`39647b0`): fixtures at 0.4, HELLO check, `imgstat` and `imgfail` script commands.
- **f6**: Help, About gains the IJG acknowledgement and the zlib 1.3.2 (inflate) notice;
  `tests/check_exe.py` requires both strings; the client version string is "0.4-A".

Implementation choices beyond the plan's text:

- (a) The report queue holds 2 x `max_images` entries (§5.2 said `max_images`). One paint
  queues at most one report per image, but paints continue while reports wait, so a later
  paint of the same document revision can queue the second report for that image
  (`DECODE_NO_MEMORY`, then `DECODE_FAILED` on a retry). Input is not fed while the queue
  holds any report, so the bound is two per image (D-136).
- (b) A held compressed mask whose pixels cannot be decoded in this paint draws nothing, like
  a mask that is not held (§9.9.2).
- (c) The metadata part of `mem_limit` includes a fixed 16 KiB explicit safety margin, not
  required by the current allocation bound (§4.3).
- (d) An empty `Codecs` setting means the tier "RAW only", with no workspace.
- (e) The pre-pass lives in the portable module `prepass.c`, called by `draw_begin` and
  `draw_end`, instead of `img_paint_begin`/`img_paint_end`.
- (f) The placeholder text layout described under f4.
- (g) `GetSysColor` (present in the Windows 3.x USER and the Windows 95 USER32) is imported
  for the status-strip note.
- (h) The HELLO is encoded by the portable `caps_hello`, shared by `net.c` and the host
  check.
- (i) A frozen copy of the 0.3 `gen_scenes.py` in `client-win32/tests_v03/` and the target
  `make fixtures-net` (`gen_net.py` moved out of `make fixtures`), until C2g.
- (j) With a connection in use, reports are sent only while the session's own connection
  is open (handshake or ready). Without it (closed, name lookup, TCP connection) they wait
  and are discarded with their session at its release; §5.2 said they are logged and
  dropped. Fixture mode still logs them.
- Choices (a), (b), (c), (d), (i) and (j) are recorded in D-136.

Host validation: `make check` ok (host tests caps 109/0, prepass 30/0, imgmem 556/0, hello 8
HELLOs decoded by refclient 0.4 with 0 failures, dlname 36/0, cfgcheck 41/0, uitext 32/0,
palcore 1222/0, pal 63/0, maskpx 3306/0, mask 1395/0; imports within the Windows 95 list;
instructions within 486/387; five notices present). `make fixturecheck` (new): 17 fixtures
on machines of 8, 16 and 64 MiB, 412637 checks, 0 failures. Executable 331,776 bytes (185,344
at 0.3-B). `server/tests/test_scroll.py` passes with the frozen copy.

Fixtures: S11.BIN (`http://scene.invalid/codecs`: DEFLATE images, a JPEG, DEFLATE masks, the
four `IMAGE_PLACEHOLDER` reasons, an image never sent); script TI.TXT (in-memory: `imgstat`,
`imgfail`, workloads, cycles); T1 and TR include S11. With A = 0 (for example an 8 MiB
machine) a local fixture stream that registers an image stops at its first image, because the
client declared `max_encoded` 0; a negotiating server sends placeholders instead.

Mixed-version state: the 0.4 client and the 0.3 browsing and synthetic servers refuse each
other at the preamble. Network runs of the 0.4 client wait for C2g.

Pending:
- hardware validation (phase D, separate authorization);
- decode timing against `ping_interval`, which needs a 0.4 server;
- a full description differential of the fixtures with the client's session parameters
  (refclient against the libsplitweb describer): not done because `sw_describe` has no
  parameterized session; the fixtures are checked by the reference decoder's verdict and by
  `test_fixtures` (libsplitweb with the client's parameters);
- the zlib and IJG texts in `NOTICE.TXT`, due at the first release with codecs (E),
  unchanged in C2f.
