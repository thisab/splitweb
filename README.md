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
>   LAN. This has been tested on physical Windows 98 machines (protocol 0.3).
> - Protocol 0.4 (JPEG and DEFLATE images, a two-level image cache) is implemented and
>   validated on the host in the portable library. The Windows client uses it since C2f
>   (C2f complete, accepted 2026-12-10; host-validated only; hardware validation and
>   network runs are pending); the servers do not use it yet (C2g).
> - Connections are not encrypted or authenticated (see "Security"). Use Splitweb only
>   on an isolated test network.
> - No binary release exists. The public release waits for checkpoint E (protocol 0.4);
>   see [`docs/RELEASING.md`](docs/RELEASING.md).

## Project status at a glance

The project is in a mixed-version state: the servers speak protocol 0.3, while the Win32
client (since C2f), the protocol document, the vectors, the Python reference and libsplitweb
are at 0.4 (`docs/PROTOCOL.md`, "0.4 implementation status"). The four categories below are kept
separate on purpose.

| Category | What | Evidence |
|---|---|---|
| **1. Implemented and physically validated** | The Win32 client 0.3 (frozen executable; it linked `libsplitweb/v03`) and the browsing server, protocol 0.3: navigation, text and bitmap rendering, local scrolling, 8-bit palette, coverage masks, the transport indicator | Runs on real Windows 98 machines; see "Tested hardware" |
| **2. Implemented and host-validated** | libsplitweb with protocol 0.4: wire decoding and session checks (C2b), vendored zlib and libjpeg decoders (C2c), codec adapters with workspace accounting (C2d), image store, L1 cache and paint API (C2e); the Win32 client on protocol 0.4 (C2f, client 0.4-A): DEFLATE and JPEG decoding, image budget from the machine's memory, placeholders, reports | Host tests only; C2b to C2f accepted (C2f on 2026-12-10) |
| **3. Protocol 0.4, awaiting integration** | Hardware validation of the 0.4 client (D, not authorized yet) and server codec choice and encoding policy (C2g, not started) | JPEG and DEFLATE images do **not** work end to end, the 0.4 client cannot connect to the 0.3 servers, and nothing is in a binary release |
| **4. Future directions** | JPEG fidelity study on real photographs, incremental decoding (only after measurements), MMX drawing, other legacy platforms | Not started; no commitments |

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
| Decides how images are encoded and which are kept (0.4 design, not implemented) | Decodes and caches images within its own memory budget |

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
and only then goes into code. Frozen 0.3 copies (`refclient/v03`, `protocol/vectors-0.3`,
`libsplitweb/v03`) are used by the servers and `tools/synthetic` until
checkpoint C2 completes; they are then removed. Native clients share the portable C89
library `libsplitweb` ([`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)).

### Images: encoded and decoded caches (protocol 0.4 design)

This is the design of [`docs/IMAGES.md`](docs/IMAGES.md). The client side is implemented
and host-validated in libsplitweb and in the Win32 client (not on hardware); the server side is not implemented.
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
- **Codecs.** JPEG (IJG libjpeg 9f decompression subset) for suitable colour images,
  DEFLATE (zlib 1.3.2 inflate subset) for lossless resources such as masks and icons, and
  RAW when compression does not help. The codecs are vendored in `third_party/` and linked
  into libsplitweb and, since C2f, the Win32 client.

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

**Browsing** (server `server/browse.py` with the Win32 client, protocol 0.3):
- Typed addresses, with or without `https://`; redirects are followed and the effective
  address is shown.
- Clickable links, with a hand cursor and the destination in the status strip.
- Back, Forward, Reload and Stop. The history is kept on the server.
- Error pages for addresses that cannot be loaded.
- Window resizing: the server lays the page out again at the new width.
- Text drawn natively with Arial, Times New Roman and Courier New, positioned from
  Chromium's layout. Characters outside windows-1252 are mapped to close equivalents, or
  sent as small glyph bitmaps.
- Images, inline SVG, canvas and small icons, sent as RAW bitmaps within the client's
  image budget. Images are shared by content, so revisits resend fewer bytes.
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
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md).

| Machine | Operating system | Role |
|---|---|---|
| Pentium MMX 233, 64 MB | Windows 98 (a reduced "Lite" build) | primary performance reference; 24 and 16 bits and 256 colours |
| Pentium III 933 MHz, 512 MB | Windows 98 SE | functional reference; client milestones and manual browsing acceptance |

- A Windows 98 run does **not** establish Windows 95, Windows ME, 486DX-class CPU,
  16-bit-runtime or low-memory compatibility. None of these has been tested.
- For those targets, compatibility is checked statically: imports are on the Windows 95
  API list and instructions are within the 486 and 387 sets (`make check` in
  `client-win32`). That is not a test on the real system.
- Windows 98 Lite is not counted as Windows 95 verification.

**Performance.** Measured figures are from single runs and are in
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) with their methods. As an indication, on the
Pentium III a full repaint of a long Wikipedia article takes a few milliseconds, the
client uses about 1.7 to 3.2 MB while browsing, and each session's Chromium on the server
uses about 300 to 600 MB.

## 2. Implemented and host-validated (libsplitweb, protocol 0.4)

Host-validated only; none of this has run on a physical machine. The Win32 client links it since
C2f (see section 3).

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

## 3. Protocol 0.4 awaiting Win32 and server integration

- **C2f, Win32 integration:** budget computation, paint pre-pass, placeholder drawing, a
  swap guard. Complete and accepted 2026-12-10, host-validated only (`make check`, `make fixturecheck`);
  hardware validation (checkpoint D, separate authorization) and network runs (C2g) are pending
  ([`docs/c2/C2F-WIN32-INTEGRATION.md`](docs/c2/C2F-WIN32-INTEGRATION.md), D-135, D-136).
