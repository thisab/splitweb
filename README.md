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

## Release 0.5-B (public preview, security maintenance)

0.5-B corrects security defects of the **server** ([release notes](docs/RELEASE-NOTES-0.5-B.md)).
The Windows client is unchanged: it is the package of 0.5-A, with the same bytes and the same
name, and it says "0.5-A" in Help, About. Anyone who runs the server of 0.5-A should replace it.

Splitweb is a complete client-server system in two parts:

- **the client**: a prebuilt Windows package,
  [`splitweb-0.5-A-win9x.zip`](https://github.com/thisab/splitweb/releases/download/0.5-A/splitweb-0.5-A-win9x.zip)
  (275,075 bytes, SHA-256
  `edf5ed156fe8630568177922cd3b663878efefd359d2bbbdde494b5da930f25b`), on the
  [release page](https://github.com/thisab/splitweb/releases/tag/0.5-A) with its release notes;
- **the server**: Python source, distributed through the release tag `0.5-B` (a clone of
  the tag, or the source archives on the release page). It runs from that checkout.

Server and client speak protocol 0.5, which is experimental. They must match it exactly, so
use the server of 0.5-B with the client of 0.5-A. Release notes:
[`docs/RELEASE-NOTES-0.5-B.md`](docs/RELEASE-NOTES-0.5-B.md) (what changed) and
[`docs/RELEASE-NOTES-0.5-A.md`](docs/RELEASE-NOTES-0.5-A.md) (everything else).

## Requirements

**Server.** Linux (the instructions are tested on Ubuntu) and Python 3.12 or later, which the
pinned NumPy requires. Only Python 3.14 has been tested; earlier versions are untested.
It also needs the packages pinned in `server/requirements.txt` (Playwright, greenlet, Pillow
and NumPy), Playwright's Chromium headless shell, and the Liberation fonts installed
system-wide (`fonts-liberation` on Debian and Ubuntu). **On Ubuntu 23.10 and later**,
Chromium's sandbox needs a one-time AppArmor profile, installed by an administrator: see the
[appendix](#appendix-chromium-sandbox-on-ubuntu-2310-and-later). Memory: see
[Server memory](#server-memory) below.

**Client.** Splitweb is designed for a 486DX with x87 or later, running Windows 95, 98 or ME.
Most of that range has not been tested on hardware:

| Configuration | Hardware testing |
|---|---|
| Pentium MMX 233, 64 MB, Windows 98 | **the 0.5-A executable**: 1024x768 at 16 bits; 640x480 at 16 bits and at 256 colours; the warning in a 16-colour mode |
| the same machine, earlier development builds | 8, 16 and 24 bits at 1024x768; 640x480 and 800x600 at 8 and 16 bits; 32 MB of memory at 800x600 |
| Pentium III 933, Windows 98 SE, earlier development builds | 8, 16 and 32 bits |
| Windows 95, Windows ME, 486-class CPUs, CPUs without MMX, 16 MB of memory | **intended, not tested** |

Every build is checked to use only 486 instructions and a reviewed list of Windows 95
imports. That is a static check of the program, not a test on hardware.

**Display.** At least 640x480 with 256 colours (8 bits per pixel); 15-, 16-, 24- and 32-bit
modes are also intended. 15-bit colour, other display drivers and other resolutions are
untested. 16-colour modes and smaller screens are not supported: the client warns and shows
"Unsupported display".

## Quick start

**1. Server** (Linux; once per installation). Clone the repository at the release tag, or
download the release's source archive ("Source code", zip or tar.gz) from the
[release page](https://github.com/thisab/splitweb/releases/tag/0.5-B) and unpack it. Then:

```
git clone --branch 0.5-B https://github.com/thisab/splitweb.git
cd splitweb                    # or the directory unpacked from the source archive
python3 -m venv .venv
.venv/bin/pip install -r server/requirements.txt
.venv/bin/python -m playwright install chromium-headless-shell
.venv/bin/python server/check_sandbox.py     # must end with "RESULT: sandbox enabled"
```

On Ubuntu 23.10 and later, `check_sandbox.py` fails until the AppArmor profile is installed:
see the [appendix](#appendix-chromium-sandbox-on-ubuntu-2310-and-later). The server refuses
to start without a working sandbox.

**2. Start the server:**

```
.venv/bin/python server/browse.py --plaintext --host 192.0.2.10
```

Replace `192.0.2.10` with the server's address on your trusted network. Without `--host` the
server listens on `127.0.0.1` only. The default port is 8091. `--plaintext` is required
because it is the only channel that exists; see Security below. Stop the server with Ctrl+C.

These steps are for release 0.5-A. In the development version, `browse.py` without
`--browser-config` runs a test browser that opens local test pages only; browsing websites needs a
Chromium installed and updated by the operating system
([`docs/RUNNING.md`](docs/RUNNING.md) section 5.10).

**3. Client.** Download
[`splitweb-0.5-A-win9x.zip`](https://github.com/thisab/splitweb/releases/download/0.5-A/splitweb-0.5-A-win9x.zip) and
check its SHA-256 (above). Copy the folder it contains to a local directory on the Windows
machine. In its `SPLITWEB.INI`, set `server` to the server's address:

```ini
[network]
transport=plaintext
server=192.0.2.10
port=8091
```

Run `SPLITWEB.EXE` and type an address, for example `news.ycombinator.com`. The server can
also be set in the program, under Settings, Connection. The package's `README.TXT` and
`NOTICE.TXT` describe the program and its licences; `SHA256SUMS.TXT` lists the hash of each
file.

All client settings: [`docs/CLIENT-CONFIGURATION.md`](docs/CLIENT-CONFIGURATION.md).
Step-by-step instructions, troubleshooting, and a synthetic test server that needs no
internet: [`docs/RUNNING.md`](docs/RUNNING.md).

## Server memory

The server sets no memory limit per session. The figures below were measured on one
development host with a few sites; other pages, hosts and workloads will differ.

| What | Measured |
|---|---|
| The server process | holds about 0.4 to 0.5 GiB after sessions (peak 505 MiB); it does not return memory to the system when sessions end |
| One session, default headless shell | Chromium typically uses 300 to 600 MB |
| Four sessions in one server, headless shell | about 1.4 GiB at peak in all, server included |
| One session, optional headed backend | about 160 MiB more than the headless shell |
| One heavy page, headed backend | a news site's cookie-consent reload took one session (server and Chromium) from 1.13 GiB to a peak of 2.15 GiB and 77 processes; the memory was released on leaving the site |

A **provisional estimate**, derived from those measurements and not validated as a sizing
rule: plan 0.5 GiB for the server plus 0.6 GiB per concurrent session (`--max-sessions`,
default 4) for ordinary pages, and up to about 1.7 GiB per session where users open heavy
pages. Whether the server's memory stays bounded over long runs has not been
established. If you run the server under a memory limit of your own (for example a systemd
unit's `MemoryMax`), base it on these figures with headroom; [`docs/RUNNING.md`](docs/RUNNING.md)
section 5.8 explains how such a limit applies to Chromium.

## Optional: headed Chromium

Some sites refuse Chromium's headless shell. `browse.py --browser headed` is an optional,
experimental backend: it runs Chromium's full build with a window on a private virtual display
(Xvfb inside bubblewrap). It needs the `xvfb` and `bubblewrap` packages, Playwright's full
Chromium build and, where unprivileged user namespaces are restricted, an AppArmor profile of
its own. It costs more memory per session (above). It does not change how Splitweb identifies
itself and does not fix every site. It has been verified on one development host, not under
SSH or a service manager. Deployment instructions: [`docs/RUNNING.md`](docs/RUNNING.md)
section 5.9.

## Building from source

The release package is the recommended way to get the client. To build it yourself,
cross-compile on Linux with Open Watcom v2 and NASM 3.02 (versions and provenance in
[`THIRD_PARTY.md`](THIRD_PARTY.md)):

```
cd client-win32
export WATCOM=/path/to/watcom
export PATH=$WATCOM/binl64:$PATH     # NASM 3.02 must also be on PATH
make && make check
```

The program is `build/turbo-mmx/SPLITWEB.EXE`; copy it to a local directory on the Windows
machine with a `SPLITWEB.INI` as in the Quick start. A build of the release revision with the
same toolchain matched the release executable except for the linker's time stamp; the
release executable itself is the one tested on hardware. `make release` assembles a package
with its licence files ([`docs/RELEASING.md`](docs/RELEASING.md)).

## Status and limitations

0.5-B is a **public preview**: protocol 0.5 is experimental, and server and client must match
it exactly. Browsing was accepted on 2026-12-18 with the limitations below, and the final
validation (host checks, and manual display checks at 640x480 and in 256- and 16-colour
modes) passed. It does not work with every website.

Supported: navigation, scrolling, images, links, buttons, check boxes, radio buttons, text
fields and text areas (edited in a native dialog) and form submission.

Not supported:

- drop-down lists (`<select>`);
- password fields, which are refused while the channel is plaintext;
- typing directly into the page (text entry uses a dialog);
- content inside frames, audio and video;
- client-side JavaScript, incremental page updates (the server resends the whole
  document after an interaction) and CAPTCHAs or challenge pages: bot-verification controls
  are not shown or cannot be operated. The content of frames (`<iframe>`) is not shown at all:
  a frame arrives as an empty area, at most with its border.

Navigation can take tens of seconds on heavy pages (for example a consent reload that waits
for third-party connections).

Some sites refuse automated browsers, and Splitweb identifies itself honestly rather than
disguising Chromium, so some pages will not load. The optional headed backend (above) is
served by some of them.

## Security: trusted LAN only

Splitweb's transport is **plaintext TCP**: no encryption, no authentication and no integrity
beyond TCP checksums. It is meant for a trusted network isolated by its operator.

- Never expose the server to the internet or any untrusted network, and avoid accounts,
  passwords and other sensitive data.
- Plaintext is enabled only when configured explicitly at both ends (`--plaintext` on the
  server, `transport=plaintext` in the client), and the server binds `127.0.0.1` by default.
- Chromium always runs with its sandbox; there is no option to disable it.
- The Chromium builds that Playwright downloads do not update themselves, and the pinned one lacks
  later security fixes. Do not open sites you do not trust
  ([release notes](docs/RELEASE-NOTES-0.5-B.md), section 3).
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
Specification 3.3). The client package carries the licence files and notices of what it
contains (`NOTICE.TXT`); the release procedure is [`docs/RELEASING.md`](docs/RELEASING.md).

## Appendix: Chromium sandbox on Ubuntu 23.10 and later

The server always runs Chromium with its sandbox, which needs unprivileged user namespaces.
Ubuntu 23.10 and later allow those only to programs named in an AppArmor profile, and the
distribution's profiles do not cover the Chromium that Playwright downloads. Check:

```
cat /proc/sys/kernel/apparmor_restrict_unprivileged_userns
```

`0`, or no such file (Debian, Fedora, most other distributions, Ubuntu before 23.10): nothing
to do. `1`: install the profile below once. Do not change that setting instead: the profile
allows exactly one program and keeps the restriction for everything else.

In the server's directory, as the user who runs the server and after `playwright install`
(Quick start, step 1), find the headless shell and the AppArmor ABI of the system's own
browser profiles:

```
EXE=$(ls -d ~/.cache/ms-playwright/chromium_headless_shell-*/chrome-headless-shell-linux64/chrome-headless-shell | sort -V | tail -1)
ABI=$(grep -h '^abi' /etc/apparmor.d/chrome /etc/apparmor.d/chromium 2>/dev/null | sort -u | head -1)
echo "$EXE"; echo "$ABI"
```

The first line printed must be an existing file. If several versions are installed,
`.venv/bin/python -m playwright install --dry-run chromium-headless-shell` shows the one this
Playwright uses. The second line is typically `abi <abi/5.0>,`; if it is empty, see
[`docs/RUNNING.md`](docs/RUNNING.md) section 5.2. In the same terminal, write and load the
profile (this needs administrator rights):

```
sudo tee /etc/apparmor.d/splitweb-chromium-headless-shell > /dev/null <<PROFILE
$ABI
include <tunables/global>

profile splitweb-chromium-headless-shell $EXE flags=(unconfined) {
  userns,
  include if exists <local/splitweb-chromium-headless-shell>
}
PROFILE
sudo apparmor_parser -r /etc/apparmor.d/splitweb-chromium-headless-shell
```

The profile stays loaded across reboots. Verify as the normal user, without `sudo`:

```
.venv/bin/python server/check_sandbox.py     # last line: RESULT: sandbox enabled
```

- **After a Playwright upgrade** Chromium moves to a new directory, and the server stops with
  "Chromium did not start with its sandbox": repeat these steps.
- **The headed backend** uses Chromium's full build, which needs a profile of its own
  ([`docs/RUNNING.md`](docs/RUNNING.md) section 5.9).
- **Security.** The profile trusts whatever file is at that path. Under a home directory, any
  program of that user could replace the file and gain user namespaces (not administrator
  rights). That is acceptable on a single-user machine. On a shared or production machine,
  install Chromium in a directory only root can write and run the server under a dedicated
  account ([`docs/RUNNING.md`](docs/RUNNING.md) section 5.2, "Production deployment").
- **Undo:** `sudo apparmor_parser -R /etc/apparmor.d/splitweb-chromium-headless-shell`, then
  delete that file.
