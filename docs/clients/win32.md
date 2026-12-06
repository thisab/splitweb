# Client profile: Win32 (Windows 95, 98 and ME)

This profile describes how the native client in `client-win32/` implements protocol 1.0
(`docs/PROTOCOL.md`) on Windows 95, 98 and ME. It is not normative for other clients: the
protocol never depends on anything here. Statements marked **to verify** have not yet been
checked on the original Windows 95 release. Each one has a fallback, and the client must
work with the fallback alone.

## Toolchain and system interfaces

- OpenWatcom v2, cross-compiled from Linux, `system win95` link target. C89: declarations at
  the top of blocks, no VLAs, no C99 library functions.
- Only APIs present in the original Windows 95. Anything newer is looked up at run time with
  `GetProcAddress` and has a fallback, or is not used.
- Networking: Winsock 1.1 (`wsock32.dll`, `WSAStartup(MAKEWORD(1, 1))`). The socket is
  non-blocking and driven by `WSAAsyncSelect` (`FD_CONNECT`, `FD_READ`, `FD_WRITE`,
  `FD_CLOSE`) from the window's message loop. `TCP_NODELAY` is set with `setsockopt`. The
  keepalive (§10.1) uses `SetTimer`.
- Configuration: `splitweb.ini` next to the executable (`GetPrivateProfileString`): server
  address, port, image cache budget, document budget, text policy.
- Structure: the client is the platform backend of `docs/ARCHITECTURE.md`. Protocol
  decoding, the display tree and resource accounting are in `libsplitweb`. Encryption is
  in the secure transport layer, between Winsock and the library. The client never
  passes bytes to the library that the transport has not authenticated.
- Transport: until the security evaluation is complete, only the development plaintext
  channel exists (PROTOCOL.md §6.1, port 8091). It is compiled in only by a build option
  and enabled by an INI setting, and is for the emulator's private network only. The key
  file and its handling are specified with the secure channel (`docs/SECURITY.md` §4).
- No DLLs beyond those of a clean Windows 95 install. The OpenWatcom runtime is linked
  statically. The About box, README.md and a license file next to the binary carry the
  notice required by its license (D-025).

## Capabilities sent in HELLO

| TLV | Value |
|---|---|
| VIEWPORT | client area of the main window, below the address bar |
| PIXEL_FORMATS | from `GetDeviceCaps(BITSPIXEL × PLANES)`: 8 → `[PAL8]`; 15 or 16 → `[RGB555]`; 24 or 32 → `[RGB888, RGB555]`; 4 or fewer → `[PAL8]` with a 16-entry palette |
| PALETTE | only for PAL8: the realized identity palette (below) |
| CHARSETS | `[windows-1252]`; `[windows-1252, cp437]` if an OEM font is declared |
| LIMITS | `max_message` 65536; `image_cache` and `document_budget` from the INI file, with defaults scaled to `GlobalMemoryStatus` |
| FONT | one entry per usable face (below) |
| PEER_INFO | `"splitweb-win32 <version>"`, platform `"windows-95"`, `"windows-98"` or `"windows-me"` from `GetVersionEx` |
| FEATURES | STICKY_LAYERS, IMAGE_STRETCH, IMPLICIT_ADVANCES. SEMANTIC_TEXT once text selection exists. DEGRADED_TEXT only if the user chooses it in the INI file (off by default) |

The client defines no platform-specific TLVs or messages.

### Charset

Fonts are created with `ANSI_CHARSET`, which draws bytes as windows-1252 whatever the
system's ANSI code page is. The client can therefore always offer windows-1252. An
`OEM_CHARSET` font (`Terminal`) draws cp437 on US systems and may be offered as a second
choice. Other Windows code pages (1250, 1251 and so on) are not in the 1.0 registry. Text
in those scripts arrives as images until a minor version adds them.

## Pixel formats and image storage

### Choice of 16-bit format: RGB555 with `BI_RGB`

At 15 and 16 bpp the client offers **RGB555 only**, stored as a `BI_RGB` 16-bit DIB.

