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

> **Status: functional experimental prototype.**
> - The browsing server loads real websites, and the Windows client browses them over a
>   LAN: typed addresses, links, Back/Forward/Reload/Stop, resizing.
> - This has been tested on physical Windows 98 machines.
> - Connections are not yet encrypted or authenticated (see "Security"). Use Splitweb
>   only on an isolated test network.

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

- The **server is the authoritative source** of page state, including layout. The client
  holds a derived representation, optimized for display and interaction.
- The protocol is platform-neutral ([`docs/PROTOCOL.md`](docs/PROTOCOL.md)). It is
  experimental, version 0.3: client and server must be built from the same version, and
  refuse each other otherwise, with a message naming both versions (D-114).
  Native clients share a portable C89 library, `libsplitweb`
  ([`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)).
- New TLS versions, JavaScript APIs and CSS features are absorbed by the server. The
  client binary does not need to change.

## What works today

**Browsing** (server `server/browse.py` with the Win32 client):
- Typed addresses, with or without `https://`; redirects are followed and the effective
  address is shown.
- Clickable links, with a hand cursor and the destination in the status strip.
- Back, Forward, Reload and Stop. The history is kept on the server.
- Error pages for addresses that cannot be loaded.
- Window resizing: the server lays the page out again at the new width.
- Text drawn natively with Arial, Times New Roman and Courier New, positioned from
  Chromium's layout.
- Mathematical and other characters outside windows-1252 are mapped to close
  equivalents, or sent as small glyph bitmaps.
- Images, inline SVG, canvas and small mask icons, sent as bitmaps within the client's
  image budget. Images are shared by content, so revisits resend fewer bytes.

**Client** (`client-win32`, Windows 95+):
- Address bar and navigation buttons.
- Smooth local scrolling of long pages.
- Connection settings dialog and connection error messages.
- Downloads with a Save dialog and a progress window. They are tested with the
  synthetic server; the browsing server does not offer downloads yet.

**Image formats.** The client offers one pixel format matching its display:

| Display | Format |
|---|---|
| 15 and 16 bits | RGB555 |
| 24 and 32 bits | RGB888 |
| 256 colours | PAL8 |

At 256 colours the client realizes an identity palette and declares it to the server.
That palette support (checkpoint 2.5e) is **pending final acceptance**: see "Limitations".

## Running it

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
.venv/bin/python server/browse.py --plaintext --host 192.0.2.10
```

- `192.0.2.10` stands for the server's address on your LAN. Without `--host` the server
  listens on `127.0.0.1` only.
- The default port is 8091.
- Chromium always runs with its sandbox. On Ubuntu 23.10 and later this needs a one-time
  AppArmor profile, installed by an administrator ([`docs/RUNNING.md`](docs/RUNNING.md)
  §5.2). The server checks the sandbox at startup and refuses to run without it.
- A synthetic test server with built-in pages, which needs no Chromium:
  `python3 tools/synthetic/server.py --plaintext`.

**Client** (Windows 95/98/ME):
- Build it with OpenWatcom v2: `make` in `client-win32/`. `make check` runs the host tests
  and checks that the executable imports only Windows 95 functions and uses only 486/387
  instructions.
- Copy `SPLITWEB.EXE` to the Windows machine and set the server's address and port in
  `[network]` of `SPLITWEB.INI`, or in the client's **Settings, Connection** dialog.
- Then type an address, for example `en.wikipedia.org/wiki/Intel_80486`.

The client connects only to the Splitweb server, never to websites. The server fetches
pages over their usual HTTP and HTTPS ports.

**Tests:**
- protocol vectors and the reference decoder:
  `python3 -m unittest discover -s refclient/tests`;
- server tests: `cd server && ../.venv/bin/python -m unittest discover -s tests -t .`.

## Tested hardware

| Machine | Operating system | Role |
|---|---|---|
| Pentium 233 MMX, 64 MB | Windows 98 (a reduced "Lite" build) | primary performance reference; tested at 16 bits and at 256 colours |
| Pentium III 933 MHz | Windows 98 SE | functional reference; all client milestones and the manual browsing acceptance |

- **Intended but not yet tested:** Windows 95, Windows ME and 486DX-class CPUs.
- Compatibility with those is checked statically: imports are on the Windows 95 API list,
  and instructions are within the 486 and 387 sets. That is not a test on the real
  system.
- Physical tests are listed in [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md).

## Performance and memory

These are measured figures, but from single runs: see
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) for methods and conditions.

**Browsing** (Pentium III, Windows 98 SE, 640×400 window, LAN; times from the server's
request to its last byte sent, including Chromium's load):

| Page | Time | Size |
|---|---|---|
| Hacker News | about 2.2 s | 28–47 KB |
| Wikipedia, Intel 80486 article (2 900–3 700 objects) | 2.9–3.5 s on first visit | 0.8 MB |
| The same article again, by Back | about 2.4 s | about a third of the first visit's bytes |

- **Client on the Pentium III:** full repaint of the Wikipedia article 3.6 ms; scrolling
  300 px 2.1 ms.
- **Client memory:** about 1.7 MB committed at start, up to about 3.2 MB while browsing.
  Heap and GDI objects return to zero at exit.
- **Server:** each session's Chromium uses about 300–600 MB.
- **Subjective (manual tests):** scrolling long articles feels fluid. Relayout after a
  resize takes a few seconds.

**Microbenchmarks** (Pentium 233, Windows 98): these measure single operations, not
browsing.
- A full 640×400 repaint takes 56 ms at 16 bits.
- At 256 colours:
  - a full repaint takes 37.5 ms;
  - palette realization with a 256-entry verification takes 0.34 ms;
  - a cached colour lookup takes 0.28 µs;
  - window activation, palette restoration and repaint take about 50 ms together.

## Limitations

**Rendering:**
- No forms or form controls beyond the address bar. Clicks on buttons and scripts do
  nothing.
- No dynamic updates: a page is captured once after loading, and again after a resize.
- CSS background images, gradients, rounded corners and shadows are not drawn.
- Frames (`<iframe>`) are not shown. Fixed and sticky layers are not kept fixed.
- Large pages are limited by the client's document and image budgets. For example,
  formula-heavy articles such as the vitalik.eth.limo article on multiplication can
  exceed the image budget, leaving some formulas blank.
- The server does not know the client's scroll position: lazily loaded and virtualized
  content can be incomplete. Links and addresses with a `#fragment` do scroll to their
  target (protocol 0.2, D-115).

**Palette support (2.5e), pending final acceptance:**
- In the foreground, colours at 256 colours are exact.
- While another application's palette is active, the client draws with the nearest
  colours available and restores the exact colours when it is activated again.
- Automated validation on the Pentium 233 at 256 colours has passed; manual browsing
  acceptance is pending ([`docs/RUNNING.md`](docs/RUNNING.md) §6).

**Scroll position (protocol 0.2, D-115):** an address with a
`#fragment` opens at its target, and a link, Back or Forward to another fragment of the
page shown scrolls without loading the page again. Restoring the position on Back is not
implemented.

**Coverage masks (protocol 0.3):** compact 1- and 2-bit masks for icons,
glyphs and formulas, drawn by the client in any colour.
- The protocol, the test vectors, the Python reference and libsplitweb support them
  (0.x-M1, D-116).
- The Win32 client draws them and offers them where its display allows: both kinds at
  16, 24 and 32 bits, 1-bit masks at 256 colours (0.x-M2, D-117). This is validated on
  the host against the reference renderer and on the Pentium 233 at 24 and 16 bits and at
  256 colours.
  The Win32 mask rendering (0.x-M2) is accepted.
- The servers do not send masks yet, so no browsing session uses them. Extracting masks
  from pages on the server is the next step (0.x-M3, not started).
- The manual package holds the validated client 0.3-M2; it needs a protocol 0.3 server
  (the servers in this tree).

**Planned:** MMX acceleration of the client's drawing, evaluated as an optional,
run-time-selected path; the 486 path stays the baseline (`docs/ROADMAP.md`, 2.5d).

## Security

- **Development plaintext only.** The only channel today has **no encryption and no
  authentication**, and must be enabled at both ends (`--plaintext`).
  - Use it only on an isolated test network.
  - Never use it for accounts, passwords or sensitive data.
- An authenticated, encrypted channel with per-client revocable keys is planned
  ([`docs/SECURITY.md`](docs/SECURITY.md)).
- The server binds to `127.0.0.1` unless `--host` is given.
- Chromium always runs sandboxed, with a temporary profile per session.
- A network guard refuses pages and requests to loopback, private and other
  non-public addresses.
- The legacy machine never talks to the internet directly. All TLS happens on the
  server.

## Documentation

| Document | Contents |
|---|---|
| [`docs/RUNNING.md`](docs/RUNNING.md) | starting the servers, client settings, manual tests |
| [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) | client architecture and libsplitweb |
| [`docs/PROTOCOL.md`](docs/PROTOCOL.md) | the normative protocol (0.3) |
| [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) | measurements and physical test results |
| [`docs/ROADMAP.md`](docs/ROADMAP.md) | milestones, status and what comes next |
| [`docs/DECISIONS.md`](docs/DECISIONS.md) | design decisions and their rationale |
| [`docs/clients/win32.md`](docs/clients/win32.md) | the Windows client's platform profile |
| [`docs/IMPLEMENTING_A_CLIENT.md`](docs/IMPLEMENTING_A_CLIENT.md) | writing a client for another platform |

**Repository layout:**
- `docs/`: documentation;
- `protocol/`: test vectors;
- `server/`: browsing server;
- `refclient/`: Python reference decoder;
- `libsplitweb/`: portable C89 protocol library;
- `client-win32/`: Windows client;
- `tools/`: synthetic server and checker;
- `spikes/`: experiments.

## Licensing

Splitweb is released under the [MIT License](LICENSE). It uses only open-source
dependencies, listed with their licenses in [`THIRD_PARTY.md`](THIRD_PARTY.md).

Windows binaries of the client contain the unmodified Open Watcom C runtime, which remains
under the Sybase Open Watcom Public License 1.0; its source is available at the pinned upstream
revision recorded in [`THIRD_PARTY.md`](THIRD_PARTY.md) and in the client's notice (Help,
About). Details: `THIRD_PARTY.md` and D-132 (technical interpretation, not legal advice). No
public binary release exists yet; one is planned after checkpoint E (protocol 0.4), following
[`docs/RELEASING.md`](docs/RELEASING.md).
