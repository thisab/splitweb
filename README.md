# Splitweb

**Browse the modern web from Windows 95/98/ME-class PCs.**

Splitweb splits a web browser in two. A modern Linux server runs Chromium, which handles
TLS, JavaScript, CSS and layout. A small native Win32 client on the old machine receives a
compact **retained display tree** (positioned text, boxes, images and interactive regions)
and draws it with GDI. Anything the client cannot draw (SVG, canvas, unusual glyphs and
similar) is rasterized by the server and sent as a bitmap.

This is not a remote framebuffer like VNC or RDP. The client receives a description of the
page, not its pixels, so:

- text and boxes are drawn locally with the client's own fonts;
- the client keeps a bounded representation of the page (very large documents are cut to
  fit its budget), so scrolling needs no round trip and the client finds what was clicked
  locally; the server then checks each click against the live page before acting on it;
- new TLS versions, JavaScript APIs and CSS features are absorbed by the server, and the
  client binary does not have to change;
- the client is a single small executable written in C89 for a 486DX with x87, with no
  extra DLLs and a strict memory budget. It never contacts websites; it talks only to the
  Splitweb server.

The server is the authoritative source of page state and layout. The client only draws,
scrolls and reports clicks, typed addresses and the like.

## Features

- Local scrolling, link following, Back, Forward, Reload, Stop and an address bar.
- Images (JPEG and lossless) cached within the client's memory budget; JPEG decoding uses
  MMX when the CPU has it.
- Page interaction (protocol 0.5): buttons, check boxes and radio buttons, text entry in a
  native dialog, and form submission.
- Downloads with a progress window, so far exercised only with the synthetic test server;
  the browsing server does not offer downloads from real sites yet.

```
  website (HTTPS)
        |
+-------+--------------------------------------+
| Splitweb server (modern Linux)               |
|   Chromium headless shell (sandboxed)        |
|   network guard | page -> display tree       |
|   bitmaps for what the client cannot draw    |
+-------+--------------------------------------+
        |  Splitweb protocol 0.5
        |  plaintext TCP, trusted LAN only
+-------+--------------------------------------+
| Windows 9x client (native Win32, GDI)        |
|   display tree | local scroll | hit-testing  |
+----------------------------------------------+
```

## Requirements

**Server.** Linux (the instructions are tested on Ubuntu), Python 3.11 or later, the
packages in `server/requirements.txt` (Playwright and others), Playwright's Chromium
headless shell, and the Liberation fonts installed system-wide (`fonts-liberation` on
Debian and Ubuntu). On Ubuntu 23.10 and later, Chromium's sandbox needs a one-time AppArmor
profile (see [`docs/RUNNING.md`](docs/RUNNING.md) section 5.2). The optional headed backend
(below) also needs `xvfb`, `bubblewrap` and Playwright's full Chromium build, with an AppArmor
profile of its own (section 5.9).

**Client.** The compatibility baseline is a 486DX with x87 and the original Windows 95 API
set; Windows 98 and ME are in scope. Be clear about what has actually been verified:

| | Status |
|---|---|
| Pentium MMX 233, Windows 98 | tested on physical hardware with 64 MiB and with 32 MiB; the main reference machine |
| Pentium III 933, Windows 98 SE | tested on physical hardware |
| Windows 95, 486-class CPUs, 16 MiB of RAM, Windows ME | **intended, not verified on hardware** |

The build is checked on every run so that it uses only 486 instructions and a reviewed list
of Windows 95 imports, but that is a static check, not a hardware test.

**Display requirements.** At least 640x480 with 256 colours (an 8-bit mode). 16-colour modes
and smaller screens are not supported; the client warns when it finds one. 8-, 16- and
24-bit modes have been tested on hardware; 15- and 32-bit modes have not.

## Quick start

There is no binary release yet; build from source.

**Server**

```
python3 -m venv .venv
.venv/bin/pip install -r server/requirements.txt
.venv/bin/python -m playwright install chromium-headless-shell
.venv/bin/python server/check_sandbox.py     # confirms the Chromium sandbox works
.venv/bin/python server/browse.py --plaintext --host 192.0.2.10
```

Replace `192.0.2.10` with the server's LAN address. Without `--host` the server listens on
`127.0.0.1` only. The default port is 8091. `--plaintext` is required because it is the
only channel that exists; see Security below.

**Client**

Cross-build on Linux with Open Watcom v2 (version and provenance in
[`THIRD_PARTY.md`](THIRD_PARTY.md)):

```
cd client-win32
export WATCOM=/path/to/watcom
export PATH=$WATCOM/binl64:$PATH     # NASM 3.02 must also be on PATH
make && make check
```

Copy `build/turbo-mmx/SPLITWEB.EXE` to a local directory on the Windows machine, with a
`SPLITWEB.INI` next to it:

