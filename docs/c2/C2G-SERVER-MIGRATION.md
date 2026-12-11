# C2g: server migration to protocol 0.4 (architecture review and implementation plan)

Status: proposed 2026-12-10; **accepted in principle 2026-12-10**. U1, U2, U4 and U5 approved
as recommended; U3 approved in principle (the server never underestimates the client's encoded
residency); U6–U16 accepted 2026-12-10 as proposed in §12 (D-137). g1 and g2 accepted
(`204a5cf`, `ffc747e`); g3 accepted (`c629091`, §13). g4 accepted 2026-12-11 (`21c7fc3`, §14). First physical smoke
test of the 0.4 client 2026-12-11 (§15): accepted for the RAW path; `Codecs` correction (D-138)
accepted; physical recheck with DEFLATE and JPEG 2026-12-11 (§16), accepted for RGB555 at 24 bpp;
PAL8 run at 8 bpp 2026-12-11 (§17), accepted. g5 (removal of the frozen 0.3 copies) accepted
2026-12-11. g6: corpus revision 3 accepted conditionally 2026-12-11; corpus downloaded, nine
images substituted after visual inspection, study run on the host (§18, report
`C2G-JPEG-STUDY.md`), accepted 2026-12-11; its criteria remain provisional. Originals may be as small as 2048 × 1536, with a crop
skipped when the reduced image is smaller (user decision 2026-12-10; U10 otherwise unchanged).
g7 (documentation and status) done 2026-12-11, pending review (§19). Original text of
the proposal follows. It
changes no protocol semantics, resource cap, codec, cache or memory-budget decision. Where it
found a conflict or a gap in the accepted texts, it lists it in §10 for a decision instead of
resolving it.

Inputs:
- `docs/PROTOCOL.md` §4.3–§4.7, §5.6, §6.2, §9.4, §9.8, §9.10, §10.5, §10.6;
- `docs/IMAGES.md` §2–§4, §8.3, §10 (C2g row and measurements), §11 (server encoding policy);
- D-120 (protocol 0.4), D-131, D-133 (I2 height restriction, greyscale JPEG, real-photograph
  study), D-134, D-135, D-136;
- `docs/c2/C2D-CODEC-INTEGRATION.md` §11.3 (subsampled JPEG accuracy, outstanding);
- the repository as of `ae947ba`: server, synthetic server and their tests at protocol 0.3;
  refclient, libsplitweb and the Win32 client at 0.4.

C2g moves the production browsing server (`server/`), the synthetic server (`tools/synthetic/`)
and every tool that still speaks 0.3 to protocol 0.4, implements the server encoding policy of
IMAGES.md §11 and the server obligations of PROTOCOL.md §10.5, runs the real-photograph JPEG
study, and removes the frozen 0.3 copies. Placeholders in the refclient diagnostics (C2h),
differential tests and fuzzing (C2i), host integration measurements and the BENCHMARKS entry
(C2j) and the final review (C2k) stay in their own phases.

Contents:
1. Findings of the review
2. Existing code and dependencies to modify
3. Server-side resource ownership and lifecycle
4. Memory-budget invariants
5. Codec selection
6. Checkpoints
7. Host regression requirements
8. JPEG fidelity study
9. Frozen 0.3 components: removal sequence
10. Decisions requiring approval
11. Physical validation requirements
12. Proposed rules for U6–U16

## 1. Findings of the review

Evidence classes: **[I]** inspection of the code at `ae947ba`, **[S]** reading of the
specification. No test was run for this review.

1. **[I] Every server component speaks 0.3 through `refclient/v03`.** `server/swcore/session.py`
   imports the frozen codec (lines 25–27), matches the version exactly against it (259–269),
   reads the 0.3 `LIMITS` (`max_message`, `image_cache`, `document_budget`; 330–331) and builds
   the 0.3 `REGISTER_IMAGE` (`data_size`; 695). No server code reads `max_images`,
   `image_budget`, `decode_reserve`, `max_encoded` or `max_decoded`.
2. **[I] Images are packed into the session format during conversion.** `browsing/bitmaps.py`
   (`Bitmaps.resolve`, 158–198) crops the screenshot, packs each crop into the session format
   (`convert.pack`), names it by a hash of the packed bytes, and admits it top to bottom (glyphs
   first, D-098) against the client's 0.3 `image_cache` (cost of the decoded size). The
   8-bit RGB source is discarded. JPEG (IMAGES.md §11.2) needs it.
3. **[I] The image cache is per page URL.** `Session.cache` is keyed by
   `(page.url, local id)` (179), with LRU eviction by `FREE_IMAGE` of anything the new document
   does not use (678–685). It therefore already frees images that only the previous document
   uses after `BEGIN_DOCUMENT`, and never shares an image across pages.
4. **[I] Images over budget are omitted silently** (`st["omitted"]`, 688). 0.4 requires an
   `IMAGE_PLACEHOLDER` for every pixel image not sent (PROTOCOL.md §9.10.1).
5. **[I] `CLIENT_ERROR` 8 and 11 are treated alike** (358–369): the image whose id equals the
   subject is dropped from the cache, and code 11 also halves the document budget. Code 11's
   subject is an image id or a revision (PROTOCOL.md §10.6), so a document `OUT_OF_MEMORY`
   whose revision equals a registered image id makes the server undercount U. In 0.4 that
   would break the U invariant. See §10, U3. Codes 12 and 13 have no handling.
6. **[I] The server produces no masks** (`session.py` 31–33; 0.x-M3 not authorized). Masks
   exist only in the synthetic scenes. C2g keeps that: mask encoding (IMAGES.md §11.1) applies
   to the synthetic server and to the shared encoder, and production mask generation stays out
   of scope.
7. **[I] The synthetic server shares `swcore.session` with the browsing server** and builds its
   pages from `client-win32/tests_v03/gen_scenes.py` and `libsplitweb/v03/tests/workloads/
   gen_workload.py` (`tools/synthetic/server.py` 77–83). Switching `swcore` to 0.4 therefore
   switches both servers at once: there is no intermediate state in which one server speaks
   0.4 and the other 0.3 without a second protocol core, which the exact-version policy rules
   out. The wire switch is one checkpoint (g3).
8. **[I] No new dependency is needed.** Pillow 13.0.0 (already a server dependency) encodes
   baseline JPEG through its bundled libjpeg-turbo; the Python standard library's `zlib`
   produces the zlib streams of §4.5. The JPEG structure walker and the DEFLATE header check
   exist in `refclient/splitweb/images.py` (0.4). `THIRD_PARTY.md` describes Pillow's use as
   decoding and cropping only; its entry needs the encoder role (§10, U12).
9. **[S] IMAGES.md §11.4 and PROTOCOL.md §9.10.1 differ on TOO_LARGE.** §11.4 removes an image
   as TOO_LARGE when its `decoded_cost` exceeds `max_decoded`. PROTOCOL.md §9.4.2 applies
   `max_decoded` to non-RAW codecs only, and §9.10.1 makes TOO_LARGE mean "under every codec the
   server could use". A RAW form within `max_encoded` is still eligible. PROTOCOL.md takes
   precedence; §10, U2.
10. **[S] IMAGES.md §11.5 is silent about images that only the previous document uses.** It
    frees "images that no paintable document needs" before CACHE_FULL. During a transition the
    previous document is paintable, so a literal reading never frees its images, and a page
    that follows an image-heavy page receives CACHE_FULL placeholders until it is reloaded.
    PROTOCOL.md §10.5 permits freeing them (the bounded fallback), and the 0.3 server does. §10,
    U1.
