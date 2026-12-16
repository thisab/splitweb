# Splitweb

**Browse the modern web from Windows 95/98/ME machines.**

Splitweb is an experimental distributed web browser. A modern Linux server runs Chromium,
which handles TLS, JavaScript, CSS and layout. A small native client on the legacy
machine receives a compact **display tree** and draws it with GDI. The tree holds
positioned text, boxes, images and link regions.

Unlike remote-framebuffer approaches (VNC, RDP, Browservice), Splitweb sends a
*description* of the page, not its pixels:
- **Native rendering:** text and boxes are drawn by the client with its own fonts.
- **Selective rasterization:** only what the client cannot draw is rendered by Chromium
  and sent as a bitmap: photographs, SVG, canvas, small icons, and characters outside
  the client's character set.
- **Local scrolling:** the whole page is held by the client, so scrolling needs no round
  trip to the server.

> **Status: experimental prototype, no binary release.**
> - The browsing server loads real websites, and the Windows client browses them over a
>   LAN. Browsing was tested on physical Windows 98 machines with protocol 0.3 (history).
> - **Protocol 0.4 is experimental** (JPEG and DEFLATE images, a two-level image cache). It is
>   the current version and carries no compatibility guarantee. All components in the tree
>   implement 0.4 only: the protocol document, vectors, reference client, libsplitweb, the
>   Win32 client (since C2f) and the browsing and synthetic servers (since C2g, step g3).
> - Validation limits: protocol 0.4 has run physically on two Windows 98 machines (Pentium MMX 233,
>   Pentium III 933), with scripted navigation of the five reference websites through the
>   browsing server (`docs/d/D8-VALIDATION.md`); free manual browsing awaits the operator's
>   acceptance (D8.7). On-screen pixels were read back only at 24 bpp (Pentium MMX 233) and
>   32 bpp (Pentium III); at 8 and 16 bpp the checks compare the client's own shadow copy.
>   Windows 95, 486-class hardware and 16 MiB of RAM are not physically validated. The
>   manual-net 0.3-B package is incompatible with the current servers.
> - Connections are not encrypted or authenticated (see "Deployment and security").
> - No binary release exists. The public release waits for checkpoint E (protocol 0.4);
>   see [`docs/RELEASING.md`](docs/RELEASING.md).

## Priorities and targets

Decisions [D-139](docs/DECISIONS.md) (priorities, performance target) and D-141 (fidelity
philosophy); details in [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) §2.5 and §3.
- Correctness, stability, responsiveness, speed and low memory use come before extra visual
  fidelity and bandwidth savings, provided meaningful visual information stays usable.
  JPEG decoders may trade fidelity for speed (D-145: no numerical bound in the protocol).
- Memory limits are hard.
- Expensive work moves to the server. Client computation is removed before it is
  accelerated.
- **Compatibility baseline (unchanged):** 486DX with x87, and the Windows 95/98 API set
  (D-064).
- **Performance target (future):** Pentium MMX and later. Original MMX for JPEG decoding
  (`JPEG=turbo-mmx`, D-149, D-152) with `s2` default and Strategy E memory management (D-153) is
  implemented and physically validated on the Pentium MMX 233 with a scalar 486DX/x87 fallback,
  and is the default build since D5 closure (D-154; `JPEG=turbo` and `JPEG=ijg` remain
  alternatives). Requiring MMX would be a separate decision.

## Project status at a glance