```ini
[network]
transport=plaintext
server=192.0.2.10
port=8091
home=news.ycombinator.com
```

All keys: [`docs/CLIENT-CONFIGURATION.md`](docs/CLIENT-CONFIGURATION.md). Step-by-step
instructions, including a synthetic test server that needs no internet, are in
[`docs/RUNNING.md`](docs/RUNNING.md).

## Status and limitations

Splitweb is **pre-release**: protocol 0.5 is experimental, server and client must match it
exactly. Browsing was accepted on 2026-12-18 with the limitations below, and the final
validation (D8.8: host checks and the manual display checks at 640x480, 256 and 16 colours)
passed. A release candidate is prepared; no binary release has been published. It does not
work with every website.

Supported: navigation, scrolling, images, links, buttons, check boxes, radio buttons, text
fields and text areas (edited in a native dialog) and form submission.

Not supported:

- drop-down lists (`<select>`);
- password fields, which are refused while the channel is plaintext;
- typing directly into the page (text entry uses a dialog);
- content inside frames, audio and video;
- client-side JavaScript, incremental page updates (the server resends the whole
  document after an interaction) and CAPTCHAs or challenge pages: bot-verification controls
  are not shown or cannot be operated (frames are at most non-interactive images).

Navigation can take tens of seconds on heavy pages (for example a consent reload that waits
for third-party connections), and heavy pages can use about 2 GiB of server memory with the
headed backend.

Some sites refuse automated browsers, and Splitweb identifies itself honestly rather than
disguising Chromium, so some pages will not load. An optional, experimental backend
(`browse.py --browser headed`) runs Chromium's full build with a window on a private virtual
display; some sites that refuse the default headless shell serve it. It does not change how
Splitweb identifies itself, it is not a fix for every site, it costs more memory per session,
and it has been verified on one development host, not under SSH or a service manager
([`docs/RUNNING.md`](docs/RUNNING.md) section 5.9).

## Security: trusted LAN only

Splitweb's transport is **plaintext TCP**: no encryption, no authentication and no integrity
beyond TCP checksums. It is meant for a trusted network isolated by its operator.

- Never expose the server to the internet or any untrusted network, and avoid accounts,
  passwords and other sensitive data.
- Plaintext is enabled only when configured explicitly at both ends (`--plaintext` on the
  server, `transport=plaintext` in the client), and the server binds `127.0.0.1` by default.
- Chromium always runs with its sandbox; there is no option to disable it.
- A network guard is designed to refuse private, loopback and other non-public
  destinations. It reduces the risk of the browser being used to reach the server's own
  network, but it is not a guarantee; see its documented limits.
- A legacy Windows machine is an unpatched endpoint whatever the transport.

Details: [`docs/SECURITY.md`](docs/SECURITY.md) and [`docs/RUNNING.md`](docs/RUNNING.md).

## Documentation

| Document | Contents |
|---|---|
| [`docs/RUNNING.md`](docs/RUNNING.md) | installing and running the servers, client settings, manual checks |
| [`docs/CLIENT-CONFIGURATION.md`](docs/CLIENT-CONFIGURATION.md) | `SPLITWEB.INI` and command-line reference |
| [`docs/PROTOCOL.md`](docs/PROTOCOL.md) | the normative wire protocol |
| [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) | libsplitweb and client architecture |
| [`docs/clients/win32.md`](docs/clients/win32.md) | the Windows client profile |
| [`docs/IMAGES.md`](docs/IMAGES.md) | image cache, codecs and encoding policy |
| [`docs/IMPLEMENTING_A_CLIENT.md`](docs/IMPLEMENTING_A_CLIENT.md) | writing a client for another platform |
| [`docs/SECURITY.md`](docs/SECURITY.md) | deployment model and transport security |
| [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) | measurements and hardware results |
| [`docs/ROADMAP.md`](docs/ROADMAP.md), [`docs/DECISIONS.md`](docs/DECISIONS.md) | plan and design decisions |
| [`docs/RELEASING.md`](docs/RELEASING.md) | binary release checklist |
| [`CONTRIBUTING.md`](CONTRIBUTING.md) | contribution and source-reuse rules |

## License

Splitweb's own original code and documentation are under the [MIT License](LICENSE). That
does not cover every file: vendored code under `third_party/` and modules derived from it
keep their upstream licenses (zlib, IJG and others), and Windows builds of the client
statically link the unmodified Open Watcom C runtime, under the Sybase Open Watcom Public
License 1.0. [`THIRD_PARTY.md`](THIRD_PARTY.md) is the inventory of components, versions
and licenses. [`REUSE.toml`](REUSE.toml), the files' SPDX headers and
[`LICENSES/`](LICENSES) give the same information in machine-readable form (REUSE
Specification 3.3). No public binary release exists yet; see
[`docs/RELEASING.md`](docs/RELEASING.md).
