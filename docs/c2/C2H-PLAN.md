# C2h: readiness assessment and proposed stages (planning, 2026-12-11)

Status: **C2h h1 to h5 done and accepted 2026-12-11; C2h complete.** h1 gap inventory (§7), h2
pre-`HELLO_ACK` termination (§8), h3 placeholder diagnostics (§9), h4 placeholder coverage (§10),
h5 closure (§11). Not a release authorization. Inputs: the C2 phase table (`docs/IMAGES.md` §10),
the C2g plan and records (`docs/c2/C2G-SERVER-MIGRATION.md`), D-137, the g6 study, the revised
direction D-139 to D-142, and read-only inspections of 2026-12-11.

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
  `obj_image_placeholder`); vectors 73 and 80 contain placeholders (vector 61, listed earlier, contains none: §7.2). The phase row therefore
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
| h1 | Gap inventory, read-only: §9.10 rules, §6.4 refusal flow and the placeholder requirements of IMAGES.md against the refclient checker, `decode.py` output and vectors 73, 80; list of missing checks and proposed diagnostics output; answers U1 and U4 as proposals | the user decides the C2h content list | a section added to this document | none (read-only) | Haiku repo-inspector for the inventory; Opus review, Low |
| h2 | Refclient checker: accept a session that the server ends with `ERROR` before `HELLO_ACK` (§6.4) without the "first frame" report; a vector or refclient unit test for it | the case is described correctly; every existing `.txt` unchanged or changed only as h1 approved | refclient change; test; vector only if approved (PROTOCOL/vectors first, per the working rules) | refclient tests, `vecasm --check`, libsplitweb `test` and `differential` | Opus Medium (protocol-adjacent), or Sonnet with Opus review |
| h3 | Placeholder diagnostics as h1 defines them, preferably as an optional `decode.py` summary that leaves the canonical description unchanged (for example placeholders per reason per document) | snapshot tests of the summary on the placeholder vectors and on recorded synthetic-server streams | refclient change; snapshot files under `refclient/tests` | refclient tests; synthetic checker; server unit tests | Sonnet Low–Medium; Opus review |
| h4 | Only if U4 assigns it to C2h: a test that produces every placeholder reason of §9.10.1 (TOO_LARGE, CACHE_FULL, UNAVAILABLE, DECODING_FAILED) through the server planner or the synthetic server, checked with the h3 diagnostics | each reason appears at least once in a host test | test additions | server unit tests, synthetic checker | Sonnet Low; Opus review |
| h5 | Closure: IMAGES.md §10 status, C2 plan records, HANDOFF/HISTORY | docs consistent | docs commit | docs consistency checks (test-runner) | Sonnet docs-agent; Opus review |

No stage needs a physical job. If one were proposed later (for example placeholders on the
real client), it would be a D item with its own authorization.

## 6. Decisions (2026-12-11)

- **U1, decided.** Diagnostics stay separate from the canonical descriptions and snapshots; the
  output is deterministic and machine-readable. The canonical vector descriptions (`.txt`, the
  `decode.py` text and the C describer) are preserved unless a change is shown necessary and is
  approved separately.
- **U2, decided: outside C2h.** JPEG fidelity is resolved in a separate normative review after C2h
  and before a release decision. The g6 criteria do not become universal normative requirements
  by default. The current normative text (`PROTOCOL.md` §4.6.4) and its regression tests stay as
  they are until that review.
- **U3, resolved by D-142.** The normative transport text follows D-140 (plaintext on an
  operator-isolated trusted network; secure channel not defined in this version).
- **U4, decided.** C2h covers every defined placeholder reason, with host-only tests where
  feasible. Reasons reachable only through faults are identified and tested by fault injection in
  tests; production behaviour is not changed to manufacture coverage.

## 7. h1: gap inventory (read-only, 2026-12-11)

### 7.1 Existing facilities

- **Refclient.** `protocol.py` defines the reasons 1 to 4 (`PLACEHOLDER_REASONS`);
  `obj_image_placeholder` reports an undefined reason and an empty destination. `decode.py` prints
  only the canonical text description; it has no machine-readable output.
- **libsplitweb.** `sw_decode.c` performs the same checks as the refclient (differential tests);
  `sw_store.c` maps client-local failures to placeholders (CACHE_FULL, UNAVAILABLE,
  DECODING_FAILED; never TOO_LARGE, which only the server decides).
