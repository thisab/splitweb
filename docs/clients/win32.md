# Client profile: Win32 (Windows 95, 98 and ME)

This profile describes how the native client in `client-win32/` implements protocol 0.5
(`docs/PROTOCOL.md`) on Windows 95, 98 and ME. It is not normative for other clients: the
protocol never depends on anything here. Statements marked **to verify** have not yet been
checked on the original Windows 95 release. Each one has a fallback, and the client must
work with the fallback alone.

## Toolchain and system interfaces

- OpenWatcom v2, cross-compiled from Linux, `system win95` link target. C89: declarations at
  the top of blocks, no VLAs, no C99 library functions.
- Only APIs present in the original Windows 95. Anything newer is looked up at run time with
  `GetProcAddress` and has a fallback, or is not used.
- Networking: Winsock 1.1 (`wsock32.dll`, `WSAStartup(MAKEWORD(1, 1))`), loaded with
  `LoadLibraryA` in network mode only, so that the program starts without TCP/IP (D-086).
  The socket is non-blocking and driven by `WSAAsyncSelect` (`FD_CONNECT`, `FD_READ`,
  `FD_WRITE`, `FD_CLOSE`) from the window's message loop. Each connection attempt registers
  its own message numbers (one of 64 slots), and a socket or lookup message counts only if its
  number and handle are the current attempt's: Winsock may deliver messages queued before
  `closesocket`, and Windows 98 gives the next socket the same handle. A slot is reused only
  after a retirement marker, posted after cancellation, comes back through the queue; a source
  whose cancellation failed gets no marker (a lookup then retires its slot with its own result,
  and no other lookup starts until it has) (D-171). `TCP_NODELAY` is set with
  `setsockopt`. The keepalive (§10.1) uses `SetTimer`.
- Configuration: `SPLITWEB.INI` next to the executable, or `-i FILE`
  (`GetPrivateProfileString`): `[fixtures]` for local fixture mode, `[network]` for
  network mode, also edited with Settings, Connection (below). The memory profile is chosen automatically
  from the physical memory P reported by `GlobalMemoryStatus` (below 12 MiB profile 2, below
  24 MiB profile 4, otherwise profile 8); `-m 2|4|8` overrides it. The `[images]` section
  can lower the image limits (see `docs/RUNNING.md` §3).
- Structure: the client is the platform backend of `docs/ARCHITECTURE.md`. Protocol
  decoding, the display tree and resource accounting are in `libsplitweb`. Encryption is
  in the secure transport layer, between Winsock and the library. The client never
  passes bytes to the library that the transport has not authenticated.
- Transport: only the plaintext channel exists (PROTOCOL.md §6.1, D-142, port 8091), behind the transport interface of D-086.
  It is enabled by `transport=plaintext` in the INI file or in Settings, Connection (and
  by `--plaintext` on the server); there is no build option, and the window always says that the
  channel is not encrypted. It has no confidentiality, authentication or integrity beyond TCP
  checksums: use it on a trusted network isolated by its operator, never exposed to untrusted
  networks, and avoid sensitive credentials. The key file and its handling are specified for a
  possible later secure channel (`docs/SECURITY.md` §4).
- No DLLs beyond those of a clean Windows 95 install. The OpenWatcom runtime is linked
  statically. The notice required by its license is in Help, About (from client 0.3-B; the
  0.3-M2 executable has none; since client 0.4-A it also carries the IJG acknowledgement
  "This software is based in part on the work of the Independent JPEG Group." and the zlib
  1.3.2 (inflate) notice) and, in binary releases, in `NOTICE.TXT` and `OWPL.TXT`
  (D-018, D-132).

### Instruction-set check (`make check`)

`tests/check_exe.py` with `tests/isa486.py` (allow-list since 2026-12-11; the earlier deny-list
missed, for example, `pmaddwd` and the MMX extensions):

- **What it guarantees.** Every instruction decoded in the CODE segments of the linker map is
  on a list of the 486 integer and 387 instructions, with 486/387 registers only. Later
  instructions (MMX, MMX extensions, SSE, CMOV, CPUID, RDTSC, P6 x87 forms, VEX), unknown
  mnemonics, undecodable bytes and stray prefixes fail, each reported with its address and
  symbol. `tests/test_isa486.py` holds positive and negative cases.
- **Data in code.** Indexed jump tables and NUL-ended text that follows an unconditional
  transfer are left out. Neither can contain a later instruction: those all begin with, or
  use as opcode, a byte that is not printable (0x0F, 0xD8–0xDF, or a VEX/EVEX prefix followed by
  a byte of 0xC0 or more), and a table is left out only where code indexes it and every dword
  is a code address. Because OpenWatcom places a switch table before the function that
  dispatches through it, the sweep can swallow the indexing jump; the checker therefore also
  finds `jmp [reg*4+table]` (`FF 24 SIB disp32`) in the bytes where the disp32 is a base
  relocation site naming code, requires every table dword to be a relocation site, and leaves a
  table out only when an instruction of the final decoding indexes it (an unconfirmed relocated
  indexing site fails). Decoding restarts at each module's code contribution from the link map,
  so an alignment byte cannot absorb the next module's first instruction (D7 E2). The checker
  reviews unusual decoded instructions by archive member, segment offset, mnemonic and exact
  bytes using the verbose link map. It rejects new sites. All three JPEG builds match the 54
  recorded OpenWatcom sites (57 before D7 E2: three were artefacts of the sweep running into a
  module start), including runtime instructions and data decoded by the linear sweep.
- **Limits.** Decoding is `objdump`'s linear sweep, which is trusted; data that is neither a
  table nor text can absorb the first bytes of the code after it, and the 54 ambiguous sites in
  the OpenWatcom run-time library are not disproved as misaligned code or non-table data. The
  check therefore shows that `objdump`'s linear sweep decoded no disallowed post-486 mnemonics
  outside those limits, not that every byte of the run-time library is verified 486 code. The
  check is static: it says nothing about instructions generated at run time (none are) or about
  the run-time library's own CPU probing. A run on a real 486 remains the only proof for the 486.
- **Dispatched regions (`JPEG=turbo-mmx`, D4, D-149).** `--jpeg turbo-mmx` declares the `.text`
  contributions of the six libjpeg-turbo MMX objects (486 integer plus original MMX only; every
  `RET` after MMX code follows `EMMS`) and the `_TEXT` contribution of `sw_cpu.obj` (the only
  place `CPUID` may appear) from the verbose map. The rest of the executable stays on the 486/387
  list, and the MMX objects fail the check in any other build. The objects are also audited before
  the link (`tests/audit_mmx.py`). That the regions run only after `CPUID` reports MMX rests on the
  library's dispatch and its tests (`docs/d/D4-MMX.md`), not on this static check. The P6
  multi-byte `NOP` is reported as beyond the 486 set in every build.
