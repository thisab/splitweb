# C2h: readiness assessment and proposed stages (planning, 2026-12-11)

Status: **proposal for review. C2h is not authorized and not started.** No code, vector,
protocol, policy or limit changes here. Inputs: the C2 phase table (`docs/IMAGES.md` §10), the
C2g plan and records (`docs/c2/C2G-SERVER-MIGRATION.md`), D-137, the g6 study, the revised
direction D-139 to D-141, and two read-only inspections of 2026-12-11.

Labels: **[R]** existing requirement; **[U]** unresolved decision; **[N]** new investigation
(belongs to D or later, not to C2h).

## 1. Scope as written

- **[R]** The only definition is one row of the C2 phase table, `docs/IMAGES.md` §10:
  "C2h | Placeholders in refclient and diagnostics | snapshot checks | Low". Each phase ends with
  its tests passing and a local commit; physical jobs belong to D.
- **[R]** Items explicitly deferred to C2h elsewhere:
  1. The refclient stream checker reports "first frame must be HELLO_ACK" for a session the
     server ends with `ERROR UNSUPPORTED_CAPABILITY` before `HELLO_ACK`, which `PROTOCOL.md` §6.4
     allows (D-137; C2G plan §14).
  2. Refclient placeholder diagnostics (C2G plan U13, §10; C2F plan §0).
- **What already exists.** Since C2a the refclient decodes `IMAGE_PLACEHOLDER`, checks its reason
  and destination, and notes the text a client draws (`refclient/splitweb/protocol.py`,
  `obj_image_placeholder`); vectors 61, 73 and 80 contain placeholders. The phase row therefore
  names work that is partly done; what "diagnostics" and "snapshot checks" must add is not
  written down. **[U1]**

## 2. Readiness by topic

| Topic | State | C2h? |
|---|---|---|
| Original objectives | placeholder handling in the reference client and its diagnostics; the refusal-before-`HELLO_ACK` checker limitation | yes, after U1 |
| JPEG fidelity, normative decisions | `PROTOCOL.md` §4.6.4 tolerance is provisional (E_p999 ≤ 8, E_mean ≤ 1.0 as initial targets, "fixed by the measurements of checkpoint C2"); g6 criteria provisional; tolerance for subsampled chroma outstanding; D-141 asks whether these belong in the protocol, in implementation tests or in guidance | no: **[U2]** a separate decision; no phase currently owns it |
| Existing provisional tolerances | libsplitweb against Pillow (`make tolerance`), g6 proposals δ_P 0.5 dB, δ_S 0.002 | unchanged by C2h |
| Host validation | refclient tests, `vecasm --check`, libsplitweb `test`/`differential`, server unit tests, synthetic checker | required for every stage |
| Physical validation | none attached to C2h | no (D, E, separate authorization) |
| Production browsing server | 0.4 since g3, host-tested with Chromium; never run with the 0.4 client on hardware | no (D) |
| Compatibility | 486DX/x87 baseline unchanged (D-139); C2h touches Python tools only | — |
| Licensing | no new dependency expected | — |
| Release readiness | release after E (D-118); transport no longer a blocker by itself (D-140), but `PROTOCOL.md` §6.1 and SECURITY/RELEASING texts still say otherwise **[U3]** | no |
| Dependencies on D | none: C2h is host-only and Python-side | — |

## 3. What C2h must not absorb

- C2i (differential tests, sanitizer fuzzing), C2j (host integration measurements, BENCHMARKS
  entry), C2k (independent review, High effort), checkpoints D and E.
- Every item of D-139 to D-141 and of `docs/d/D-PLANNING-NOTES.md` §6.5 **[N]**: PAL8 mapping,
  libjpeg-turbo, MMX, dispatch, IDCT and upsampling changes, achromatic detection, selection by
  cost, eviction, resizing, other platforms. C2h is not a performance checkpoint.
- Any change of the canonical vector descriptions that libsplitweb must reproduce (it would
  cascade into the C describer and the differential tests) unless U1 decides it explicitly.

## 4. Inconsistencies found (recorded, not resolved)

- **[U4]** "Every placeholder reason is produced by a test" (`docs/IMAGES.md` §10, measurements)
  has no owning phase (C2h, C2i or C2j).
- Authorization wording: IMAGES.md §10 says a checkpoint authorization covers commits within a
  phase; each phase has in practice been authorized separately. No conflict in substance.
- Physical jobs "belong to D" (IMAGES.md §10), yet the first 0.4 physical runs and the decoder
  benchmark took place during C2g under separate authorizations; documented in their records.
- Tolerance ownership: PROTOCOL.md §4.6.4 assigns the bounds to "checkpoint C2"; no C2 phase
  lists it (U2).

## 5. Proposed stages (each independently reviewable; host only)

| Stage | Content | Acceptance | Artifacts | Tests | Model / effort |
|---|---|---|---|---|---|
| h1 | Gap inventory, read-only: §9.10 rules, §6.4 refusal flow and the placeholder requirements of IMAGES.md against the refclient checker, `decode.py` output and vectors 61, 73, 80; list of missing checks and proposed diagnostics output; answers U1 and U4 as proposals | the user decides the C2h content list | a section added to this document | none (read-only) | Haiku repo-inspector for the inventory; Opus review, Low |
| h2 | Refclient checker: accept a session that the server ends with `ERROR` before `HELLO_ACK` (§6.4) without the "first frame" report; a vector or refclient unit test for it | the case is described correctly; every existing `.txt` unchanged or changed only as h1 approved | refclient change; test; vector only if approved (PROTOCOL/vectors first, per the working rules) | refclient tests, `vecasm --check`, libsplitweb `test` and `differential` | Opus Medium (protocol-adjacent), or Sonnet with Opus review |
| h3 | Placeholder diagnostics as h1 defines them, preferably as an optional `decode.py` summary that leaves the canonical description unchanged (for example placeholders per reason per document) | snapshot tests of the summary on the placeholder vectors and on recorded synthetic-server streams | refclient change; snapshot files under `refclient/tests` | refclient tests; synthetic checker; server unit tests | Sonnet Low–Medium; Opus review |
| h4 | Only if U4 assigns it to C2h: a test that produces every placeholder reason of §9.10.1 (TOO_LARGE, CACHE_FULL, UNAVAILABLE, DECODING_FAILED) through the server planner or the synthetic server, checked with the h3 diagnostics | each reason appears at least once in a host test | test additions | server unit tests, synthetic checker | Sonnet Low; Opus review |
| h5 | Closure: IMAGES.md §10 status, C2 plan records, HANDOFF/HISTORY | docs consistent | docs commit | docs consistency checks (test-runner) | Sonnet docs-agent; Opus review |

No stage needs a physical job. If one were proposed later (for example placeholders on the
real client), it would be a D item with its own authorization.

## 6. Decisions needed before or during C2h

- **U1** Concrete C2h content: which diagnostics, which snapshot format, whether canonical
  descriptions may change.
- **U2** Owner and form of the JPEG fidelity criteria (PROTOCOL.md §4.6.4 provisional bounds, g6
  proposals, subsampled-chroma tolerance) under D-141: normative text, implementation-specific
  regression tests, or guidance. Recommended: decide outside C2h.
- **U3** Normative transport text versus D-140 (PROTOCOL.md §6.1, SECURITY.md, D-042/D-043,
  RELEASING.md): a protocol and release decision, outside C2h.
- **U4** Owner of "every placeholder reason is produced by a test".