All components in the tree implement protocol 0.4 only (`docs/PROTOCOL.md`, "0.4
implementation status"): the protocol document, vectors, the Python reference,
libsplitweb, the Win32 client (since C2f) and the servers (since C2g, step g3). Protocol 0.3
remains in Git history; the frozen 0.3 copies were removed in C2g step g5. The categories
below are kept separate on purpose.

| Category | What | Evidence |
|---|---|---|
| **1. Implemented and physically validated** | Protocol 0.3 (history): the Win32 client 0.3 and the browsing server: navigation, text and bitmap rendering, local scrolling, 8-bit palette, coverage masks, the transport indicator. Protocol 0.4 (2026-12-11, one machine): the Win32 client's RAW image path, and DEFLATE and JPEG decoding to RGB555 and PAL8, against the 0.4 synthetic server | Runs on real Windows 98 machines; see "Tested hardware" |
| **2. Implemented and host-validated** | libsplitweb with protocol 0.4 (C2b to C2e); the Win32 client 0.4-A (C2f); the 0.4 servers: encoder candidates, quality steps and greyscale detection (g1), the planner (g2), the wire switch (g3), the network test scripts (g4), removal of the frozen 0.3 copies (g5) and the JPEG fidelity study (g6); the C2h refclient and libsplitweb placeholder checks; the 0.4 browsing server with real websites | Host tests; C2b to C2f and C2g g1 to g7 accepted; C2h (placeholder diagnostics, D-143, D-144) complete and accepted 2026-12-11; the browsing server has run with the 0.4 client on hardware only with local test pages (D1–D3), not with real websites |
| **3. Pending review or implementation** | C2i and later phases. D0–D5.3 and D-146 are accepted; **D5.4 implemented & P233-validated 2026-12-12 (D-156, awaiting review & independent licensing audit):** exact eager 512-box PAL8 inverse-colormap acceleration (`libsplitweb/src/sw_pal8_inverse.c` from `libjpeg-turbo 3.2.1` `jquant2.c`, `docs/d/D5.4-PAL8-INVESTIGATION.md` §7: `103.8–104.6 ms` once/session LUT init, `-4 KiB` heap, cold `img5` MMX `1,120.5 → 207.7 ms`, warm `Conv` `71.7 → 42.7–44.0 ms`, 24/24 paired P233 runs ok). **D7.1 implemented & P233-validated 2026-12-12 (D-158, accepted):** the memory controller no longer treats low free memory as pressure (capacity target plus qualified paging evidence, idle sampling; 94 D6 escalations replay with 0 reductions). **D6.1 implemented & P233-validated at 16, 24 and 8 bpp 2026-12-12 (D-159, D-160, accepted and closed):** on a native 5-6-5 display the client negotiates `RGB565` (cached repaint of stretched images 195–386 → 113–131 ms, accounting unchanged; `[images] PixelFormat=rgb555` fallback; self-tests at every display initialisation; a driver stretch quirk is compensated only where a start-up test detects it). At 24 bpp the RGB555 session is kept (measured: native-format matching does not remove the GDI stretch cost; RGB888 would add 25–50 % image memory); 8 bpp PAL8 regression-tested; 15 bpp is not offered by the test driver, 32 bpp is deferred to D8, Windows 95 is not validated. **D6.2 implemented, P233-validated at 8 and 16 bpp and independently reviewed 2026-12-12 (D-161, D-162, accepted and closed; D6 closed):** the server reduces classified photographs (SSIM_y ≥ 0.80, `--image-resize`, `auto` = `balanced` for `RGB565`, availability-only for `PAL8`/`RGB555`/`RGB888`; explicit `balanced` for PAL8 clients known to render indexed colour efficiently) so images the client could not hold are shown and decode, memory and server encoding cost less (first paint −25…−52 %, heap −48…−59 %). **Rest of D7 in progress (2026-12-13, [`docs/d/D7-INVESTIGATION.md`](docs/d/D7-INVESTIGATION.md)):** codec thresholds kept (E3); diagnostic and test-mode storage committed on use, image 1,159,168 → 741,376 bytes (D-163, D-164, accepted); the receive loop's confirmatory `recv` kept after measurement (D-165, accepted); libjpeg-turbo linked for 8-bit lossy decoding only, image 741,376 → 630,784 bytes, output unchanged (D-166, accepted). **E5 implemented and P233-validated at 24, 16 and 8 bpp 2026-12-13 (D-167):** stretched RGB555 images, and PAL8 images on 16 and 24 bpp displays, are built in software in small strips with a clip-independent mapping. Cached repaint is 1.6–2.2× faster at 16 bpp and 1.5–1.8× at 24 bpp, the image draw itself 2.4–4.2×. Native RGB565, 8 bpp palette displays, 1:1 draws and RGB888 keep the GDI path unchanged; the workspace is 11,264 bytes, allocated on first use. **Consolidated D7 review complete 2026-12-13 ([`docs/d/D7-CLOSURE.md`](docs/d/D7-CLOSURE.md), D-169):** no defect in production code, defaults unchanged. **D7 accepted and closed; D8 in progress ([`docs/d/D8-VALIDATION.md`](docs/d/D8-VALIDATION.md)):** the initial integrated-stability stage on the P233 at 8 bpp met its long-session, accounting, pressure-rule and reference-site criteria; swap-triggered memory pressure and automatic recovery were accepted on three genuine cycles across two sessions (low-memory hardware deferred to D8.4). D8.2 found and corrected a stale-notification defect: after Windows 98 reused a socket handle, a queued `FD_CLOSE` of the previous connection could close the new one; each connection attempt now has its own message numbers, reused only after a retirement marker comes back through the queue (D-171; 50 of 50 P233 reuse cycles clean). A human exploratory validation by the operator (D8.7, D-172) is a mandatory gate before release. See [checkpoint D](docs/d/D-READINESS.md) for remaining validation, including real websites, Windows 95, the 486 and low-memory hardware. | No binary release |
| **4. Future directions** | Incremental decoding (only after measurements), MMX acceleration, removal of redundant client work, other legacy platforms | Not started; no commitments |

Details for each category follow. The authoritative status is in
[`docs/ROADMAP.md`](docs/ROADMAP.md).

## How it works

```
        Internet (HTTPS, modern JS/CSS)
                         │
┌────────────────────────┴────────────────────────┐
│ Splitweb server (modern Linux machine)          │
│  Chromium (headless, sandboxed, over CDP)       │
│  Page → display tree conversion                 │
│  Bitmaps for what the client cannot draw        │
│  Network guard  ·  one Chromium per session     │
└────────────────────────┬────────────────────────┘
                         │  Splitweb protocol (binary, one TCP connection, LAN)
┌────────────────────────┴────────────────────────┐
│ Splitweb client (Windows 95/98/ME)              │
│  Retained display tree  ·  GDI renderer         │
│  Local scrolling  ·  native Win32 window        │
│  Winsock 1.1  ·  no external DLLs               │
└─────────────────────────────────────────────────┘
```

The **server is the authoritative source** of page state, including layout. The client
holds a derived representation, optimized for display and interaction.

| The server | The client |
|---|---|
| Fetches pages (all TLS), runs JavaScript, CSS and layout in Chromium | Never contacts websites; connects only to the Splitweb server |
| Converts the page to a display tree and rasterizes what the client cannot draw | Holds the tree, draws it with GDI, scrolls locally |
| Keeps the navigation history; follows redirects; guards against non-public addresses | Sends typed addresses, link clicks, Back, Forward, Reload, Stop, resizes |
| Decides how images are encoded (RAW, DEFLATE or JPEG) and which are kept | Decodes and caches images within its own memory budget |

New TLS versions, JavaScript APIs and CSS features are absorbed by the server. The client
binary does not need to change.

### Protocol and versioning

The protocol is platform-neutral and normative in [`docs/PROTOCOL.md`](docs/PROTOCOL.md).
While the major version is 0:
- the document describes one version, the current one (0.4, frozen 2026-12-09);
- every change to the wire format or to the meaning of a message increments the minor
  version;
- peers speak exactly one version and refuse any other at the preamble, with a message
  naming both versions (D-114).

Every protocol change starts in `docs/PROTOCOL.md` and the vectors in `protocol/vectors/`,
and only then goes into code. The frozen 0.3 copies used during the migration were removed
in C2g step g5 and remain in Git history. Native clients share the portable C89
library `libsplitweb` ([`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)).

### Images: encoded and decoded caches (protocol 0.4 design)

This is the design of [`docs/IMAGES.md`](docs/IMAGES.md). The client side is implemented
and validated on hardware for the decoding paths listed in section 1; the servers choose
RAW, DEFLATE or JPEG per image (policy in `docs/IMAGES.md` §11).
- **L2, encoded resources.** Images arrive as RAW, DEFLATE or JPEG data. The server
  manages the encoded resources exactly, within the client's advertised budget, and never
  frees what a paintable document needs.
- **L1, decoded copies.** A smaller client-local cache holds decoded images for drawing,
  evicted least recently used first. The encoded form stays in L2, so an evicted image can
  be decoded again.
- **Pre-pass before banded painting.** Before the band loop, a paint decodes the images it
  needs and pins them: nothing is decoded inside the band loop, and an image is decoded at
  most once per paint. A failed decode is sticky, and a retry after a memory failure waits
  for memory to be freed.
- **Placeholders.** An image that cannot be stored or decoded within the limits is shown
  as a visible placeholder ("Image too large", "Image cache full", "Image unavailable",
  "Image decoding failed"), not omitted silently.
- **Codecs.** JPEG for suitable colour images, DEFLATE (zlib 1.3.2 inflate subset) for
  lossless resources such as masks and icons, and RAW when compression does not help. JPEG
  decoding uses the libjpeg-turbo 3.2.1 decompression subset (8-bit lossy only, D-166) with run-time original-MMX
  routines and a scalar fallback (`JPEG=turbo-mmx`, the default since D5, D-154); scalar
  libjpeg-turbo (`JPEG=turbo`) and IJG libjpeg 9f (`JPEG=ijg`, the default until D5) are
  build-time alternatives. The codecs are vendored in `third_party/` and linked into
  libsplitweb and, since C2f, the Win32 client.

### Memory management principles

- Explicit budgets: the client's caches, decoder workspace, documents and buffers have
  stated limits, advertised to the server in the protocol.
- Checked arithmetic on every size computed from protocol data.
- Bounded allocations: nothing is allocated in full at start, and decoder allocations and
  execution are capped.
- Accounting before allocation: an image or document that does not fit is refused or
  replaced by a placeholder before memory is requested.
- Graceful allocation failure: it is reported and recovered from, never a crash.
- No default depends on swapping. In 0.4 both image caches share one budget: at most 30 %
  of physical RAM, and less when available memory, the client's other needs and a headroom
  left to the OS require it. The decoded copies use whatever the encoded resources leave
  free. Settings can only lower the computed values.
- The client library must survive malformed and hostile input. Malformed protocol data is
  distinguished from valid images that cannot be rendered because of local limits.

## 1. Implemented and physically validated

**Browsing** (server `server/browse.py` with the Win32 client, validated with protocol 0.3; the current 0.4 pair by scripted navigation of the five reference websites on the Pentium MMX 233 and the Pentium III 933, D8; free manual browsing acceptance pending, D8.7):
- Typed addresses, with or without `https://`; redirects are followed and the effective
  address is shown.
- Clickable links, with a hand cursor and the destination in the status strip.
- Back, Forward, Reload and Stop. The history is kept on the server.
- Error pages for addresses that cannot be loaded.
- Window resizing: the server lays the page out again at the new width.
- Text drawn natively with Arial, Times New Roman and Courier New, positioned from
  Chromium's layout. Characters outside windows-1252 are mapped to close equivalents, or
  sent as small glyph bitmaps.
- Images, inline SVG, canvas and small icons, sent as RAW, DEFLATE or JPEG within the
  client's image budget (the 0.3 validation covered RAW only). Images are shared by content, so revisits resend fewer bytes.
- Smooth local scrolling of long pages; an address with a `#fragment` opens at its target.

**Client** (`client-win32`, Windows 95+ API set):
- Address bar and navigation buttons, a connection settings dialog and connection error
  messages.
- A persistent status indicator for the unencrypted development transport.
- One pixel format: PAL8 at 256 colours (or under the smallest memory profile), with an
  identity palette declared to the server; RGB555 otherwise, including on 24- and 32-bit
  displays. Offering RGB888 there is planned, not implemented
  ([`docs/clients/win32.md`](docs/clients/win32.md)).
- Coverage masks (1- and 2-bit) drawn in any colour, validated against the reference
  renderer. The servers do not send masks yet, so no browsing session uses them
  (checkpoint 0.x-M3, not started).
- Downloads with a Save dialog and a progress window. These are tested with the synthetic
  server only; the browsing server does not offer downloads yet.

**Tested hardware.** Physical tests run on real machines and are listed in
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md). The 0.4 client was physically tested on
2026-12-11 on the Pentium MMX 233 only, through the synthetic server on an isolated LAN
(plaintext enabled at both ends): the RAW image path at 24 bits
(C2g report §15); DEFLATE and JPEG decoding to RGB555 at 24 bits, 0 decode failures (§16);
DEFLATE and JPEG decoding to PAL8 on an 8-bit palette display (§17), where the PAL8 pixels on
screen were **not verified** (no screen read-back on that display); and the controlled decoder
benchmark, 192 cases with all outputs identical to the host reference
([`docs/d/D-DECODER-BENCHMARK.md`](docs/d/D-DECODER-BENCHMARK.md)). In one client run a large JPEG
to PAL8 took about 1.3 s, during which painting waits. Responsiveness measurements belong to checkpoint D. Later validation (D8, `docs/d/D8-VALIDATION.md`) added
long sessions, accounting and reference websites on the Pentium MMX 233, the Pentium III 933 with protocol 0.4, and the
Pentium MMX 233 with 32 MiB of physical RAM, and, on the host, isolation of four concurrent server sessions (D8.5). A
measured reassessment of the image-resizing defaults on the Pentium MMX 233 kept them unchanged (D8.6, D-184).

| Machine | Operating system | Role |
|---|---|---|
| Pentium MMX 233, 64 MB (also run with 32 MB) | Windows 98 (a reduced "Lite" build) | primary performance reference; 24 and 16 bits and 256 colours |
| Pentium III 933 MHz, 512 MB | Windows 98 SE | functional reference; client milestones and manual browsing acceptance |

- A Windows 98 run does **not** establish Windows 95, Windows ME, 486DX-class CPU,
  16-bit-runtime or low-memory compatibility. None of these has been tested, except that the Pentium MMX 233 has run the
  validation workloads with 32 MiB of physical RAM at 800x600 and 8, 16 and 24 bpp (full browsing with a reduced image
  budget; `docs/d/D8-VALIDATION.md` §8.3.12). 16 MiB is physically unvalidated: deferred, not failed and not declared
  unsupported (D-181).
- For those targets, compatibility is checked statically: imports are on the Windows 95
  API list and instructions are within the 486 and 387 sets (`make check` in
  `client-win32`). That is not a test on the real system.
- Windows 98 Lite is not counted as Windows 95 verification.
- Support claims keep their evidence apart: *physically validated* (named machine, system, driver and mode),
  *OS-limited physical* (the OS limits usable RAM; installed RAM stated), *forced-scalar* (the scalar decoder forced on a
  CPU that has MMX; not a non-MMX processor), *static compatibility check*, *intended compatibility target* and
  *untested*. Windows 95 and the 486DX with x87 are intended targets with static checks only: no functional or
  performance validation exists, and none is claimed (D-177). In short, three levels (D-181): *physically demonstrated*
  (the machines and modes listed here), *static verification* (Windows 95 imports, the 486/387 instruction set, the
  forced-scalar decoder) and *architectural compatibility* (Windows 95 and ME, 486 and non-MMX CPUs, 16 MiB: intended,
  not run). The missing physical validation of these targets is documented and is not a release blocker.

### Display requirements

Splitweb requires a functional graphics driver that provides at least an 8-bit, 256-colour display mode and the GDI
operations the renderer uses (device-independent bitmaps and sections, stretched and unstretched bitmap transfers, and
palettes on 8-bit displays). Hardware acceleration is not required, provided that the driver performs those operations
correctly (D-168; classes as refined by D-169).

| Class | Configurations |
|---|---|
| Intended | a functional driver with at least 256 colours (8, 15, 16, 24 or 32 bpp) and the GDI operations above, at 640x480 or more (the minimum supported resolution will be set by D8 usability and rendering validation, not assumed) |
| Physically validated | 1024x768 at 8 bpp (256-colour palette), 16 bpp (5-6-5) and 24 bpp, Pentium MMX 233 with Windows 98 Lite and its driver; 800x600 and 640x480 at 8 and 16 bpp on the same machine (automated checks; manual visual acceptance pending, D-176); 800x600 at 8, 16 and 24 bpp on the same machine with 32 MiB of physical RAM (D-181); 1280x1024 at 32 bpp (GDI path), 16 bpp (5-6-5, software stretch eligible) and 8 bpp (256-colour palette), Pentium III 933 with Windows 98 SE and its driver (one adapter; no 15 bpp mode offered) |
| Untested | the rest of the intended scope: 15 and 24 bpp on the P3 (its driver offers neither), 15 bpp anywhere; other drivers, graphics cards and 32-bpp adapters; resolutions other than those listed above, down to 640x480; Windows 95 and ME; 486-class processors |
| Unsupported | the generic Windows Standard VGA driver in 16-colour mode, and any display with fewer than 256 colours; resolutions below 640x480 |

In the automated checks, displayed pixels were read back from the screen only at 24 bpp (Pentium MMX 233) and 32 bpp
(Pentium III 933); at 8 and 16 bpp the drivers do not allow it, and the checks compare the client's shadow copy of the
window, which is not a reading of the screen.

Unsupported configurations are outside the testing and compatibility scope. The client detects a display with fewer
than 256 colours or smaller than 640x480 at start-up and warns about it, saying what to change in Control Panel,
Display. It keeps running and shows "Unsupported display" beside the status strip until a supported mode returns, but
such a mode remains unsupported (D-174).

**Decoder benchmark (accepted).** One Pentium MMX 233 (64 MB, Windows 98), 192 cases, all
outputs identical to the host reference, no allocator errors
([`docs/d/D-DECODER-BENCHMARK.md`](docs/d/D-DECODER-BENCHMARK.md)). At 640x480: RAW row copy
about 14 ms (RGB555); DEFLATE 0.07 to 0.2 s; JPEG 4:2:0 about 0.33 to 0.37 s to RGB555 and up
to 0.71 s to PAL8. Decoding to the 8-bit palette in that baseline cost about 59 us per distinct colour, because
the colour table was rebuilt for each decode.

D2 was accepted on 2026-12-11. On the P233, the controlled 6-decode synthetic halftone
benchmark fell from 6,584 ms to 2,644 ms (2.49×) with persistent lazy mapping. On the fixed
stand-in palette, the static 32 KiB LUT reduced cold step 0 from 1,321 ms to 312 ms (4.24×)
and the 6-decode sequence from 2,641 ms to 1,393 ms (1.90×), both against persistent lazy mapping.
In the end-to-end `D1.TXT` run with the realized Win98 session palette, total JPEG time fell
from 4,944 ms to 4,070 ms. Peak decoder workspace `W` fell by 36,880 B, with 36,872 B charged
separately to session heap and 33,536 B of static palette and LUT data linked into the executable.
All eight CRCs matched. [D2 report](docs/d/D2-PAL8-MAPPING.md)

A greyscale JPEG of a greyscale image decodes in about 39 to 48% of the colour 4:2:0 time
in the decoder test tool.

D3 physical validation on the Pentium MMX 233 (2026-12-11, [`docs/d/D3-LIBJPEG-TURBO.md`](docs/d/D3-LIBJPEG-TURBO.md),
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md)) compared scalar libjpeg-turbo 3.2.1 against IJG 9f
in paired AB/BA runs: turbo is 1.27–1.34× faster on 4:2:0, 1.09–1.19× on 4:2:2, 0.97–1.00×
on 4:4:4, and 0.91–0.96× on greyscale, with peak decoder workspace `W` reduced to 43,344 B
at 640×480 4:2:0 (from 50,896 B). Static `SPLITWEB.EXE` size grows by +195,584 B (565,760 B
turbo vs 370,176 B IJG); Win98 demand-paged image residency and page faults remain unmeasured
(`VirtualQuery` committed private 2,236 → 2,940 KiB does not measure them). In the
browsing-server smoke run on P233/Win98 Lite against local test pages, 5/5 decoded-buffer CRCs
matched and D-146 placeholder rendering was physically verified. IJG 9f stays default until D5;
these P233 results do not extrapolate to other processors (486, K6, Pentium III) or OSes
(Windows 95), and first-decode PAL8 lazy-fill cost (~73–75 ms at 640×480 4:2:0) plus the
unexplained ~920 ms client-context excess remain separate open issues.

D4 (`JPEG=turbo-mmx`, [`docs/d/D4-MMX.md`](docs/d/D4-MMX.md), D-149; implementation, host validation and isolated P233 benchmark accepted; awaiting final acceptance)
adds libjpeg-turbo's original-MMX decoder routines, chosen per decode after a CPUID MMX check, with
scalar fallback (`[images] JpegMmx = 0` forces scalar). Output equals the scalar build exactly on
all fixtures and benchmark streams. On the Pentium MMX 233 (2026-12-11) MMX decoding was 2.14–2.46×
faster than forced scalar on colour and 1.61–1.63× on greyscale (2.16× over 12 streams; 640×480
4:2:0 RGB555 244.8 → 99.6 ms against 331.9 ms for IJG 9f), with `W` peaks at most 1,200 B higher.
`SPLITWEB.EXE` is 519,680 B (−47,104 B against `turbo`; the scalar `turbo` build links an unused
64 KiB encoder table, a future footprint optimisation). Two production-client smoke jobs ran with
MMX selected but decoded no image (insufficient available memory, tier 0, both times), so MMX
decoding inside the production client on hardware is not shown; processors without MMX,
Windows 95 and the early-486 no-CPUID path have not been run. IJG 9f stays default until D5.

**Performance (historical, protocol 0.3).** Measured figures are from single runs and are in
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) with their methods. The following 0.3 measurements
have not been repeated with 0.4: on the Pentium III a full repaint of a long Wikipedia article
takes a few milliseconds, the client uses about 1.7 to 3.2 MB while browsing, and each
session's Chromium on the server uses about 300 to 600 MB.

