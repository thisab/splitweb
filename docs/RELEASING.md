# Releasing the Win32 client (binary release checklist)

**Status (2026-12-18).** The first public binary release is the preview 0.5-A (protocol 0.5;
there was never a 0.4 release). Its client package, `splitweb-0.5-A-win9x.zip`, holds the
executable measured on the Pentium MMX 233 (D-209, D-210); the server is distributed as source
through the release tag `0.5-A`. The maintenance release 0.5-B changes the server's source only
and keeps that client package (`docs/RELEASE-NOTES-0.5-B.md`). Final validation: `docs/d/D8-VALIDATION.md` §11.21. Release
notes: `docs/RELEASE-NOTES-0.5-A.md`.

**Historical development binaries are not to be published.** The executables of protocols
0.1 and 0.2, client 0.3-M2 and the hardware-validated client 0.3-B (the local manual package)
predate Help, About (`a351ac2`). They have no OWPL source notice and no MIT notice.
`THIRD_PARTY.md` ("Historical development binaries") identifies each one by SHA-256 and
source commit; a label such as "0.3-B" does not identify a binary. Any of them would need its
own verification against this checklist before publication; none is planned.

This checklist is a technical procedure, not legal advice, and completing it is not a claim
of compliance. Decisions: D-018, D-118, D-132, D-157. Component records: `THIRD_PARTY.md`.
Contribution and licensing rules: `CONTRIBUTING.md`.

**Every release with server changes:** the server tests pass on both backends (`SPLITWEB_TEST_BROWSER=shell`, then
`headed`). One backend is not enough: the defect of D-236 shows on the headed one only.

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

`make release` in `client-win32` (for the `JPEG` configuration built; the default is
`turbo-mmx`) builds the package below `build/<configuration>/release/` as a directory and a
zip. It checks the result from the zip itself. It never writes into `build/manual-net` and
never publishes anything. The steps:

1. `tests/check_exe.py`: imports, 486/387 baseline, MMX regions and the notices in the
   executable.
2. `release/mkpkg.py`: reads the third-party components from the link map (the Open Watcom
   runtime, zlib, the JPEG decoder actually linked, the MMX objects, `sw_pal8_inverse.obj`).
   It stops if they disagree with `JPEG`, if a libjpeg-turbo build does not show the
   8-bit-only link (`sw_jprec.obj` present, no 12-bit, 16-bit or lossless module; D-166),
   or if the map names a library that was not reviewed (section 3). It assembles the files from the tracked and vendored sources.
   `OWPL.TXT` must be the pinned toolchain's `license.txt` (its SHA-256 is checked).
3. `tests/check_package.py --selftest`: checks every required file and its content against
   its source, CRLF line endings, `SHA256SUMS.TXT`, `BUILD.TXT` against the executable, the
   executable's notices, and private data in every file. It then confirms that defective
   copies (each file missing, notices removed, wrong line endings or hashes, an extra file, a
   private path) are rejected.

