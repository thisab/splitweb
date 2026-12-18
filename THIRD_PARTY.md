# Third-party components

This file records every piece of third-party software the project uses, in four
categories that have different rules:

| Category | What it is | Rule |
|---|---|---|
| **Incorporated code** | third-party source copied, adapted or vendored into this repository | allowed only under a license compatible with MIT, with its copyright and license notices kept next to the code and listed here. Never from GPL or LGPL projects (Wine, ReactOS, DOSEMU, QEMU, 86Box and others); reading them for reference is fine, copying is not |
| **External dependencies** | software the project's programs load or drive at run time, installed separately | the license must be OSI-approved, or a well-known permissive license that is FSF-free and compatible with MIT (for example MIT-CMU, PSF-2.0, CC0-1.0) |
| **Development tools** | compilers, test and analysis tools, used to build or check the project but not shipped | same license rule as external dependencies |
| **Redistributed runtimes** | third-party code that ends up inside, or next to, binaries the project distributes | same license rule, plus whatever notice the license requires in the distribution |

Non-free licenses are rejected in every category.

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
(https://github.com/spdx/license-list-data), checked on 2026-12-05.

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

| Component | Version | License | OSI | Accepted under | Use |
|---|---|---|---|---|---|
| Playwright for Python | 1.65.3 | Apache-2.0 | yes | OSI | browsing server (`server/browse.py`): drives Chromium over CDP; also used by the spikes |
| greenlet (Playwright dependency) | 3.5.6 | MIT AND PSF-2.0 | MIT yes, PSF-2.0 no | OSI + permissive | installed by Playwright |
| Chromium (Chrome Headless Shell, downloaded by Playwright) | 159.0.8154.6 | BSD-3-Clause, plus the licenses of its bundled components | yes | OSI | renders pages. Downloaded to `~/.cache/ms-playwright`; not part of this repository |
| Chromium (full build, downloaded by Playwright) | 159.0.8154.6 | BSD-3-Clause, plus the licenses of its bundled components | yes | OSI | spikes only: headed execution mode under Xvfb (D-054). The browsing server uses the headless shell. Downloaded to `~/.cache/ms-playwright`; not part of this repository |
| Pillow | 13.0.0 | MIT-CMU | no (an HPND variant; HPND is OSI-approved) | permissive | browsing server: decodes the page screenshot and crops images; both servers: encode baseline JPEG images (protocol 0.4, C2g; D-137 U9, U12) through the bundled libjpeg-turbo (row below); tests and spike analyzer; `libsplitweb/tests/bench/gen_bench.py` (input generator of the controlled decoder benchmark) |
| libjpeg-turbo (bundled in the Pillow wheel) | 3.2.0 | IJG (the wheel's licence file carries the IJG terms under "LIBJPEG"); libjpeg-turbo's own terms add BSD-3-Clause and Zlib for parts of it | IJG no (FSF-free); BSD-3-Clause and Zlib yes | OSI + permissive | the JPEG encoder Pillow calls for the servers' JPEG image forms. The IJG terms ask for this acknowledgement: the servers use software from the Independent JPEG Group, through libjpeg-turbo |
| Python `zlib` module (standard library), linking zlib | zlib 1.3.1 on the development host (`zlib.ZLIB_RUNTIME_VERSION`) | Python-2.0 (the module, as part of the standard library row below), Zlib (the library) | yes | OSI | both servers: DEFLATE image forms (protocol 0.4, C2g; D-137 U12); the system's zlib, not bundled |
| NumPy | 2.5.5 | BSD-3-Clause AND 0BSD AND MIT AND Zlib AND CC0-1.0 | yes except CC0-1.0 | OSI + permissive | browsing server: converts image crops to the client's pixel format; spike analyzer; libsplitweb JPEG study tools (`tests/jpeg_study.py`, `tests/jpeg_corpus/`); `libsplitweb/tests/bench/gen_bench.py` (input generator of the controlled decoder benchmark) |
| Liberation fonts (system package `fonts-liberation`) | 2.1.5 | OFL-1.1 | yes | OSI | browsing server: Chromium draws pages with them and the server reads their advance widths (D-091). Read from the system font directories through fontconfig; not bundled. If the server ever bundles them, the OFL text goes next to them |

## Development and test tools

| Component | Version | License | OSI | Accepted under | Use |
|---|---|---|---|---|---|
| Python standard library | 3.14 | Python-2.0 | yes | OSI | everything in Python |
| Xvfb (system package `xvfb`, X.Org server) | 21.1.22 | MIT (X11 license family) | yes | OSI | virtual display for headed Chromium (`xvfb-run`); fingerprint experiment |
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

## Redistributed runtimes (planned)

| Component | Version | License | OSI | Accepted under | Use |
|---|---|---|---|---|---|
| Open Watcom C runtime (`clib3r.lib`) | same as the compiler | Watcom-1.0 | yes (not FSF-free) | OSI | linked statically and unmodified into the Win32 client (and into the libsplitweb test executable `sw_test.exe`, built locally, not distributed). The client carries the OWPL notice in Help, About (`a351ac2`); `OWPL.TXT` and `NOTICE.TXT` ship with every binary release (D-132). No binary has been released yet |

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
None of them has been released. The Git hosting shows no release or tag (checked 2026-12-12),
but that does not prove that no copy was ever passed on by other means; that part of the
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
| A self-contained server bundle (virtual environment, installer, frozen executable) | as for wheels, plus Python and its standard library (Python-2.0), and Chromium's licence notices if the browser is bundled |
| A container image | everything in the image that is redistributed: the above, plus the base system's packages |

The Pillow 13.0.0 wheel bundles native libraries besides libjpeg-turbo: on the development
host, `pillow.libs/` holds freetype, harfbuzz, libpng, libtiff, libwebp (with demux and mux),
libsharpyuv, OpenJPEG, Little CMS, libavif, brotli, zstd, liblzma, libxcb and libXau. The
wheel carries their licences under `licenses/` and an SBOM under `sboms/` in its
`.dist-info`. Playwright's wheel bundles a Node.js driver. These components are used, not
redistributed, by the project today.

**Release gate.** No wheel set, server bundle or container image is published until its
bundled native and Python dependencies have been inventoried from the artefact itself (the
wheels' licence and SBOM files, a local licence scan) and their notices are included. This
inventory is not drawn up in advance for hypothetical forms of distribution.