- A 16-bit `BI_RGB` DIB is 5-5-5 by definition. It needs no color masks, and every GDI path
  accepts it (`SetDIBitsToDevice`, `StretchDIBits`, `CreateDIBSection`). The protocol's
  RGB555 layout (little-endian word, bit 15 zero) is exactly that DIB's pixel format, so
  received bytes are used without conversion.
- RGB565 would need `BI_BITFIELDS` with explicit masks. Windows 95 documents support for
  the 5-6-5 masks, but it adds a second path that depends on the display driver. The gain
  is one bit of green, and on a 5-6-5 display GDI converts 5-5-5 itself.
- **To verify** in milestone 4: the cost of that conversion on a 5-6-5 display. If it is
  significant, the client offers `[RGB565, RGB555]` when `BI_BITFIELDS` drawing works.

At 24 and 32 bpp the client prefers RGB888: the protocol's byte order (blue, green, red)
is that of a 24-bit DIB.

### Storage

- Each image is one block of `data_size` bytes, allocated through the library's
  accounting allocator, which the client backs with the process heap (`HeapAlloc`). No
  `HBITMAP` is created per image: GDI resources on Windows 9x come from small 16-bit heaps.
- The protocol sends rows top-down. The client stores row `y` at offset
  `(height − 1 − y) × stride`, so the block is a standard **bottom-up** DIB and is drawn
  with a positive `biHeight`. Top-down DIBs (negative `biHeight`) are **to verify** on
  Windows 95 and are not used. The client's image sink (D-067) receives spans of one row
  with their row number and byte offset, and writes each span directly at its place in
  the bottom-up block: no row buffer is needed.
- Padding: the protocol stride is the DIB stride (rows padded to 4 bytes), so the data
  needs no repacking.
- One shared `BITMAPINFOHEADER` per session format. Width, height and image size are
  filled in before each draw.
- Drawing: `SetDIBitsToDevice` at 1:1, `StretchDIBits` when the destination size differs
  (IMAGE_STRETCH). Both draw into the back buffer.
- Accounting: `image_cost` = 64 + `data_size` (§4.3). The 64 units cover the client's
  per-image record (id, size, pointer, LRU fields).

### 8-bit displays: identity palette

The client must send exactly the colors that PAL8 index `i` produces on screen, and draw
PAL8 images without color matching. The approach is the identity palette:

1. Create the halftone palette: `CreateHalftonePalette` (**to verify** on Windows 95;
   fallback: `CreatePalette` with the refclient's layout of the 20 static colors, a
   6×6×6 cube and 20 grays). Select it into the window DC and realize it with
   `RealizePalette`.
2. Read the resulting **system palette**: `GetSystemPaletteEntries(hdc, 0, 256)`. Entries
   0–9 and 246–255 are the 20 static colors.
3. Create a new logical palette with those 256 entries, the static ones unflagged and the
   other 236 with `PC_NOCOLLAPSE`. Select and realize it: logical index `i` is now system
   index `i`.
4. Send these 256 entries as PALETTE. Draw PAL8 images with `DIB_PAL_COLORS` and a shared
   color table of the indices 0–255, so pixel `i` is shown as system entry `i`.

The window handles `WM_QUERYNEWPALETTE` (realize again, repaint) and `WM_PALETTECHANGED`
(realize in the background, repaint). In the background other windows may change the
system palette and colors may shift. That is accepted: the protocol has no palette
renegotiation in 1.0.

## Text

- One `HFONT` per `font_id`, created when `DEFINE_FONT` arrives with `CreateFont`:
  - `height` = `−strike`, or `−round(size)` for a scalable face (a negative height is the
    em size in pixels);
  - weight and italic from the declared face style, underline and strikeout from
    `decoration`;
  - `ANSI_CHARSET`;
  - `OUT_RASTER_PRECIS` for bitmap faces, `OUT_TT_PRECIS` for TrueType.