- **JPEG decoder settings (`[images]`, D4/D5/D5.1, D-149, D-152).** Local client settings (no
  protocol change), parsed with whitespace trimming, case-insensitive matching and predictable
  fallback to defaults on missing, empty or unrecognised values (with a warning logged on invalid
  values):
  - `JpegIdct`: `accurate` (default; aliases `islow`, `slow`, `default`) or `fast` (`ifast`,
    opt-in).
  - `JpegUpsampling`: `merged` (default, setting `s2`: non-fancy / merged upsampling for 4:2:0
    and 4:2:2; aliases `no-fancy`, `nofancy`, `fast`, `0`, `default`) or `fancy` (`1`).
  - `JpegMmx`: `auto` (default; aliases `1`, `yes`, `on`, `default` — uses original MMX in a
    `JPEG=turbo-mmx` build when `CPUID` reports MMX, scalar otherwise) or `0` (`off`, `no`,
    `scalar` — forces scalar JPEG code).
  The log records the active decoder options once per session (`images: JPEG options: ...`, plus
  `images: JPEG MMX routines built in; ...` in `JPEG=turbo-mmx` builds).

## Capabilities sent in HELLO

| TLV | Value |
|---|---|
| VIEWPORT | client area of the main window, below the address bar |
| PIXEL_FORMATS | phase B (D-086): `[PAL8]` under the 2 MiB profile or at 8 bits or fewer, `[RGB555]` otherwise. Planned: 24 or 32 → `[RGB888, RGB555]`; 4 or fewer → `[PAL8]` with a 16-entry palette |
| PALETTE | only for PAL8: the realized identity palette on a 256-colour palette display (D-108, below); otherwise the stand-in palette (D-079) |
| CHARSETS | `[windows-1252]`; planned, `[windows-1252, cp437]` if an OEM font is declared |
| LIMITS | from the budget computation of IMAGES.md §4: `image_budget` A, `decode_reserve` R, `max_encoded`, `max_decoded`, `max_images`, `document_budget` and `max_message`, from the memory profile and the machine's memory; `[images]` keys can only lower them |
| FONT | one entry per usable face (below) |
| PEER_INFO | `"splitweb-win32 <version>"`, platform `"windows-95"`, `"windows-98"` or `"windows-me"` from `GetVersionEx` |
| FEATURES | STICKY_LAYERS, IMAGE_STRETCH, DOWNLOADS, SCROLL_POSITION, INTERACTION (D-196), the mask features below, and IMAGE_DEFLATE and IMAGE_JPEG as the budget tier allows (none when A = 0 or `Codecs` is empty). Planned: IMPLICIT_ADVANCES once the client has advance tables (2.5d); SEMANTIC_TEXT once text selection exists; DEGRADED_TEXT only if the user chooses it in the INI file (off by default) |

The client defines no platform-specific TLVs or messages.

### Images (protocol 0.4)

The code is host-validated (C2f, accepted 2026-12-10; client version 0.4-A). Since D9 the client
(version 0.5-A) speaks protocol 0.5 only; its image paths are those of 0.4. On the host the network
scripts are checked against the synthetic server, and local fixture mode works; on hardware the
client has run against the synthetic server only (below).

Physical validation (2026-12-11, one machine: Pentium MMX 233, 64 MB, Windows 98, a reduced
"Lite" build of 4.10.2222 A), through the 0.4 synthetic server over an isolated LAN (plaintext
enabled at both ends for development testing; `docs/c2/C2G-SERVER-MIGRATION.md` §15 to §17):
- the RAW image path at 24 bpp: accepted;
- DEFLATE and JPEG decoding to RGB555 at 24 bpp: accepted, 0 decode failures;
- DEFLATE and JPEG decoding to PAL8 on an 8-bpp palette display: accepted; the PAL8 pixel
  output on screen was **not verified** (no screen read-back on that display);
- the controlled decoder benchmark (192 cases, all outputs identical to the host reference;
  `docs/d/D-DECODER-BENCHMARK.md`): accepted. A JPEG 4:2:0 image of 640x480 decodes in about
  0.33 to 0.37 s to RGB555 and up to 0.71 s to PAL8 on that machine; in one client run a
  large JPEG to PAL8 took about 1.3 s, during which painting waits.

Not validated physically (**to verify**): the 0.4 browsing server with real websites and the
client (D1 ran it on the P233 with local test pages only, `docs/d/D1-BASELINE.md`); Windows 95; any 486; low-memory machines; the
Pentium III with 0.4; and the items of checkpoint D: responsiveness during long decodes
(decode timings against `ping_interval`, PING during long decodes), the report queue under
backpressure, reconnection, private-heap retention across reconnects, real `HeapAlloc`
per-block overhead and fragmentation, `HeapAlloc` of large blocks, `dwAvailPhys` reporting,
GDI resource use. 8-bpp palette coverage of other displays is also untested.

Known limitations recorded for triage before the public release (2026-12-10):
- when the allocation of a new document fails and the previous document is kept, the end of
  that document frees the shown one and nothing replaces it (blank page);
- with a misbehaving server: session answers sent without an output-room check can be
  dropped (log only), PING is queued every tick while output is stuck, a stale loading flag
  remains after a send closes the connection, RESIZE is not retried after a failed send, the
  final CLIENT_ERROR is lost when the connection closes, and other client messages are
  dropped (log only) on a full output buffer.

- Storage: images (encoded, RAW and decoded) are plain heap blocks of the client's private
  heap in bottom-up DIB layout, charged through the session's accounting allocator; decoded
  copies are the L1 cache; there is no GDI object per image.
- Budget: A, R and the per-image limits come from P per IMAGES.md §4.1-§4.6. When A = 0 the
  status strip adds "Insufficient memory for images." and every image is a placeholder.
- Codecs: IMAGE_DEFLATE and IMAGE_JPEG are offered as the budget tier allows. An empty
  `Codecs` setting offers none (RAW only, no workspace).
- Pre-pass: every paint runs the image pre-pass; the reports it produces go to a queue of
  2 x `max_images` entries, sent from the message loop and flushed before every feed.
- Swap guard: before a decoded copy of 1 MiB or more, `GlobalMemoryStatus` is read again and
  the copy is a memory failure if `dwAvailPhys` minus its size would fall below the headroom.