## 2. Implemented and host-validated (libsplitweb and servers, protocol 0.4)

Host-validated; the parts the Win32 client links (since C2f) are also exercised on hardware as
listed in section 1. The server side is in section 3.

| Checkpoint | Content | Status |
|---|---|---|
| C2a | 0.4 vectors and the Python reference decoder | host-validated |
| C2b | wire decoding and session checks | accepted |
| C2c | vendored zlib 1.3.2 inflate and IJG libjpeg 9f decompression subsets | accepted |
| C2d | codec adapters with decoder workspace accounting ([`docs/c2/C2D-CODEC-INTEGRATION.md`](docs/c2/C2D-CODEC-INTEGRATION.md)) | accepted |
| C2e | image store, L1 cache, paint API with pre-pass and pins, sticky failure, retry rule, host paint harness ([`docs/c2/C2E-IMAGE-STORE.md`](docs/c2/C2E-IMAGE-STORE.md)) | formally accepted 2026-12-09 |

Host validation uses GCC, Clang, AddressSanitizer and UBSan, a big-endian s390x build
under emulation, differential testing against the Python reference client (`refclient`),
and an OpenWatcom build with the 486/387 compiler target. JPEG decoding against an
independent decoder has a documented tolerance, still open for subsampled images until the
real-photograph study. Checkpoint C2b has its own record in
[`docs/c2/C2B-REFERENCE-TRACKING.md`](docs/c2/C2B-REFERENCE-TRACKING.md).