- **Win32 client.** `draw.c` draws the placeholder text; a reason outside 1 to 4 draws no text.
- **Server.** `imgplan.py` produces DECODING_FAILED (after a client `DECODE_FAILED` report),
  CACHE_FULL, TOO_LARGE, and UNAVAILABLE when image ids are exhausted; `session.py` produces
  UNAVAILABLE for a stretch the client cannot do, plus one defensive fallback; per-image records
  with `--log-images`.
- **Synthetic server.** Scene S11 (codecs) contains all four reasons; `check.py` summarises
  placeholders and can script `CLIENT_ERROR` reports.

### 7.2 Placeholder coverage matrix (proposed for review)

| Reason | Reachable in production | Covered now | Missing (proposed for h3/h4) |
|---|---|---|---|
| 1 TOO_LARGE | yes: an image over the client's limits | vectors 73, 80; server `test_imgplan`, `test_imgsrc`, `test_session_images`; S11 | a diagnostics snapshot (h3) |
| 2 CACHE_FULL | yes: client cache budget exhausted | vector 80; libsplitweb `test_store.c`; server tests; S11 | a diagnostics snapshot (h3) |
| 3 UNAVAILABLE | partly: id exhaustion and a client without stretch are reachable but rare; capture failure is a fault | vector 80; `test_store.c`; server tests (id exhaustion through `start_id`, stretch, unregistered image); capture failure only at unit level | session-level test of a capture failure by fault injection in the test (a patched capture function), and of the defensive fallback in `session.py` (h4) |
| 4 DECODING_FAILED | only after a client decode failure (corrupt or unsupported data) | vector 80; `test_store.c`; server tests with a scripted `CLIENT_ERROR`; `check.py`; libsplitweb `test_prepass.c` | a refclient unit test (h4) |
| 0 and 5+ (undefined) | must not be sent; a receiver reports them | vector 80 only | refclient and libsplitweb unit tests; a host test of the `draw.c` range guard (h4) |
| empty destination | must not be sent | refclient check only | refclient and libsplitweb unit tests (h4) |

Refclient placeholder checks have no unit tests today: they are exercised only through the
expected `.txt` of the vectors. Vector 61 contains no placeholder frame (the phase table's list is
corrected here).

### 7.3 Fault-injection cases (tests only)

- Capture failure leading to UNAVAILABLE: replace the capture call in the test, not in production.
- Defensive UNAVAILABLE fallback in `session.py`: reachable only with an inconsistent plan; a
  test constructs that plan directly.
- DECODING_FAILED: a scripted `CLIENT_ERROR` (already available in server tests and `check.py`).
- Undefined reasons: hand-built frames in unit tests (refclient, libsplitweb, client host test).

### 7.4 Proposed diagnostics design (h3, for review)

- An optional `decode.py --diag` mode that writes JSON lines, one per placeholder (and per
  checker problem), with sorted keys and no timestamps or paths: frame index, stream offset, op,
  object id, image id, revision, kind, reason code and name, problem text. Built from the existing
  decoded frames; the canonical text output is unchanged and remains the default.
- Snapshots: expected `.jsonl` files in a separate directory under `refclient/tests`, compared by
  a refclient test, regenerated only by an explicit script (the pattern of `compare.py` and
  `gen_scenes.py`). Inputs: vectors 73 and 80 and recorded synthetic-server streams of S11.
- No change to the C describer or to the expected `.txt` files.

## 8. h2: pre-`HELLO_ACK` termination (2026-12-11, D-143)

The refclient checker and libsplitweb now accept, as the first server frame, `HELLO_ACK` or an
`ERROR` with `fatal = 1` (§6.4, §7.1); a non-fatal `ERROR`, an `ERROR` whose `fatal` is not 1, or any
other frame is still reported, and frames after the fatal error are still reported. The client's
first frame must still be `HELLO`. In strict mode libsplitweb now stops with `SW_STOP_CLOSED` in
the valid case instead of `SW_STOP_PROTOCOL`. Regression tests: refclient `HandshakeEndTests`,
libsplitweb `test_handshake_end`, server `test_version` (no problems on the refusal streams). No
vector or expected `.txt` changed.