11. **[S] Editorial contradiction on id reuse.** PROTOCOL.md §9.4.3 ("the id may then be
    registered again for any image") and IMAGES.md §3 ("the id is free for any image")
    contradict §9.4.5 (ids are never reused). The implementation follows §9.4.5; §10, U4.
12. **[S] Glyph bitmaps fall back to `?`** when the conversion-stage budget refuses them
    (D-098, DECISIONS.md "Glyph"). When admission moves to the session planner (§3), the text
    is already built and a refused glyph would be a pixel image not sent: 0.4 requires an
    `IMAGE_PLACEHOLDER`. §10, U5.

## 2. Existing code and dependencies to modify

| Component | Today (0.3) | C2g change |
|---|---|---|
| `server/swcore/session.py` | codec `refclient/v03`; 0.3 handshake, `LIMITS`, `REGISTER_IMAGE`; `build()` with the LRU cache; `on_client_error` | codec `refclient/splitweb` (0.4); version 0.4; the 0.4 `LIMITS` with the relation check (fatal `UNSUPPORTED_CAPABILITY`); features 11 and 12 enabled when offered (9 and 10 stay disabled in production); `build()` calls the planner (§3); `IMAGE_PLACEHOLDER`; codes 8, 11, 12, 13 (§3.4) |
| `server/swcore/imgenc.py` (new) | none | candidate encoding of §5: RAW, L, J, mask DEFLATE; q(S); greyscale detection; walker validation; per-image record |
| `server/swcore/imgplan.py` (new) | none | the planner of §3 and §4 as a pure function over the session's image table |
| `server/browsing/bitmaps.py` | packs crops to the session format; budget gate against `image_cache`; glyph share | keeps the 8-bit RGB crop; content key from it; no client-budget gate (§10, U5, U6); order key (glyph first, then top to bottom) carried to the page |
| `server/browsing/convert.py`, `worker.py`, `browse.py` | `pack()` in the worker; `image_cache` in `convert_args` | encoding of candidates in the worker (§10, U7); the session's format, palette, enabled codecs and limits in `convert_args` |
| `tools/synthetic/server.py` | 0.3 scenes and workloads from the frozen copies | 0.4 `gen_scenes.py` and `libsplitweb/tests/workloads/gen_workload.py`; scene images as source pixels, encoded by the shared encoder and placed by the shared planner; masks lossless |
| `tools/synthetic/check.py`, `other_version.py` | 0.3 scripted client and version emulation | 0.4 codec; checks of §7 (stream oracle, budget profiles, refusals); version emulation based on 0.4 |
| `client-win32/tests/gen_net.py`, `Makefile` (`fixtures-net`) | scenes from `tests_v03` | 0.4 scenes; scripts for the budget profiles of §7; the "pending C2g" note removed |
| `server/tests/test_version.py`, `test_scroll.py` | 0.3 codec and scenes | 0.4; a 0.3 client is emulated by its 8-byte preamble only |
| `server/tests/` (new) | none | `test_imgenc.py`, `test_imgplan.py`, `test_session_images.py` (§7) |
| `libsplitweb/tests/jpeg_study.py`, `Makefile` | synthetic classes (C2d §11.3.1) | corpus mode for the real-photograph study (§8) |
| `THIRD_PARTY.md` | Pillow: decoding and cropping | Pillow: also JPEG encoding (bundled libjpeg-turbo); §10, U12 |
| Frozen copies | `refclient/v03`, `protocol/vectors-0.3`, `libsplitweb/v03`, `client-win32/tests_v03` | removed (§9) |

Unchanged: libsplitweb, the Win32 client, the refclient codec, vectors, vendored files,
`server/browsing/chromium.py`, `netguard.py`, `chars.py`, `fonts.py`, navigation, history,
downloads and the RESIZE coalescing (D-097), except where they pass the new `Page` image
model through.

**Page image model.** `Page.images` changes from `{id: (w, h, packed bytes)}` to
`{key: ImageSource}`:
- `kind`: pixel or mask (mask only from the synthetic scenes);
- `w`, `h`; the 8-bit RGB pixels (pixel) or the mask samples and mask format (mask);
- `key`: `(kind, w, h, SHA-256 of the source samples)`;
- `order`: the planner order of IMAGES.md §11.5 (glyphs first as in D-098, then top to
  bottom, then left to right; the order `bitmaps.py` uses today);
- `glyph`: true for D-098 glyph bitmaps.

The candidates (§5) are computed from it for the session's format, palette and enabled codecs
and attached to it before the page reaches the session.

## 3. Server-side resource ownership and lifecycle

### 3.1 The session image table

The session owns one table of the images it has registered, keyed by content key:

| Field | Meaning |
|---|---|
| `image_id` | assigned at registration |
| `form` | codec, `encoded_size`, `decoded_size` |
| `encoded_cost`, `decoded_cost` | §4.3; `decoded_cost` from `stride × height` |
| `needs_decode` | codec ≠ RAW (counts in D) |
| `state` | SENT (the server believes it registered), or gone |
| `last_use` | revision of the last document that referred to it (LRU) |
| `refs` | the paintable documents (previous, current) that refer to it |

Session-wide: `next_id` (starts at 1, only increases), the paintable document references
(`prev_refs`, `cur_refs`), the failed-content set (keys reported `DECODE_FAILED`), and a
bounded candidate cache (§10, U7).

### 3.2 Rules

1. **Ids.** Every `REGISTER_IMAGE` takes `next_id` and increments it. Ids of refused and freed
   images are never used again. When `next_id` would exceed `0xFFFFFFFF`, nothing more is
   registered in the session and new images get a placeholder (§10, U14).
2. **Ownership.** U is the sum of `encoded_cost` over SENT entries. The server's U is the whole
   encoded residency of the client: the client must keep every encoded resource until it is
   freed and never evicts one on its own (PROTOCOL.md §10.5). The server never counts on the
   client recovering room by evicting encoded storage. Decoded copies are the client's, within
   A − U ≥ max(R, D).
3. **An entry leaves U only** by a `FREE_IMAGE` the server sends, or by a registration refusal
   (`CACHE_OVERFLOW`, or `OUT_OF_MEMORY` read as an image refusal, §3.4) received for its id.
4. **No messages for gone ids.** The server never sends `IMAGE_DATA` or `FREE_IMAGE` for an id it
   freed or knows was refused. A refusal that arrives after the server freed the id changes
   nothing.
5. **Registration and transfer.** `REGISTER_IMAGE` is followed at once by its `IMAGE_DATA`
   chunks, contiguous from offset 0, each at most `min(32768, max_message − header − 8)` bytes
   of data, all inside the document that first uses the image (after `BEGIN_DOCUMENT`, before
   the first record that refers to it).
6. **Reuse.** An image already SENT is referred to again without any message, in the form it
   was registered in, whatever the current preference would be. A reused image moves to the
   most-recently-used end.
7. **Release.** Freeing follows PROTOCOL.md §10.5:
   - never an image the document being sent has referred to or will refer to;
   - outside a document, never an image the last document refers to;
   - after `BEGIN_DOCUMENT`, images that no paintable document needs first, then (per §10, U1)
     images that only the previous document refers to, least recently used first.
8. **Transitions.** From `BEGIN_DOCUMENT` to `END_DOCUMENT`, both documents' references count in
   U and in D. At `END_DOCUMENT` the previous references are dropped: the images only they used
   become freeable but stay registered (they are reused if a later document needs them).
   `STOP` and load failures end the document with `END_DOCUMENT` as usual (§10.7); the same
   rules apply.
9. **Sessions.** The table dies with the connection; a new session starts empty on both sides.
   `RESIZE`, `RELOAD`, `BACK` and `FORWARD` are ordinary documents and reuse by content key.
10. **Server memory.** The encoded bytes of an entry are kept until its last chunk is queued,
    then dropped; re-registration after a refusal re-encodes (deterministic, §5.4). The
    candidate cache is bounded in bytes per session (§10, U7).

### 3.3 Order inside a document

```
FREE_IMAGE ...              before the document: images no paintable document needs, freed to
                            make room for images the document reuses (see below)
BEGIN_DOCUMENT
  FREE_IMAGE ...            only as rule 7 allows, interleaved as the planner needs room
  REGISTER_IMAGE + IMAGE_DATA for each new image, in planner order
  DEFINE_FONT ...
  records (DRAW_IMAGE or IMAGE_PLACEHOLDER in place of each pixel image)
  SCROLL_TO (when a fragment applies)
END_DOCUMENT
```

**Reused images count from `BEGIN_DOCUMENT`** (found in g2, 2026-12-10). D includes every
registered non-RAW image the document refers to, from its `BEGIN_DOCUMENT` on (PROTOCOL.md
§10.5; the reference checker evaluates it so). A reused image that raises D therefore needs its
room before `BEGIN_DOCUMENT`. That room can come only from images no paintable document needs,
freed outside the document (allowed by §10.5); images of the previous document can be freed
only after `BEGIN_DOCUMENT`, too late for a reuse. When that is not enough, the reused image
gets CACHE_FULL. New registrations count from their `REGISTER_IMAGE`, so they may still use the
transition frees of D-137 U1. This applies the accepted rules; it adds none.

`IMAGE_PLACEHOLDER` takes the header (object id, parent, paint order, clip) and destination of
the `DRAW_IMAGE` it replaces. Both cost 32 (§9.8), so the document-budget truncation, which runs
before image planning as today, is unaffected.

### 3.4 Client reports

| Code | Server action |
|---|---|
| 8 `CACHE_OVERFLOW` (subject image id) | if the id is SENT: remove it from U, mark the key not registered (a later document registers it under a new id). Logged as a warning and counted: with a correct server it does not occur, since U ≤ A − max(R, D) ≤ A − R |
| 11 `OUT_OF_MEMORY` | subject ambiguous (image id or revision); handled as §10, U3 decides |
| 12 `DECODE_FAILED` (image id) | add the key to the failed-content set; free the id at the first point rule 7 allows; later documents draw that content with `IMAGE_PLACEHOLDER` DECODING_FAILED and never send the same bytes again (§9.4.3) |
| 13 `DECODE_NO_MEMORY` (image id) | logged and counted only; the image stays registered and AVAILABLE; no budget change |
| any, subject not a SENT id | logged, no state change |

Each report is logged at most once per (code, id) to bound log growth under a hostile client.

## 4. Memory-budget invariants

The server enforces these at every frame it emits. The tests assert them after each frame
(`imgplan` keeps the running values), and an independent oracle (the 0.4 refclient checker)
re-evaluates them over the emitted stream (§7).

| # | Invariant |
|---|---|
| B1 | U ≤ A − max(R, D), with D the largest `decoded_cost` among SENT non-RAW images referred to by a paintable document (both documents during a transition) |
| B2 | number of SENT images ≤ `max_images` |
| B3 | each registration: `encoded_size ≤ max_encoded`; non-RAW `decoded_cost ≤ max_decoded`; JPEG `width ≤ 4096`; no JPEG taller than 65 500 rows (D-133, I2); the format and codec combination allowed by §4.4 |
| B4 | an image shared by records, or by both paintable documents, counts once in U and once in the set that gives D |
| B5 | release ordering as §3.2 rule 7; no `FREE_IMAGE` or `IMAGE_DATA` for a gone id |
| B6 | the server never assumes the client can recover by evicting encoded storage: room for a new image comes only from the server's own `FREE_IMAGE` |
| B7 | A = 0 (then R = 0, `max_encoded` = 0, `max_decoded` = 0): no `REGISTER_IMAGE` at all; every pixel image is `IMAGE_PLACEHOLDER` TOO_LARGE; no capture or encoding is done for it |
| B8 | R = A (then `max_encoded` = 0): as B7 |
| B9 | a refusal only lowers U; the image is never assumed registered after one |
| B10 | ids strictly increase across every `REGISTER_IMAGE` of the session, refused ones included |

**Planner arithmetic.** All costs are integers (Python `int`, no overflow). D is kept as a
count of entries per `decoded_cost` so that it can be recomputed exactly after each free.
"D including this image" is max(D, `decoded_cost` of the candidate form) when that form is
non-RAW, else D.

## 5. Codec selection

### 5.1 Candidates (IMAGES.md §11.1–§11.2)

For an image of decoded size S in the session format F (S = stride × height, §11.1):

| Form | When | Content |
|---|---|---|
| RAW | always | the exact F bytes |
| L | feature 11 enabled | `zlib.compress(F bytes, 6)`: one zlib stream, as §4.5 |
| J | feature 12 enabled, pixel image, `width ≤ 4096`, `height ≤ 65 500` | Pillow baseline JPEG of the 8-bit RGB source: `quality = q(S)`, `subsampling = 4:2:0`, `optimize = False`, `progressive = False`, no EXIF, no ICC, no restart interval; greyscale (mode L, Nf = 1) when R = G = B in every pixel |
| M (mask) | masks, feature 11 enabled | `zlib.compress(mask bytes, 9)` |

- q(S): 85 for S ≤ 64 KiB, 70 for S ≤ 256 KiB, 50 for S ≤ 512 KiB, 30 for S ≤ 1 MiB, else 18
  (the default; the 15–20 range is a server option). The boundaries are inclusive on the
  smaller side, from S in bytes of the F image (not of the RGB source).
- Every J passes the refclient's §4.6.1 walker before it is used; a J that fails is dropped
  and counted (an encoder regression, never expected).
- PAL8: L and RAW carry the server's nearest-palette mapping (unchanged); J carries RGB and the
  client maps it (§4.7).
- Masks are never JPEG.
- Original JPEG files are never passed through (D-120); every J is encoded from the screenshot
  pixels.

### 5.2 Eligibility and preference (§11.3, §10 U2)

A form is eligible when `encoded_size ≤ max_encoded`, and, for L and J, also
`decoded_cost ≤ max_decoded`. With no eligible form the image is TOO_LARGE.

Among the eligible forms:
- masks: M if it saves at least 10 % of S, else RAW;
- pixel images: the preferred form is L if L ≤ k × J (k = 2; 4 in PAL8 sessions), else J; only
  L or only J when only one is eligible;
- RAW if the preferred form does not save at least 10 % of S, or if no codec form is eligible.

### 5.3 Pressure rule (§11.4) and planner (§11.5)

Per document, deterministic, in the page's `order`:
1. Images already SENT are reused (§3.2 rule 6). Images whose key is in the failed-content set
   get DECODING_FAILED. Images with no eligible form get TOO_LARGE.
2. The remaining new images: Σ `encoded_cost` of their preferred forms is compared with the
   room A − max(R, D′) − U_kept, where U_kept is the U of the SENT images the paintable
   documents use and D′ is D over those images and the preferred forms. If the sum fits, the
   preferences stand. If not, every image that has a J switches to the smaller of L and J
   (among eligible forms). Masks never switch. The order does not change.
3. Each new image in order is accepted while U + `encoded_cost` ≤ A − max(R, D including it)
   and the count stays within `max_images`. Before refusing it, the planner frees images by
   §3.2 rule 7 (least recently used first) until it fits or nothing more may be freed. An image
   that still does not fit gets CACHE_FULL.
4. Identical crops (same key) share one image and one decision.
5. Measured sizes only: every comparison uses the bytes actually produced.

Glyph bitmaps take part in the same planner, first in order, within the glyph share (§10, U5).

### 5.4 Encode cost and temporary allocations

- Encoding runs once per (key, session format, palette, enabled codecs); the result is cached
  per session (§10, U7), so `RESIZE` and `RELOAD` of an unchanged image cost nothing.
- Peak temporary memory per image: the RGB source (3 × w × h), the F bytes (S), L and J. The
  existing capture bounds (`BAND_MAX_HEIGHT`, `MAX_PAGE_SHARE`, `MAX_DIM`) bound one image; the
  per-page bound is §10, U6.
- Determinism: zlib level and Pillow settings are fixed; the outputs are pure functions of the
  inputs for a given library build. The planner does not depend on timing. Tests compare
  decisions, not encoded bytes across library builds.
- The per-image record (C2g "per-image records") logs: key prefix, w × h, format, S, the sizes
  of RAW, L and J, q, subsampling or grey, the chosen form, the reason (preference, pressure,
  RAW 10 % rule, TOO_LARGE, CACHE_FULL, DECODING_FAILED, reused), encode time in ms, and the
  image id. One line per image at debug level; one summary line per document at info level.

## 6. Checkpoints

Each checkpoint ends with its tests passing and a local commit (incremental and WIP commits
within it are covered by the checkpoint authorization). All are host only.

| # | Content | Done when | Effort |
|---|---|---|---|
| g1 | `swcore/imgenc.py`: candidates, q(S), greyscale detection, walker validation, eligibility and preference (§5.1–§5.2), per-image record; no wire change, no caller yet | `test_imgenc.py`: q boundaries at 64, 256, 512 KiB and 1 MiB; greyscale only for R = G = B; no J for `width > 4096` or `height > 65 500`; PAL8 k = 4; the 10 % rule; every J passes the walker and decodes with Pillow; M for masks never JPEG; determinism; RAW-only and DEFLATE-only feature sets | Medium |
| g2 | `swcore/imgplan.py`: the table of §3.1, rules of §3.2, the pressure rule and planner of §5.3, transitions, reports of §3.4; pure, no sockets | `test_imgplan.py`: every invariant of §4 after each emitted action, on hand cases and on a seeded randomized sequence of documents, limits and reports; zero budget; R = A; `max_images` 1 and 2; `max_decoded` below S (RAW still eligible); refusal then re-registration under a new id; DECODE_FAILED then DECODING_FAILED; id exhaustion | Medium |
| g3 | **Wire switch to 0.4**, one commit series ending green: `swcore/session.py` (version, `LIMITS`, features, `REGISTER_IMAGE`, planner, placeholders, reports), the `Page` image model and the browsing pipeline (§2), the synthetic server and checker, `other_version.py`, `test_version.py`, `test_scroll.py` | server unit tests; the synthetic checker on every scene and workload for the profiles of §7; the oracle of §7 over every recorded stream; browsing server tests with Chromium (sandbox on) against `server/tests/pagesrv.py` pages | Medium |
| g4 | `client-win32/tests/gen_net.py` and `make fixtures-net` at 0.4; scripts for the budget profiles | `make fixtures-net` generates every script; the synthetic checker replays the script sequences; `make check` and `fixturecheck` unchanged | Low |
| g5 | Removal of the frozen 0.3 copies (§9) and of every reference to them | no code reference to `v03` or `vectors-0.3`; every suite of §7 green | Low |
| g6 | Real-photograph JPEG study (§8): corpus manifest and fetch script, `jpeg_study.py` corpus mode, report with proposed thresholds | the report in `docs/c2/C2G-JPEG-STUDY.md`; no change to PROTOCOL.md §4.6.4 | Medium |
| g7 | Documentation and status: IMAGES.md §10 status, PROTOCOL.md implementation status, ROADMAP, RUNNING, `protocol/README.md`, README, THIRD_PARTY | consistency check by docs-agent, reviewed by the lead | Low |

g1, g2 and g6 are independent of each other. g3 needs g1 and g2. g4 needs g3. g5 needs g3 and
g4. g6 needs only the encoder settings of g1. If g3 finds a conflict in the accepted texts, it
stops and reports (IMAGES.md §10: the specification is frozen).

## 7. Host regression requirements

Every checkpoint from g3 on runs the full set; g1 and g2 run their own tests and the server unit
suite.

**Suites.** Server unit tests (`python -m unittest discover`); refclient tests; `vecasm --check`;
libsplitweb `make test`, `clang`, `sanitize`, `differential`; `client-win32` `make` (WATCOM
toolchain), `make check`, `make fixturecheck`; `make -C third_party verify`. None of the
existing expected results changes.

**Stream oracle.** The synthetic checker records the server's byte stream for each run, and
the 0.4 refclient decoder checks it with the session parameters of that run: every §9.4 rule,
§9.4.5 id monotonicity, §9.10 placeholders, and the §10.5 rule U ≤ A − max(R, D) at each
`END_DOCUMENT` and while an excess lasts. The server's own assertions (§4) and the oracle must
agree.

**Profiles** (each with the synthetic server, and a subset with the browsing server):

| Profile | Limits and features |
|---|---|
| Win32 | the `HELLO`s the Win32 client sends for its machine sizes and display depths (the dumps of `client-win32/tests/hello_dump.c`, as `check_hello.py` decodes them): profiles 2, 4 and 8, PAL8 and RGB555 |
| zero budget | A = 0 |
| reserve only | R = A |
| RAW-only | features 11 and 12 not offered |
| DEFLATE-only | feature 11 only |
| JPEG-only | feature 12 only |
| tight | small A, `max_images` 1 and 2, `max_encoded` and `max_decoded` just below the largest image |
| formats | PAL8, RGB555, RGB565, RGB888 |
| invalid | each `LIMITS` relation broken: fatal `UNSUPPORTED_CAPABILITY` |

**Behaviour to preserve** (synthetic checker flows; browsing server where Chromium is needed):
- navigation: `NAVIGATE`, `CLICK`, `BACK`, `FORWARD`, `RELOAD`, `STOP` during a load and during
  a document, redirects, load failure and timeout documents;
- scrolling: fragments, `SCROLL_TO` on the initial document and within the shown document;
- downloads: offer, accept, credit, cancel, completion with CRC, a document sent during a
  download;
- `RESIZE` (coalesced, D-097) and reuse of unchanged images;
- masks: the synthetic mask scenes (S10, S11), lossless, drawn identically to the local
  fixtures;
- rendering fidelity: the scene images in each format compared with the reference pixels the
  local fixtures use (RAW and L exact; J within the C2d tolerance classes, reported).

**Image-specific checks:**
- every placeholder reason produced by a test: TOO_LARGE (A = 0, `max_encoded`,
  `max_decoded`, JPEG width), CACHE_FULL (tight), UNAVAILABLE (capture failure, injected),
  DECODING_FAILED (a scripted `DECODE_FAILED` report);
- refusal handling: scripted `CACHE_OVERFLOW` and `OUT_OF_MEMORY`, then the next document
  re-registers under a new id; no `IMAGE_DATA` or `FREE_IMAGE` for the refused id afterwards;
- transitions: an image-heavy document followed by a different image-heavy document, with the
  invariants checked at every frame;
- hostile reports: subjects never sent, above the highest id, repeated: no state change, bounded
  logs;
- id monotonicity over long sessions (a forced high starting id to reach exhaustion).

**Network robustness backlog** (HANDOFF triage list, C2f deferred findings) stays separate. A
failure that blocks a C2g check is reported, not fixed in C2g.

## 8. JPEG fidelity study

*Since D-145 (2026-12-11): `PROTOCOL.md` §4.6.4 has no numerical bound and no IDCT floor; the
questions below about keeping the bounds normative are closed.*

Bounded; host only. It answers IMAGES.md §11.2 (D-133) and ends with proposed thresholds for a
recorded decision. PROTOCOL.md §4.6.4 stays unchanged until that decision, and the subsampled
mismatch stays documented as outstanding; the study never reports it as met.

**Corpus** (§10, U10).
- 24 to 32 photographs whose licence permits use and redistribution without conditions beyond
  attribution (proposed: CC0 or public domain only, e.g. from Wikimedia Commons and US federal
  agencies), listed in a committed manifest: title, author, source URL, licence, SHA-256 of
  the downloaded file, crop and scaling recipe.
- Content classes, at least three images each: faces and skin; foliage and fine texture; sky
  and smooth gradients; saturated colour edges (red and blue on contrast, the 4:2:0 worst
  case); low light and noise; architecture and straight edges; signs or text in the scene;
  objects on plain backgrounds.
- Sources already compressed as JPEG carry block artifacts that bias low error. Each image is
  downscaled by an integer factor of at least 4 with an area filter, or taken from a lossless
  original.
- Test sizes match the q(S) steps in RGB555: about 180 × 180, 360 × 360, 512 × 512, 724 × 724
  and 1024 × 768 crops, so every quality step is exercised at the sizes that select it.

**Settings.** Each image at q ∈ {85, 70, 50, 30, 18} (and 15 and 20 for the low step), in
4:4:4, 4:2:2, 4:2:0 and greyscale (greyscale measured against the greyscale of the original),
plus L (DEFLATE level 6 of the RGB555 and PAL8 bytes) as the compression baseline.

**Measures**, for libjpeg 9f (the libsplitweb adapter) and the reference decoder (Pillow,
libjpeg-turbo), each against the original 8-bit image:
- PSNR (per channel and combined RGB);
- SSIM on the BT.601 luma, standard parameters (11 × 11 Gaussian window, σ = 1.5,
  K1 = 0.01, K2 = 0.03, L = 255), implemented in the study script with numpy (no new
  dependency, §10, U11);
- the per-image error distribution: mean, 99th and 99.9th percentile, maximum of
  `|c − c_orig|`;
- after the §4.7 conversion: RGB555 error against the exact RGB555 of the original (what the
  Win32 client shows), and in PAL8 the share of pixels whose index differs from the server's
  nearest-palette mapping of the original, with the mean colour distance;
- encoded size (bytes, bits per pixel, ratio against RAW RGB555 and against L);
- decoding cost: host µs per megapixel for both decoders (reference only) and the adapter's
  charged workspace W (granule and overhead as C2d §11.3.1).
- Inter-decoder (§4.6.4) measures: E_max, E_p999, E_mean, kept as diagnostics.

**Reporting.** Per image and per setting in a generated table; per setting the corpus
distribution (minimum, 10th percentile, median, 90th percentile, maximum). Host times are
labelled as host measurements; P233 decode times belong to checkpoint D, under separate
authorization, and are never estimated from host times.

**Proposed criteria (form only; values come from the data).** The study proposes:
1. a decoder conformance criterion stated against the original, e.g. for each corpus image and
   setting, the PSNR and SSIM of the receiver's decoding within δ_P and δ_S of the reference
   decoder's, with the inter-decoder measures as diagnostics where chroma is subsampled;
2. whether the §4.6.4 inter-decoder bounds remain normative for 4:4:4 and greyscale (where C2d
   met them);
3. any observation on the accepted policy (for example 4:2:0 at q85 for small images) as a
   finding for a separate decision. C2g implements the accepted policy unchanged.

## 9. Frozen 0.3 components: removal sequence

| Copy | Consumers today | Removable after |
|---|---|---|
| `client-win32/tests_v03/` | `tools/synthetic/server.py`, `client-win32/tests/gen_net.py`, `server/tests/test_scroll.py` | g3 (synthetic server, `test_scroll`) and g4 (`gen_net`) |
| `libsplitweb/v03/` | its workload generator, used by `tools/synthetic/server.py` and `tests_v03/gen_scenes.py`; nothing builds its library (the Win32 client moved to 0.4 in C2f) | g3 and the removal of `tests_v03` |
| `refclient/v03/` | `server/swcore/session.py`, `tools/synthetic/{server,check,other_version}.py`, `server/tests/{test_version,test_scroll}.py`, `tests_v03`, `libsplitweb/v03` workload generator | g3, g4 and the two copies above |
| `protocol/vectors-0.3/` | the tests of `refclient/v03` and `libsplitweb/v03` only | with `refclient/v03` and `libsplitweb/v03` |

g5 removes all four in one commit, after a search shows no consumer left, and updates the
references in README.md, PROTOCOL.md ("0.4 implementation status"), `protocol/README.md`,
IMAGES.md §10 and ROADMAP.md. Until g5 the copies are unchanged.

The manual package (client 0.3-B, protocol 0.3, `build/manual-net`) is not replaced in C2g;
its replacement follows physical validation and its own acceptance. After g3 the repository's
servers no longer serve that 0.3 client: the package then works only with a server from an
earlier commit (to be stated in RUNNING.md in g7).

## 10. Decisions requiring approval

Resolved 2026-12-10: U1, U2, U4, U5 approved as recommended; U3 approved in principle, with the
rule that the server never underestimates the client's encoded-image residency (the exact rule
implemented in g2 is §12, U3). U6–U16 accepted 2026-12-10 as proposed in §12; recorded in D-137.


