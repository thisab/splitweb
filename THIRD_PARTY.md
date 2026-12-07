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

None. No third-party source code is copied into this repository.

## External dependencies (server)

| Component | Version | License | OSI | Accepted under | Use |
|---|---|---|---|---|---|
| Playwright for Python | 1.65.3 | Apache-2.0 | yes | OSI | browsing server (`server/browse.py`): drives Chromium over CDP; also used by the spikes |
| greenlet (Playwright dependency) | 3.5.6 | MIT AND PSF-2.0 | MIT yes, PSF-2.0 no | OSI + permissive | installed by Playwright |
| Chromium (Chrome Headless Shell, downloaded by Playwright) | 159.0.8154.6 | BSD-3-Clause, plus the licenses of its bundled components | yes | OSI | renders pages. Downloaded to `~/.cache/ms-playwright`; not part of this repository |
| Chromium (full build, downloaded by Playwright) | 159.0.8154.6 | BSD-3-Clause, plus the licenses of its bundled components | yes | OSI | spikes only: headed execution mode under Xvfb (D-054). The browsing server uses the headless shell. Downloaded to `~/.cache/ms-playwright`; not part of this repository |
| Pillow | 13.0.0 | MIT-CMU | no (an HPND variant; HPND is OSI-approved) | permissive | browsing server: decodes the page screenshot and crops images; tests and spike analyzer |
| NumPy | 2.5.5 | BSD-3-Clause AND 0BSD AND MIT AND Zlib AND CC0-1.0 | yes except CC0-1.0 | OSI + permissive | browsing server: converts image crops to the client's pixel format; spike analyzer |
| Liberation fonts (system package `fonts-liberation`) | 2.1.5 | OFL-1.1 | yes | OSI | browsing server: Chromium draws pages with them and the server reads their advance widths (D-091). Read from the system font directories through fontconfig; not bundled. If the server ever bundles them, the OFL text goes next to them |

## Development and test tools

| Component | Version | License | OSI | Accepted under | Use |
|---|---|---|---|---|---|
| Python standard library | 3.14 | Python-2.0 | yes | OSI | everything in Python |
| Xvfb (system package `xvfb`, X.Org server) | 21.1.22 | MIT (X11 license family) | yes | OSI | virtual display for headed Chromium (`xvfb-run`); fingerprint experiment |
| GCC (system package `gcc`) | 15.2.0 | GPL-3.0-or-later WITH GCC-exception-3.1 | yes | OSI | builds and tests libsplitweb (`-std=c89 -pedantic`), sanitizers, stack-usage measurement |
| GCC cross compiler for s390x (`gcc-s390x-linux-gnu`) | 15.2.0 | GPL-3.0-or-later WITH GCC-exception-3.1 | yes | OSI | big-endian build of the libsplitweb tests |
| GNU C library for s390x (`libc6-dev-s390x-cross`) | 2.43 | LGPL-2.1-or-later | yes | OSI | linked statically into the big-endian test executable, which stays on the development host and is never distributed |
| Clang and LLVM (`clang-21`, `llvm-21`) | 21.1.8 | Apache-2.0 WITH LLVM-exception | yes | OSI | second compiler for libsplitweb; libFuzzer |
| LLVM compiler-rt (`libclang-rt-21-dev`) | 21.1.8 | Apache-2.0 WITH LLVM-exception | yes | OSI | AddressSanitizer, UndefinedBehaviorSanitizer and libFuzzer runtimes, in test builds only |
| QEMU user-mode emulation (system package `qemu-user`) | 10.2.1 | GPL-2.0-only (and other licenses for some parts) | yes | OSI | runs the big-endian (s390x) libsplitweb tests on the development host. A tool only; no QEMU code enters the repository |
| Open Watcom v2 | `Current-build` snapshot of 2026-12-05, archive SHA-256 `04dad87fb4193e697cdfb6ad3a32c92c8ea58ae1e4aa2dddddfedd52b25753d5` | Watcom-1.0 (Sybase Open Watcom Public License 1.0) | yes (not FSF-free) | OSI | C compiler, linker and disassembler for the Windows 95 and 16-bit builds of libsplitweb (D-062). Installed under the developer's home directory; not part of this repository |

## Planned development tools (not used yet)

None.

## Redistributed runtimes (planned)

| Component | Version | License | OSI | Accepted under | Use |
|---|---|---|---|---|---|
| Open Watcom v2 C runtime | same as the compiler | Watcom-1.0 | yes (not FSF-free) | OSI | linked statically into the libsplitweb test executable (`sw_test.exe`, built locally, not distributed) and, from 2.5c, into the Win32 client binary. Each distributed binary carries the OWPL notice (D-018, D-025): an About box line, a line in README.md, and the license text shipped next to the binary |
