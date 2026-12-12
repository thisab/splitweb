# Releasing the Win32 client (binary release checklist)

**Status (2026-12-11).** No binary release exists, and there is no 0.4 release. Every component in the tree speaks protocol 0.4 (the servers since C2g step g3); the Win32 client 0.4-A has run on one physical machine against the synthetic server (Pentium MMX 233, 2026-12-11), and the physical validation of checkpoint D and E is still to come. The manual package remains the validated 0.3-B package (protocol 0.3, not compatible with the current servers) and is not a release. The validated client 0.3-M2 is not to be
published: it has no About box and no OWPL notice (D-132), and the release gate of D-118 stands.
The public binary release waits for checkpoint E (protocol 0.4). This checklist is a technical
procedure, not legal advice, and completing it is not a claim of compliance. Decisions: D-018,
D-118, D-132. Component records: `THIRD_PARTY.md`.

## 1. Toolchain identity

Record, for the release build:

- compiler and linker banners (`wcc386`, `wlink`);
- the toolchain archive's SHA-256, and that the installed files used by the build are
  byte-identical to it;
- the dated upstream release whose asset is byte-identical to the archive, the commit its tag
  points to, and the upstream CI run that built it.

State the provenance level reached, and never a higher one:

| Level | Wording | Release |
|---|---|---|
| Reproduced | confirmed by an independent rebuild | allowed |
| Dated-release match | inferred from CI evidence, not independently confirmed | allowed, worded as shown |
| Rolling only | not sufficient for a release | not allowed |

Rules:

- Install from a dated release, or match the archive to one, before publishing.
- Preserve the archive before the release build (section 7).
- The released executable is the hardware-validated build. A toolchain change means a new build
  and a new validation.

## 2. Link evidence

- Build with `option map`; keep the map.
- The map's time stamp equals the executable's PE time stamp.
- The map lists only `clib3r`, `kernel32`, `user32` and `gdi32` as libraries.
- `make check` in `client-win32` passes: imports, 486/387 instruction baseline, notices.

## 3. Embedded notices

- `client-win32/tests/check_exe.py` finds the runtime copyright string, the OWPL notice and the
  pinned source URL in the executable.
- Help, About shows them.
- Redo the licensing review (and record it in `docs/DECISIONS.md`) if any of these appears: a new
  library, a runtime DLL (`-br`), modified or replaced runtime or startup code, or a different
  license text.

## 4. Release package

Text files use CRLF line endings.

| File | Content |
|---|---|
| `LICENSE.TXT` | the MIT license |
| `OWPL.TXT` | the toolchain's `license.txt`, identical apart from line endings |
| `NOTICE.TXT` | OWPL scope, the §2.2(e) statement, the runtime copyright notices, the pinned source location with its provenance qualification; once the codecs are linked (C2d), the zlib licence and copyright notice and the IJG README "LEGAL ISSUES" text with the acknowledgement "This software is based in part on the work of the Independent JPEG Group." |
| `README` / `INSTALL` | what the program is, how to start it |
| `SPLITWEB.INI` | a clean copy of `client-win32/release/SPLITWEB.INI` |
| `SHA256SUMS.txt` | hashes of every file above and of the executable |

If the executable is also published alone, `NOTICE.TXT` and `OWPL.TXT` are published as separate
assets next to it.

For the scalar libjpeg-turbo build, identify version 3.2.1 and carry its upstream `README.ijg`
and `LICENSE.md` as `JPEG-IJG.TXT` and `JPEG-LIC.TXT`. The developer package targets copy and
hash both files. See `third_party/libjpeg-turbo/PROVENANCE` for the verified source archive.

## 5. Release notes

Include a Licenses section (MIT for Splitweb's original code; incorporated third-party code under
its respective upstream licenses in `THIRD_PARTY.md`; the runtime under the OWPL 1.0; the source
location; the provenance level; with the codecs linked, zlib under the Zlib licence and the IJG
acknowledgement covering libjpeg-turbo and `sw_pal8_inverse.c` under the IJG License). Check `make -C third_party verify` before building. While a release has no encrypted transport, the notes state
that its plaintext connection has no confidentiality, authentication or integrity, is for a trusted
network isolated by the operator, must never be exposed to the Internet or other untrusted
networks, and is not for credentials or sensitive browsing (D-140, D-142). A public preview
still needs explicit approval (D-132).

## 6. Documentation

Update the `THIRD_PARTY.md` tables, record in `docs/DECISIONS.md` any change of interpretation,
and make no categorical compliance claims.

## 7. Local preservation (outside Git)

- Per build: the executable, link map, objects, banners, check output, build note and
  `SHA256SUMS`, made read-only.
- Once, in a local store outside the repository shared by the projects that use the toolchain,
  keyed by the archive's SHA-256: the toolchain archive and the upstream source archive.
- An independent backup on another device, checked against `SHA256SUMS`.

## 8. After publishing

Download the published assets and verify them against `SHA256SUMS.txt`.

## 9. Privacy check

Inspect every asset (including the INI, the notes and any log) for private addresses, local
paths, user names and synthetic fixture URLs.
