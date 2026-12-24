# Third-party components

This file records every piece of third-party software the project uses, in five
categories that have different rules:

| Category | What it is | Rule |
|---|---|---|
| **Incorporated code** | third-party source copied, adapted or vendored into this repository | allowed only under a license compatible with MIT, with its copyright and license notices kept next to the code and listed here. Never from GPL or LGPL projects (Wine, ReactOS, DOSEMU, QEMU, 86Box and others); reading them for reference is fine, copying is not |
| **External dependencies** | software the project's programs load or drive at run time, installed separately | the license must be OSI-approved, or a well-known permissive license that is FSF-free and compatible with MIT (for example MIT-CMU, PSF-2.0, CC0-1.0) |
| **Development tools** | compilers, test and analysis tools, used to build or check the project but not shipped | same license rule as external dependencies |
| **Operator-provided programs** | programs that users installed for themselves and that the server only starts; the project does not distribute, download, install or need them (D-242) | named one by one, by a decision, with their license stated; the license rule for dependencies does not apply. A free alternative must exist and stay the reference |
| **Redistributed runtimes** | third-party code that ends up inside, or next to, binaries the project distributes | same license rule, plus whatever notice the license requires in the distribution |

Non-free licenses are rejected in every category except operator-provided programs. That category has one
approved entry, Google Chrome (D-242), which the server does not support yet.

**OSI approval is not permission to copy.** That a license is OSI-approved (or otherwise
accepted) only means the component may be *used* as a dependency or tool. Incorporating
its source into this repository is a separate decision: the license must be compatible
with the project's MIT license for that use, the notices must be kept, and the code must
be listed under "Incorporated code". Some accepted licenses, such as OFL-1.1 or Watcom-1.0,
allow use and redistribution of the component but are not suitable for mixing its source
into MIT-licensed files.

See `docs/DECISIONS.md` (D-018, D-025, D-037).