## 3. Protocol 0.4: server migration and what remains

- **C2f, Win32 integration:** budget computation, paint pre-pass, placeholder drawing, a
  swap guard. Accepted 2026-12-10
  ([`docs/c2/C2F-WIN32-INTEGRATION.md`](docs/c2/C2F-WIN32-INTEGRATION.md), D-135, D-136).
- **C2g, server migration:** g1 encoder candidates, quality steps and greyscale detection;
  g2 the planner that keeps encoded resources within the client's budget; g3 the wire switch
  of the browsing and synthetic servers to 0.4; g4 the network test scripts; g5 removal of
  the frozen 0.3 copies; g6 the JPEG fidelity study on real photographs
  ([`docs/c2/C2G-JPEG-STUDY.md`](docs/c2/C2G-JPEG-STUDY.md), 32 CC0 or public-domain photographs):
  all accepted. Its fidelity criteria are an experimental reference (D-145); no normative thresholds have been
  adopted. g7 (documentation and status) is done: C2g is complete and accepted. The servers use JPEG through
  Pillow's bundled libjpeg-turbo and DEFLATE through zlib. See
  [`docs/c2/C2G-SERVER-MIGRATION.md`](docs/c2/C2G-SERVER-MIGRATION.md).
- C2h ([`docs/c2/C2H-PLAN.md`](docs/c2/C2H-PLAN.md)), placeholder diagnostics and tests of
  every placeholder reason, is complete and accepted (2026-12-11, host-only). The JPEG
  fidelity normative review is closed by D-145 (2026-12-11,
  [`docs/d/D-JPEG-FIDELITY-REVIEW.md`](docs/d/D-JPEG-FIDELITY-REVIEW.md)): `PROTOCOL.md` §4.6.4
  sets no numerical bound. Not started:
  further differential tests and fuzzing (C2i), integration regression (C2j), a final security review (C2k), then
  checkpoints D (integration and physical test preparation) and E (physical validation,
  package and release).