- Decoding feedback: wait cursor and, above 256 KiB decoded, "Decoding image WxH ..." drawn
  directly on the status strip (no message dispatch), restored at the end of the paint.
  Decode and prepare durations are logged.
- Placeholders: drawn for `IMAGE_PLACEHOLDER` records and for local reasons, with the
  PROTOCOL.md §9.10 texts centred and repeated every 256 document rows; the text is left out
  when it does not fit.
- Decode timings on the Pentium 233 are measured only by the controlled benchmark above; timings on a 486 are not measured (**to verify**).
- Test commands `perf [LABEL]` (write the counter summary), `perf reset`, `perf off` and
  `perf crc on|off` (one CRC-32 line per decoded copy, at most 200) use the instrumentation of
  `src/perf.c`, active only while the log is open. Test tools `tests/d1_proxy.py` (recording
  relay) and `tests/d1_verify.py` (compares the CRC lines with decodes of the recorded streams);
  scripts D1.TXT and D1T.TXT from `tests/gen_net.py`. See `docs/d/D1-BASELINE.md`.
- Hardware runs: lightweight W9xRunner jobs within the limits of `docs/d/D-READINESS.md` §1.1
  (policy of 2026-12-11) need no individual approval; larger jobs need separate authorization.

### Charset

Fonts are created with `ANSI_CHARSET`, which draws bytes as windows-1252 whatever the
system's ANSI code page is. The client can therefore always offer windows-1252. An
`OEM_CHARSET` font (`Terminal`) draws cp437 on US systems and may be offered as a second
choice. Other Windows code pages (1250, 1251 and so on) are not in the registry. Text in those
scripts arrives as images until a protocol version adds them.

## Pixel formats and image storage

Display modes (D-168; support classes in the README, "Display requirements"): the renderer needs at least an 8-bit,
256-colour mode. Validated on the test machine at 1024x768: 8 bpp (palette display, compatible-bitmap band), 16 bpp
(5-6-5 DIB-section band) and 24 bpp (24-bit BGR DIB-section band). 15 and 32 bpp are untested. The Windows Standard VGA
driver in 16-colour mode and resolutions below 640x480 are unsupported. The client detects both at start-up and after
every display change (D-174): `GetDeviceCaps` `BITSPIXEL` x `PLANES` below 8, or `SM_CXSCREEN`/`SM_CYSCREEN` below
640x480. It warns with a message box at start-up (the status strip after a display change, the log always). While the
mode lasts, the permanent indicator beside the status strip shows "Unsupported display"; a return to a supported mode
clears it. The client keeps running and never refuses a mode, but such a mode stays unsupported.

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
- Software stretching (D-167, `src/sstretch.c`): a stretched RGB555 image, or a stretched
  PAL8 image on a direct-colour display, is built a few rows at a time at its destination
  size in the band's own format and drawn 1:1 with `SetDIBitsToDevice`, where the band is a
  16-bit 5-6-5 DIB section with the native path verified (D6.1) or a 24-bit BGR DIB section,
  and a check of the strip draw on that band passed at drawing setup. Nearest neighbour,
  pixel centre, mapped from the offset inside the image's whole destination rectangle, so a
  destination pixel shows the same source pixel through any clip, band, scroll position or
  repaint. RGB565 on its native band, PAL8 on a palette display, 1:1 draws, RGB888, masks and
  every other band keep the GDI path. The path is chosen before an image is drawn. The
  workspace (11,264 bytes for a 1,024-pixel band: palette table, column map and an 8 KiB strip)
  is one block of the program heap, allocated at the session's first such draw and released at
  its end and with the drawing resources; if it cannot be allocated, GDI stretches every image
  of that session. Test commands: `stretch [auto|gdi|report] [fail N]`, `ssdiff [COLW ROWH [MUT]]`.
- Accounting: `image_cost` = 64 + `data_size` (§4.3). The 64 units cover the client's
  per-image record (id, size, pointer, LRU fields).

### 8-bit displays: identity palette

The client must send exactly the colours that PAL8 index `i` produces on screen, and
draw PAL8 images without colour matching while that holds. Implemented in
`src/pal.c` and `src/palcore.c` (ROADMAP 2.5e, D-108). It is active only on a
256-colour palette display: `RC_PALETTE`, `SIZEPALETTE` 256, 8 bits per pixel.

**Creating the palette**, at start-up:
1. The colours come from the halftone palette. `CreateHalftonePalette` is resolved in
   GDI32 at run time, and its 256 entries are read with `GetPaletteEntries`.
   - Where the function or its 256 entries are missing (**to verify** on Windows 95),
     the client uses the reference client's stand-in layout instead.
   - In both cases, entries 0–9 and 246–255 are the system's 20 static colours, read
     with `GetSystemPaletteEntries`.
   - The colours do not depend on which window is in the foreground at start-up.
2. A logical palette is created with these entries: the static ones unflagged, the
   other 236 with `PC_NOCOLLAPSE`. It is selected into the band's memory DC, and later
   into the test shadow.
3. Realized in the foreground, logical index `i` is system index `i`. Measured on
   Windows 98 (study 3.4a.5, D-104).

**Declaring it.** In network mode, HELLO declares these 256 entries as PALETTE whenever
PAL8 is chosen: at 8 bits or fewer, or under the 2 MiB profile. Local fixtures, and PAL8
on displays without the palette, keep the stand-in palette (D-079), drawn with a colour
table.

**Verification.** After every realization (`pal_realize`), a probe draws indices 0–255
with `DIB_PAL_COLORS` into a 256×1 compatible bitmap, reads it back raw
(`GetBitmapBits`), and compares each pixel's system colour with the declared colour.
- The correspondence counts as guaranteed only if all 256 indices show their colour.
- It counts colours, not slots: an index on another system entry of the same colour is
  correct.

**PAL8 drawing.** The index table (`DIB_PAL_COLORS`, indices 0–255) is used only when
all three hold:
- the session declared the identity palette;
- the palette is still that generation. A palette created again, for example the
  fallback layout in tests, starts a new generation, so indices declared against the
  old one are never sent through the new one;
- the last verification passed.

Otherwise the session's declared colours are used as a `DIB_RGB_COLORS` table, which GDI
maps to the nearest available colours.

**Activation and palette changes** (D-110):
- **`WM_QUERYNEWPALETTE`:** the identity palette is selected again into the band's DC
  and the shadow, realized in the foreground and verified, and the viewport is
  repainted. The exact colours and the index table come back.
