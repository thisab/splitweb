# C2b corrections: reference tracking, filter and refusal record (implementation plan)

Status: specified 2026-12-09 (D-131, accepted with corrections); implemented 2026-12-09, awaiting
C2b acceptance. C2b stays
pending until this plan is implemented and passes the acceptance criteria below. Normative
text: `PROTOCOL.md` §10.5, "Frees of referenced images". No wire change; the version stays 0.4.
Checked-in vector outputs (`protocol/vectors/*.txt`) do not change.

## 1. Semantics (from §10.5 and D-131)

Two flags per held image, in the existing `sw_image.flags` byte:

| Flag | Meaning |
|---|---|
| `IF_REF_CUR` (0x10) | a `DRAW_IMAGE` or `DRAW_MASK` of the document being received named this image |
| `IF_REF_LAST` (0x20) | the last completed document named this image |

| Event | Effect |
|---|---|
| `DRAW_IMAGE` / `DRAW_MASK` inside a document (`m->checked`), naming a LIVE image | set `IF_REF_CUR`, before the kind, status and size checks, and whether or not the object is stored (no building document after a memory failure, dropping after `DOCUMENT_OVERFLOW`) |
| the same, naming an id not held (refused, forgotten, stale, freed, above the highest, 0) | nothing: no image, no reference |
| object outside a document | nothing (already: `on_object` returns when `!m->checked`) |
| `BEGIN_DOCUMENT` (also inside an open document: abandons it) | clear `IF_REF_CUR` on every slot; `IF_REF_LAST` unchanged |
| `END_DOCUMENT` inside a document, whatever its problems | for every slot: `IF_REF_LAST` = `IF_REF_CUR`, then clear `IF_REF_CUR` |
| `END_DOCUMENT` outside a document | nothing (already: `on_end` returns when `!in_doc`) |
| `FREE_IMAGE` of a LIVE image, inside a document, with `IF_REF_CUR` | report `SW_P_FREE_REFERENCED` (v0 id, v1 0), then release as before |
| `FREE_IMAGE` of a LIVE image, outside a document, with `IF_REF_LAST` | report `SW_P_FREE_REFERENCED` (v0 id, v1 1), then release as before |
| `FREE_IMAGE` inside a document with only `IF_REF_LAST` | nothing reported: allowed (document transition) |
| `FREE_IMAGE` of an id not held | unchanged (`not_registered`) |
| release of a slot (free, session release) | flags vanish with the slot (`img_release` clears it whole) |
| `FREE_IMAGE` of a held id, then a re-registration of that id (a violation, checker mode only) | no flags: the free ended the id's references. The reference implementation keyed references by id for the whole document; it now forgets an id's references at its free, as §10.5 defines a reference (found by the session differential; every `.txt` unchanged) |
| re-registration of a held id (a violation, checker mode only) | the new slot takes over the id's two flags: a reference names the id (corrected during implementation, so that vector 77 matches the reference) |
| strict stop | nothing further is processed (existing `s->stopped` checks) |

Diagnostic behaviour: new severity `SW_SEV_SERVER_ERROR` (5): "the server broke a rule that
the client does not enforce: reported only". It never stops a strict session and produces no
response. Problem texts, identical to the reference:
- v1 0: `image N freed although the document being sent refers to it`
- v1 1: `image N freed outside a document although the last document refers to it`

Invariants:
- `IF_REF_CUR` is set only while `in_doc`; after `END_DOCUMENT` no slot has it.
- Only LIVE slots carry either flag; REFUSED and FREE slots carry neither.
- The flags never affect `image_used`, the sink, refusal, drawing or any response.
- A "will refer to" free (free, then reference later in the same document) is not reported
  here: the later draw reports an id not held, as today.

Memory: no new bytes (two unused bits of `flags`). Time: one `img_find` per draw object
(already done) and one pass over the slots at `BEGIN_DOCUMENT` and `END_DOCUMENT` (already
done by `img_clear_doc_flags`; fold the flag updates into it). No new allocation; no 16-bit,
big-endian or C89 concern (bit operations on a `sw_u8`, loops over `sw_u16` counts).

## 2. Changes by file

`libsplitweb/include/splitweb.h`
- `SW_SEV_SERVER_ERROR 5`, with the comment above.
- `SW_P_FREE_REFERENCED` (v0 image id, v1 0 = document being received, 1 = last document);
  append to the problem enum where the image problems are.
- Remove the `refusals_lost` member of `sw_session` (D-131).

`libsplitweb/src/sw_session.c`
- `IF_REF_CUR 0x10`, `IF_REF_LAST 0x20`.
- `on_object`, cases `SW_OP_DRAW_IMAGE` and `SW_OP_DRAW_MASK`: look the image up with a
  non-const pointer; when it is LIVE, set `IF_REF_CUR` first, then run the existing checks
  unchanged.
- `img_clear_doc_flags` becomes the document-boundary pass, with a parameter: at
  `BEGIN_DOCUMENT` clear `IF_IN_DOC | IF_REF_CUR`; at `END_DOCUMENT` clear `IF_IN_DOC`, set
  `IF_REF_LAST` from `IF_REF_CUR`, clear `IF_REF_CUR`. Keep the call order in `on_end`:
  `img_end_document` (incomplete images) first, then the pass.
- `on_free_image`: for a LIVE image, before `img_release`, report `SW_P_FREE_REFERENCED` at
  `SW_SEV_SERVER_ERROR` when (`in_doc` and `IF_REF_CUR`) or (`!in_doc` and `IF_REF_LAST`).