A client built from the current tree speaks the same protocol as the current servers. On the
host, the network scripts are checked against the synthetic server, and the browsing server is
tested with Chromium against local test pages; local fixture mode works. On hardware (Pentium
MMX 233 / Windows 98 Lite), the 0.4 client and the browsing server have run together only
against local test pages (D1–D4), not real websites. Protocol 0.3
and 0.4 peers refuse each other at the preamble, so an older 0.3 client or package does not
work with the current servers. No released binary exists.

## 4. Future research directions

Investigations only; none is implemented, scheduled or promised
([`docs/ROADMAP.md`](docs/ROADMAP.md), "Deferred"; the checkpoint D plan is
[`docs/d/D-READINESS.md`](docs/d/D-READINESS.md), its candidate list
[`docs/d/D-PLANNING-NOTES.md`](docs/d/D-PLANNING-NOTES.md) §6.5):
- MMX acceleration with run-time dispatch and scalar reference paths;
- open-source reuse first, with libjpeg-turbo as the primary candidate
  ([`docs/d/D-UPSTREAM-REUSE.md`](docs/d/D-UPSTREAM-REUSE.md));
- removing redundant work: greyscale JPEG for achromatic
  images and server-side resizing (D6, expected future gains, not started; persistent/static PAL8
  colour mapping was accepted in D2 on 2026-12-11, `docs/d/D2-PAL8-MAPPING.md`);