| # | Question | Options | Recommendation |
|---|---|---|---|
| U1 | Images that only the previous document refers to, in the planner (§1 item 10) | (a) never freed during the transition (literal IMAGES.md §11.5); (b) freed after `BEGIN_DOCUMENT`, after the images no paintable document needs, least recently used first (PROTOCOL.md §10.5 bounded fallback; the 0.3 behaviour) | (b); IMAGES.md §11.5 amended editorially to say so |
| U2 | TOO_LARGE and `max_decoded` (§1 item 9) | (a) IMAGES.md §11.4 as written; (b) per-form eligibility as PROTOCOL.md §9.4.2 and §9.10.1 (RAW eligible when within `max_encoded`) | (b); IMAGES.md §11.4 aligned editorially |
| U3 | `OUT_OF_MEMORY` subject (image id or revision) | (a) image only; (b) revision only; (c) both, conservatively: if the subject is a SENT id, keep it counted in U (an overestimate is safe), never refer to it again, and free it when §3.2 rule 7 allows (a free of a refused id is ignored by the client); if the subject is a sent revision, halve the document budget (§9.8) | (c) for C2g; a disambiguating wire change would be a protocol decision outside C2g |
| U4 | Id reuse wording in PROTOCOL.md §9.4.3 and IMAGES.md §3 | editorial correction to match §9.4.5, no semantic change; or leave | editorial correction in g7 |
| U5 | Glyph bitmaps under the planner (§1 item 12) | (a) refused glyphs become `IMAGE_PLACEHOLDER` CACHE_FULL, first in planner order, admitted within `GLYPH_SHARE` of the room A − max(R, D); `?` only when no bitmap can be made (capture); (b) keep a conservative conversion-stage budget for glyphs with the `?` fallback | (a) |
| U6 | Conversion-stage bound in `bitmaps.py` (the client-budget gate no longer applies) | (a) a server resource bound on captured source pixels per page (a fixed server constant), images beyond it get UNAVAILABLE; (b) a bound derived from A (for example Σ decoded cost ≤ c × A); (c) none | (a), plus no capture at all when A = 0 or R = A |
| U7 | Where candidates are encoded, and the cache bound | (a) in the worker thread, where `pack()` runs today, cached per session with a byte bound (proposed 64 MiB) and LRU; (b) in the session thread at `build()` | (a) |
| U8 | Cache key | (a) content key across pages; (b) page URL and content (today) | (a): identical images are shared across navigation, which IMAGES.md §11.5 ("identical crops share one image") allows |
| U9 | JPEG before the study's thresholds are decided | (a) enabled when the client offers feature 12, with a server option to disable it; (b) disabled until the decision | (a); C2g closes with the study report, the threshold decision can follow it |
| U10 | Study corpus | sources and licences (proposed CC0 or public domain only); storage (committed manifest with the images fetched into an ignored directory, or small derived images committed); the fetch is a network download from public sites that needs approval of the list | manifest committed, images fetched, list approved before the fetch |
| U11 | SSIM implementation | numpy in the study script; or a new dependency | numpy, no new dependency |
| U12 | `THIRD_PARTY.md` | Pillow's entry gains the JPEG encoder role and names its bundled libjpeg-turbo (IJG and BSD-3-Clause terms) and zlib | update in g3 |
| U13 | Phase boundaries | per-image records in C2g; refclient placeholder diagnostics stay C2h; compression and repaint measurements stay C2j | as IMAGES.md §10 |
| U14 | Placeholder reason after id exhaustion | UNAVAILABLE or CACHE_FULL | UNAVAILABLE (unreachable in practice) |
| U15 | After `DECODE_FAILED` | placeholder DECODING_FAILED (§9.4.3); or a retry in RAW | placeholder, as §9.4.3 |
| U16 | Synthetic sources | workload images expanded from their RGB555 bytes to 8-bit RGB (e(v) of §4.7) as sources; the fixed JPEG of scene S11 decoded and re-encoded by the policy (D-120) | as stated |