- `img_refuse`: delete the two `refusals_lost` assignments. Keep the comment on the path where
  no slot is free, which stays checker-only.

`libsplitweb/tests/describe.c`
- The problem texts above. The new code is not a note (it prints `!!` and counts as a problem).
  It ranks with the other `FREE_IMAGE` problems, so that its line falls where the reference
  puts it.
- `DEFERRED`: add both texts. The decoder alone cannot produce them; the decoder-only
  conformance pass leaves them out, as it does the other session lines.

`libsplitweb/tests/reference_only.py`
- Remove the two "freed ... refers to it" patterns from `_DROP`. Keep the budget pattern and
  the mask rewrite.
- `flush()`: move notes before problems only in a frame where `_MASK_FREED` was rewritten
  (track a per-frame flag); leave every other frame in the reference's order.
- Update the module docstring to match D-131.

`refclient/splitweb/protocol.py`
- `obj_draw_mask`: call `self.refer(...)` before the kind check, as `obj_draw_image` already
  does (§10.5: a reference counts whatever the kind). Regenerate every vector description with
  `refclient/decode.py` and confirm it is byte-identical to the checked-in `.txt`; it is
  expected to be (no vector frees a pixel image after a `DRAW_MASK` named it). If any `.txt`
  would change, stop and report; do not edit the `.txt`.

`libsplitweb/tests/gen_vectors.py`: no logic change. Its summary must then list the filtered
whole-stream checks as `52_mask_missing (1), 73_zero_budget (1), 78_transition_budget (2)`.

Documentation: `libsplitweb/README.md` (filtered list and the reference tracking),
`protocol/README.md` if its filter description changes, `IMAGES.md` §10 and `ROADMAP.md`
status when accepted.

## 3. Tests (`libsplitweb/tests/test_main.c`, new group next to `test_images`)

Build each stream with `sbuf` and the `describe_meta` helper (checker mode), plus a strict run
through `strict_stop` where noted. RAW 1x1 images and masks are enough.
1. Inside a document: `DRAW_IMAGE 1`, `FREE 1` reports v1 0. In strict mode: no stop, no
   response, the image is released and `image_used` returns to its previous value.
2. Same with `DRAW_MASK` naming a mask.
3. Transition: document A names 1 and ends; `BEGIN` B; `FREE 1`: nothing reported.
4. Outside a document: A names 1 and ends; `FREE 1` before the next `BEGIN`: v1 1.
5. "Will refer": `BEGIN`; `FREE 1`; `DRAW_IMAGE 1`: no free diagnostic; the draw reports an id
   not held.
6. Abandoned document: `BEGIN`; `DRAW 1`; `BEGIN` (violation, checker); `FREE 1`: nothing
   (the abandoned document's references are discarded). Then `END`, and `FREE` outside the
   document of an image only the abandoned document named: nothing.
7. `END_DOCUMENT` without `BEGIN` between A (names 1) and `FREE 1`: still v1 1.
8. Dropped objects: `document_budget` exceeded (`DOCUMENT_OVERFLOW`) before `DRAW_IMAGE 1`;
   `FREE 1` in the same document: v1 0.
9. Kind mismatch (checker): `DRAW_MASK` naming a pixel image, then `FREE`: v1 0; and
   `DRAW_IMAGE` naming a mask, then `FREE`: v1 0.
10. Ids not held: `DRAW` and `FREE` of a refused id, a forgotten refused id (17 refusals) and a
    stale id: only the existing refused and stale notes, never `FREE_REFERENCED`.
11. Slot reuse: free a referenced image after `END` of a document that does not name it, then
    register a new image into the same slot: no flags carried over (a later `FREE` outside a
    document reports nothing).
12. Feeding: tests 1 and 4 whole and byte at a time give the same description.

Existing coverage that must keep passing: session conformance on all vectors (52, 76 and 77
now include the free lines), fragmentation, every-allocation failure, budgets, strict mode,
malformed input.

## 4. Host validation (only after implementation)

`libsplitweb`: `make test`, `make clang`, `make sanitize`, `make differential` (decoder and
session), `make s390x-run`, `make watcom` (32-bit and 16-bit models), `make memory`, a short
`make fuzz` run. `refclient`: unit tests and the `.txt` reproduction check above.
`client-win32` `make check` (unchanged, built on `libsplitweb/v03`). Server tests unchanged.

## 5. Acceptance criteria

- Session conformance reproduces vectors 52, 76 and 77 including their free lines. The
  decoder-only pass and every other vector are unchanged.
- `gen_vectors.py` reports the filtered checks as 52 (1), 73 (1), 78 (2). The awaiting-codec
  list is unchanged (62, 63, 64, 71, 72, 77, 78, 79): pending C2d.
- The differential tests show 0 mismatches in both modes, with the reordering limited to
  rewritten frames.
- The 12 tests above pass. A strict session never stops on, and never answers, a free of a
  referenced image.
- `refusals_lost` no longer exists in libsplitweb (`libsplitweb/v03` keeps its own); no code
  reads it.
- The size of `sw_image` is unchanged.
- The builds listed above pass: no new warnings, OpenWatcom 16-bit included.
- Checked-in `.txt` files are unchanged.

Recommended effort: Medium (session state across document boundaries). The C2b review then
closes, and C2c (vendoring) can be authorized.