- asynchronous or incremental decoding, proposed only after measurements;
- server-side mask extraction (0.x-M3);
- other legacy platforms: dedicated Windows 3.11 clients (386/486-class) and DOS clients for
  earlier hardware, possibly over serial, are possible research directions, not commitments.
  The protocol and libsplitweb are designed to allow them.

## Limitations

- No forms or form controls beyond the address bar. Clicks on buttons and scripts do
  nothing. No JavaScript runs on the client.
- No dynamic updates: a page is captured once after loading, and again after a resize.
- CSS background images, gradients, rounded corners and shadows are not drawn. Frames
  (`<iframe>`) are not shown. Fixed elements stay fixed only where the server can keep them
  so safely (D-202); sticky elements scroll with the page. No `:hover`.
- The server does not know the client's scroll position: lazily loaded and virtualized
  content can be incomplete. Restoring the position on Back is not implemented.
- Large pages are limited by the client's document and image budgets; images over the
  budget are shown as placeholders by the 0.4 client.
- 8-bit palette support (checkpoint 2.5e): colours are exact in the foreground; while
  another application's palette is active the client draws with nearest colours and
  restores the exact ones when activated. Manual browsing acceptance is pending
  ([`docs/RUNNING.md`](docs/RUNNING.md) §6).

## Deployment and security

Decisions: D-140 (deployment model), D-142 (normative transport text); see also the note at the top of
[`docs/SECURITY.md`](docs/SECURITY.md).
- **Trusted LAN.** The primary deployment is a trusted LAN isolated by its operator.
- **No transport protection today.** The client-server connection is plaintext TCP,
  enabled explicitly at both ends (`--plaintext`). It is **not encrypted or
  authenticated**. On a trusted LAN this is acceptable and not by itself a release blocker
  (D-140). Transport protection (TLS, Noise, PSK) is a deferred investigation; no
  cryptography is implemented.
