# Third-party components

Every dependency of Splitweb must be free and open source, under a license that is either:

- **OSI-approved**, or
- a **well-known permissive license** that is FSF-free and compatible with MIT (for example
  MIT-CMU, PSF-2.0 or CC0-1.0).

Non-free licenses are rejected. Code under licenses incompatible with MIT (GPL, LGPL) is
never copied into the repository; reading such projects for reference is fine. See
`docs/DECISIONS.md` (D-018, D-025).

This file lists each dependency: version, license (SPDX id, from the package metadata) and
how the project uses it. Update it in the same commit that adds, removes or upgrades a
dependency. "OSI" is the `isOsiApproved` flag of the SPDX license list
(https://github.com/spdx/license-list-data), checked on 2026-12-05.

## Runtime dependencies (server)

| Component | Version | License | OSI | Accepted under | Use |
|---|---|---|---|---|---|
| Playwright for Python | 1.65.3 | Apache-2.0 | yes | OSI | drives Chromium over CDP (spike; server from milestone 2) |
| greenlet (Playwright dependency) | 3.5.6 | MIT AND PSF-2.0 | MIT yes, PSF-2.0 no | OSI + permissive | installed by Playwright |
| Chromium (Chrome Headless Shell, downloaded by Playwright) | 159.0.8154.6 | BSD-3-Clause, plus the licenses of its bundled components | yes | OSI | renders pages. Downloaded to `~/.cache/ms-playwright`; not part of this repository |

## Development and test tools

| Component | Version | License | OSI | Accepted under | Use |
|---|---|---|---|---|---|
| Pillow | 13.0.0 | MIT-CMU | no (an HPND variant; HPND is OSI-approved) | permissive | spike analyzer: rebuilds pages and diffs them against screenshots |
| NumPy | 2.5.5 | BSD-3-Clause AND 0BSD AND MIT AND Zlib AND CC0-1.0 | yes except CC0-1.0 | OSI + permissive | spike analyzer: image metrics |
| Liberation fonts (system package `fonts-liberation`) | 2.1.5 | OFL-1.1 | yes | OSI | read from `/usr/share/fonts`; not bundled. If the server ever bundles them, the OFL text goes next to them |
| Python standard library | 3.14 | Python-2.0 | yes | OSI | everything in Python |

## Planned build tools (not used yet)

| Component | Version | License | OSI | Accepted under | Use |
|---|---|---|---|---|---|
| Open Watcom v2 | to be pinned in milestone 2.5 | Watcom-1.0 (Sybase Open Watcom Public License 1.0) | yes (not FSF-free) | OSI | C compiler, linker and C runtime for the Win32 client. Client binaries that link its runtime carry the OWPL notice (D-018): an About box line, a line in README.md, and the license text shipped next to the binary |