- **`WM_PALETTECHANGED` from another window:** a palette of the current system colours,
  with no flags, replaces the identity palette in the drawing DCs, and is realized in
  the background.
  - PAL8 then uses the colour table of the session's declared colours. That palette,
    and the declared palette's generation, are not touched.
  - RGB images and solid colours resolve to the nearest colour available.
  - The palette is kept, without a repaint, when the system colours have not changed;
    otherwise the old one is deleted.
  - Windows 98 never remaps the identity palette in the background, whatever is tried.
    The 2.5e diagnosis tried `UnrealizeObject`, reselection, a fresh DC and a fresh
    palette object; every index stayed on its own system entry, which then held
    another window's colour. The system-colour palette's entries equal the system
    entries, so it gives the right colours whether or not GDI remaps.
  - Exact colours are not required in the background. The client shows the nearest
    available colour, never a stale index, and the exact colours again on
    reactivation.
- **`WM_PAINT`:** the drawing palette (identity in the foreground, system colours in the
  background) is selected and realized in the paint DC, and the old palette selected
  back before `EndPaint`.
- **Index table only through the identity palette.** In the background the index table
  is never used, even where every colour exists, because its indices would name the
  system-colour palette's entries.

**Solid colours** (fills, borders, text, placeholders) are `PALETTEINDEX` of the drawing
palette's nearest entry. A plain `RGB` would be limited to the 20 static colours.
- The nearest entry is found by the client's own search over the 256 entries, rather
  than `GetNearestPaletteIndex` (68 µs per call on the Pentium 233). On the Pentium 233
  a cold lookup takes about 51 µs and a cached one 0.28 µs.
- The result is cached per colour: 512 slots, cleared when 384 are in use.
- The cache is emptied whenever the drawing palette changes: identity to system colours,
  a new system-colour palette, back to identity, or a new generation.

**Test compares at 8 bits** compare raw device indices (`GetBitmapBits`). The 24-bit
read-back through `GetDIBits` with the screen DC converts the same indices differently
between reads (2.5e diagnosis).
- A compare refuses to run if the window's last full paint used another drawing palette
  than the one now in use.
- Other depths keep the 24-bit compare.

**1-bpp masks** (0.x-M2, D-117) use the same palette colours as their brush, a
`PALETTEINDEX` brush made again when the drawing palette changes. A plain brush is
dithered.

**Display changes.** Until 0.x-M2 the band bitmap, the bit depth and the palette were
chosen once at start-up. Since 0.x-M2 (D-117), `WM_DISPLAYCHANGE` makes them again for
the new display, and a session whose mask features can no longer be drawn is
reconnected ("Coverage masks", below). Not yet tested on a real mode change.

**Validated on the host** (`make hosttest`):
- `tests/test_palcore.c`: layouts, nearest search, cache, correspondence and table
  choice;
- `tests/test_pal.c`: `pal.c` itself against `tests/palmock`, a model of an 8-bit
  palette display. It covers foreground and background realization, the
  `WM_PALETTECHANGED` broadcast, the probe, the system-colour palette (PAL8, solid
  colours, RGB555), restoration, a new generation, missing halftone, `PALETTEINDEX`
  lookups and their invalidation, and GDI object balance.
  - The mock follows the Windows 98 behaviour measured on hardware: a background or
    memory-DC realization never changes a palette's mapping, with or without
    `UnrealizeObject`; a new palette maps its `PC_NOCOLLAPSE` entries to their own index.
  - It draws 8-bit and RGB555 sources, and finds window classes by name and instance,
    as Windows does.
  - The previous `pal.c` (D-109) fails 12 of its 63 checks.

On the hardware the test script `TP.TXT` (`palette` commands of `src/test.c`) repeats
these checks at 256 colours.

## Text

- One `HFONT` per `font_id`, created with `CreateFont` the first time the font is drawn
  (D-079):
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
Until milestone 2.5d measures advance tables, the client declares a fixed table of 12
SCALABLE faces without tables: Arial, Times New Roman and Courier New, each regular,
bold, italic and bold italic, omitting those not installed (D-079).

- TrueType faces are SCALABLE, with sample strikes at 13 and 16 px.
- Bitmap faces are declared with one strike per size they really have.
- For each strike: `GetTextMetrics` gives the ascent and descent, and `GetCharWidthA`
  gives a single-byte advance table (integer widths, × 64). `GetCharWidth32` does not
  exist on Windows 95 and is not used.

These metrics only inform the server's compatibility assessment (§8.3). They never move
text. Only the advance tables establish compatibility, so a face is worth declaring with
tables whenever `GetCharWidthA` works for it.

## Drawing and GDI limits

- **Bands** (D-079, D-082): one compatible bitmap in a memory DC, of the screen width
  and as many rows as the profile's drawing-buffer cap allows (provisionally 64 KiB,
  256 KiB, 1 MiB, 2 MiB and 4 MiB for the 2 to 32 MiB profiles). When the cap holds fewer
  than 16 rows, the band is 16 rows tall and narrower than the screen, and paints tile
  horizontally too. `WM_PAINT` draws each rectangle of the update region band by band
  and copies each band to the viewport; the records a rectangle can reach are listed
  once, then drawn in every band (D-084). A band as tall as the viewport is a full back
  buffer. `WM_ERASEBKGND` erases nothing.
- **Order:** records in send order, which is paint order. Each record is moved by its
  layer's offset (§9.6, `sw_layer_offset`) and by the local horizontal pan.
- **16-bit coordinates:** GDI on Windows 9x uses 16-bit device coordinates (±32767), while
  documents can be taller. Every rectangle is intersected with the band before any GDI
  call, records outside it are skipped, and text is drawn in pieces whose origins stay
  near the viewport.
- **Fills and borders:** `SetBkColor` and `ExtTextOut(ETO_OPAQUE)`, no brushes. Each
  border side is one filled strip of `max(1, round(width))` px. Dashed and dotted
  borders are drawn solid.
- **Text:** pieces of at most 256 characters from the text cursor (D-077), each drawn at
  its own rounded origin, which also keeps below the `ExtTextOutA` length limit. Rows
  are culled with the font's real metrics (`sw_text_rows`).
- **Scrolling** (D-083): the viewport's own scrollbars, in whole pixels (scaled to stay
  within 16-bit scrollbar positions); a horizontal scrollbar pans the whole drawing when
  the viewport is narrower than the document. A move of less than a viewport copies the
  pixels with `ScrollWindowEx` and repaints the uncovered strip and every record of a
  FIXED or STICKY layer that did not move with the document, where its copy landed and
  where it now belongs. Larger moves repaint the viewport.