- Do not expose the server or client to untrusted networks, and avoid sensitive
  credentials.
- Transport encryption would not make an unpatched legacy operating system safe.
- [`docs/PROTOCOL.md`](docs/PROTOCOL.md) §6.1 defines plaintext on a trusted network as the
  channel of this version (D-142).
- The server fetches websites over HTTPS through Chromium, which always runs sandboxed, with a
  temporary profile per session. The legacy machine never talks to the internet directly.
- The server binds to `127.0.0.1` unless `--host` is given.
- A network guard refuses pages and requests to loopback, private and other non-public
  addresses.

## Building and running

Full instructions, including troubleshooting and a manual test procedure, are in
[`docs/RUNNING.md`](docs/RUNNING.md).

**Server** (Linux; tested on Ubuntu), needs:
- Python 3.11+;
- Playwright with its Chromium headless shell;
- the Liberation fonts (`fonts-liberation`).

```
python3 -m venv .venv
.venv/bin/pip install -r server/requirements.txt
.venv/bin/python -m playwright install chromium-headless-shell
.venv/bin/python server/browse.py --plaintext --host <server-address>
```

- `<server-address>` stands for the server's address on your LAN. Without `--host` the
  server listens on `127.0.0.1` only.
- The default port is 8091 (`--port`). Other options: `--max-sessions`, `--load-timeout`,
  `--page-deadline`, `--offer-timeout`; see `server/browse.py --help`.
- Chromium always runs with its sandbox. On Ubuntu 23.10 and later this needs a one-time
  AppArmor profile, installed by an administrator ([`docs/RUNNING.md`](docs/RUNNING.md)
  §5.2). The server checks the sandbox at startup and refuses to run without it.
- A synthetic test server with built-in pages, which needs no Chromium:
  `python3 tools/synthetic/server.py --plaintext`.

**Client** (Windows 95/98/ME), built on Linux with OpenWatcom v2:

```
cd client-win32
WATCOM=$WATCOM PATH=$WATCOM/binl64:$PATH make
WATCOM=$WATCOM PATH=$WATCOM/binl64:$PATH make check
```

- `$WATCOM` is the OpenWatcom install directory. `make` builds `build/SPLITWEB.EXE`.
  `make check` runs the host tests and checks that the executable imports only Windows 95
  functions and uses only 486/387 instructions.
- Copy `SPLITWEB.EXE` to the Windows machine and set the server's address and port in
  `[network]` of `SPLITWEB.INI`, or in the client's **Settings, Connection** dialog.
- Then type an address, for example `en.wikipedia.org/wiki/Intel_80486`.

The client connects only to the Splitweb server, never to websites.

## Testing and validation

| What | Command (from the repository root unless noted) |
|---|---|
| Protocol vectors and the reference decoder | `python3 -m unittest discover -s refclient/tests` |
| Server | `cd server && ../.venv/bin/python -m unittest discover -s tests -t .` |
| libsplitweb, GCC (strict C89, warnings as errors) | `cd libsplitweb && make test` |
| libsplitweb, Clang | `make clang` |
| libsplitweb, ASan and UBSan | `make sanitize` |
| libsplitweb against the Python reference | `make differential` |
| libsplitweb, big-endian s390x under emulation | `make s390x-run` |
| libsplitweb, OpenWatcom (`WATCOM` set) | `make watcom` |
| Win32 client host tests and executable checks | `cd client-win32 && make check` |

The `make` targets of libsplitweb run in `libsplitweb/`. Besides the unit tests, the suite
covers every protocol vector fed whole, byte by byte and in random chunkings, truncation,
injected allocation failures, and synthetic malformed streams. `make fuzz` builds a
libFuzzer target. Physical-hardware runs are recorded in
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md). The 486/387 instruction check shows what the
compiler emitted; it is not a test on a 486.

## Documentation

