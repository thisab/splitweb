# Contributing to Splitweb

These rules apply to every contribution, whoever or whatever writes it: people, scripts and
AI-assisted tools alike. The normative documents are `docs/PROTOCOL.md` and
`docs/DECISIONS.md`; licensing decisions are D-018, D-025, D-037 and D-157.

## 1. Library-first engineering

For client and server work alike, prefer in this order:

1. direct use of an existing mature library through its public interface;
2. selective reuse of appropriately licensed existing routines;
3. minimal, maintainable adaptation of them;
4. a custom implementation, only when the options above are unsuitable for a recorded reason.

## 2. Licensing and provenance review before incorporation

Before external material enters the repository or a distributed artefact, verify:

- the applicable licence or licences, and that the material is under them;
- the copyright notices that must be kept;
- the upstream provenance: project, exact version or commit, file, functions;
- compatibility with the project's policy (below);
- whether the intended integration is permitted: linking, vendoring, extracting, adapting;
- the obligations that a modification creates;
- the obligations for source distribution and for binary distribution.

The review covers dependencies, vendored source, statically linked libraries, extracted and
adapted routines, snippets and examples, test code and fixtures, generated tables (and the data
they are generated from), documentation, images and other assets.

**AI-assisted work is not exempt.** Code produced with AI assistance is not automatically
original. When it is derived from identifiable external material, it is that material's
derivative and follows these rules. When its origin cannot be established, the contribution
stops for review.

**Stop for review** when provenance or licensing is materially uncertain, or when it conflicts
with an existing decision. Do not commit the material in the meantime.

### Policy

- Splitweb's own material is MIT (`LICENSE`).
- Dependencies need an OSI-approved licence, or a well-known permissive FSF-free licence
  compatible with MIT (D-025). Non-free licences are rejected.
- A program that users installed for themselves and that the server only starts is not a dependency.
  Each needs a decision of its own; the project never distributes, downloads or requires it (D-242).
- A licence that permits use does not by itself permit copying source into the repository
  (D-037). Incorporated code needs a licence compatible with MIT for that use, keeps its
  notices, and is listed under "Incorporated code" in `THIRD_PARTY.md`.
- Nothing is copied or adapted from GPL or LGPL projects (for example Wine, ReactOS, DOSEMU,
  QEMU, 86Box). Reading their documentation, observing or interoperating with them, and
  running them as tools is allowed; copying their code is not.
- Third-party code is never relicensed as Splitweb's MIT code and its origin is never
  obscured. A derived file keeps the upstream licence and notices and adds its own
  modification notice.

### What is not incorporation

Consulting documentation, observing an external program's behaviour, interoperating with it,
running a tool, and implementing a published specification or algorithm from its description
do not incorporate code. When upstream source was studied before an independent
implementation, say so in the commit message (`Reference:` below), so the boundary stays
reviewable. Matching only the function signatures that an interface requires does not by
itself establish independent authorship, and is not treated as proof.

## 3. Same-commit requirements for third-party code

When third-party code is introduced or adapted, the same commit:

- updates `THIRD_PARTY.md` (component, version, licence, use, category);
- keeps the required notices, and adds a modification notice to each modified or derived file;
- identifies the upstream project, version, file and functions;
- describes significant modifications;
- makes the licence texts available: upstream notice files next to vendored code, SPDX texts
  in `LICENSES/`, machine-readable data in the file's own SPDX header or in `REUSE.toml`;
- states the reuse in its message body:

```
Source: <upstream project> <exact version>
Origin: <upstream file> (<functions or line range>)
License: <SPDX identifier>
Adaptations: <short description>
Provenance: THIRD_PARTY.md
```

For an independent implementation after reading upstream code, one line is enough:
`Reference: <project> <version> <file> (studied, not copied)`.

These lines are needed when external code is actually incorporated or studied as above, not
for every consultation of documentation. Commit messages carry no AI attribution and no
private or machine-specific details (paths, user names, addresses, host names).