Rendered by the client on the test machine (Windows 98 SE, offscreen test screenshots of
synthetic scenes, 640 × 400): rectangles and borders; text in the declared faces; a
PAL8 image drawn 1:1, scaled and clipped; a FIXED header under a STICKY bar near its limit.
The text's spacing comes from the advances in the test stream, which the generator
computes from approximate metrics, not from the Windows fonts: the client draws each
glyph where the stream places it.

![Rectangles and borders](img/win32-rects.png)
![Text](img/win32-text.png)
![PAL8 images](img/win32-images-pal8.png)
![FIXED and STICKY layers](img/win32-layers.png)

## Browser window

Three parts, USER32 controls only (D-078): a toolbar with Back, Forward, Reload, Stop,
the address bar (`EDIT`) and Go; the viewport, a child window with its own class and
scrollbars; a status strip with the load state, the link under the cursor and errors.
Downloads have their own window (see Downloads). A menu bar holds Settings, Connection... (see Network mode). Every document coordinate is relative to the viewport. Keyboard:
Alt+D or F6 for the address bar, F5 Reload, Esc Stop, Alt+Left and Alt+Right for Back
and Forward. The address bar selects its whole text when it receives the focus (D-191):
from the keyboard, and from the click that gives it the focus, unless that click drags a
selection of its own. Typing then replaces the address. Clicks in a bar that already has
the focus place the caret or select as usual. The address bar accepts at most 2 048 bytes after conversion to
windows-1252, and rejects, never truncates or replaces, what it cannot send. An address
without a scheme is accepted and sent as typed; the server adds the scheme, `https://`
first (D-085). In local fixture mode it is looked up as typed, then with `https://`, then
with `http://`.

## Network mode

*Connection settings and error reporting: D-086, D-089. Ports: PROTOCOL.md §6.1.*

The client connects to one **Splitweb server**, given as a transport, a server
(a dotted IPv4 address or a host name) and a TCP port. This endpoint is not a
website: websites are typed in the address bar and fetched by the server, over their
own HTTP and HTTPS ports, which the client never uses.

| Transport | Default port | In this version |
|---|---|---|
| Secure channel (not defined in this version; `docs/SECURITY.md`) | TCP **8090** (reserved) | not available; cannot be selected |
| Plaintext, **not encrypted** | TCP **8091** | available, selected explicitly |

The defaults are only defaults: client and server can each be given any port from 1 to
65535, and **the client's port must be the one the server listens on**.