Each entry gives the version, the license (SPDX id, from the package metadata) and how the
project uses it. Update this file in the same commit that adds, removes or upgrades a
component. "OSI" is the `isOsiApproved` flag of the SPDX license list
(https://github.com/spdx/license-list-data), checked on 2026-12-05; the rows added on 2026-12-22
were checked against the list of 2026-11-25.

## What Splitweb redistributes, and what it does not

The project's own obligations (notices, license texts, source locations) apply to what it
redistributes. Everything else is installed by the operator, from its own source and under its own
terms; for those components the project's obligation is to record them accurately here.

| | Components | Where recorded |
|---|---|---|
| **Redistributed by Splitweb** | the source repository: Splitweb's MIT code and the incorporated third-party code, each under its own license | "Incorporated code" |
| | the client package of release 0.5-A (`splitweb-0.5-A-win9x.zip`): the Win32 client executable, which contains Splitweb's MIT code, the incorporated code its build links and the Open Watcom C runtime, with `LICENSE.TXT`, `OWPL.TXT`, `NOTICE.TXT`, `JPEG-IJG.TXT` and `JPEG-LIC.TXT` | "Incorporated code", "Redistributed runtimes", `docs/RELEASING.md` |
| **Not redistributed: external runtime dependencies** | the servers' Python packages, installed from the Python Package Index by the operator, with the programs and libraries bundled inside their wheels | "External dependencies (server)" |
| | the browser builds and Playwright's FFmpeg build, downloaded by `playwright install` from Playwright's download server | "External dependencies (server)", "Browser builds" |
| | the operating system's packages (Xvfb, bubblewrap, the Liberation fonts, the system zlib) | "External dependencies (server)" |
| **Not redistributed: development tools** | compilers, assemblers and test tools | "Development and test tools" |

The servers are distributed as source only. "Server distribution" at the end of this file says what
would change if a server package, wheel set or container image were ever published.

## Incorporated code

Vendored under `third_party/`, or selectively reused with upstream notices in the files recorded
below, separate from Splitweb's MIT code; each `third_party/` directory keeps its notices, a
`PROVENANCE` file (source URL, SHA-256, files kept and excluded, local changes) and an
`UPSTREAM.sha256` manifest (D-129, D-132, `docs/IMAGES.md` §8).

| Component | Version | License | Use | Category |
|---|---|---|---|---|
| zlib, inflate subset (`third_party/zlib/`) | 1.3.2 | Zlib | DEFLATE decoding in libsplitweb (linked into libsplitweb and its tests since C2d and into the Win32 client since C2f; the client's Help, About carries the zlib notice) | Incorporated code |
| IJG libjpeg, decompressor subset (`third_party/libjpeg/`) | 9f | IJG | JPEG decoding in libsplitweb (linked into libsplitweb and its tests since C2d and into the Win32 client since C2f; the client's Help, About carries the IJG acknowledgement). Build-time alternative (`JPEG=ijg`) since D5 closure (D-154); the default until then. The upstream files are unchanged; the local `jconfig.h` is derived from upstream's `jconfig.txt`/`jconfig.wat`, keeps their IJG notice and is under the IJG terms (`PROVENANCE`, `CONFIG.sha256`) | Incorporated code |
| libjpeg-turbo, libjpeg API decoder subset (`third_party/libjpeg-turbo/`) | 3.2.1 | IJG for the libjpeg API code; Zlib for the SIMD source (the original-MMX i386 decoder routines and their NASM include files). Upstream `LICENSE.md` records both, and BSD-3-Clause for components not vendored here. | JPEG decoding: scalar with run-time MMX (`JPEG=turbo-mmx`, D4) is the default build since D5 closure (D-154); scalar only (`JPEG=turbo`, D3) and IJG 9f (`JPEG=ijg`) are build-time alternatives. Upstream notices retained; the upstream SIMD dispatcher and CPU detection are not used (D-149). `turbo` and `turbo-mmx` link the 8-bit lossy decoder only: the 12-bit, 16-bit and lossless files stay vendored, unchanged and unlinked, and Splitweb's `libsplitweb/src/sw_jprec.c` (MIT, interface names only) defines the 19 initialisers `jdmaster.c` still names so that they fail with `JERR_NOT_COMPILED` (D-166; revalidated on every upstream update, see `PROVENANCE`). | Incorporated code |
| `libsplitweb/src/sw_pal8_inverse.c` (derived from libjpeg-turbo 3.2.1 `src/jquant2.c`, upstream lines 628–880: `find_nearby_colors`, `find_best_colors`, `fill_inverse_cmap`; the upstream file stays vendored unchanged) | derived from libjpeg-turbo 3.2.1 | IJG (SPDX identifier `IJG` in the file header), Splitweb modifications included | Eager `8×8×8` box-pruned exact `PROTOCOL.md` §4.7 RGB555→PAL8 inverse-colormap builder (D-037, D-156, D5.4), compiled into libsplitweb and the client in every JPEG configuration (`ijg`, `turbo`, `turbo-mmx`). Third-party-derived code adapted for Splitweb: the upstream algorithm, structure and much of its code and comments are kept, restructured for a caller-supplied palette, equal `1:1:1` weights, `4×4×4` boxes (`STEP=8`, `minc=33*box`), explicit `sw_i32`/`sw_u8`/`sw_u16` widths, lowest-index tie-breaking and a flat 32 KiB LUT. Keeps the Thomas G. Lane (1991–1996) and D. R. Commander (2009, 2014–2015, 2020, 2022–2023) notices and the upstream `README.ijg` reference, adds a Splitweb modifications copyright line and the modification list. Its header `sw_pal8_inverse.h` holds no upstream code and is MIT | Incorporated code |

## External dependencies (server)

None of these is redistributed by Splitweb (see "What Splitweb redistributes"). Programs and libraries
that arrive inside another package are listed in their own rows, marked "inside".

| Component | Version | License | OSI | Accepted under | Use |
|---|---|---|---|---|---|
| Playwright for Python | 1.66.1 | Apache-2.0 | yes | OSI | browsing server (`server/browse.py`): drives Chromium over CDP; also used by the spikes |
| Playwright Core, the driver package (inside the Playwright wheel, `driver/package`) | 1.66.1 | Apache-2.0. Its `NOTICE`: Microsoft, with code derived from the Puppeteer project (Apache-2.0). The npm packages inlined into its bundles are listed, with their license texts, in `lib/*.js.LICENSE` (MIT, ISC, BSD-3-Clause, BlueOak-1.0.0); its WebP codec in `lib/webp_codec.LICENSE` (libwebp, BSD-3-Clause; Emscripten output, MIT or NCSA) | yes | OSI | the driver process that Playwright for Python starts; it speaks the Chrome DevTools Protocol to the browser |
| Node.js (inside the Playwright wheel, `driver/node`) | 26.15.1 | MIT. Its `LICENSE` also carries the licenses of the 43 components built into the binary, among them V8, ICU (Unicode-3.0), OpenSSL (Apache-2.0), libuv, llhttp, nghttp2, zlib and npm (Artistic-2.0); all are OSI-approved or permissive, and one (SipHash) is dedicated to the public domain | yes | OSI | runs the Playwright driver |
| greenlet (Playwright dependency) | 3.5.6 | MIT AND PSF-2.0 | MIT yes, PSF-2.0 no | OSI + permissive | installed by Playwright |
| chrome-headless-shell, Google's build (downloaded by `playwright install chromium-headless-shell`) | 161.0.8219.4 (Playwright browser build 1260) | not settled. The executable's `ABOUT` file reads "Google Chrome", "Copyright 2026 Google LLC. All rights reserved." and refers to Google's Terms of Service; the same archive carries Chromium's license file `LICENSE.headless_shell` (BSD-3-Clause for Chromium's own code, and the licenses of its bundled components). Google publishes no statement of which terms govern this binary | not determined | open item B1 ("Browser builds") | the default backend (`--browser shell`): renders pages. Downloaded to `~/.cache/ms-playwright`; not part of this repository. Contains no Widevine module. Decodes H.264 video and AAC audio ("AVC patent notice") |
| Chrome for Testing, Google's build (downloaded by `playwright install chromium`; Playwright's `chromium` channel) | 161.0.8219.4 (Playwright browser build 1260) | proprietary executable: Google's terms (the `ABOUT` file as above; Google's Chrome Additional Terms "apply to the executable code version of Chrome"). Its source code is Chromium's, under BSD-3-Clause and the licenses listed at `chrome://credits` | no | **not accepted under this file's policy: open nonconformity B2** ("Browser builds") | the optional headed backend (`--browser headed`) on a private Xvfb display (D-206, D-216). Downloaded to `~/.cache/ms-playwright`; not part of this repository. Contains the Widevine module (next row). Decodes H.264 video and AAC audio |
| Widevine Content Decryption Module (inside the Chrome for Testing archive, `WidevineCdm/`) | 4.10.3112.0 | proprietary. Its `LICENSE`: "You may not use, modify, sell, or otherwise distribute the Software without a separate license agreement with Google. The Software is not open source software." | no | **not accepted: part of open nonconformity B2** | not used by Splitweb. The browser offers it to pages for encrypted media (checked on the development host on 2026-12-24: available in this build, absent from the headless shell). The server neither needs nor seeks protected-media playback and never circumvents it |
| Playwright's FFmpeg build (downloaded by `playwright install` with the browsers) | Playwright build 1013 | LGPL-2.1 (`COPYING.LGPLv2.1` next to it) | yes | OSI | not used: Playwright uses it only to record video, which the server never does |
| Xvfb (system package `xvfb`, X.Org server) | 21.1.22 | MIT (X11 license family) | yes | OSI | private virtual display for the optional headed Chromium backend (D-206) |
| bubblewrap (system package `bubblewrap`) | 0.11.1 | LGPL-2.0-or-later | yes | OSI | the sandbox the headed backend runs its Xvfb in (D-206); executed as a separate program, not linked |
| Pillow | 13.0.0 | MIT-CMU | no (an HPND variant; HPND is OSI-approved) | permissive | browsing server: decodes the page screenshot and crops images; both servers: encode baseline JPEG images (protocol 0.4, C2g; D-137 U9, U12) through the bundled libjpeg-turbo (row below); tests and spike analyzer; `libsplitweb/tests/bench/gen_bench.py` (input generator of the controlled decoder benchmark) |
| libjpeg-turbo (bundled in the Pillow wheel) | 3.2.0 | IJG (the wheel's licence file carries the IJG terms under "LIBJPEG"); libjpeg-turbo's own terms add BSD-3-Clause and Zlib for parts of it | IJG no (FSF-free); BSD-3-Clause and Zlib yes | OSI + permissive | the JPEG encoder Pillow calls for the servers' JPEG image forms. The IJG terms ask for this acknowledgement: the servers use software from the Independent JPEG Group, through libjpeg-turbo |
| Other native libraries inside the Pillow wheel (`pillow.libs/`; versions from the wheel's SBOM and file names) | FreeType 2.14.3, HarfBuzz 14.5.0, raqm 0.11.0, Little CMS 2.19.1, libtiff 4.7.2, libwebp 1.6.0 (with libsharpyuv, demux and mux), libavif 1.4.2, OpenJPEG 2.5.4, libpng 1.6.58, liblzma 5.8.4, Zstandard 1.5.7, Brotli 1.2.0, libxcb 1.17.0, libXau 1.0.9 | FreeType: FTL (FreeType is offered under FTL or GPL-2.0; the SBOM records FTL); HarfBuzz, raqm, Little CMS, Brotli: MIT; libtiff: libtiff; libwebp: BSD-3-Clause; libavif, OpenJPEG: BSD-2-Clause; libpng: libpng-2.0; liblzma: 0BSD; Zstandard: BSD-3-Clause; libxcb: X11; libXau: MIT-open-group. The wheel's `licenses/LICENSE` carries these texts and those of components compiled into them (AOM, dav1d, libyuv, bzip2) | FTL, libtiff, libpng-2.0, X11, MIT-open-group: no; the others yes | OSI + permissive (FTL and X11 are FSF-free; libtiff, libpng-2.0 and MIT-open-group are permission notices of the same kind as Pillow's own MIT-CMU) | loaded with Pillow; the servers use Pillow for PNG and JPEG images only. Pillow also finds the system's FriBiDi (LGPL-2.1-or-later) at run time if installed; it is not in the wheel. The SBOM also names libimagequant (GPL-3.0-or-later), which this wheel does not contain (`PIL.features` reports it unavailable) |
| Python `zlib` module (standard library), linking zlib | zlib 1.3.1 on the development host (`zlib.ZLIB_RUNTIME_VERSION`) | Python-2.0 (the module, as part of the standard library row below), Zlib (the library) | yes | OSI | both servers: DEFLATE image forms (protocol 0.4, C2g; D-137 U12); the system's zlib, not bundled |
| NumPy | 2.5.5 | BSD-3-Clause AND 0BSD AND MIT AND Zlib AND CC0-1.0 (the package metadata). The wheel also bundles, in `numpy.libs/`, OpenBLAS (BSD-3-Clause) with LAPACK (BSD-3-Clause-Open-MPI) and the GCC runtime library libgfortran (GPL-3.0-or-later WITH GCC-exception-3.1, which permits this use); its `LICENSE.txt` records them | yes except CC0-1.0 | OSI + permissive | browsing server: converts image crops to the client's pixel format; spike analyzer; libsplitweb JPEG study tools (`tests/jpeg_study.py`, `tests/jpeg_corpus/`); `libsplitweb/tests/bench/gen_bench.py` (input generator of the controlled decoder benchmark) |
| Liberation fonts (system package `fonts-liberation`) | 2.1.5 | OFL-1.1 | yes | OSI | browsing server: Chromium draws pages with them and the server reads their advance widths (D-091). Read from the system font directories through fontconfig; not bundled. If the server ever bundles them, the OFL text goes next to them |

## Browser builds

The browsers Playwright 1.66.1 downloads are Google's builds, not builds of the open-source
Chromium project: chrome-headless-shell for the default backend and Chrome for Testing for the
headed backend. Chromium's BSD-3-Clause license governs Chromium's source code; it does not by itself
describe these executables. The project never redistributes them (D-216 pins the version and checks
the executable; it does not bundle it). Security: Chromium's own guidance on these two builds is
quoted in `docs/RUNNING.md` 5.2.

**Open items (2026-12-22).** Neither is a permanent exception to the policy at the top of this file.

- **B1. chrome-headless-shell: license classification unresolved.** The archive carries Chromium's
  full license file, but its `ABOUT` file names Google Chrome, Google's copyright with all rights
  reserved, and Google's Terms of Service. Google publishes no license statement specific to this
  build. Until that is settled, the build is treated as possibly governed by Google's terms, and
  it is not redistributed in any form.
- **B2. Chrome for Testing and its Widevine module do not meet the policy.** The executable is under
  Google's terms and contains the Widevine module, whose license is explicitly non-free. This is
  recorded as an open nonconformity, not accepted as an exception. It is confined to the optional,
  experimental headed backend, which the operator installs and selects; the default backend does
  not use this archive. It is to be resolved by the choice of a production browser
  (`docs/RUNNING.md` 5.2, "Browser builds and security updates"), and no package, image or service
  may include this archive.

**AVC patent notice.** Both builds decode H.264 (AVC) video and AAC audio (checked on the
development host on 2026-12-22, and on 2026-12-24 for 161.0.8219.4: `canPlayType` answers "probably" for both in each build). Google's
Chrome and ChromeOS Additional Terms of Service (last modified 30 September 2025), which "apply to the
executable code version of Chrome", carry this notice:

> THIS PRODUCT IS LICENSED UNDER THE AVC PATENT PORTFOLIO LICENSE FOR THE PERSONAL USE OF A
> CONSUMER OR OTHER USES IN WHICH IT DOES NOT RECEIVE REMUNERATION TO (i) ENCODE VIDEO IN
> COMPLIANCE WITH THE AVC STANDARD (“AVC VIDEO”) AND/OR (ii) DECODE AVC VIDEO THAT WAS ENCODED BY A
> CONSUMER ENGAGED IN A PERSONAL ACTIVITY AND/OR WAS OBTAINED FROM A VIDEO PROVIDER LICENSED TO
> PROVIDE AVC VIDEO. NO LICENSE IS GRANTED OR SHALL BE IMPLIED FOR ANY OTHER USE. ADDITIONAL
> INFORMATION MAY BE OBTAINED FROM MPEG LA, L.L.C. SEE HTTPS://WWW.VIA-LA.COM

The pool's administrator, Via LA, summarises the end user's right as use "for personal and consumer
(including internal business) purposes without remuneration but not for other uses", and states
that "the actual License agreement provides the only definitive and reliable statement of license
terms". How the notice is read here (an engineering reading, not legal advice):

- It is a patent notice, separate from the copyright licenses above. It grants nothing for uses with
  remuneration: a paid service, or one run as part of a paid offering, is outside it.
- A person running the server for their own browsing, without remuneration, is within "the personal
  use of a consumer". A use without remuneration by an organisation for its internal purposes
  appears to fall within "other uses in which it does not receive remuneration" and Via LA's
  "internal business" wording. Whether "it" means the user, and whether an indirect benefit counts as
  remuneration, is not defined in the notice; such uses are therefore not treated as settled.
- Decoding is granted only for video encoded by a consumer in a personal activity or obtained from a
  licensed video provider. Splitweb cannot check this for a site's video; it is the same condition
  any user of these builds is under.
- The server sends the client still images captured from the page, never AVC video. The notice does
  not address sending decoded pictures to a second device.
- Whether Google's AVC license covers Chrome for Testing and chrome-headless-shell at all is not
  stated anywhere Google publishes (B1). An open-source Chromium build that decodes H.264 carries no
  such notice and no license from Google; moving to one does not resolve the patent question unless
  the build leaves H.264 out.

**Review result.** No confirmed violations were identified within the audited scope: the
repository, the 0.5-A client package, and the server's dependencies as installed on the development
host, reviewed on 2026-12-19 and again on 2026-12-22. This is a technical review, not legal advice;
B1, B2 and the AVC reading above remain open, and any redistribution of server components or any
shared or paid service needs the review described in "Server distribution".

## Development and test tools

| Component | Version | License | OSI | Accepted under | Use |
|---|---|---|---|---|---|
| Python standard library | 3.14 | Python-2.0 | yes | OSI | everything in Python |
| GCC (system package `gcc`) | 15.2.0 | GPL-3.0-or-later WITH GCC-exception-3.1 | yes | OSI | builds and tests libsplitweb (`-std=c89 -pedantic`), sanitizers, stack-usage measurement |
| GNU Binutils (system package `binutils`) | 2.46 | GPL-3.0-or-later | yes | OSI | `objdump`: the disassembler of the instruction-set checks (`client-win32/tests/isa486.py`, `check_exe.py`, `audit_mmx.py`, `libsplitweb/tests/qemu_trace_isa.py`); `ar` for the host test archives. A tool only |
| GCC cross compiler for s390x (`gcc-s390x-linux-gnu`) | 15.2.0 | GPL-3.0-or-later WITH GCC-exception-3.1 | yes | OSI | big-endian build of the libsplitweb tests |
| GNU C library for s390x (`libc6-dev-s390x-cross`) | 2.43 | LGPL-2.1-or-later | yes | OSI | linked statically into the big-endian test executable, which stays on the development host and is never distributed |
| Clang and LLVM (`clang-21`, `llvm-21`) | 21.1.8 | Apache-2.0 WITH LLVM-exception | yes | OSI | second compiler for libsplitweb; libFuzzer |
| LLVM compiler-rt (`libclang-rt-21-dev`) | 21.1.8 | Apache-2.0 WITH LLVM-exception | yes | OSI | AddressSanitizer, UndefinedBehaviorSanitizer and libFuzzer runtimes, in test builds only |
| QEMU user-mode emulation (system package `qemu-user`) | 10.2.1 | GPL-2.0-only (and other licenses for some parts) | yes | OSI | runs the big-endian (s390x) libsplitweb tests on the development host, and the OpenWatcom Linux build of the libsplitweb tests under the i386 CPU models of the D4 dispatch checks (emulation only). A tool only; no QEMU code enters the repository |
| Open Watcom C/C++ | 2.0 beta (Linux x86-64 host), upstream `2026-12-05-Build`; archive `ow-snapshot.tar.xz`, SHA-256 `04dad87fb4193e697cdfb6ad3a32c92c8ea58ae1e4aa2dddddfedd52b25753d5` | Watcom-1.0 (Sybase Open Watcom Public License 1.0) | yes (not FSF-free) | OSI | C compiler, linker and disassembler for the Windows 95 and 16-bit builds of libsplitweb and the Win32 client (D-062). Installed outside the repository; not part of it. Provenance level: dated-release match (see "Open Watcom toolchain and runtime", D-132) |
| NASM (the Netwide Assembler) | 3.02; source archive `nasm-3.02.tar.xz`, SHA-256 `87336eba53b4acfe917424ab5d500d2b0054d9f5148d35c2273ccf2cfb712f0d` (computed locally: upstream publishes no checksum or signature; the archive's `git.id` matches the upstream tag `nasm-3.02`) | BSD-2-Clause | yes | OSI | assembles the vendored libjpeg-turbo MMX routines to COFF for `JPEG=turbo-mmx` (D4, D-149); built from source on the development host with the system GCC. The build checks the version. Installed outside the repository; not part of it |

## Planned development tools (not used yet)

None.

## Redistributed runtimes

| Component | Version | License | OSI | Accepted under | Use |
|---|---|---|---|---|---|
| Open Watcom C runtime (`clib3r.lib`) | same as the compiler | Watcom-1.0 | yes (not FSF-free) | OSI | linked statically and unmodified into the Win32 client (and into the libsplitweb test executable `sw_test.exe`, built locally, not distributed). The client carries the OWPL notice in Help, About (`a351ac2`); `OWPL.TXT` and `NOTICE.TXT` ship with every binary release (D-132). First published in the client package of release 0.5-A (`docs/RELEASE-NOTES-0.5-A.md`) |

## Open Watcom toolchain and runtime

Technical interpretation, not legal advice. Decisions: D-018 and D-132. Release procedure:
`docs/RELEASING.md`.

### Toolchain

| Item | Value |
|---|---|
| Product | Open Watcom C/C++ 2.0 beta, Linux x86-64 host |
| Compiler banner | `Open Watcom C x86 32-bit Optimizing Compiler`, `Version 2.0 beta Dec  5 2026 08:28:46 (64-bit)` |
| Linker banner | `Open Watcom Linker Version 2.0 beta Dec  5 2026 08:25:15 (64-bit)` |
| Archive | `ow-snapshot.tar.xz`, SHA-256 `04dad87fb4193e697cdfb6ad3a32c92c8ea58ae1e4aa2dddddfedd52b25753d5`, downloaded 2026-12-05 from the rolling upstream release `Current-build` |
| Dated release | byte-identical to the asset of https://github.com/open-watcom/open-watcom-v2/releases/tag/2026-12-05-Build (checked 2026-12-09) |
| Upstream revision | commit `863c45c6e5a507a5466c38fbbb7cf1171b23c5f8` (tree `f38c06769c702fc906cd53a96f87460cc319464b`), qualified under "Provenance level" below |
| Runtime source | https://github.com/open-watcom/open-watcom-v2/tree/863c45c6e5a507a5466c38fbbb7cf1171b23c5f8/bld/clib |
| Client options | `wcc386 -q -bt=nt -4r -fpc -ox -wx -we` (libsplitweb also `-za`); `wlink system win95 option map` |

The installed `wcc386`, `wlink`, `license.txt`, `clib3r.lib`, `kernel32.lib`, `user32.lib` and
`gdi32.lib` are byte-identical to the archive (checked 2026-12-09).

### What is linked

- Statically: `clib3r.lib` only: 109 modules in the link map of the release candidate (the 2026-12-16 build of
  `d229243`; the count follows the runtime functions the program uses) (startup `cstrtwwt`/`wmainwnt`/`mainwnt`/`initrtns`,
  near heap, string, memory and multibyte functions, environment, exception and signal handling
  `excptwnt`/`signlwnt`/`fclex387`, code-generator support `i8d`/`i8m`/`__stos`).
- Import libraries `kernel32.lib`, `user32.lib`, `gdi32.lib` (stubs only; the code is in Windows).
- Loaded at run time: WSOCK32, COMDLG32 and two GDI32 functions.
- No Open Watcom DLL. The runtime is unmodified.

### Runtime copyright notices

- String embedded in the executable: "Open Watcom C/C++32 Run-Time system. Copyright (c) Open
  Watcom Contributors 2002-2026. Portions Copyright (C) Sybase, Inc. 1988-2002."
- Runtime source file headers: "Copyright (c) 2002-YYYY The Open Watcom Contributors. All Rights
  Reserved." and "Portions Copyright (c) 1983-2002 Sybase, Inc. All Rights Reserved."

### How the OWPL 1.0 clauses are applied

| Clause | Application |
|---|---|
| §4 (Larger Work) | the client binary combines MIT code with Covered Code (the runtime); the OWPL keeps applying to the runtime portion, MIT to Splitweb's own code. No runtime or linker-output exception is assumed |
| §2.2(a), §2.1 | the runtime is linked unmodified; its copyright notices are not removed; the license text ships as `OWPL.TXT`; no Open Watcom source is distributed |
| §2.2(b), (c) | not applicable while the runtime is unmodified; they would apply if runtime or startup code were changed or replaced |
| §2.2(d) | notice in the program (Help, About; checked by `client-win32/tests/check_exe.py`) and in `NOTICE.TXT` and the release notes, with the runtime source location pinned to the upstream commit |
| §2.2(e) | `NOTICE.TXT` states that the runtime portions remain under the OWPL and that differing terms are offered by the Splitweb author alone |

### Unresolved interpretations (D-132)

- Whether a notice reachable from Help, About is "prominent" under §2.2(d); the license does not
  define the term. A notice also shown at startup would be a more cautious reading.
- How specific the source location must be; the pinned commit is a precaution.
- The toolchain revision is not reproduced (see below).

### Provenance level

Dated-release match: inferred from upstream CI evidence (the tag points to the commit; the
scheduled workflow "Release Build (daily and monthly)" ran on it on 2026-12-05, 08:10 to 09:39
UTC, and the compiler and linker build times above fall inside that run). It is not confirmed
by an independent rebuild of the toolchain.

### Historical development binaries (not to be published)

Executables were built during development and validated on the project's own test machines.
None of them has been released (release 0.5-A, published later, is not one of them). The Git
hosting showed no release or tag when checked on 2026-12-12, but that does not prove that no
copy was ever passed on by other means; that part of the
distribution history is not established. The label shown in a binary is not enough to
identify it: two different executables are labelled "0.3-B". Each is identified by its SHA-256.

| Label shown | SHA-256 | Size | Source commit | Build | Validation | Notices in the executable | Status |
|---|---|---|---|---|---|---|---|
| none (protocol 0.1) | `86170323666d7d6e31711631d5efaf721daf96b8af08046d08affc1f7f84ad93` | 163 840 | `94b692a`, probable (PE time stamp one minute before the commit; not rebuilt) | Open Watcom 2.0 beta (toolchain above), no codecs | one P233 job, 2026-12-08 | Open Watcom runtime copyright string only; no About box, no OWPL source notice, no MIT notice | local development artefact; not to be published |
| none (protocol 0.2) | `130d396ac7bed77eed793676af2965657203a98de959f60b6619500838fd64ff` | 165 888 | `4ec309d`, probable (as above) | as above | one P233 job, 2026-12-08 | as above | as above |
| 0.3-M2 | `d4fcd3af3ff43ce82da51dcc17427841a9de770d2851ba517495eedaf69d137e` | 182 784 | `7da14cf` | as above | M2 hardware validation, 2026-12-09 | as above | as above (D-118, D-132) |
| 0.3-B (hardware-validated) | `e2203550eb1b0e6d9b096937340c77b9d5b91d61f1c53e98d219f75e757660e3` | 184 832 | `64c3674` (PE time stamp 14 s before the commit) | as above | checkpoint B hardware run, 2026-12-09 | as above: it predates Help, About (`a351ac2`) | as above |
| 0.3-B (later builds) | various | — | `a351ac2` to before `c6b7296` | as above | host only | Help, About with the MIT, OWPL and runtime notices | not hardware-validated; not released |

The link maps and objects of these builds were not preserved and are not reconstructed. They
contain the Open Watcom C runtime (OWPL 1.0) and Splitweb's MIT code only. A binary without
the OWPL §2.2(d) notice must not be Deployed, so none of them may be published. Building,
keeping and running them on the project's own machines for development is internal research
and development use under the OWPL's definition of Deploy (§1.4); this is an engineering
reading, not legal advice. Any historical binary considered for publication needs its own
verification against the requirements of `docs/RELEASING.md` first. The hardware-validated
0.3-B package is kept unchanged as the validation record, and so are the others.

Help, About exists from `a351ac2`. Executables built since then carry the notices, which
`client-win32/tests/check_exe.py` checks. The client's version label changes whenever the notice content
changes (`CONTRIBUTING.md`, D-157), so that a label identifies one notice state.

## Server distribution

The servers are distributed as source only. Their Python dependencies are installed by the
user from the Python Package Index (`server/requirements.txt`). What each form of distribution
would involve:

| Form | Project's obligations for the dependencies |
|---|---|
| Server source in this repository, dependencies installed from PyPI by the user | none beyond the inventory above: the project redistributes no dependency |
| Redistributing Python wheels (for example an offline wheel set) | each wheel's licence files and notices go with it, including those of the native libraries it bundles |
| A self-contained server bundle (virtual environment, installer, frozen executable) | as for wheels, plus Python and its standard library (Python-2.0). The browser builds Playwright downloads must not be bundled ("Browser builds", B1 and B2; the Widevine module forbids distribution); a bundle would need a browser whose license allows redistribution, with its notices |
| A container image | everything in the image that is redistributed: the above, plus the base system's packages |

The programs and native libraries inside the Playwright, Pillow and NumPy wheels are listed in
"External dependencies (server)"; each wheel carries their licenses (Pillow also an SBOM under
`sboms/` in its `.dist-info`). They are used, not redistributed, by the project today.

**Release gate.** No wheel set, server bundle or container image is published until its
bundled native and Python dependencies have been inventoried from the artefact itself (the
wheels' licence and SBOM files, a local licence scan) and their notices are included. This
inventory is not drawn up in advance for hypothetical forms of distribution.