Vendored upstream files stay byte-identical. They are recorded in `third_party/*/PROVENANCE`
and `UPSTREAM.sha256`, and annotated in `REUSE.toml` instead of being edited. Local files
derived from them are listed in `CONFIG.sha256`. `make -C third_party verify` checks both.
Updating a vendored component repeats this review for the new version; a component's
`PROVENANCE` lists any further checks it needs (libjpeg-turbo: the revalidation of
`libsplitweb/src/sw_jprec.c`, D-166).

## 4. Machine-readable licensing

<!-- REUSE-IgnoreStart -->
The repository follows the REUSE Specification 3.3. `REUSE.toml` assigns MIT to Splitweb's
own files and the upstream licences to `third_party/`. A non-MIT file outside `third_party/`
carries its own `SPDX-License-Identifier` header (for example `IJG` in
`libsplitweb/src/sw_pal8_inverse.c`). Identifiers must exist in the SPDX License List;
`LicenseRef-` identifiers need a decision. Headers are not added to every MIT file: the
manifest covers them.
<!-- REUSE-IgnoreEnd -->

Check before a commit that changes licensing data (the tool is optional, never a build
dependency):

```
reuse lint
```

### Continuous integration

Two GitHub Actions workflows run on pushes to `main`, on pull requests and on demand. Both use
standard GitHub-hosted runners, read-only repository permissions and action references pinned
to full commit hashes.

- `.github/workflows/reuse.yml` runs `reuse lint` (REUSE 6.3.0). It **enforces** the licensing
  metadata: a non-compliant file fails the check.
- `.github/workflows/license-scan.yml` runs ScanCode Toolkit 33.0.0 (licences, copyrights,
  package manifests) over a `git archive` of the checked-out commit, so only tracked files are
  scanned. Its findings are **informational**: they never fail the job. Its operational
  failures are not: the job fails if the installation fails, the scanner exits with an error
  or prints one, or the report is missing, invalid, lists scan errors, or does not cover
  exactly the files of the snapshot (`.github/scripts/check_scancode_report.py`). The
  expected files come from the snapshot, minus ScanCode's own default exclusions
  (version-control metadata such as `.gitignore`). The report and the scanner output are kept
  as a workflow artifact for 7 days. Findings are reviewed by a person; a detection is
  evidence, not a licence decision, and correct declarations are not changed to satisfy a
  scanner.
- The two tools count files differently. REUSE checks every tracked file except licence
  files (`LICENSE`, `LICENSES/`, upstream `LICENSE*`/`COPYING*`), `REUSE.toml` and empty
  files. ScanCode scans every file of the snapshot except its default exclusions.

These workflows see only what has been pushed to GitHub. Unpublished work is checked locally
before it is pushed.

To reproduce them locally (tools in their own virtual environments, never build
dependencies):

```
reuse lint
git archive HEAD | tar -x -C <empty scratch directory>
scancode --license --copyright --package -n 0 --json-pp <report.json> <scratch directory> \
    2>&1 | tee <output.txt>
python .github/scripts/check_scancode_report.py <report.json> <scratch directory> <output.txt>
```

Run the check with the Python of the ScanCode installation. The workflow uses Python 3.14,
because the ScanCode 33.0.0 package ships a cache that older Python versions cannot load.

`-n 0` (single process) keeps ScanCode's memory to about 1.5 GiB. Each extra process loads the
licence index again, so on a memory-limited machine run it alone. The hosted workflow uses
two processes. Validate a workflow change with
[actionlint](https://github.com/rhysd/actionlint) (`actionlint` from the repository root).

## 5. Releases

Publishing anything (pushing, tagging, releases, packages) needs the maintainer's explicit
approval. Before a public source publication or binary release:

- `make -C third_party verify` passes, and `reuse lint` reports compliance;
- a licence scan (ScanCode Toolkit or equivalent, run locally, never through an online
  service) of the tree and of the release package is reviewed; its findings are investigated,
  not accepted blindly;
- binary packages are built by the release target and checked from the produced archive, not
  from documentation (`docs/RELEASING.md`);
- no historical development binary is published unless it has been verified on its own
  against the distribution requirements (`THIRD_PARTY.md`, "Historical development binaries");
- a self-contained server bundle, wheel redistribution or container image needs the review of
  bundled native dependencies described in `THIRD_PARTY.md` ("Server distribution").