- At most 64 fonts (§8.2), held in a fixed table and all deleted at the end of the session.
- Drawing: `SetTextAlign(TA_BASELINE | TA_LEFT | TA_NOUPDATECP)`, `SetBkMode(TRANSPARENT)`,
  then `ExtTextOutA` with `lpDx`. The `lpDx` entries are computed exactly as §2.4 requires:
  `d[i] = round(o[i+1]) − round(o[i])` from origins accumulated in 26.6. Rounding each
  advance separately is wrong: the error accumulates along the line.
- `ETO_CLIPPED` with the object's clip, when it has one.
- **To verify:** negative `lpDx` entries on Windows 9x. Fallback: split the run at each
  negative advance and draw every segment at its own rounded origin.
- **To verify:** the maximum string length of `ExtTextOutA` on Windows 9x (believed to be
  8192 characters). The client splits longer runs.

### Declaring fonts

The client enumerates faces with `EnumFontFamilies` and declares a useful subset: the core
TrueType faces (Arial, Times New Roman, Courier New) when present, and the bitmap faces
(MS Sans Serif, Courier, Fixedsys).

- TrueType faces are SCALABLE, with sample strikes at 13 and 16 px.
- Bitmap faces are declared with one strike per size they really have.
- For each strike: `GetTextMetrics` gives the ascent and descent, and `GetCharWidthA`
  gives a single-byte advance table (integer widths, × 64). `GetCharWidth32` does not
  exist on Windows 95 and is not used.

These metrics only inform the server's compatibility assessment (§8.3). They never move
text. Only the advance tables establish compatibility, so a face is worth declaring with
tables whenever `GetCharWidthA` works for it.

## Drawing and GDI limits

- **Back buffer:** one compatible bitmap the size of the client area, in a memory DC,
  created once and recreated on resize. `WM_PAINT` draws the visible part of the display
  tree into it, then `BitBlt`s it to the window.
- **Order:** document objects in send order (it is already paint order), then each layer
  with its children.
- **16-bit coordinates:** GDI on Windows 9x uses 16-bit device coordinates (±32767), while
  documents can be taller. The client subtracts the scroll offset before any GDI call and
  skips objects outside the viewport. Objects that cross it (a tall rectangle) are
  intersected with the viewport first.
- **Borders:** each side is one filled rectangle of `max(1, round(width))` px. Dashed and
  dotted borders are drawn solid in the first version.
- **Scrolling:** the native vertical scrollbar of the window, in whole pixels. Fixed layers
  are drawn at screen positions and sticky layers with the §9.6 formula, so a scroll
  repaints the whole client area.

## Memory

- Display tree: records in blocks allocated as the document grows, within the
  configured `doc_bytes_max` (D-066). If a block cannot be allocated, the client sends
  `OUT_OF_MEMORY` (§9.8), keeps what it stored and shows the document as incomplete.
- The document cost model is provisional and says nothing about real heap use (§9.8).
  Milestone 2.5d measures the client's actual bytes per cost unit on the reference sites,
  and the INI defaults for `document_budget` are derived from that measurement.
- No allocation proportional to page size beyond the display tree and the image cache.
- With `keep_previous` (D-073), freeing the previous document is deferred until
  `END_DOCUMENT` of the next one, so the old page stays on screen while the new one
  arrives, and peak memory holds two documents. Without it (the 2 MiB profile), the old
  document is freed at `BEGIN_DOCUMENT` and the new one is drawn as it arrives. The INI
  defaults for `document_budget` take the setting into account.

## Input

- Hit testing walks interactive regions (§9.5) from the highest paint order. A region in
  a layer is tested in screen coordinates and converted back with the layer's formula. The
  cursor is the hand (`IDC_HAND` does not exist on Windows 95: the client ships its own
  cursor resource).
- A click inside a REMOTE_CLICK region sends `CLICK` with the region's layer and the point
  in document space (§10.3). A click elsewhere does nothing in 1.0.
- The address bar is a native `EDIT` control. Enter sends `NAVIGATE`, with the text
  converted to windows-1252. The Back button sends `BACK`.
