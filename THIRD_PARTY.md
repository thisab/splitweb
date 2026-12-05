# Third-party components

Every dependency of Splitweb must be open source (an OSI-approved license). This file
lists each one: version, license (SPDX id, taken from the package metadata) and how the
project uses it. Update it in the same commit that adds, removes or upgrades a dependency.

The "OSI" column is the `isOsiApproved` flag of the SPDX license list
(https://github.com/spdx/license-list-data), checked on 2026-12-05.

## Runtime dependencies (server)

| Component | Version | License | OSI | Use |
|---|---|---|---|---|
| Playwright for Python | 1.65.3 | Apache-2.0 | yes | drives Chromium over CDP (spike; server from milestone 2) |
| greenlet (Playwright dependency) | 3.5.6 | MIT AND PSF-2.0 | MIT yes, PSF-2.0 **no** | installed by Playwright |
| Chromium (Chrome Headless Shell, downloaded by Playwright) | 159.0.8154.6 | BSD-3-Clause, plus the licenses of its bundled components | yes | renders pages. Downloaded to `~/.cache/ms-playwright`; not part of this repository |

## Development and test tools

| Component | Version | License | OSI | Use |
|---|---|---|---|---|
| Pillow | 13.0.0 | MIT-CMU | **no** (an HPND variant; HPND itself is OSI-approved) | spike analyzer: rebuilds pages and diffs them against screenshots |
| NumPy | 2.5.5 | BSD-3-Clause AND 0BSD AND MIT AND Zlib AND CC0-1.0 | all yes except CC0-1.0 | spike analyzer: image metrics |
| Liberation fonts (system package `fonts-liberation`) | 2.1.5 | OFL-1.1 | yes | read from `/usr/share/fonts`; not bundled. If the server ever bundles them, the OFL text goes next to them |
| Python standard library | 3.14 | Python-2.0 | yes | everything in Python |

## Planned build tools (not used yet)

| Component | Version | License | OSI | Use |
|---|---|---|---|---|
| Open Watcom v2 | to be pinned in milestone 2.5 | Watcom-1.0 (Sybase Open Watcom Public License 1.0) | yes (not FSF-free) | C compiler, linker and C runtime for the Win32 client. Conditions for distributing client binaries are in `docs/DECISIONS.md` (D-018) |

## Open question

Pillow (MIT-CMU), greenlet (PSF-2.0 part) and NumPy (CC0-1.0 part) are free software but not
OSI-approved by the strict SPDX flag. See `docs/DECISIONS.md` (D-018) for the options.