## 11. Physical validation requirements

Not part of C2g's host checkpoints. Every job needs explicit authorization, one job at a time,
stopping at the first unexpected failure, with the P233 storage precautions (no BMP dumps, small
buffered logs). Results are recorded as hardware observations, kept apart from host results and
estimates; a Pentium MMX 233 or Pentium III run never establishes 486, Windows 95, 16-bit or
low-memory compatibility.

After g4, the first network runs of the 0.4 Win32 client become possible:
1. **Synthetic server, scripted** (NET, NS, N1 and the image scenes): handshake at 0.4, the
   placeholders, the codecs, masks, scroll and downloads; profiles 2, 4 and 8 with `-m`; the
   8-bit display gives a PAL8 session, so JPEG with client-side palette mapping is the path
   under test there.
2. **Browsing server, reference sites:** navigation, scroll, downloads, image counters
   (`imgstat`), "Insufficient memory" status, heap and GDI at exit.
3. **The C2f outstanding hardware items** (D-135/D-136 measurements pending) in the same
   series.
4. **Measurements** (feeding C2j and D): decode ms per megapixel per codec, steady repaint
   against the 0.3-B repaint, decodes on the return pass of a down-and-up scroll, peak U, L, W.

The manual package is replaced only after these runs are accepted.

## 12. Proposed rules for U6–U16

Proposed 2026-12-10; accepted 2026-12-10 (D-137). Implemented in g2 (U3) and g3 (U6–U9,
U12–U16); U10 and U11 belong to g6. Implementation details are in §13. All limits are server-side constants (not wire values) and change no protocol
semantics. Sizes: KiB = 1024 bytes, MiB = 1024 KiB, Mpx = 2^20 pixels. "Session format"
is F; S is the decoded size of a crop in F (stride × height).

### U3 (approved in principle): `OUT_OF_MEMORY` with subject s — exact rule, g2

1. If s is the id of an image the server holds as SENT, the entry becomes **suspect**:
   - it stays in U, and in D while a paintable document refers to it (an overestimate if the
     client did refuse it);
   - its content key is unbound: a later document that needs the content registers it under a
     new id, and the suspect id is never referred to again;
   - it is freed at the first point §3.2 rule 7 allows: at once when no paintable document
     refers to it, else after the next `BEGIN_DOCUMENT`. If the client did refuse it, the
     client ignores that `FREE_IMAGE` (§9.4.5); the server does not know of a refusal, so the
     message is allowed.
2. If s is the revision of a document the server sent, the planner reports it, and the session
   halves the document budget (§9.8 SHOULD; g3).