| File | Content | When |
|---|---|---|
| `SPLITWEB.EXE` | the program (Help, About carries the MIT, OWPL, runtime, IJG and zlib notices) | always |
| `SPLITWEB.INI` | a clean copy of `client-win32/release/SPLITWEB.INI` | always |
| `README.TXT` | what the program is, how to start it, the trusted-network warning, the IJG acknowledgement, the file list (`client-win32/release/README.TXT`) | always |
| `LICENSE.TXT` | the MIT license (Splitweb's own code) | always |
| `OWPL.TXT` | the toolchain's `license.txt`, identical apart from line endings | always |
| `NOTICE.TXT` | Splitweb's MIT scope; OWPL scope, the §2.2(e) statement, the runtime copyright notices, the pinned source location with its provenance qualification, the §2.1(c) acceptance statement; the IJG acknowledgement "This software is based in part on the work of the Independent JPEG Group." with the README "LEGAL ISSUES" text of each IJG library linked; the libjpeg-turbo decoder and the `sw_pal8_inverse.c` statement (IJG, not MIT); the zlib License for the SIMD routines; the zlib licence and copyright notice | always; sections follow the link map |
| `JPEG-IJG.TXT`, `JPEG-LIC.TXT` | libjpeg-turbo 3.2.1 `README.ijg` and `LICENSE.md` | every configuration: `sw_pal8_inverse.c`, derived from libjpeg-turbo, is linked in all of them, and the decoder too in `turbo` and `turbo-mmx` |
| `IJG-9F.TXT` | IJG libjpeg 9f `README` | `JPEG=ijg` |
| `BUILD.TXT` | version label, source revision (`-dirty` if the tree differed from it), JPEG configuration, compiler banner, executable size, SHA-256 and PE time stamp, third-party code linked | always |
| `SHA256SUMS.TXT` | hashes of every file above | always |

Text files use CRLF line endings. If the executable is also published alone, `NOTICE.TXT` and
`OWPL.TXT` are published as separate assets next to it. A release is built from a clean tree:
`BUILD.TXT` must not show `-dirty`. `make package` remains a developer package (fixtures and
test scripts, the JPEG notice files) and is not a release.

The program itself is a related document of its own: its notices stay in Help, About
(`check_exe.py`). Whether a notice reachable from Help, About is "prominent" under OWPL
§2.2(d) was an open interpretation (D-132). The package therefore repeats the notice in
`NOTICE.TXT` and `README.TXT` points to it. For 0.5-A the About notice is retained, with no
notice at startup, and only the complete package is distributed (D-210).

## 5. Release notes

Include a Licenses section (MIT for Splitweb's original code; incorporated third-party code under
its respective upstream licenses in `THIRD_PARTY.md`; the runtime under the OWPL 1.0; the source
location; the provenance level; with the codecs linked, zlib under the Zlib licence and the IJG
acknowledgement covering libjpeg-turbo and `sw_pal8_inverse.c` under the IJG License). Check
`make -C third_party verify` and `reuse lint` before building, and review a local licence scan of
the tree and of the package (ScanCode Toolkit or equivalent; never an online service; the
commands are in `CONTRIBUTING.md`, "Continuous integration"). After the source is published, the
REUSE workflow must pass on the release commit. Review the ScanCode workflow report for that
commit as well: it is informational and does not cover the package, so the local package scan is
still needed. While a release has no encrypted transport, the notes state
that its plaintext connection has no confidentiality, authentication or integrity, is for a trusted
network isolated by the operator, must never be exposed to the Internet or other untrusted
networks, and is not for credentials or sensitive browsing (D-140, D-142). A public preview
still needs explicit approval (D-132).

The notes state the display requirements (D-168, D-169; README, "Display requirements"):
- a functional graphics driver with at least an 8-bit, 256-colour mode and the GDI operations the renderer uses
  (hardware acceleration not required if those operations are correct);
- the intended configurations: at least 256 colours (8, 15, 16, 24 or 32 bpp) at 640x480 or more, with the minimum
  resolution as set by D8;
- the physically validated configurations of the release (at D7: 8, 16 and 24 bpp at 1024x768 on the test machine,
  Windows 98 Lite and its driver);
- the untested ones: the rest of the intended scope, including 15 and 32 bpp until validated, other drivers, and
  resolutions other than the validated ones down to 640x480;
- the explicitly unsupported ones: the Windows Standard VGA driver in 16-colour mode or any display below 256 colours,
  and resolutions below 640x480.

The notes do not describe an untested configuration as validated.

## 6. Documentation

Update the `THIRD_PARTY.md` tables, record in `docs/DECISIONS.md` any change of interpretation,
and make no categorical compliance claims.

## 7. Local preservation (outside Git)

- Per build: the executable, link map, objects, banners, check output, build note and
  `SHA256SUMS`, made read-only.
- Once, in a local store outside the repository shared by the projects that use the toolchain,
  keyed by the archive's SHA-256: the toolchain archive and the upstream source archive.
- An independent backup on another device, checked against `SHA256SUMS`. For 0.5-A it is
  deferred, an accepted deviation (D-210).

## 8. After publishing

Download the published assets and verify them against `SHA256SUMS.txt`.

## 9. Privacy check

Inspect every asset (including the INI, the notes and any log) for private addresses, local
paths, user names and synthetic fixture URLs.

Exception (D-211): the canonical public repository and release URLs
(`https://github.com/thisab/splitweb` and its `/releases` pages) may appear in tracked files and
release assets, although they contain the account name. A second, narrow exception of D-211 covers
the existing description of the hardware test runner's setup (target names `pc1`/`PC2`, nested
roots in one share through GVFS) in `docs/d/D8-VALIDATION.md` and `docs/DECISIONS.md`; it
does not extend to new text.

One exception is accepted (D-209): the executable contains the string `http://scene.invalid/` once.
It is the address prefix of the test-script command `typelen`, which builds an address of a
given length in the address bar (`client-win32/src/test.c`). Only a test script run with `-t`
reaches it, and `.invalid` is a reserved top-level domain that never resolves. `check_package.py`
exempts it only in binary files. It must not appear in the INI, the notes, `README.TXT` or any
other text asset.