- **C2g, server:** codec choice, JPEG quality steps, the planner that keeps encoded
  resources within the client's budget, and image placeholders. Not started.
- Later phases: placeholders in the reference client (C2h), further differential tests and
  fuzzing (C2i), integration regression (C2j), a final security review (C2k), then
  checkpoints D (integration and physical test preparation) and E (physical validation,
  package and release).

Until these are done, **JPEG and DEFLATE images are not available end to end**, the servers
send and expect protocol 0.3, and no released binary contains them. The 0.4 Win32 client and
the 0.3 servers refuse each other at the preamble; the client runs local fixtures only until
C2g.

## 4. Future research directions

Nothing here is scheduled or promised ([`docs/ROADMAP.md`](docs/ROADMAP.md), "Deferred"):
- a real-photograph JPEG fidelity study (planned with C2g);
- asynchronous or incremental decoding, proposed only after measurements;
- MMX acceleration of drawing, as an optional run-time path with the 486 path as
  baseline;
- server-side mask extraction (0.x-M3);
- other legacy platforms (DOS, Windows 3.1): the protocol and libsplitweb are designed to
  allow them, but they are not being implemented.

## Limitations

- No forms or form controls beyond the address bar. Clicks on buttons and scripts do
  nothing. No JavaScript runs on the client.
- No dynamic updates: a page is captured once after loading, and again after a resize.
- CSS background images, gradients, rounded corners and shadows are not drawn. Frames
  (`<iframe>`) are not shown. Fixed and sticky layers are not kept fixed. No `:hover`.
- The server does not know the client's scroll position: lazily loaded and virtualized
  content can be incomplete. Restoring the position on Back is not implemented.
- Large pages are limited by the client's document and image budgets; images over the
  budget may be left blank until the 0.4 placeholders reach the client.
- 8-bit palette support (checkpoint 2.5e): colours are exact in the foreground; while
  another application's palette is active the client draws with nearest colours and
  restores the exact ones when activated. Manual browsing acceptance is pending
  ([`docs/RUNNING.md`](docs/RUNNING.md) §6).

## Security

- **Development plaintext only.** The only channel today has **no encryption and no
  authentication**, and must be enabled at both ends (`--plaintext`).
  - Use it only on an isolated test network.
  - Never use it for accounts, passwords or sensitive data.
- Production connections are designed to use an authenticated, encrypted channel with
  mutual authentication and a separate, revocable pre-shared key per client
  ([`docs/SECURITY.md`](docs/SECURITY.md)). No cryptography is implemented before the
  security evaluation milestone.
- The server binds to `127.0.0.1` unless `--host` is given.
- Chromium always runs sandboxed, with a temporary profile per session.
- A network guard refuses pages and requests to loopback, private and other
  non-public addresses.
- The legacy machine never talks to the internet directly. All TLS happens on the
  server.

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
| [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) | client architecture and libsplitweb |
| [`docs/PROTOCOL.md`](docs/PROTOCOL.md) | the normative protocol (0.4) |
| [`docs/IMAGES.md`](docs/IMAGES.md) | two-level cache, memory budget, codecs and encoding policy |
| [`docs/c2/`](docs/c2/) | checkpoint C2 plans: [reference tracking](docs/c2/C2B-REFERENCE-TRACKING.md), [codec integration](docs/c2/C2D-CODEC-INTEGRATION.md), [image store](docs/c2/C2E-IMAGE-STORE.md), [Win32 integration](docs/c2/C2F-WIN32-INTEGRATION.md) (implemented, awaiting review) |
| [`docs/SECURITY.md`](docs/SECURITY.md) | transport security |
| [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) | measurements and physical test results |
| [`docs/ROADMAP.md`](docs/ROADMAP.md) | milestones, status and what comes next |
| [`docs/DECISIONS.md`](docs/DECISIONS.md) | design decisions and their rationale |
| [`docs/RELEASING.md`](docs/RELEASING.md) | binary release checklist; no release exists |
| [`docs/clients/win32.md`](docs/clients/win32.md) | the Windows client's platform profile |
| [`docs/IMPLEMENTING_A_CLIENT.md`](docs/IMPLEMENTING_A_CLIENT.md) | writing a client for another platform |
| [`THIRD_PARTY.md`](THIRD_PARTY.md) | components, versions and licenses |

**Repository layout:**
- `docs/`: documentation;
- `protocol/`: test vectors (0.4 and the frozen 0.3 set);
- `server/`: browsing server;
- `refclient/`: Python reference decoder (and the frozen 0.3 copy);
- `libsplitweb/`: portable C89 protocol library (and the frozen 0.3 copy);
- `third_party/`: vendored zlib and libjpeg decoder subsets;
- `client-win32/`: Windows client;
- `tools/`: synthetic server and checker;
- `spikes/`: experiments.

## Licensing

Splitweb is released under the [MIT License](LICENSE). It uses only open-source
dependencies, listed with their licenses in [`THIRD_PARTY.md`](THIRD_PARTY.md). The
vendored zlib (Zlib license) and libjpeg (IJG license) subsets are linked into libsplitweb
and its tests and, since C2f, into the Windows client.

Windows binaries of the client contain the unmodified Open Watcom C runtime, which remains
under the Sybase Open Watcom Public License 1.0; its source is available at the pinned upstream
revision recorded in [`THIRD_PARTY.md`](THIRD_PARTY.md) and in the client's notice (Help,
About). Details: `THIRD_PARTY.md` and D-132 (technical interpretation, not legal advice). No
public binary release exists yet; one is planned after checkpoint E (protocol 0.4), following
[`docs/RELEASING.md`](docs/RELEASING.md).