3. Both can apply to one report. Neither lowers U.

### U6: capture limits per document (browsing server; g3)

Crops are considered in planner order (glyphs first, then top to bottom, then left to right).

| Rule | Limit | Images past it |
|---|---|---|
| C1 no room | A − R = 0 (covers A = 0 and R = A) | nothing is captured or encoded; every pixel image TOO_LARGE (B7, B8) |
| C2 budget-relative | the distinct crops captured so far satisfy Σ S ≤ 16 × (A − R) | CACHE_FULL, not captured |
| C3 absolute | Σ source pixels of distinct crops ≤ 8 Mpx (8 388 608 px) per document | UNAVAILABLE, not captured |
| existing | `MAX_DIM`, `MAX_PAGE_SHARE` 0.5, `BAND_MAX_HEIGHT` 8192 (unchanged) | as today |

Rationale and trade-offs:
- The client can never hold more than A − R of encoded images. C2 stops capturing where even a
  16:1 average reduction against F would not fit. JPEG at the q(S) steps typically gives
  about 8:1 (q70) to 20:1 (q18) against RGB555 on photographs [estimate, to be measured by the
  study], so C2 rarely refuses an image that could have fitted. The exception is
  very compressible content (flat areas, where DEFLATE can exceed 50:1): past 16 × (A − R) it
  gets CACHE_FULL although it might have fitted. For every Win32 profile with A ≥ 1 MiB, C3
  binds before C2 in RGB555 (8 Mpx × 2 B = 16 MiB ≤ 16 × (A − R) once A − R ≥ 1 MiB), so C2
  matters only for small budgets, where it saves server work.
- C3 bounds server CPU and memory independently of what a client declares. 8 Mpx of crops at
  layout size is about a 1024 × 8192 px wall of images. A client with a large A (128 MiB
  machines: A − R ≈ 31.9 MiB) could hold more on very image-heavy pages; those images get
  UNAVAILABLE. The alternative, 16 Mpx, doubles the worst-case server memory of U7.
- UNAVAILABLE for C3 ("the server could not capture"), CACHE_FULL for C2 (budget). 

### U7: encoding context, candidate store and server memory (g3)

**Context and concurrency.**
- Candidates are encoded in the session's existing worker thread (the one that drives Chromium
  and runs `pack()` today), one image at a time, in planner order, right after the crop is
  grabbed. No thread pool, no process pool, no encoding in the session's socket thread.
- Sessions are independent: up to `--max-sessions` (default 4) workers encode concurrently.
  Measured in g3 on the development host: `zlib.compress` releases the GIL (two threads in
  0.51 of the serial time); Pillow 13.0.0's JPEG encoder does not (1.07). JPEG encoding of
  concurrent sessions is serialized by the interpreter; no limit is added in C2g.
- The session's format, palette, enabled codecs and limits are fixed at `HELLO`; the worker
  receives them with `convert_args` before any page.

**Order of work per image** (bounds the transient memory):
J from the RGB crop; F = pack(RGB); the RGB crop dropped; L = DEFLATE(F); F dropped when L is
kept (RAW is recovered from L by `zlib.decompress` when needed).

**Candidate store.**
- Key: (content key, F, SHA-256 of the palette entries, enabled codec set, low quality step,
  k). Value: the sizes of RAW, L and J (always kept, for the records), and the bytes of the
  forms that can still be chosen under the session's limits:
  - L's bytes are dropped when J is eligible, L > k × J and J saves at least 10 % of S (then
    the preference chooses J, the pressure rule keeps J as the smaller form, and RAW is never
    chosen);
  - J's bytes are dropped when J is not eligible;
  - RAW is never stored separately (from L, or F when DEFLATE is not enabled).
- Lifetime: the session. Owned and accessed by the worker thread only; candidates reach the
  session attached to the `Page`, through the existing worker-to-session hand-off (no lock).
  Cleared when the session ends. Never shared between sessions.
- Bound: entries referenced by the two most recent pages are kept; the others form an LRU
  bounded at 16 MiB of stored bytes per session.

**Worst-case server memory per session** (pathological incompressible content at the C3 limit;
typical pages are far below):

| Item | RGB555 / RGB565 | RGB888 | PAL8 |
|---|---|---|---|
| transient, one image at a time: RGB (3 B/px) + F + J + L | ≤ 9 B/px of the largest crop, ≤ 72 MiB | ≤ 11 B/px, ≤ 88 MiB | ≤ 7 B/px, ≤ 56 MiB |
| store, two pages pinned (L + J ≤ about 2 × S each) | ≤ 64 MiB | ≤ 96 MiB | ≤ 32 MiB |
| store, LRU | 16 MiB | 16 MiB | 16 MiB |

Typical photographic pages keep J only (about S/8): about 4 MiB pinned per 8 Mpx page in
RGB555 [estimate]. The band capture (`BAND_MAX_HEIGHT`) is unchanged. The figures multiply by
the number of live sessions (`--max-sessions`).

### U8: sharing across documents (g3)

- The content key is (kind, w, h, SHA-256 of the source samples: 8-bit RGB for pixel images,
  mask bytes for masks), with no URL. Identical content on two pages of the same session is one
  image.
- Sharing is per session only: no cache crosses sessions, so no content of one client's pages
  reaches another's.
- A reused image keeps the form it was registered in (§3.2 rule 6), even when the pressure
  rule would choose differently for the new document.
- Trade-offs: fewer bytes on navigation within a site (logos, icons, repeated thumbnails); the
  cost is one SHA-256 per crop (fast against capture). A collision of SHA-256 is not a practical
  concern. The planner treats the key as opaque, so g2 does not depend on this decision.

### U9: provisional JPEG selection (g3)

- Feature 12 is enabled when the client offers it. The selection is exactly IMAGES.md §11:
  baseline 4:2:0, q(S) with the low step 18, greyscale for achromatic images, k = 2 (4 in PAL8),
  the 10 % rule, the pressure rule.
- It is provisional: until the decision on the study's thresholds, documentation and logs call
  JPEG fidelity provisional, and PROTOCOL.md §4.6.4 keeps the subsampled mismatch outstanding.
- One server option, `--no-jpeg`, leaves feature 12 disabled (diagnostics and comparison).
- Alternatives: (b) JPEG disabled until the decision: photographs then use L or RAW (typically
  1.2:1 to 2:1 on photographs [estimate]); the 3× goal of IMAGES.md §10 cannot be measured.
  (c) 4:4:4 until the decision: meets the §4.6.4 targets measured in C2d, at a size cost to be
  measured, but changes an accepted policy, so it is not proposed.

### U10: study corpus

- **Size and classes.** 32 photographs: four in each of eight classes (faces and skin; foliage
  and fine texture; sky and smooth gradients; saturated colour edges; low light and noise;
  architecture and straight edges; signs and text in the scene; objects on plain backgrounds).
- **Source.** Wikimedia Commons only, one file per entry.
- **Licences.** Only files whose description page carries CC0 1.0 or a public-domain template
  (for example PD-self, PD-USGov, PD-NASA), checked on each page. Excluded: CC BY and CC BY-SA
  (attribution and share-alike obligations for derived crops), the Kodak suite (terms not
  stated as a licence), Unsplash and Pexels (custom licences that are not FSF-free or
  OSI-approved).
- **Originals.** At least 4096 × 3072 px, so that a 4× area reduction still yields the
  1024 × 768 crop; camera JPEGs at high quality are acceptable after the reduction.
- **Derived images.** `Image.reduce(4)` (box average), then centred crops of 180 × 180,
  360 × 360, 512 × 512, 724 × 724 and 1024 × 768. In RGB555 these are 64 800, 259 200,
  524 288, 1 048 352 and 1 572 864 bytes, so they select q 85, 70, 50, 30 and 18.
- **Storage.** A committed manifest (`libsplitweb/tests/jpeg_corpus/MANIFEST.tsv`: id, class,
  title, author, file page URL, original URL, licence template, SHA-256 of the original,
  original size, reduction, crop boxes). Originals and derived images are downloaded into
  `libsplitweb/build/jpeg-corpus/` (ignored by git), about 32 × 3–12 MB; the fetch script
  verifies each SHA-256 recorded at the first fetch. No image is committed.
- **Approval steps.** (1) Compiling the candidate list means reading Commons file description
  pages (web access, no image download): approval requested. (2) The list with URLs and
  licences is presented. (3) The download happens only after the list is approved.

### U11: SSIM

numpy in the study script; no new dependency. Luma Y = 0.299 R + 0.587 G + 0.114 B (float64);
separable Gaussian window 11 × 11, σ = 1.5; K1 = 0.01, K2 = 0.03, L = 255; valid region only (no
padding); the mean of the SSIM map. Self-tests: SSIM(x, x) = 1; symmetry; agreement within
1e-9 with a direct per-window implementation on small images.

### U12: `THIRD_PARTY.md`

Pillow 13.0.0 row: use extended to "server: encodes baseline JPEG images (protocol 0.4) through
its bundled libjpeg-turbo"; the bundled libjpeg-turbo (3.2.0 in the installed wheel; licence:
IJG License, BSD-3-Clause and zlib, as its `LICENSE.md` states, to be confirmed from the wheel's
licence files) named in the row. A line for the Python standard library `zlib` module (PSF-2.0;
links zlib, 1.3.1 on this host, zlib licence), used to produce DEFLATE images. Updated in the
commit that first uses them in a server (g3); g1 uses them in tests only.

### U13: phase boundaries

As IMAGES.md §10: the encoder returns a per-image record (g1, fields of §5.4); the session
logs it (g3). Refclient placeholder diagnostics stay in C2h, compression and repaint
measurements in C2j.

### U14: id exhaustion

When `next_id` would exceed `0xFFFFFFFF`, nothing more is registered (§9.4.5 MUST) and every
image not yet registered gets `IMAGE_PLACEHOLDER` UNAVAILABLE for the rest of the session.
CACHE_FULL would wrongly name the budget. Unreachable in practice (4.29 × 10^9 registrations).
Until approved, the g2 planner raises an explicit "ids exhausted" error at that point instead of
choosing a reason.

### U15: after `DECODE_FAILED`

As PROTOCOL.md §9.4.3 and §9.10.1 (the accepted texts): the key joins the failed-content set
for the session, the id is freed at the first point §3.2 rule 7 allows, and every later use of
that content gets `IMAGE_PLACEHOLDER` DECODING_FAILED. No retry in RAW. The set grows by at most
one key per registration. The g2 planner implements this, because it is the specified
behaviour; the decision only confirms that the RAW-retry alternative is not adopted.