| Document | Contents |
|---|---|
| [`docs/RUNNING.md`](docs/RUNNING.md) | starting the servers, client settings, manual tests |
| [`docs/CLIENT-CONFIGURATION.md`](docs/CLIENT-CONFIGURATION.md) | authoritative `SPLITWEB.INI` and client startup flag reference (update in same commit as INI changes) |
| [`docs/d/D7.1-MEMORY-CONTROLLER.md`](docs/d/D7.1-MEMORY-CONTROLLER.md) | D7.1 memory-pressure controller correction: D6 failure diagnosis, review, specification, host and P233 results (`D-158`, accepted) |
| [`docs/d/D7-INVESTIGATION.md`](docs/d/D7-INVESTIGATION.md) | D7 system-level investigation: receive path, codec policy, RAW, executable residency, software stretching (E1-E6; `D-163` to `D-167`) |
| [`docs/d/D7-CLOSURE.md`](docs/d/D7-CLOSURE.md) | D7 consolidated review: findings, footprint, performance, coverage, release gates and the prioritised D8 plan (`D-169`, `D-170`) |
| [`docs/d/D8-VALIDATION.md`](docs/d/D8-VALIDATION.md) | D8 integrated validation: gates, acceptance criteria, hardware dependencies, stage results |
| [`docs/d/D6.1-NATIVE-RENDERING.md`](docs/d/D6.1-NATIVE-RENDERING.md) | D6.1 native display-format image rendering: candidates, the odd-column driver defect, correctness, the 24 bpp study, the 8 bpp regression and P233 results (`D-159`, `D-160`, pending final acceptance) |
| [`docs/d/D6.2-ADAPTIVE-RESIZING.md`](docs/d/D6.2-ADAPTIVE-RESIZING.md) | D6.2 adaptive server-side image resolution: classification, fidelity floor, availability and performance policies, `--image-resize`, server cost, P233 results and the review (`D-161`, `D-162`, accepted and closed) |
| [`docs/d/D5.4-PAL8-INVESTIGATION.md`](docs/d/D5.4-PAL8-INVESTIGATION.md) | D5.4 library-first PAL8 inverse-colormap acceleration (`jquant2.c`), server offload study & P233 results (`D-156`, pending review) |
| [`docs/d/D5.3-TIMING-ATTRIBUTION.md`](docs/d/D5.3-TIMING-ATTRIBUTION.md) | D5.3 P233 phase-level timing attribution and 8 vs 16 bpp comparison (accepted 2026-12-12) |
| [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) | client architecture and libsplitweb |
| [`docs/PROTOCOL.md`](docs/PROTOCOL.md) | the normative protocol (0.4) |
| [`docs/IMAGES.md`](docs/IMAGES.md) | two-level cache, memory budget, codecs and encoding policy |
| [`docs/c2/`](docs/c2/) | checkpoint C2 plans: [reference tracking](docs/c2/C2B-REFERENCE-TRACKING.md), [codec integration](docs/c2/C2D-CODEC-INTEGRATION.md), [image store](docs/c2/C2E-IMAGE-STORE.md), [Win32 integration](docs/c2/C2F-WIN32-INTEGRATION.md) (accepted) |
| [`docs/SECURITY.md`](docs/SECURITY.md) | deployment model and transport security |
| [`docs/d/D-DECODER-BENCHMARK.md`](docs/d/D-DECODER-BENCHMARK.md) | accepted Pentium MMX 233 decoder benchmark |
| [`docs/d/D2-PAL8-MAPPING.md`](docs/d/D2-PAL8-MAPPING.md) | D2 PAL8 JPEG colour-mapping optimization (accepted 2026-12-11) |
| [`docs/d/D3-LIBJPEG-TURBO.md`](docs/d/D3-LIBJPEG-TURBO.md) | D3 scalar JPEG build options, workspace measurements and validation |
| [`docs/d/D4-MMX.md`](docs/d/D4-MMX.md) | D4 original-MMX JPEG build option (`JPEG=turbo-mmx`), ISA verification and P233 results (awaiting final acceptance) |
| [`docs/d/D-UPSTREAM-REUSE.md`](docs/d/D-UPSTREAM-REUSE.md) | open-source reuse research (libjpeg-turbo), floating-point audit |
| [`docs/c2/C2H-PLAN.md`](docs/c2/C2H-PLAN.md) | plan and record of C2h (complete, accepted 2026-12-11) |
| [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) | measurements and physical test results |
| [`docs/ROADMAP.md`](docs/ROADMAP.md) | milestones, status and what comes next |
| [`docs/DECISIONS.md`](docs/DECISIONS.md) | design decisions and their rationale |
| [`docs/RELEASING.md`](docs/RELEASING.md) | binary release checklist; no release exists |
| [`docs/clients/win32.md`](docs/clients/win32.md) | the Windows client's platform profile |
| [`docs/IMPLEMENTING_A_CLIENT.md`](docs/IMPLEMENTING_A_CLIENT.md) | writing a client for another platform |
| [`THIRD_PARTY.md`](THIRD_PARTY.md) | components, versions and licenses |

**Repository layout:**
- `docs/`: documentation;
- `protocol/`: test vectors (0.4);
- `server/`: browsing server;
- `refclient/`: Python reference decoder;
- `libsplitweb/`: portable C89 protocol library;
- `third_party/`: vendored zlib, IJG libjpeg 9f and libjpeg-turbo 3.2.1 decoder subsets;
- `client-win32/`: Windows client;
- `tools/`: synthetic server and checker;
- `spikes/`: experiments.

## Licensing

Splitweb's own original source code and documentation are released under the
[MIT License](LICENSE). The MIT License does not cover every file of the repository:

- vendored third-party code under `third_party/` keeps its upstream licence (zlib: Zlib;
  IJG libjpeg 9f: IJG; libjpeg-turbo: IJG for the libjpeg API code, Zlib for the SIMD
  source), including the local configuration headers derived from it;
- derived modules adapted from third-party code keep the upstream licence: today
  `libsplitweb/src/sw_pal8_inverse.c` (from libjpeg-turbo's `jquant2.c`, IJG License);
- dependencies and tools that are not part of the repository have their own terms.

[`THIRD_PARTY.md`](THIRD_PARTY.md) is the inventory. [`REUSE.toml`](REUSE.toml), the files'
own SPDX headers and [`LICENSES/`](LICENSES) give the same information in machine-readable
form ([REUSE Specification 3.3](https://reuse.software/spec-3.3/)). Contribution and
source-reuse rules: [`CONTRIBUTING.md`](CONTRIBUTING.md).

Windows binaries of the client contain the unmodified Open Watcom C runtime, which remains
under the Sybase Open Watcom Public License 1.0; its source is available at the pinned upstream
revision recorded in [`THIRD_PARTY.md`](THIRD_PARTY.md) and in the client's notice (Help,
About). Details: `THIRD_PARTY.md` and D-132 (technical interpretation, not legal advice). No
public binary release exists yet; one is planned after checkpoint E (protocol 0.4), following
[`docs/RELEASING.md`](docs/RELEASING.md).