**Settings, Connection...** (in the window's menu) opens a dialog of standard controls
with the transport, the Splitweb server, the port and an optional home page. Values are
checked before they are accepted (an IPv4 address of four numbers 0–255 or a host name
of letters, digits, hyphens and dots; a port from 1 to 65535; a home page without
control characters); an invalid field is named in the dialog, which stays open. OK
saves the values in `[network]` of the INI file and applies them without restarting
the program: if the transport, server or port changed, the session is closed and the
page shown is requested again from the new server (or the home page, if none is shown).
If a download is in progress, the dialog asks first; changing the endpoint stops the
download and keeps its partial file. Cancel changes nothing. The transport list offers
only *Development plaintext (not encrypted)* and *None: local fixtures only*; the
secure transport is named in the dialog as not available.

The same settings in the INI file; the address below is a documentation example:

```ini
[network]
transport=plaintext     ; plaintext, or none for local fixture mode
server=192.0.2.10       ; the Splitweb server (a dotted address or a host name)
port=8091               ; the Splitweb server's port (the plaintext default)
home=scene.invalid/page ; optional: requested at start
```

Without the section, or with `transport=none`, the client is in local fixture mode
(`[fixtures]`), and Winsock is not loaded. Any other transport name, or an invalid
server or port, leaves the client without a connection: the title and status strip say
why and point to Settings, Connection. Nothing falls back to another transport or
endpoint.

**Window title and connection indicator (D-123).** The window title names the shown
document: its title, else its URL, else the address requested; it never carries the
transport. In network mode with the development plaintext transport, a permanent
indicator at the right of the status strip reads **Unencrypted connection**. It refers to
the connection between the client and the Splitweb server, not to the website: a page
fetched over `https://` is still carried unencrypted to the client. Loading messages,
errors and link texts never replace it. In local fixture mode, or without a connection,
it is hidden. While the document shown is shorter than the page, because the server cut it
to fit this client's document budget (TRUNCATED) or it ended incomplete, the indicator
adds **page shortened**, or shows **Page shortened** alone (D-191). The next document
clears it.

**The server.** For development it is `tools/synthetic/server.py`, started with
`--plaintext`. It listens on `127.0.0.1:8091` unless `--host` and `--port` say
otherwise. Loopback is reachable from the same machine only: for a client on another
machine, give `--host` an address of the server that the client can reach (a LAN
address, never `0.0.0.0` on an untrusted network), and set the same address and port
in the client. Use it on a trusted network isolated by its operator only: nothing is encrypted or authenticated. If the host's
firewall blocks the port, allow that TCP port from the test machine's address only.
Several servers can run at once on different ports; each client chooses one with its
port. Client and server must speak the same protocol version (§6.2).

```
python3 tools/synthetic/server.py --plaintext                                   # this machine only
python3 tools/synthetic/server.py --plaintext --host 192.0.2.10 --port 8092    # reachable on the LAN
```

**Connection errors.** The status strip names the endpoint and where it failed:
*Cannot connect to the Splitweb server HOST:PORT* (no connection was made),
*No session with ...* (connected, but the handshake did not complete) or
*Disconnected from ...* (an established session was lost), followed by the reason:

| Reason shown | Usual cause |
|---|---|
| nothing accepts connections there; check that the Splitweb server is running, and its address and port | connection refused: no server on that port, or the wrong port or address |
| no answer in time | an address with no machine on it, or a firewall that drops the packets |
| the server's network or host cannot be reached from this computer | no route to the address |
| the server's name could not be resolved | an unknown host name |
| the program on that port is not a Splitweb server (check the port) | another service, such as a web server, on that port |
| incompatible protocol | the server speaks another protocol version; the message names it (rebuild client and server from the same version) |
| the server is busy (it has too many sessions) | the server refused the session; try again later |
| the connection was lost (reset by the network or the server) | the server stopped, or the network failed |

The Winsock error code, or the status in the server's preamble, is written to the log
(`-l`) with each of these. After a disconnection the last page stays shown, and the
next navigation reconnects.

In network mode every address goes to the server: Enter and Go send `NAVIGATE`, a click
on a link sends `CLICK`, Back sends `BACK`, and the address bar shows the URL the server
announces. The client speaks protocol 0.5 only (since D9, client 0.5-A; a peer of another version refuses it at the preamble): it sends its preamble and `HELLO` at once (§6.4,
D-114), listing STICKY_LAYERS, IMAGE_STRETCH, DOWNLOADS, SCROLL_POSITION and INTERACTION. The navigation controls are
part of every session: Forward and Reload are enabled once a
document has arrived and send `FORWARD` and `RELOAD`; Stop is enabled while a request has
no answer or a document is arriving, and sends `STOP`. After a `STOP` that has nothing to
complete, the address bar shows the shown document's URL again. The status strip
reports connecting, receiving, done, server errors and every disconnection with its
reason; after a disconnection the last page stays shown and the next navigation
reconnects with a new session.

![The synthetic page over TCP](img/win32-network-page.png)

## Downloads

*PROTOCOL.md §10.8 (D-087), implemented in phase C of milestone 2.5c (D-088):
`client-win32/src/dl.c` and `dlname.c`.*

- **No silent saves.** Every `DOWNLOAD_OFFER` opens the Save dialog
  (`GetSaveFileNameA`, with `OFN_OVERWRITEPROMPT`), after the decoder has returned to the
  message loop, never from inside it. The user chooses the destination; cancelling the
  dialog declines the offer. A known size of 4 GiB or more is declined without a dialog,
  and `max_size` is 2³² − 1, so an unknown size ends with TOO_LARGE at that limit.
  `COMDLG32.DLL` is loaded when first needed; without it offers are declined. Documents
  and keepalive go on while the dialog is open, and when it closes the offer is checked
  again: if the server withdrew it meanwhile, the choice is ignored. A navigation answered
  with an offer instead of a document leaves the shown document and its URL in place.
- **Suggested name.** The `filename` of the offer is only the dialog's default, cleaned
  as follows:
  1. Keep only what follows the last `\`, `/` or `:` (no path components).
  2. Replace control characters and `" * < > ? |` with `_`; keep bytes 0x80–0xFF only
     when the system's ANSI code page is 1252, the session charset, and replace them
     otherwise.
  3. Remove leading spaces and trailing dots and spaces.
  4. Reject reserved device names: `CON`, `PRN`, `AUX`, `NUL`, `CLOCK$`, `COM1`–`COM9`
     and `LPT1`–`LPT9`, in any case, alone or with an extension (the part before the
     first dot is compared).
  5. Shorten to at most 200 bytes, keeping the extension.

  If nothing valid remains, the default is `download.bin`. The name the user then types
  is the user's choice. These rules are implemented in Splitweb itself.
- **Partial file.** Data is written to a new file next to the destination, `DEST.part`
  (or `.part2` … `.part99` if taken), created with `CREATE_NEW`, so no existing file is
  ever overwritten. Writes are small and synchronous; credit is granted only for bytes
  written (16 KiB initial, topped up after each 8 KiB).
- **Completion.** If the destination does not exist, the partial file is renamed to it
  with `MoveFile`. If it exists (the user confirmed overwriting), it is first moved aside
  to `DEST.old` (or `.old2` …), the partial file is moved into place and the old file is
  deleted. A destination that appeared after the dialog is not replaced. If a
  step fails, what can be undone is undone, and the downloaded data stays in the partial
  file, which is reported. `MoveFileEx` is not implemented on Windows 95 and 98, and
  `ReplaceFile` does not exist there.
- **Cancellation and failure.** A cancellation by the user deletes the partial file that
  this download created, and nothing else. A write failure, a failure on the server or a
  lost connection keeps the partial file and reports it as incomplete (an empty one is
  deleted). There is no resume.
- **Progress window** (D-090). Once a destination is chosen, a modeless window owned by
  the browser window opens, centred on it and inside the screen's work area, without
  taking the focus; the browser stays usable. It shows the file name, the source URL,
  the destination, the bytes written and the announced size with a percentage, a
  progress bar, the transfer rate over the last four seconds (once it covers one
  second), and the time left when the size is known (after two seconds). Without an
  announced size it shows the bytes only, with no bar position and no percentage. It is
  updated at most every 250 ms, from the download's own counters. The status strip keeps
  one-line messages.
  - A destination too wide for its field is shortened in the middle
    (`C:\...\folder\file.bin`); while the field has the focus it holds the whole path,
    to scroll, select and copy. The URL field holds the whole URL.
  - **Cancel** in the window cancels as above. Esc or the close box while the transfer
    runs asks first; No keeps the transfer and the window.
  - At the end the window stays, titled *Download complete*, *Download cancelled*,
    *Download failed* or *Download not in place* (received but kept in the partial file),
    with the total time, the average rate and a short detail, such as where the bytes of
    a failed download are kept; the button becomes **Close**.
  - **Close this window when the download completes** closes it after a success only;
    the choice is kept as `autoclose` in `[downloads]` of the INI file.
  - The bar is COMCTL32's progress control, loaded at run time; without COMCTL32 the
    window shows the numbers only. Size: 260 × 150 dialog units, 396 × 269 pixels with
    small fonts, within a 640 × 480 screen.

![Download in progress](img/win32-download-running.png)
![A completed download, with a shortened destination](img/win32-download-complete.png)
![A failed download](img/win32-download-failed.png)

  *Screenshots from the Windows 98 SE test machine. In the first and third, the
  destination field, which showed the test runner's working directory, is masked.*
- Downloaded files are never opened or executed by the client.
- Memory: the download state is constant in size; data goes from the input buffer to
  the file without another copy, and nothing grows with the size of the file.

## Scroll position (protocol 0.2, implemented)

How this client meets `PROTOCOL.md` §10.9 (feature 8, D-115). It lists SCROLL_POSITION in
every `HELLO`.
- **INITIAL** arrives inside a document. `doc.c` keeps it and applies it at
  `END_DOCUMENT`, after the new document has replaced the old one (which resets the view
  to the top): `view_place` clamps the position to the document, sets the scroll bars
  and repaints the whole view once.
- **FRAGMENT** arrives between documents and moves the document shown through the
  existing scroll path, so only what scrolls into view is drawn. The address bar shows
  the frame's URL and the status strip "Done". With URL_ONLY (no target) only the
  address changes. A FRAGMENT for another revision than the document shown is ignored.
- Clamping: `min(round(y), max(0, round(height) - view height))` in device pixels, the
  rule of §10.9; x is clamped the same way against the width.
- Test commands: `position X Y` asserts the view's origin, `docs N` the number of
  documents received. The script NF (`tests/gen_net.py`) drives the fixture
  `scene.invalid/sections` of the synthetic server.

## Coverage masks (0.x-M2, accepted 2026-12-09; validated on hardware at 24 and 16 bits and at 256 colours)

How this client meets `PROTOCOL.md` §9.9 (features 9 and 10; D-117). It is informative;
the normative rules are in `PROTOCOL.md`. The design follows the mask study
(`docs/m2/MASK_STUDY.md` §13–15, D-101 to D-105), except that MASK1 is also composed in
software at 16, 24 and 32 bits (D-117). Validated on the host and on the Pentium 233 at 24 and 16 bits and at 256 colours; checkpoint 0.x-M2 was accepted and closed on 2026-12-09. That hardware validation was done with the 0.3 client; the 0.4 client (C2f) carries the same drawing code; its masks are host-validated (`maskpx`, `mask` and the fixtures pass), with no mask-specific hardware run. The 0.4 hardware runs of 2026-12-11 (see "Images (protocol 0.4)") exercised the image paths, not masks. Remaining limitations: no server enables masks yet (0.x-M3), a real display-mode change during a session and end-to-end reconnection are not tested, Windows 95 and the physical 486 are not covered, and the 16-bit colour difference between the DIB engine and the driver is not observable without screen read-back.

### Features listed in HELLO

| Feature | Listed when |
|---|---|
| 9 MASKS | the band is a DIB section in one of the four formats below; or 8 bits per pixel with the identity palette of 2.5e active |
| 10 MASKS_2BPP | the band is a DIB section in one of the four formats below. Never at 8 bits, where the study found no gain (D-103) |

Neither is listed on any other display: another 16-bit channel layout, fewer than 8 bits,
8 bits without the identity palette, or when a DIB section cannot be made.

### The band and its format

At start-up the client sets four probe pixels (red, green, blue, white) in a compatible
bitmap and reads their raw bytes with `GetBitmapBits`. The format comes from those
bytes, not from the bit count: 16-bit 5-5-5, 16-bit 5-6-5, 24-bit BGR or 32-bit BGRX.
The drawing band is then a bottom-up DIB section in exactly that format (`BI_BITFIELDS`
for 5-6-5), so copying it to the screen needs no conversion. Everything is drawn into it:
fills, text and images by GDI, masks by the client. Otherwise the band stays the
compatible bitmap of 2.5c.

### Drawing masks at 16, 24 and 32 bits

MASK1 and MASK2 are composed in software, straight into the band's pixels, from the
mask's rows as received (never expanded):
- **coverage 0:** the pixel is not touched;
- **full coverage:** the pixel becomes the **ink**, the pixel this client's own solid
  fill of the colour gives. The ink is read back from a 1 x 1 DIB section of the band's
  format after an `ETO_OPAQUE` fill, once per colour (an eight-entry ring). Full
  coverage therefore equals a fill (§9.9.5, rule 2), whatever rounding GDI applies;
- **partial coverage** (MASK2 1 and 2): each channel level is widened to 8 bits (§4.2),
  `R` computed, and `R` stored quantized to the format (`q_ref`): no level error.
  Per-ink tables at 16 bits, a division table at 24 and 32 bits; integer arithmetic
  only. The 5-5-5 bit 15 and the X byte are kept.

A mask is clipped to its record's clip and the band before any pixel is read or
written. `GdiFlush` is called, where it exists, before the client touches pixels GDI may
still be drawing.

### Drawing masks at 8 bits

With the identity palette active, MASK1 is drawn by `StretchDIBits` of the 1-bit rows
(colour table black, white) with ROP `0xE20746` (`D ^ (S & (P ^ D))`) and a solid brush
of the `PALETTEINDEX` colour that fills use. A plain RGB brush would be dithered. One
brush is kept, and made again when the colour or the drawing palette (`pal_serial`,
D-110) changes. MASK2 is not listed; in a local fixture that enables it anyway, MASK2
records are counted as not drawable and draw nothing.

### Storage

Mask bits are stored as received, rows bottom-up as images are (D-035), at their compact
size. They are never expanded to the display format.

### Display changes

Capabilities are fixed for the session (§6.5). After `WM_DISPLAYCHANGE` (documented for
Windows 95; not yet verified there), the client frees and makes again its band, palette
and mask state for the new display. Then:
- if the session's enabled mask features can still be drawn, it goes on;
- otherwise it closes the session and requests the current address over a new
  connection, whose `HELLO` lists what the new display supports. The same check runs
  when `HELLO_ACK` arrives.

It never reduces MASK2 to two levels. At 8 bits, palette changes follow the 2.5e rules.

### Effect on ordinary rendering

With a DIB-section band, fills, text and images are drawn by GDI's DIB engine instead of
the display driver. At 16 bits the two can map a colour to levels one apart (MASK_STUDY
§14), so colours may differ by one level from builds before 0.x-M2. The TR run at 16 bits
(2026-12-09) found full repaints 46 % slower than in 2.5e (`docs/BENCHMARKS.md`); a
colour difference against the driver cannot be seen with shadow compares. This regression
is accepted as a known, temporary limitation (D-117, amendment, 2026-12-09); optimization
is deferred to the mask workload characterization (`docs/ROADMAP.md`, 0.x-M3).

### Test mode

`mask` (state and counters), `mask verify` (every visible mask in the current document,
band by band, against the same paint without masks: rules 1–3, the clip, nothing changed
outside), `mask selftest` (synthetic masks over fills on the real band, drawing in parts
against drawing whole), `mask on|off`, `mask mark`, `mask expect drawn|none`,
`mask force N|auto`, `mask display` (the display-change path without a real change). All
checks read the band in memory; none writes a file. Script TM and fixture S10
(`tests/gen_scenes.py`).

## Interaction (protocol 0.5, feature 13; D9, host-validated)

How this client meets `PROTOCOL.md` §10.14 (D-196). Not yet run on hardware (**to verify**).
- **State.** `src/ia.c` holds the session's interaction state without Win32 calls: one
  outstanding interaction and its `seq` (from 1), the client-only result checks of §10.11 (a
  result while none is outstanding, of another `seq`, or NOT_SUBMITTED on anything but a
  submitted text: `PROTOCOL_VIOLATION`, and the session closes), and one text entry with its own
  copy of the field. `tests/test_ia.c` runs it against a stream of six documents
  (`tests/gen_ia.py`, checked by the reference decoder). `src/interact.c` shows the state and
  sends what it says.
- **Clicks.** A LINK, BUTTON or CHECKBOX region sends `CLICK` with the next `seq`, the region's
  `target_node`, the point and the scroll position. Until its result arrives no other
  interaction is sent: the status strip says that the click was not sent. Address, Back,
  Forward, Reload and Stop stay available; a result after them does not end the loading state
  they started. The result is reported in the status strip: nothing changed, the page was
  updated, not done (STALE or REFUSED, with the reason), or no answer in time (FAILED); a
  navigation shows its document. SELECT regions and password fields are not acted on, and
  the status strip says so.
- **Text entry.** A text field opens the "Enter text" dialog, built in memory like the
  Connection dialog: a single-line `EDIT` with "Send and submit" (Enter; INPUT_TEXT with
  SUBMIT), "Send only" and Cancel, or a multi-line one (Enter is a line break) with Send and
  Cancel. Every opening shows "NOT ENCRYPTED" over the plaintext transport; a value sent
  TRUNCATED or LOSSY, or one with characters the ANSI code page lacks, adds the notice that
  sending replaces the whole value. The text is converted to windows-1252 without replacement;
  a character windows-1252 lacks, a line break in a single-line field, a tab or more than 1024
  bytes is refused with a message in the dialog. Password fields open nothing.
- **While the entry is open or waits.** The connection is read while the dialog is open.
  Another page load, the field's disappearance or change to a password field, and a
  disconnection close the dialog, or drop a confirmed entry that waits for a result, and a
  message box says that the text was not sent. A changed value or flags reopen the dialog with
  the new value and a notice (what was typed is discarded). A confirmed entry waits for an
  outstanding result and is then sent; a navigation request or Stop drops it. Nothing
  outstanding is sent again after a reconnection.
- **SAME_PAGE.** A refresh keeps the scroll position while it arrives; with `SCROLL_TO`
  RESTORE it keeps the position it had, clamped to the new document, and without it shows the top.
- **Logs.** `log_line` writes the query and fragment of every URL as their length (`?<12>`),
  the server's rule; the status texts it records are covered too. No entered text or field
  value is logged.
- **Memory.** The entry's buffers are one heap block of 10,268 bytes, allocated when a session
  enables INTERACTION. That block and an 8 KiB allowance for the dialog are added to O
  (IMAGES.md §4.5) whenever INTERACTION is offered, before the image budget is computed. A
  region record takes 28 bytes instead of 20 (`flags`, `target_node`). The interaction code
  adds about 8.5 KB of code, 4.9 KB of constant text and 4.5 KB of static data (the dialog
  template, the test-mode text) to the turbo-mmx executable.
- **Test mode.** `entry MODE [TEXT]` answers the next dialog (`send`, `submit`, `cancel`, or
  `open` to leave it to a document or the connection; `\n` is a line break) and logs which
  notices it showed; `result OUTCOME [notsubmitted]` checks the last result.
- **Host harness (`make netia`).** `tests/net_ia.c` runs the client's portable core (`caps.c`
  HELLO and session parameters, libsplitweb, `ia.c`, the view's hit test) as a TCP client of
  `server/browse.py` with the local test pages; `tests/run_net_ia.py` runs five scenarios: a
  password field, a check box refresh with RESTORE, a text that waits for a click's result and
  is sent with the new revision, SUBMIT navigating, multi-line text, a field changed, removed
  or masked by the page while the text waits, a navigation dropping it, the late recapture
  changing an open entry's field, STALE on a field changed by its focus, and NOT_SUBMITTED. It
  also checks that the server's log holds no typed text, value, or URL query. The windows,
  the dialog and Winsock are not exercised on the host.

## Memory

- Display tree: records in blocks allocated as the document grows, within the
  configured `doc_bytes_max` (D-066). If a block cannot be allocated, the client sends
  `OUT_OF_MEMORY` (§9.8), keeps what it stored and shows the document as incomplete.
- The document cost model is provisional and says nothing about real heap use (§9.8).
  Milestone 2.5d measures the client's actual bytes per cost unit on the reference sites,
  and the INI defaults for `document_budget` are derived from that measurement.
- No allocation proportional to page size beyond the display tree and the image cache.
- Downloads: about 2 KiB of static state (the cleaned name, the URL shown, three paths)
  and no heap allocation; a 100 MB transfer on the test machine left the heap and the
  committed memory unchanged (docs/BENCHMARKS.md).
- Test-mode and log storage is committed on use, outside the program heap (D-163, D-164): the
  script engine's workspace (95,340 bytes) from the script's start to exit, the 32 KiB log
  buffer while the log is open (`-l`, `-t`), and the `dibcheck`/`dibmap` workspaces (265,840
  bytes; 29,160 for the PAL8 check) while those commands run. An ordinary session has none;
  the `mem` command reports the test-mode blocks on their own line.
- Network buffers are static: 4 KiB of input (shared with fixture input), 8 KiB of
  output, 1 KiB for the name lookup and 2 KiB for a navigation waiting for the session,
  15 KiB in all. The system's socket buffers are not counted.
- With `keep_previous` (D-073), freeing the previous document is deferred until
  `END_DOCUMENT` of the next one, so the old page stays on screen while the new one
  arrives, and peak memory holds two documents. Without it (the 2 MiB profile), the old
  document is freed at `BEGIN_DOCUMENT` and the new one is drawn as it arrives. The INI
  defaults for `document_budget` take the setting into account.

## Input

- Hit testing walks interactive regions (§9.5) from the highest paint order. A region in
  a layer is tested in screen coordinates and converted back with the layer's formula.
- **Link cursor (D-095).** Over a region that can be acted on the cursor is a hand and the
  status strip describes it: "Link: " and the URL, a button, a check box, a text field (never
  its value); password fields and drop-down lists keep the arrow and say they are not
  supported (D-196). Elsewhere the arrow and the status text come back.
  The hand is the system's `IDC_HAND` (resource 32649) where `LoadCursor` finds it
  (Windows 98, 2000 and later); Windows 95 has none, and the client then makes its own
  32x32 monochrome hand with `CreateCursor` (destroyed at exit). The log names the one
  used. The cursor is set on `WM_SETCURSOR` from the same hit test as clicks. Hover is
  recomputed without a mouse move after scrolling, panning and a new document (a
  resize brings a new document), at the pointer's position (`GetCursorPos`,
  `WindowFromPoint`). Windows 95 has no `TrackMouseEvent`: while a link is hovered, a
  200 ms timer checks that the pointer is still over the viewport, and clears the hover
  when it is not. Hover is local only: nothing is sent to the server, and no CSS
  `:hover` effect is drawn.
- A click inside a REMOTE_CLICK region sends `CLICK` with the region's layer and the point
  in document space (§10.3), and with INTERACTION its `seq` and `target_node`; a TEXT_ENTRY
  region opens the text entry (above). A click elsewhere does nothing.
- The address bar is a native `EDIT` control. Enter sends `NAVIGATE`, with the text
  converted to windows-1252. The Back button sends `BACK`.