### U16: synthetic server sources (g3)

- Workload pages: RGB555 image bytes expanded to 8-bit RGB with e(v) = (v << 3) | (v >> 2)
  (PROTOCOL.md §4.7), PAL8 bytes through the session palette, RGB888 bytes as BGR to RGB.
- Scenes: pixel functions evaluated to 8-bit RGB; masks as their packed bytes.
- Scene S11's fixed JPEG: decoded with Pillow and encoded again by the policy (D-120: no
  pass-through).

## 13. g3 record (host only, 2026-12-10)

**What changed.** The browsing server and the synthetic server speak 0.4 through the shared core
(`server/swcore/`): `session.py` (HELLO with `LIMITS`, features 11 and 12, `--no-jpeg`,
`--log-images`, the planner, placeholders, client reports), `imgenc.py` (U7 encoding order,
stored forms and sizes, pruning), `imgplan.py` (U14), and the new `imgsrc.py` (content keys,
sources, the capture limits of U6 and the per-session candidate store of U7). The browsing
pipeline (`browsing/bitmaps.py`, `convert.py`, `worker.py`) applies the capture limits before
grabbing and encodes one crop at a time in the worker. The synthetic server, its checker and
`other_version.py` follow; the server tools (`compare.py`, `maskstudy.py`, `gen_hwnav.py`,
`render.py`) use the 0.4 limits. The frozen 0.3 components are not removed (g5).

**Implementation details within the accepted rules** (also in D-137, implementation notes):
C2 counts distinct boxes before their content is known; a crop that could satisfy no form gets
TOO_LARGE before capture; glyphs under C1 get TOO_LARGE; a stretch to a client without
`STRETCH` becomes UNAVAILABLE; the document budget halves to a floor of 1 (0 means "not
declared"); client reports are logged once per (code, subject), at most 256; a `NAVIGATE` to
the URL already shown is answered with `SCROLL_TO`, as before.

**Wire order of a document**, as emitted and checked: the frees of the first release group
(§3.3), `BEGIN_DOCUMENT`, the planner's actions in order (frees, then `REGISTER_IMAGE` and its
`IMAGE_DATA` chunks), `DEFINE_FONT`s, records, `SCROLL_TO`, `END_DOCUMENT`, then the frees the
planner leaves for after the document. The session emits the planner's actions as returned: it
does not reorder, drop or add image actions, and every substitution (placeholder for a refused,
unknown or stretched image) happens before the plan is fixed.

**Host validation** (development host; no hardware run):
- `server/tests/test_session_images.py` drives the synthetic server and, with Chromium (sandbox
  on), the browsing server through sockets, decodes every stream with refclient 0.4, and checks
  it against an independent model of PROTOCOL.md §10.5 (U ≤ A − max(R, D) after each frame, a
  reused image counted in D from `BEGIN_DOCUMENT`, frees before `BEGIN` only of images the new
  document does not use, release ordering, previous-document images): document transitions,
  reuse, memory pressure, zero budget, R = A, RAW-only and DEFLATE-only and JPEG clients in
  every pixel format, `CACHE_OVERFLOW`, `OUT_OF_MEMORY` (image and revision subjects),
  `DECODE_FAILED`, `DECODE_NO_MEMORY`, hostile reports, placeholder geometry and reasons, id
  exhaustion, `--no-jpeg`.
- `server/tests/test_imgsrc.py`: sources, keys, capture limits, the store's pruning, pinning
  and LRU, the capture stage with a fake source.
- The synthetic checker on every scene, the test pages and the workloads, with back, forward,
  reload and resize, for 17 client profiles (the Win32 client's HELLO at 8, 16, 32 and 64 MiB in
  8 and 16 bits, zero budget, R = A, RAW-only, DEFLATE-only, JPEG, two tight budgets, RGB565,
  RGB888, no masks): no problems reported.
- The full host suites on the final tree: server 140 tests OK (with Chromium, sandbox on);
  refclient 77 OK; `vecasm.py --check` clean; libsplitweb `make test`, `clang` and `sanitize`
  264 206 checks, 0 failed; differential 12 663/12 663 in both modes; client-win32 `make check`
  (instruction check: 486 and 387 only) and `fixturecheck` (412 637 checks, 0 failures);
  `third_party` verify. libsplitweb and the client are unchanged by g3.

**Memory.** The worst-case image-processing memory per session of §12 U7 (about 152 MiB in
RGB555/RGB565, 200 MiB in RGB888, 104 MiB in PAL8) is a calculated estimate, separate from
Chromium's and the rest of the server's memory, and is recorded in `docs/BENCHMARKS.md` for the
future concurrency and scalability benchmarks. Not measured.

## 14. g4 record (host only; WIP 2026-12-10, completed 2026-12-11): ACCEPTED 2026-12-11

Status: accepted 2026-12-11 (`21c7fc3`). The WIP commit
`027caf0` left the NP replay timing out and the regression suites unrun; the completion
(2026-12-11) fixed the replay, tightened what a replay accepts, reviewed the WIP changes and ran
every suite (results below). Host replay is not execution of the Win32 client: no client
program ran, on this host or on hardware.

**What changed.**
- `client-win32/tests/gen_net.py` imports the 0.4 scene generator (`tests/gen_scenes.py`);
  `make fixtures-net` works again. NS adds the masks (S10) and codecs (S11) scenes; N01's
  other-version server is 0.5 by default (`--old-version`).
- New script NI.TXT (images over 0.4), run with NET.INI and four `[images]` profiles: NIR.INI
  (RAW only), NID.INI (DEFLATE only), NIZ.INI (no image budget), NIT.INI (160 KiB budget:
  cache pressure, CACHE_FULL, TOO_LARGE). It covers photograph pages and a page sharing one
  of their images (reuse, frees before `BEGIN_DOCUMENT`), Back (the previous document's
  images), 40 small images, an image wider than JPEG allows, the codecs and masks scenes, a
  workload, a decoding failure, forced memory failures (`imgfail`), reports queued while
  disconnected followed by a reconnection (D-136 R1), and reconnection cycles.