Open: `SERVER_BUSY` (6) is both a preamble status (§6.3) and an `ERROR` code; the checker accepts
any fatal `ERROR` first. Whether §6.4 should list the §7.1 codes explicitly is an editorial
question for a later protocol review.

## 9. h3: placeholder diagnostics (2026-12-11)

`refclient/decode.py --diag` writes JSON Lines to standard output instead of the canonical
description (`refclient/splitweb/diag.py`); the default output, the expected `.txt` files and the
C describer are unchanged. Schema version 1, documented in `protocol/README.md` ("Placeholder
diagnostics"): a `stream` line, then per frame a `placeholder` event (frame, offset, object and
parent ids, document revision, destination in fx, reason and name, `valid`) and one `problem`
event per checker problem, then stream-level problems, then a `summary` (valid placeholders per
reason name, invalid placeholders, frames, problems). An undefined reason is a problem and is
never counted as a reason. Keys sorted, ASCII, no timestamps, paths or host data.

Snapshots: `refclient/tests/diag/` (vectors 73 and 80, and `S11_codecs.bin`, a recorded stream
of synthetic scene S11, kept as bytes so that the snapshot does not depend on the host's zlib).
`refclient/tests/test_diag.py` compares them and tests ordering, determinism, validity and the
command line; only `refclient/tests/gen_diag.py --write` (or `--record-s11`) rewrites them.

## 10. h4: placeholder coverage (2026-12-11)

| Reason | Reachable | Tests after C2h |
|---|---|---|
| 1 TOO_LARGE | production | unchanged: vectors 73, 80; `test_imgplan`, `test_imgsrc`, `test_session_images`; S11; diagnostics snapshots; `test_placeholders` (matrix) |
| 2 CACHE_FULL | production | unchanged: vector 80; `test_store.c`; server tests; S11; diagnostics snapshots; `test_placeholders` (matrix) |
| 3 UNAVAILABLE | capture failure (fault), unregistered image (defensive fallback), id exhaustion, no stretch | **new** `test_placeholders`: a capture failure injected through `browsing.bitmaps` with a fake pixel source, followed to the wire; the fallback for a `DRAW_IMAGE` without an image (a `DRAW_MASK` without one is dropped, §9.9.2). Unchanged: id exhaustion, no stretch, `test_store.c`, S11 |
| 4 DECODING_FAILED | after a client `DECODE_FAILED` | **new** `test_placeholders` (scripted report, checked with the diagnostics); unchanged: `test_session_images`, `check.py`, `test_store.c`, `test_prepass.c` |
| 0, 5 and above | never valid | **new**: refclient (`test_diag`: 0, 5, 255 are problems, `valid` false, not counted); libsplitweb (`test_placeholder_negatives`: reported; strict mode stops before the record is delivered) |
| empty destination | never valid | **new**: refclient (`test_diag`); libsplitweb (`test_placeholder_negatives`) |

All four reasons appear valid in one session (`test_placeholders`, every reason, 0 problems).
Correction to §7.2: the session fallback was already exercised by the S11 test of
`test_session_images` (its `DRAW_IMAGE` of image 999); h4 adds a targeted test. No production
code changed.

**Remaining limitations.**
- The Win32 client's guard in `draw.c` (no text for a reason outside 1 to 4) has no host test: the
  function draws through GDI and has no host harness. It is defence in depth: in strict mode,
  which the client uses, libsplitweb stops the stream on such a frame before the record exists
  (tested), and client-local placeholders take their reason from a fixed set.
- Capture failure is injected with a fake source; a real Chromium capture failure is not
  reproduced.
- Placeholder drawing on real hardware belongs to checkpoint D.
- Diagnostics cover server-to-client placeholders and checker problems; client reports
  (`CLIENT_ERROR`) are visible as frames in the canonical description only.

## 11. h5: closure (2026-12-11)

C2h is complete (accepted 2026-12-11). Status documents updated (`docs/IMAGES.md` §10, ROADMAP,
README). **JPEG fidelity normative review** (U2, D-141, D-144) is a separate checkpoint after C2h
and before any release decision (proposal: `docs/d/D-JPEG-FIDELITY-REVIEW.md`), and `PROTOCOL.md` §4.6.4 and its regression
tests stay as they are until then. C2h closure is not a release authorization.

