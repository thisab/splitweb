# Splitweb client 0.5-A (protocol 0.5): release notes

Release tag `0.5-A`. A public preview: client and server are released together.

## 1. What it is

Splitweb splits a web browser in two. A modern Linux server runs Chromium, which handles TLS,
JavaScript, CSS and layout. A small native Win32 client on an old machine receives a compact
retained display tree (positioned text, boxes, images and interactive regions) and draws it with
GDI; what the client cannot draw is rasterized by the server and sent as a bitmap. The client
scrolls and hit-tests locally and never contacts websites; it talks only to the Splitweb server.
See [`README.md`](../README.md).

- Client version: 0.5-A. Protocol: 0.5, experimental. Server and client must match it exactly.
- The client is the prebuilt package `splitweb-0.5-A-win9x.zip` (section 8), on the release
  page https://github.com/thisab/splitweb/releases/tag/0.5-A. The server is
  distributed as Python source through the release tag `0.5-A` (a clone of the tag or the
  release's source archives) and runs from that directory; installation:
  [`README.md`](../README.md), "Quick start", and [`RUNNING.md`](RUNNING.md) §5.
- Compatibility baseline of the client: a 486DX with x87 and the Windows 95 API set. Only the
  configurations in section 5 were run on hardware.

## 2. The release executable

| Item | Value |
|---|---|
| File | `SPLITWEB.EXE` |
| SHA-256 | `1fccf1327f74b617045eb03361bc955313196857005234023f19e5216e737068` |
| Size | 501,760 bytes |
| Built | 2026-12-16 21:17:51 UTC (PE time stamp) |
| Source | tree identical to `d229243` in the client, libsplitweb, the protocol and `third_party` (`JPEG=turbo-mmx`) |
| Package | `splitweb-0.5-A-win9x.zip`, 275,075 bytes, SHA-256 `edf5ed156fe8630568177922cd3b663878efefd359d2bbbdde494b5da930f25b`, made at `44677d5` |

This is the executable measured on the test machine. The release commit of the repository is
later than `d229243` and differs from it only outside the client: the server, the documentation
and host test tools. `client-win32`, `libsplitweb`, `protocol`, `refclient` and `third_party` are
unchanged, except the host tool `client-win32/tests/realsite.py` and the packaging files
`client-win32/release/mkpkg.py` and `README.TXT`.

Only the complete package is published, never the executable alone (D-210). It was made from
the measured executable, unchanged, without rebuilding. Its `BUILD.TXT` names the executable's
source revision (`d229243`) and the revision the package was made at (`44677d5`). Compared
with the package used in the hardware tests, only `README.TXT`, `NOTICE.TXT` (its title),
`BUILD.TXT` and `SHA256SUMS.TXT` differ; the executable, `SPLITWEB.INI` and the licence files
are byte-identical. Made again from the same inputs, the zip is byte-identical.

Reproducibility: a rebuild of `d229243` with the same toolchain gave an executable identical
except for the linker time stamp (the 4-byte PE `TimeDateStamp` field; 3 bytes differed in that
rebuild) and a link map that differs only in its creation/link time lines. This was observed for
that one rebuild; no general claim of reproducible builds is made.

Toolchain: Open Watcom C/C++ 2.0 beta (Linux x86-64 host), `2026-12-05-Build`; banners and the
archive hash are recorded in `BUILD.TXT` and [`THIRD_PARTY.md`](../THIRD_PARTY.md).

## 3. Licenses

- Splitweb's original code is under the MIT license (`LICENSE.TXT`).
- Incorporated third-party code is under its respective upstream licenses, recorded in
  [`THIRD_PARTY.md`](../THIRD_PARTY.md).
- The Open Watcom C runtime (`clib3r.lib`) is linked statically and unmodified, under the Sybase
  Open Watcom Public License 1.0 (`OWPL.TXT`, `NOTICE.TXT`). Source location:
  <https://github.com/open-watcom/open-watcom-v2/tree/863c45c6e5a507a5466c38fbbb7cf1171b23c5f8/bld/clib>.
  Provenance level: dated-release match, inferred from CI evidence, not independently
  confirmed (the toolchain archive is byte-identical to the asset of upstream release
  `2026-12-05-Build`; it has not been confirmed by an independent rebuild).
- zlib 1.3.2 (inflate subset, and the SIMD source of libjpeg-turbo) is under the Zlib licence.
- This software is based in part on the work of the Independent JPEG Group. This covers
  libjpeg-turbo 3.2.1 (decoder subset) and `libsplitweb/src/sw_pal8_inverse.c` (derived from
  libjpeg-turbo), both under the IJG License (`JPEG-IJG.TXT`, `JPEG-LIC.TXT`).
- The program's Help, About shows the MIT, OWPL, runtime, IJG and zlib notices.

This is a technical description, not legal advice, and makes no claim of compliance. Procedure:
[`RELEASING.md`](RELEASING.md).

## 4. Security

The connection is plaintext TCP. It has no confidentiality, no authentication and no integrity
beyond TCP checksums. It is for a trusted network isolated by the operator, must never be exposed
to the Internet or other untrusted networks, and is not for credentials or sensitive browsing
(D-140, D-142; [`SECURITY.md`](SECURITY.md)). Plaintext is enabled only when configured at both
ends (`--plaintext` on the server, `transport=plaintext` in the client). The packaged
`SPLITWEB.INI` already contains `transport=plaintext`, so the client side is preset; the server
must still be started with `--plaintext`. The server binds
`127.0.0.1` by default. Chromium always runs with its sandbox. Password fields are refused while
the channel is plaintext. A legacy Windows machine is an unpatched endpoint.

## 5. Display requirements

Required: a functional graphics driver with at least an 8-bit, 256-colour mode and the GDI
operations the renderer uses (hardware acceleration is not required if those operations are
correct). Intended: at least 256 colours (8, 15, 16, 24 or 32 bpp) at 640x480 or more.

**This executable** ran on hardware only on the test machine (Pentium MMX 233, 64 MB, Windows 98
Lite and its driver; one machine, one driver):
- 1024x768 at 16 bpp: the D-203 scroll measurement and the G10 browsing session;
- 640x480 at 16 bpp and at 256 colours: the D8.8 manual session (usability and colour checks);
- 16 colours: the automated `TC16` check (warning text, "Unsupported display" indicator); the
  warning box in a client started by hand, the indicator clearing on the return to 1024x768
  and a window resize and restore were observed by the operator. No client log of these steps
  reached the record, and the final automated identity check at 1024x768 was not run.

**Earlier client builds** (protocol 0.4 development builds, not this file) ran on:
- the same machine at 8, 16 and 24 bpp at 1024x768 (D7), and 640x480 and 800x600 at 8 and
  16 bpp (D8.3, automated);
- a Pentium III 933 at 8, 16 and 32 bpp, and the Pentium MMX 233 with 32 MiB of physical memory
  at 800x600 at 8, 16 and 24 bpp (D8.4).

**Untested:** 16 MiB of memory, Windows 95 and Windows ME, a 486, CPUs without MMX, 15 bpp,
other drivers, and resolutions other than those listed
([`d/D8-VALIDATION.md`](d/D8-VALIDATION.md) §11.6). The static checks of the build (486/387
instruction baseline, reviewed Windows 95 imports) are not hardware tests.

**Unsupported:** any display below 256 colours (the program warns and shows an indicator) and
resolutions below 640x480.

## 6. Server requirements

- Linux and Python 3.12 or later (corrected in 0.5-B: the pinned NumPy requires it; only Python 3.14 tested), the packages pinned in
  `server/requirements.txt` (Playwright, greenlet, Pillow, NumPy), Playwright's
  `chrome-headless-shell`, and the Liberation fonts installed system-wide. On Ubuntu 23.10 and later Chromium's sandbox needs a
  one-time AppArmor profile ([`RUNNING.md`](RUNNING.md) §5.2).
- Default backend: Playwright's `chrome-headless-shell`.
- Optional backend `--browser headed` (experimental): full Chromium on a private Xvfb inside
  bubblewrap, a compatibility option for sites that refuse the headless shell. It needs `xvfb`,
  `bubblewrap`, Playwright's full Chromium build and, where
  `apparmor_restrict_unprivileged_userns` is `1`, an AppArmor profile for it ([`RUNNING.md`](RUNNING.md)
  §5.9). It does not change how Splitweb identifies itself and does not fix every site.
- Memory: the server sets no per-session limit. Measurements on one host, and a provisional
  sizing estimate, are in [`README.md`](../README.md), "Server memory" (server process about 0.4 to 0.5 GiB; a
  headless-shell session typically 300 to 600 MB; one heavy page with the headed backend took
  one session to a peak of 2.15 GiB and 77 processes, [`d/D8-VALIDATION.md`](d/D8-VALIDATION.md)
  §11.19). Deployment of the headed backend under SSH or a service manager is not verified
  (D-206).

## 7. Known limitations

Sources: [`d/D8-VALIDATION.md`](d/D8-VALIDATION.md) §11.6, §11.13, §11.19;
[`d/D9-INTERACTION.md`](d/D9-INTERACTION.md) §9; README "Status and limitations".

- Not supported: drop-down lists; password fields over plaintext; typing directly into the page
  (text entry uses a dialog); content of and interaction with frames; audio and video;
  client-side JavaScript; incremental updates (the server resends the whole document).
- CAPTCHAs and challenge pages: verification controls are not shown or cannot be operated.
  Identity stays honest and nothing tries to pass a challenge.
- Only code page 1252 was run for text entry; other code pages are untested.
- Navigation can take tens of seconds on heavy pages (42.6 s for one consent reload, 25.1 s for
  one article, in the G10 session).
- Some sites refuse automated browsers; the server identifies itself honestly.
- Server memory grows with session turnover and is kept while idle; long-term boundedness is not
  shown (D-188).
- Containment: a memory limit on the server applies to Chromium only through the D-205
  measure, verified on one host and one Chromium build, and not for the full Chromium build
  under Xvfb ([`RUNNING.md`](RUNNING.md) §5.8).
- D-207 recovers one bounded capture when a document is replaced during the post-click capture;
  a replacement showing none of its three signs is not detected.
- Downloads were exercised only with the synthetic test server.
- Not shown: severe memory-pressure states.

## 8. Package contents

| File | Content |
|---|---|
| `SPLITWEB.EXE` | the program |
| `SPLITWEB.INI` | sanitized example configuration, no home page |
| `README.TXT` | what it is, the requirements (protocol 0.5 exactly, display), the tested and untested configurations, how to start it, the trusted-network warning, the IJG acknowledgement, the file list |
| `LICENSE.TXT` | the MIT license |
| `OWPL.TXT` | the toolchain's `license.txt` (Open Watcom Public License 1.0) |
| `NOTICE.TXT` | license scopes, runtime notices, source location and provenance, IJG and zlib notices |
| `JPEG-IJG.TXT`, `JPEG-LIC.TXT` | libjpeg-turbo 3.2.1 `README.ijg` and `LICENSE.md` |
| `BUILD.TXT` | version, the executable's source revision and the packaging revision, configuration, compiler banner, size, SHA-256, PE time stamp, third-party code linked, the preview status |
| `SHA256SUMS.TXT` | SHA-256 of every file above |

Verify the package from its directory with `sha256sum -c SHA256SUMS.TXT` (Linux) or by comparing
each file's SHA-256 with the corresponding line. Text files use CRLF line endings; if
`sha256sum` rejects the CR, strip it from the list first. Compare the executable's hash with
section 2.

Compare the zip's hash with section 2.

The packaged `SPLITWEB.INI` points to `127.0.0.1`. Set `server=` to the Splitweb server's
address on the trusted network.