- Synthetic server: the test page `http://test.invalid/corrupt`. Its first image is sent as
  a DEFLATE stream that inflates to half its decoded size, so it is valid at registration and
  fails to decode (the client's `DECODE_FAILED`). It needs DEFLATE: without it the image is
  TOO_LARGE.
- `tools/synthetic/check.py`:
  - the report subject `drawnN`;
  - a click without a layer takes the layer of the region under the point, as a client's
    hit test does;
  - a click on no region is not sent (before, it waited for an answer that never came).
- `client-win32/tests/hello_dump.c` also writes the HELLO of the four NI profiles
  (`H32_16{R,D,Z,T}.BIN`; `check_hello.py` decodes all 12).
- New `client-win32/tests/replay_net.py` and `make netcheck`:
  - checks that every script line starts with a command the client's interpreter knows;
  - replays each server-facing script's navigation through `check.py` against the synthetic
    server, using each profile's HELLO. The refclient 0.4 decoder checks every stream,
    including the rules of PROTOCOL.md §9.4, §9.10 and §10.5;
  - compares the NI INI files with the HELLOs made for them.
- `swcore/session.py` asserts that every registration uses a codec negotiated in the
  session. This holds by construction (the policy makes only enabled forms); the corrupt test
  page, which bypasses the policy, showed that the planner itself does not check it.

**Completion (2026-12-11).**
- NP timeout. The script cancels its 30 MB downloads from the download window (`dlwin press`
  while it runs, `dlwin close yes`); the replay did not translate those cancels, so a download
  either completed on loopback during the next document (and `dlend` then waited for a second
  end) or ran on. Now `check.py` has `dlcancel` (DOWNLOAD_CANCEL, reason USER, then the
  download's end, which must be CANCELLED or a completion that crossed the cancel) and a
  `hold@N` mode (credit stops after N bytes and the download stays open, as when the client's
  writes lag); `dlend` returns at once when no download is open. The replay starts a download
  that the script later cancels in hold mode (1 000 000 bytes), so the next document is
  requested and served while the download waits for credit, and the cancel always meets an
  open download. NP passes: both cancelled downloads end CANCELLED with total = bytes received.
- Stricter replay acceptance. Before, a DEFLATE decoding failure or a truncated stream was
  accepted in any session, and a session the server ended early (an exception, a protocol
  error it detected) or a 30 s silence passed unnoticed (`check.py` does not count them as
  problems). Now each expected problem is accepted only in a session that requested its page
  (`test.invalid/corrupt`, `test.invalid/drop`); an early end seen by `check.py` fails the
  replay, except the drop page's close; and any session end the server logs other than the
  client closing or the drop page fails it.
- `check.py` corrections from the review of the WIP diff: a click's hit test rounds region
  edges to device pixels as libsplitweb does (`sw_rect_device`, half-open); the images drawn
  are cleared at `BEGIN_DOCUMENT` (a document cut before its end no longer leaves `drawnN`
  subjects for the next one); a `drawn` subject without a number is an error. Still an
  approximation, now stated in its usage text: the hit test takes the last region containing
  the point and applies neither the paint order of layers nor opaque records (PROTOCOL.md
  §9.6); the synthetic pages clicked have their regions in one layer.
- Review of the WIP diff (repo-inspector): `hello_dump` derives the NI profiles' HELLOs with
  the client's functions in the client's order (`doc.c`, `caps.c`); it models a 32 MiB
  machine with 14 MiB available and offers MASKS and MASKS_2BPP regardless of the display
  (the client's offer depends on `mask_caps()`). The session's codec assertion is reachable by
  no legitimate path. `gen_net.py` has no 0.3 leftover; the stale 0.3 sentence in
  `tests/gen_scenes.py` was corrected.
- Frozen copies: no code outside the four frozen 0.3 copies uses them any longer (two
  comments mention them), which is g5's precondition.

**Mutation checks of the replay (2026-12-11, on an exported copy of the tree; the repository
was not changed).** Each mutation of the server was replayed and had to fail:
- the server ends a user-cancelled download as FAILED: NP fails (2 failures);
- the server omits the in-document `FREE_IMAGE` frames: NI fails under NIT (30 failures,
  image budget exceeded at `END_DOCUMENT`); the other NI profiles do not reach that pressure;
- a session ends with an exception (a missing JPEG fixture): NS fails (the early close in
  both profiles and the server's two `connection lost` lines). Before the stricter acceptance
  this case passed with 0 failures.
- The frees sent before `BEGIN_DOCUMENT` (`pre_actions`) are not exercised by these scripts:
  omitting them changed no result. They are covered by `test_imgplan.py` and
  `test_session_images.py`, not by the replay.

**Host replay (final, 2026-12-11; no Win32 client run).** `make netcheck`: the commands of all
19 scripts pass the check (58 known commands); the INI profiles match their HELLOs; the
replays of NI under nine profiles (the Win32 HELLO at 8, 16, 32 and 64 MiB, 8 and 16 bits,
and the four INI profiles), N1 and NS (two profiles each), NW (two), NC, ND, NF, NH, NH2 and
NP pass: 0 failures. `make fixtures-net` generates the 17 fixtures, 11 local scripts and the
network files (16 probed shots). Exercised there:
- RAW, DEFLATE and JPEG, and compressed masks;
- PAL8 and RGB555 sessions and every codec set;
- reuse and release ordering, and the encoded and decoded limits;
- zero budget, cache pressure and placeholders;
- the server's handling of `DECODE_FAILED` and `DECODE_NO_MEMORY`;
- reconnection as new sessions, navigation, scrolling (fragments) and downloads.

What the client does by itself is approximated in the replay: its reports after a decoding
failure or an `imgfail`.

**Requires the Win32 client (on Windows; separate authorization, phase D):**
- everything the scripts assert about the window, the log, the files and the screenshots
  (NPROBES.JSN);
- NE, NX, NB, NK, NK2, N01, NR, NT and NL, which need no server, another server or several
  servers, the browsing server and the internet, or one 100 MB download;
- the pending C2f items, unchanged:
  - report-queue backpressure: `report_room` wired to `net_state`, the `WM_APP_REPORTS` /
    `FD_WRITE` resume, the reconnection with reports queued ("image reports not sent");
  - Winsock connection-state behaviour on Windows 98: `FD_READ`/`FD_WRITE` re-enabling,
    reports during HANDSHAKE/READY on a real link;
  - PING against a 0.4 server during long decodes;
  - heap, GDI and decode-latency measurements (C2f §11).

**Regression suites on the final tree (2026-12-11, host).**
- Server: `unittest discover`, 141 tests OK (Chromium, sandbox on). The test page server
  prints `BrokenPipeError` tracebacks when Chromium aborts a request (in `test_scroll` and
  `test_session_images` browsing tests); no test fails. The ResourceWarnings of g3 remain.
- refclient 77 tests OK; `vecasm.py --check` exit 0 (it prints nothing on success).
- libsplitweb `test`, `clang`, `sanitize`: 264206 passed, 0 failed (no sanitizer report);
  `differential` 12663/12663 equal for the decoder and the session; `watcom` 0 errors (five
  W136 warnings in upstream libjpeg).
- Client: `make` (nothing to rebuild; executable unchanged, 331 776 bytes, sha256
  0ecf2ddf…341ff3), `make check` RESULT ok (486/387, notices), `fixturecheck` 412637 checks,
  0 failures; `third_party verify` ok.

**Not changed.**
- The frozen 0.3 copies (g5), RUNNING.md, `docs/clients/win32.md` and README: they still say
  that `fixtures-net` waits for C2g and that the servers speak 0.3, and are updated in g7.
- The manual package (0.3-B): it no longer has a matching server in this tree since g3.
- The refclient checker's report on a refusal before `HELLO_ACK` stays for C2h.

## 15. First physical smoke test of the 0.4 client (2026-12-11)

One W9xRunner job, separately authorized; results accepted for the RAW path.

- Machine: Pentium MMX 233, 64 MiB (65 020 KiB reported), Windows 98 4.10.2222 "A"; display set
  by its operator, unchanged: 1024 × 768, 24 bpp, 96 dpi, no palette device, read-back available.
  The CPU model is not printed by the client's `info`; the machine was identified by its
  Windows build and memory.
- Program: `SPLITWEB.EXE` 0.4-A, 331 776 bytes, SHA-256
  `0ecf2ddf4fa41db40ab5e60df3f5534a4fd3e3c2bbcc599549c7afb906341ff3`. Server: the 0.4 synthetic
  server on the development host, plaintext enabled at both ends, isolated network.
- Script: a minimal subset of NI (31 lines; not added to the tree): `info`; `test.invalid/photos`,
  `photos2` (one image reused), Back (six reused); `scene.invalid/codecs` with `compare`;
  `imgstat` and `mem` after each; `netstats`; disconnect; `quit`. No screenshots, no downloads;
  the client's log is written only at exit.
- Outcome: exit 0 in 10.6 s; RESULT ok, 0 errors, 0 checks skipped.
- Negotiated: protocol 0.4, RGB555 (the client's format on a display without a palette),
  `max_message` 65 536, `document_budget` 838 860, `max_images` 1 024, 12 faces; features
  0x3c6 offered and enabled: STICKY_LAYERS, IMAGE_STRETCH, DOWNLOADS, SCROLL_POSITION, MASKS,
  MASKS_2BPP (feature numbers 2, 3, 7, 8, 9, 10, as the server logged them; the client's log
  names them one position too low, see §16); ping interval 30 s.
- Image budget: P 66 580 480, V 23 527 424, O 3 631 104, H 4 161 280 → A 15 735 040 (tier 3),
  R 2 622 506, max_encoded 13 112 534, max_decoded 14 751 600, W_max 49 152, library limit
  17 998 104. No codec was offered (D-138), so every image was RAW.
- Images: 14 registered (RAW), the client's U equal to the server's at every document
  (1 373 952 at the end); no decode, eviction, memory failure, refusal or report.
- Rendering: `compare` found the window identical to the library's offscreen rendering on the
  codecs scene. This checks that the window shows what the library rendered; it does not check
  the rendering against an independent reference.
- Timings: a full repaint of the 640 × 400 view with images about 110 ms (codecs scene 78 ms);
  longest message-loop gap 177 ms over 45 probes; longest input call 12.9 ms. No decode timing.
- Memory and cleanup: library charge peak 1 489 736 bytes, 1 472 928 at the end, under the limit;
  program heap peak 1 590 429 bytes, no allocation failure; at exit the program's heap and GDI
  objects were back to 0; no image report pending or lost.
- Not covered: DEFLATE and JPEG decoding (D-138), the 8-bit palette path (24-bpp display), masks,
  workloads, decoding failures, memory failures, reconnection and the report queue, downloads,
  Windows 95 and a 486 processor.

## 16. Physical recheck with DEFLATE and JPEG (2026-12-11)

One W9xRunner job, separately authorized, after the `Codecs` correction (D-138, `64443fd`). Same
machine, display (1024 × 768, 24 bpp, unchanged), server, script and INI file as §15.

- Program: `SPLITWEB.EXE` 0.4-A, 331 776 bytes, SHA-256
  `619206df07030b342399eccaa84ee11016dd55c3cab2fd984942f0ff0b9aaa23` (checked before the run).
- Outcome: exit 0 in 7.0 s; RESULT ok, 0 errors, 0 checks skipped.
- Profile API, measured: with no `[images]` section, `GetPrivateProfileStringA` with the default
  `"\x01"` returned an empty string (0 bytes) on this Windows 98 (4.10.2222 "A"). This explains
  §15; Windows 95 is not measured.
- Codec selection: "Codecs not set: automatic"; tier 1, codecs DEFLATE and JPEG.
- Budget: V 23 371 776 → A 15 186 176, R 2 531 029, max_encoded 12 655 147, max_decoded
  14 237 040, W_max 393 216, library limit 17 842 456.
- Negotiated: protocol 0.4, RGB555, features 0xfc6 offered and enabled: STICKY_LAYERS,
  IMAGE_STRETCH, DOWNLOADS, SCROLL_POSITION, MASKS, MASKS_2BPP, IMAGE_DEFLATE, IMAGE_JPEG (the
  server logged 2, 3, 7, 8, 9, 10, 11, 12).
- Images received (server record): 14 registered, 11 JPEG (all ten photographs, q 70 or q 85,
  4:2:0, and one 64 × 48 image of the codecs scene), 3 DEFLATE (one 64 × 48 image, two 64 × 32
  masks), 0 RAW; one UNAVAILABLE placeholder; photos2 reused one image and Back reused six.
- Images decoded by the client: 12 (9 JPEG, 3 DEFLATE), 0 failed, 0 memory failures, 0
  evictions, 0 refusals. The two photographs outside the 640 × 400 view (images 6 and 10) were
  registered and not decoded (never drawn). Decode durations (the client's millisecond clock;
  its resolution is not measured):

  | Codec | Size | Decoded bytes | ms |
  |---|---|---|---|
  | JPEG q70 | 400 × 300 | 240 000 | 159 |
  | JPEG q70 | 400 × 260 | 208 000 | 145 |
  | JPEG q70 | 300 × 220 | 132 000 | 94 |
  | JPEG q70 | 320 × 200 | 128 000 | 90 |
  | JPEG q70 | 240 × 180 | 86 400 | 61 |
  | JPEG q85 | 180 × 180 | 64 800 | 51 |
  | JPEG q70 | 220 × 160 | 70 400 | 45 |
  | JPEG q85 | 200 × 150 | 60 000 | 44 |
  | JPEG q85 | 64 × 48 | 6 144 | 2 |
  | DEFLATE | 64 × 48 | 6 144 | 8 |
  | DEFLATE (mask) | 64 × 32 | 256 | 6 |
  | DEFLATE (mask) | 64 × 32 | 512 | 0 |

  The eight photographs took 1.28–1.57 µs per pixel (0.64–0.79 ms per 1 000 decoded bytes at
  RGB555). A paint that decoded five photographs spent 405 ms preparing them; one that decoded
  three, 284 ms.
- Occupancy: encoded U at most 145 394 bytes, decoded copies L at most 1 003 424 bytes (12
  copies), decoder workspace W peak 39 904 bytes (W_max 393 216); library charge peak 1 287 072
  bytes, limit 17 842 456; program heap peak 1 364 527 bytes, no allocation failure.
- Responsiveness: longest message-loop gap 126 ms over 13 probes; longest input call 22 ms;
  full repaints with decoded images in the cache 89–112 ms. The probes are samples and do not
  cover the decoding paints above.
- Rendering: `compare` found the window identical to the library's offscreen rendering on the
  codecs scene (one JPEG and one DEFLATE image, two masks, seven placeholders). Limitations: the
  comparison uses the same decoders on both sides, so it shows that the window shows what the
  library decoded, not that the decoded pixels are right; the photograph pages were not
  compared; decoder correctness rests on the host tests (vectors, differential and fixture
  tests of libsplitweb).
- Cleanup: at exit the program's heap was 0 bytes live and GDI objects 0 live (peak 4); no
  image report pending or lost.
- Finding, not corrected: the client's log names features one position too low
  (`ui_features` in `uitext.c` indexes the name table, which is by feature number, with the bit
  number); for example 0xfc6 is logged as "SEMANTIC_TEXT, STICKY_LAYERS, 6, DOWNLOADS,
  SCROLL_POSITION, MASKS, MASKS_2BPP, 11". The HELLO and the negotiation are not affected (the
  server's log shows the right numbers); only the log text is wrong. Corrected afterwards (bit N − 1
  named as feature N, IMAGE_DEFLATE and IMAGE_JPEG named; host tests of each feature and of
  0x3c6 and 0xfc6); the logs of §15 and §16 keep the old names. Comparison of the two runs and
  the prepared PAL8 run: `docs/d/D-PLANNING-NOTES.md`.
- Not covered: the 8-bit palette path, the masks scene and workloads, decoding failures,
  memory failures, reconnection and the report queue, downloads, Windows 95 and a 486.

## 17. Physical PAL8 run (8 bpp) with DEFLATE and JPEG (2026-12-11)

One W9xRunner job, separately authorized; script NQ8 (`docs/d/D-PLANNING-NOTES.md` §2). Same
machine and server as §15–§16; the display was set to 8 bpp by its operator for this run.

- Program: `SPLITWEB.EXE` 0.4-A, 331 776 bytes, SHA-256
  `618d2429cf7339b89ea7504939040427a1f0811583e23fc341db904cc8a5b6df` (checked before the run).
- Outcome: exit 0 in 12.2 s; RESULT ok, 0 errors, 2 checks skipped (both `compare`, below).
- Display and palette: 1024 × 768, 8 bpp, palette device with 256 entries, no screen read-back.
  Identity palette from the halftone palette (`CreateHalftonePalette`), realized in the
  foreground and verified: 256 system entries equal, 256 indices show their colour, 256 on their
  own entry.
- Negotiated: protocol 0.4, PAL8 with the identity palette; features 0xdc6 offered and
  enabled: STICKY_LAYERS, IMAGE_STRETCH, DOWNLOADS, SCROLL_POSITION, MASKS, IMAGE_DEFLATE,
  IMAGE_JPEG (no MASKS_2BPP: the renderer supports 1-bit masks only at 8 bpp, so the codecs
  scene's 2-bit mask was not sent). "Codecs not set: automatic"; tier 1; A 14 293 248, R 2 382 208,
  max_encoded 11 911 040, max_decoded 13 399 920, W_max 393 216.
- Codec selection (server record): 13 DEFLATE (every photograph of the baseline pages, the
  codecs scene's images and its 1-bit mask) and 1 JPEG: `test.invalid/photo-large`, 560 × 480,
  JPEG q 50 4:2:0, 31 227 bytes (DEFLATE would have been 143 374: L/J 4.59 with the client's real
  palette).
- Decoding (the client's millisecond clock): 12 decodes, 0 failures, 0 memory failures, 0
  evictions, 0 refusals; the two off-view photographs were not decoded.

  | Codec | Size | Encoded bytes | ms | µs per pixel |
  |---|---|---|---|---|
  | JPEG q50 → PAL8 | 560 × 480 | 31 227 | 1 339 | 4.98 |
  | DEFLATE | 400 × 300 | 63 499 | 59 | 0.49 |
  | DEFLATE | 400 × 260 | 54 803 | 55 | 0.53 |
  | DEFLATE | 320 × 200 | 34 977 | 35 | 0.55 |
  | DEFLATE | 300 × 220 | 35 130 | 33 | 0.50 |
  | DEFLATE | 240 × 180 | 22 855 | 26 | 0.60 |
  | DEFLATE | 220 × 160 | 18 651 | 24 | 0.68 |
  | DEFLATE | 180 × 180 | 17 155 | 20 | 0.62 |
  | DEFLATE | 200 × 150 | 16 243 | 20 | 0.67 |
  | DEFLATE | 64 × 48 | 45 / 2 029 | 2 / 0 | — |
  | DEFLATE (1-bit mask) | 64 × 32 | 18 | 0 | — |

- JPEG to PAL8: photo-large decoded to its palette indices without error; its paint took
  1 372 ms in all (1 339 ms decoding). The window was not compared (below), so the decoded
  indices are not verified on the machine.
- Paints: decoding paints 160 ms (five DEFLATE photographs), 112 ms (three), 2 ms (codecs
  scene), 1 339 ms (photo-large). Cached full repaints: 33.6 ms (photographs after Back), 30.7 ms
  (codecs scene), 29.7 ms (photo-large, three repaints); at 24 bpp they were about 90–110 ms.
- Occupancy: U at most 396 873 bytes; L at most 770 768 bytes (12 copies); decoder workspace
  peak 83 696 bytes (photo-large; 39 904 before it); library charge peak 1 350 488 bytes, limit
  16 949 528; program heap peak 1 369 443 bytes, no allocation failure; 398 594 bytes received.
- Responsiveness: longest message-loop gap 75 ms over 141 probes, longest input call 21.5 ms.
  The probes did not capture the 1.37 s decoding paint (as in §16; instrumentation deferred to
  checkpoint D).
- Pixel comparison: both `compare` steps were skipped: at 8 bpp this display cannot be read
  back and the client keeps no shadow copy. This run therefore verifies decoding without
  errors, accounting and cleanup, not the pixels shown.
- Cleanup: at exit the program's heap was 0 bytes live and GDI objects 0 live (peak 6); no image
  report pending or lost.
- Comparison with §16 (RGB555): the photographs of the baseline pages were JPEG there and DEFLATE
  here: a codec-selection difference (PAL8 factor k = 4), not a decoder difference. The PAL8
  JPEG (4.98 µs per pixel, q 50, 560 × 480) and the RGB555 JPEGs (1.28–1.57 µs per pixel, q 70
  and q 85, at most 400 × 300) differ in quality, size and output format, so the ratio is not a
  measurement of the palette-conversion cost; isolating it is a checkpoint D benchmark
  (`docs/d/D-PLANNING-NOTES.md` §4).
- Not covered: pixel verification at 8 bpp, 2-bit masks at 8 bpp, workloads, decoding failures,
  memory failures, reconnection and the report queue, downloads, Windows 95 and a 486.

## 18. g6 record: JPEG fidelity study on photographs (host only, 2026-12-11): ACCEPTED 2026-12-11

D-145 (2026-12-11): the g6 criteria are a documented experimental reference, not a conformance requirement.

- Corpus: 32 Wikimedia Commons photographs, eight U10 classes × 4, CC0 or `PD-` templates read
  from each file page; at most two per source within a class; 24 of 32 meet 4096 × 3072, all the
  minimum; none upscaled. #30 replaced by a CC0 photograph before download; nine more replaced
  after inspection of the centred crop regions (report §2, with reasons). Originals in
  `libsplitweb/build/jpeg-corpus/` (ignored), unchanged, SHA-256 in `MANIFEST.tsv`.
- Code (tests only): `libsplitweb/tests/jpeg_corpus/` (`corpus.tsv`, `fetch.py`, `study.py`,
  `summarize.py`, `MANIFEST.tsv`, `results/`); `tests/sw_jpegdec.c` writes RGB555 and PAL8 rows
  and reads a palette file; Makefile targets `jpeg-corpus-fetch`, `jpeg-corpus-study`. The corpus
  mode is a separate script beside `jpeg_study.py`, which keeps its synthetic C2d study.
- Method as §8 and U10/U11: reduce(4), centred crops, prepared lossless reference at the same
  size; stages kept apart (JPEG encoding, chroma subsampling, decoders, RGB555 floor, PAL8 floor,
  end to end). 149 crops (180² 32, 360² 32, 512² 31, 724² 30, 1024 × 768 24; 11 skipped),
  4172 rows; §4.7 consistency 0 differing pixels.
- Findings (report §4): at the policy setting, median JPEG PSNR 33.3 dB / SSIM 0.943 against an
  RGB555 floor of 38.3 dB; PAL8 dominated by the palette floor (26.7 dB); 4:2:0 costs a median
  0.6–1.6 dB (red/blue up to 7.5 dB) for ≈ 20 % fewer bytes, invisible to luma SSIM; decoders
  identical in greyscale, within 1 in 4:4:4; subsampled mismatch outstanding (E_p999 > 8 in 59 % of
  4:2:0 rows), adapter within 0.45 dB of the reference decoder against the reference.
- Proposals for review (report §7): a decoder criterion against the reference (δ_P 0.5 dB,
  δ_S 0.002), §4.6.4 bounds kept normative for 4:4:4 and greyscale, candidate fidelity envelope.
  No threshold, policy, cap, decoder or protocol text changed. CPU, throughput, selection,
  resolution, cache and responsiveness stay in checkpoint D.


## 19. g7 record: documentation and status (2026-12-11), pending review

Documentation only; no code, protocol semantics, policy, limit or default changed.

- Status brought to the current tree in README.md, `docs/RUNNING.md`, `docs/clients/win32.md`,
  `protocol/README.md`, `libsplitweb/README.md`, `docs/RELEASING.md`, IMAGES.md §10 (status
  paragraph), the PROTOCOL.md
  "0.4 implementation status" paragraph and ROADMAP.md: every component speaks 0.4 only; the
  physical 0.4 runs of §15–§17 and the decoder benchmark (`docs/d/D-DECODER-BENCHMARK.md`) are
  described with their limits (one Pentium MMX 233, synthetic server only, PAL8 pixels on screen
  not verified; the browsing server with the 0.4 client, Windows 95, 486 and low memory not run);
  the g6 fidelity criteria are stated as provisional.
- The manual package stays the 0.3-B package; RUNNING.md states that it is not compatible with the
  current servers and works only with a server from a commit before the wire switch (`2c36b59`).
- U4 (§10) applied: PROTOCOL.md §9.4.3 and IMAGES.md §3 no longer say that a freed id may be
  registered again, matching §9.4.5. Editorial; no semantic change.
- `protocol/README.md` and `libsplitweb/README.md` no longer describe the C2b `--no-decode`
  comparison as current (all 81 vectors are compared in full since C2d, D-133); the docstring of
  `libsplitweb/tests/reference_only.py` says the same. Older figures in `libsplitweb/README.md`
  (milestones 2.5a/2.5b) are marked as not re-measured rather than changed.
- THIRD_PARTY.md: the Pillow and NumPy rows name the benchmark input generator
  (`libsplitweb/tests/bench/gen_bench.py`).
- `docs/RUNNING.md`: the version-refusal example uses `other_version.py 0.5` (0.4 is now the
  current version, which the tool refuses to impersonate).
