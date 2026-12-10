# C2e: image store and L1 cache (architecture review and implementation plan)

Status: proposed and accepted 2026-12-09 (E3 and E7 refined); implemented in e1–e5 with the
corrections of §12; **formally accepted 2026-12-09**, final correction `936f0d8`. Decision
record: D-134.

Inputs:
- PROTOCOL.md §4.5 and §4.6.2, §9.1, §9.4 and §10.5–§10.6;
- `docs/IMAGES.md` §2–§6 and §10 (C2e row);
- D-131 (image table, storage sink, reference tracking);
- D-133 (codec adapters, `sw_image_decode`, I1);
- libsplitweb as of `da557d6`.

C2e adds the client-side image store to libsplitweb:
- the L1 cache of decoded copies, with least-recently-used eviction and pins;
- U/L accounting against A, and W within W_max;
- the paint pre-pass and release (IMAGES.md §5) as a platform-independent API;
- sticky FAILED, the memory-failure retry rule, and the two image `CLIENT_ERROR` reports;
- a host paint harness.

The Win32 integration (budget computation, profiles, drawing, swap guard) is C2f. The server
is C2g. The checker mode of C2d (decoding at completion) is unchanged.

Scope: the production target is Win32 on Windows 95/98, 32-bit flat. Nothing here adds
segmented-memory or 64 KiB constraints. `SW_NO_CODECS` builds keep compiling: the store
then holds RAW images only, and the decode path returns UNSUPPORTED (§6).

Contents:
1. Findings of the review
2. Architecture and ownership
3. Interfaces
4. Image states and transitions
5. Memory accounting and invariants
6. Decoding outcomes, retry and reports
7. Document transitions and cleanup
8. Decisions for review (D-134)
9. Validation
10. Implementation checkpoints
11. Acceptance criteria

## 1. Findings of the review

Evidence is from the code at `da557d6` and was gathered with repo-inspector.

| # | Finding | Consequence for C2e |
|---|---|---|
| F1 | The image table (`sw_image`, `include/splitweb.h`) is allocated once at init for `max_images` + 16 entries. Each slot is FREE, LIVE or REFUSED; a live image is RECEIVING, AVAILABLE or FAILED. Flags carry D-131 reference tracking (`IF_REF_CUR`, `IF_REF_LAST`). | The store extends the existing entry with fixed fields. No new table and no per-image allocation for metadata. |
| F2 | Every encoded form, RAW, DEFLATE or JPEG, is held by the platform through the D-131 sink (`create`, `write(offset)`, `read(offset)`, `destroy`). `create` runs after the budget and count checks; NULL refuses with OUT_OF_MEMORY. | L2 stays the sink (E1). IMAGES.md §2 says "libsplitweb image store" for the encoded form; that means policy and accounting, while the bytes live in the platform storage (§2). |
| F3 | U is kept in cost units (`image_used += encoded_cost`). The refusal test is U + cost > A − R. `decoded_cost` is never charged, and R is used only in the refusal test. | L must be added in cost units, beside U, with U + L ≤ A (§5). |
| F4 | All allocations go through the session's `sw_mem` allocator: document memory, the image table, sink storage in the default sink, and the C2d workspace (a nested `sw_mem` over the session allocator in checker mode). | W is charged the same way in client mode: a nested account capped at W_max, outside A and inside the session's allocator limit. |
| F5 | `sw_image_decode` is called only in checker mode (`img_check_decode`). Its destination comes from `decoded_open`/`decoded_close` session hooks. | Client mode needs its own decoded-copy interface with row access (E2). The checker path stays as accepted in C2d. |
| F6 | Non-fatal responses go to `s->resp[2]`, read after each feed. A paint can produce one report per image. | Paint reports need their own bounded queue, drained after the paint (§6.4). |
| F7 | The session parameters carry the palette size (`palette`), not its colours. JPEG to PAL8 needs the colours (C2d request field `palette`). | A `palette_rgb` parameter is required when the session format is PAL8 and JPEG is enabled (E7). |
| F8 | `sw_session_image(s, id)` returns a `const sw_image *`, valid until the next feed or free. Nothing pins. | The paint API replaces direct lookups during a paint. `sw_session_image` stays for tools. |
| F9 | The 0.3 Win32 client destroys the session for every new document, which frees all images. It has no cache and no decode step. | 0.4 keeps images across documents (§9.4). The change of session lifetime belongs to C2f. |
| F10 | IMAGES.md §4.8 lets a memory-failed image be tried again only after the released-bytes counter grows by its `decoded_cost`, or after a new document ends. §5 step 3 also gives "cache full for this paint" when only pinned copies stand in the way. If that case were recorded as a memory failure, nothing would be released afterwards: the blocking copies are merely unpinned and evicted only during an attempt. The image would then stay a placeholder until the next document, even when it is the only one on screen. | That case is separated from memory failure (E3). |
| F11 | `docs/DECISIONS.md` D-131 still says its corrections are "specified but not yet implemented". They were implemented in `5622c8e` and `8eb396b` and accepted. | A status note is added to D-131 (documentation only). |

## 2. Architecture and ownership

### 2.1 Layers

```
platform (Win32 in C2f; the host harness in C2e)
  ├─ sink: L2 storage (create/write/read/destroy)               [exists, D-131]
  ├─ copy ops: L1 storage (create/row/destroy)                  [new, E2]
  └─ renderer: walks the records, calls the paint API, draws
libsplitweb
  ├─ session: messages, image table, U, refusals, references    [exists]
  ├─ store (sw_store.c): L, LRU, pins, paint pre-pass, retry,
  │   reports, eviction, teardown                               [new]
  └─ codec adapters: sw_image_decode with W                     [exists, D-133]
```

### 2.2 Ownership

| Object | Storage owner | Policy and accounting owner | Allocated | Freed | Account |
|---|---|---|---|---|---|
| Encoded form (all codecs) | platform, through the sink | session | `REGISTER_IMAGE`, after the step-1, budget and count checks and the L eviction of §5.3 | `FREE_IMAGE`, session release | U: `encoded_cost` |
| Decoded copy (DEFLATE, JPEG) | platform, through the copy ops | store | paint pre-pass, step 3 (§4.4) | eviction, `FREE_IMAGE`, a failed decode (at once), session release | L: `decoded_cost` |
| Decoder workspace | codec adapter | store (one nested `sw_mem` per decode) | during `sw_image_decode` | every exit of that decode | W ≤ W_max |
| Image metadata | session (the table) | session | `sw_session_init` | `sw_session_release` | allocator bytes, part of O |
| Pins, paint list, report flags | fields in the table entries | store | — | — | none |

- RAW images are drawn from their L2 form. They never have a decoded copy and never count in
  L.
- Documents refer to images by id only; pins exist only inside a paint (IMAGES.md §2).

## 3. Interfaces

### 3.1 Session parameters (added)

```c
typedef struct sw_copy_ops {
    /* A decoded copy of decoded_size bytes in rows of stride; NULL on failure.
       mem is the session allocator; a platform that allocates elsewhere (a DIB)
       still reports failure by NULL. */
    void *(*create)(void *user, const sw_allocator *mem, const sw_image_info *info);
    /* Row y (0 = top) of the copy: stride bytes. Never fails for a live copy. */
    sw_u8 *(*row)(void *user, void *copy, const sw_image_info *info, sw_u16 y);
    void (*destroy)(void *user, const sw_allocator *mem, void *copy,
                    const sw_image_info *info);
    /* Optional: called once before each decode (wait cursor, status line). */
    void (*decoding)(void *user, const sw_image_info *info);
    void *user;
} sw_copy_ops;

/* in sw_session_params */
sw_u8 store;              /* 1: client image store (C2e); excludes decode_at_completion */
sw_copy_ops copy;         /* required with store and any codec enabled */
sw_u32 ws_max;            /* W_max: 384 KiB with JPEG, 48 KiB with DEFLATE only */
const sw_u8 *palette_rgb; /* palette entries x r,g,b; required for PAL8 with JPEG */
sw_u8 report_nomem;       /* 1 (default): send DECODE_NO_MEMORY (MAY, §10.5) */
```

`sw_session_init` returns PARAM when:
- `store` is set together with `decode_at_completion`;
- `store` is set and a codec is enabled, but `copy.create`, `copy.row` or `copy.destroy` is
  missing ("enabled" includes "can be enabled by `HELLO_ACK`", §12);
- `store` is set and `ws_max` is 0;
- `store` is set, PAL8 can be the session format and JPEG can be enabled, and `palette_rgb`
  is NULL ("can be" includes "can be chosen or enabled by `HELLO_ACK`", §12).

### 3.2 Paint API (new, `splitweb.h`)

```c
typedef struct sw_draw {
    sw_u8 kind;          /* SW_DRAW_PIXELS, SW_DRAW_PLACEHOLDER */
    sw_u8 placeholder;   /* SW_PH_CACHE_FULL, SW_PH_FAILED, SW_PH_UNAVAILABLE */
    const sw_image *img; /* PIXELS: the entry (format, size) */
    void *pixels;        /* PIXELS: the L2 handle (RAW) or the copy (DEFLATE, JPEG) */
} sw_draw;

int  sw_paint_begin(sw_session *s);                 /* PARAM if a paint is active */
void sw_paint_want(sw_session *s, sw_u32 image_id);  /* step 1, in paint order; repeats ignored */
void sw_paint_prepare(sw_session *s);                /* steps 2 and 3 */
void sw_paint_get(sw_session *s, sw_u32 image_id, sw_draw *out);  /* band loop */
void sw_paint_end(sw_session *s);                    /* step 5: unpin, LRU, W check */
int  sw_paint_report(sw_session *s, sw_response *out); /* after end: 1 while reports remain */
```

- The platform keeps its record walk. It calls `sw_paint_want` for each `DRAW_IMAGE` and
  `DRAW_MASK` that intersects the paint rectangle after clipping.
- The store decides residency, pins and placeholders.
- `sw_paint_get` for an id that was not wanted in this paint returns the placeholder the
  image would get without decoding, and never decodes.
- Lookup results:

| Id | `sw_paint_get` |
|---|---|
| not registered, refused (a refusal record exists) | PLACEHOLDER CACHE_FULL |
| not registered, otherwise (freed, never registered, ≤ highest id) | PLACEHOLDER UNAVAILABLE |
| RAW, AVAILABLE | PIXELS (L2 handle) |
| DEFLATE/JPEG with a pinned copy | PIXELS (copy) |
| FAILED | PLACEHOLDER FAILED |
| AVAILABLE without a copy (memory failure, retry not allowed, or pin-blocked) | PLACEHOLDER CACHE_FULL |

A `DRAW_IMAGE` or `DRAW_MASK` of a RECEIVING image is a protocol violation at record time
(PROTOCOL.md §9.4.1), so a shown document never refers to one.

- `sw_session_feed` during an active paint is refused with `SW_EV_BUSY` (§12): nothing is
  consumed and the paint is left intact. Messages
  are never handled during a paint (IMAGES.md §4.4).
- `sw_session_release` during a paint ends the paint first, then releases.

## 4. Image states and transitions

### 4.1 State variables per image (table entry)

| Field | Values | Meaning |
|---|---|---|
| `state` | FREE, LIVE, REFUSED | slot (exists) |
| `status` | RECEIVING, AVAILABLE, FAILED | registration status (exists) |
| `copy` | NULL or the copy handle | L1 residency (DEFLATE, JPEG only) |
| `IF_PINNED` | flag | pinned in the current paint (implies a copy, or RAW) |
| `IF_WANTED` | flag | listed in the current paint (deduplication) |
| `IF_MEMFAIL` | flag | memory failure recorded (§6.2) |
| `IF_BLOCKED` | flag | pin-blocked in the current paint (E3); cleared at paint end |
| `IF_Q_FAILED`, `IF_Q_NOMEM` | flags | report queued (§6.4) |
| `fail_reason` | `SW_DR_*` | why FAILED (diagnostics) |
| `mf_released` | `sw_wide` | the released-bytes counter at the memory failure |
| `mf_docs` | `sw_u32` | the ended-documents counter at the memory failure |
| `nomem_rev`, `IF_NOMEM_SENT` | `sw_u32`, flag | revision of the last DECODE_NO_MEMORY |
| `lru_prev`, `lru_next`, `paint_next` | `sw_u32` slot indices | intrusive lists, no allocation |

Session fields: `L`; `released` (`sw_wide`); `docs_ended`; the LRU head and tail; the paint
list head and tail; `paint_active`; the report cursor. The cost per entry is about 40 bytes,
measured in e5. The table size stays `max_images` + 16.

### 4.2 Combined states of a live image

| Name | status | copy | pinned | Drawn as |
|---|---|---|---|---|
| R | RECEIVING | — | no | (cannot be drawn) |
| A0 | AVAILABLE | none | no | decoded when wanted |
| A0m | AVAILABLE | none, `IF_MEMFAIL` | no | CACHE_FULL unless the retry rule holds |
| A1 | AVAILABLE | resident | no | in the LRU list; pinned when wanted |
| A1p | AVAILABLE | resident | yes | pixels (inside a paint only) |
| Araw | AVAILABLE, RAW | — (L2 is the pixels) | yes inside a paint when wanted | pixels |
| F | FAILED | none | no | FAILED placeholder |

### 4.3 Transitions

| # | From | Event | Guard | Actions (in this order) | Accounts |
|---|---|---|---|---|---|
| T1 | none | `REGISTER_IMAGE` | step 1 passes; U + ec ≤ A − R; count ok | evict LRU copies until L ≤ A − (U + ec) (no pins exist); `sink.create`; on NULL → T2; fill the entry; commit U | U += ec; L −= evicted; released += evicted |
| T2 | none | `REGISTER_IMAGE` | refusal test fails, or `sink.create` NULL | refusal record (D-131); CACHE_OVERFLOW or OUT_OF_MEMORY response | U unchanged; any evictions already made stay made (copies are discardable) |
| T3 | R | `IMAGE_DATA` completes | structure valid | status AVAILABLE | — |
| T4 | R | completion | structure invalid | PROTOCOL_VIOLATION (fatal); session teardown (§7) | → 0 |
| T5 | A0 | wanted (step 3) | fits after eviction (§4.4) | L1 decode (§4.4); OK → A1p | L += dc |
| T6 | A0, A0m | step 3 decode | data failure (§6.1) | free the copy; FAILED; `fail_reason`; queue DECODE_FAILED | L back; released += dc |
| T7 | A0, A0m | step 3 | memory failure (§6.1) | free any copy; `IF_MEMFAIL`, stamps; queue DECODE_NO_MEMORY per §6.4 | L back |
| T8 | A0, A0m | step 3 | pin-blocked (E3) | `IF_BLOCKED` for this paint; nothing allocated; no stamp, no report | — |
| T9 | A0m | wanted (step 3) | retry rule fails (§6.2) | skipped: CACHE_FULL | — |
| T10 | A1 | wanted (step 2) | — | pin (A1p) | — |
| T11 | A1p | paint end | — | unpin; move to the LRU head in paint-list order | — |
| T12 | A1 | eviction (T1, §4.4) | not pinned | `copy.destroy`; → A0 | L −= dc; released += dc |
| T13 | any live | `FREE_IMAGE` | no paint active | destroy the copy if any; `sink.destroy`; clear queued flags; slot FREE | U −= ec; L −= dc; released += ec + dc |
| T14 | any | session release | — | end the paint if active; destroy every copy (L1), then every encoded form (L2); free the table | U = L = 0 |

ec = `encoded_cost`, dc = `decoded_cost`. A successful decode clears `IF_MEMFAIL`.

### 4.4 Paint procedure (IMAGES.md §5, exact)

1. **Collect** (`sw_paint_want`). An entry that is LIVE and not yet wanted is set
   `IF_WANTED` and appended to the paint list. Ids that are not registered are not listed.
2. **Pin what is free** (the start of `sw_paint_prepare`). In list order, pin every RAW
   AVAILABLE image and every image with a copy.
3. **Decode what fits.** In list order (paint order; each id once), for each AVAILABLE
   non-RAW image without a copy:
   1. If `IF_MEMFAIL` is set and the retry rule (§6.2) fails, skip it (T9).
   2. If dc > A − U, it cannot fit even with every copy discarded. This is a memory failure
      (T7) with reason "budget".
   3. Evict unpinned copies from the LRU tail until dc ≤ A − U − L. If only pinned copies
      remain and it still does not fit, the image is pin-blocked (T8).
   4. Charge L += dc. Call `copy.decoding`, then `copy.create`. On NULL, uncharge L: memory
      failure (T7).
   5. Open W: a nested `sw_mem` over the session allocator, limit `ws_max`. Call
      `sw_image_decode`:
      - `read` is the sink read;
      - `row` is `copy.row`;
      - the palette is `palette_rgb`/`palette`;
      - `check_pal8` is set for DEFLATE PAL8 (I1).
   6. On OK, pin (A1p). Otherwise `copy.destroy` and uncharge L, then classify by §6.1.
   7. W must be 0 after the call (assert).
4. **Band loop** (platform). It calls `sw_paint_get`. Nothing is decoded.
5. **Release** (`sw_paint_end`), on every exit path of the paint:
   - unpin, in list order;
   - move each image that had pixels to the LRU head, in list order: deterministic;
   - clear `IF_WANTED` and `IF_BLOCKED`;
   - assert W = 0 and no pin left.

   Reports are then drained with `sw_paint_report` and sent from the message loop.

**Properties:**
- An image is decoded at most once per paint (`IF_WANTED`, and step 3 visits each listed id
  once).
- Pinned copies are never evicted.
- Selection depends only on the paint list order, the LRU order and the accounts.

## 5. Memory accounting and invariants

### 5.1 Two layers

- **Cost units** (protocol, PROTOCOL.md §10.5):
  - U = Σ ec over LIVE images;
  - L = Σ dc over resident copies;
  - A = `image_budget`;
  - checks are made before the allocation they guard.
- **Allocator bytes** (`sw_mem`):
  - every allocation of the session (table, documents, default sink, the copies when the
    platform allocates through `mem`, W) is charged as round_up(n, granule) + overhead
    against `mem_limit` before the base allocator is called;
  - one block of n bytes with the Win32 rule (8, 8) charges at most n + 15 < n + 64. A store
    item held in one block therefore never charges more allocator bytes than its cost.

### 5.2 Invariants (checked by `sw_store_check` in host builds after every operation)

| # | Invariant |
|---|---|
| M1 | U + L ≤ A at every point, including inside the paint after each charge |
| M2 | L = Σ dc over entries with a copy; U = Σ ec over LIVE entries |
| M3 | A copy exists only for an AVAILABLE DEFLATE or JPEG image, and every such entry is in the LRU list exactly once |
| M4 | `IF_PINNED` only while `paint_active`; no pins and no `IF_WANTED` outside a paint |
| M5 | W live = 0 outside step 3e; W ≤ `ws_max` at every allocation |
| M6 | A FAILED image has no copy, is never decoded again, and keeps its U until `FREE_IMAGE` |
| M7 | At most one queued report of each kind per image; none survives `FREE_IMAGE` |
| M8 | After `sw_session_release`: U = L = 0, the allocator's live bytes and blocks are 0, and the sink and copy ops saw one destroy per create |
| M9 | No allocation in the paint other than copies and W; the metadata is fixed at init |

### 5.3 Interaction of U, L, A, R, W and D

- **R** appears only in the refusal test: U + ec ≤ A − R. Because ec ≤ A − R − U, eviction
  in T1 can always reach L ≤ A − (U + ec): no pins exist outside a paint, so T1 never fails
  for lack of L room.
- **D** is the server's obligation (U ≤ A − max(R, D)) and is not evaluated by the client.
  If the server keeps it, every image of a paintable document has dc ≤ D ≤ A − U and fits
  once every other copy is discarded. If it breaks it, step 3b turns it into a memory
  failure, never into an allocation above A.
- **W** is outside A (§10.5) and bounded by `ws_max` (C2d measured at most 270 872 B
  charged, under the 384 KiB cap).
- **Peak image memory** is U + L + W ≤ A + W_max in cost units. In allocator bytes, it is at
  most the same plus allocator overhead, under `mem_limit`.

### 5.4 Accounting under allocation failure

| Failing allocation | Charged before | Undone | Result |
|---|---|---|---|
| `sink.create` (T1) | nothing in U | — | refusal OUT_OF_MEMORY; U unchanged |
| `copy.create` (step 3d) | L += dc | L −= dc | memory failure (T7) |
| W, any block (inside the decode) | the copy, L | the adapter frees W (C2d); the store destroys the copy, L −= dc | memory failure (T7) |
| allocator limit (`mem_limit`) on any of these | the same as a heap refusal | the same | the same |

A failed charge means no allocation was made; a failed allocation is uncharged before the
function returns. Tests inject a failure at every allocation of every scenario (§9).

## 6. Decoding outcomes, retry and reports

### 6.1 Classification (permanent or transient)

| `sw_image_decode` result, or step | Kind | New state | Report |
|---|---|---|---|
| OK | — | A1p | — |
| FAILED, any data reason (INVALID, ADLER, OVERRUN, TRUNCATED, TRAILING, SHORT, JPEG_ERROR, JPEG_WARNING, GEOMETRY, PAL8_INDEX) | permanent | F (sticky) | DECODE_FAILED, once |
| FAILED, UNREADABLE (the sink returned no data) | permanent (D-131: the stored form is unusable) | F | DECODE_FAILED, once |
| NOMEM (W or the decoder) | transient | A0m | DECODE_NO_MEMORY, §6.4 |
| `copy.create` NULL; dc > A − U (step 3b) | transient | A0m | DECODE_NO_MEMORY, §6.4 |
| pin-blocked (step 3c) | transient, this paint only | A0 (`IF_BLOCKED`) | none |
| UNSUPPORTED, PARAM | internal error (unreachable: the codec gating of §4.4 and the request built by the store) | F, reason recorded, host assert | DECODE_FAILED |

- I1 (D-133): a DEFLATE PAL8 image with an index ≥ the palette count fails with PAL8_INDEX.
  It becomes FAILED and is never clamped. RGB555 bit 15 and padding are not checked. RAW PAL8
  is unchanged.
- JPEG to PAL8 cannot produce such an index.

### 6.2 Retry rule (IMAGES.md §4.8)

An A0m image is attempted again only if `released − mf_released ≥ dc` (wide arithmetic; the
counter only grows; frees and evictions add, allocations do not), or `docs_ended ≠ mf_docs`.
The stamps are taken at the moment of the failure, after any evictions of that attempt.

### 6.3 Pin-blocked (E3)

dc ≤ A − U, but the unpinned copies cannot free enough room:
- the image is drawn as CACHE_FULL for this paint;
- it records no stamp and sends no report;
- it is attempted again in the next paint where it is wanted.

Because resident images are pinned first, an image that does not fit cannot displace them in
the same view. There is no decode-and-evict cycle within a view, and a smaller view retries.

### 6.4 Reports and duplicate suppression

- **DECODE_FAILED** (subject = image id) is queued at the transition to F.
  - F is sticky, and ids are never reused (§9.4.5), so it is sent at most once per image in a
    session.
- **DECODE_NO_MEMORY** (subject = image id) is queued at T7 when `report_nomem` is set.
  - It is not queued if `IF_NOMEM_SENT` is set and `nomem_rev` equals the revision of the
    painted document; this gives "at most once per image per document revision" (§10.5).
- **The queue** is the `IF_Q_*` flags of the paint-list entries. `sw_paint_report` scans the
  paint list after `sw_paint_end`, in list order, and clears the flags. It is bounded by the
  images of one paint and allocates nothing.
- Reports are drained before the next message is handled (the platform's contract; asserted
  by `sw_session_feed`), so `FREE_IMAGE` never meets a queued report.
- Placeholder logging (once per image and document) is the platform's (C2f).

## 7. Document transitions and cleanup

| Event | Store actions |
|---|---|
| `BEGIN_DOCUMENT` | none |
| `END_DOCUMENT` | `docs_ended++` (the retry rule). Nothing freed. The painted document's revision changes, which re-allows DECODE_NO_MEMORY. |
| `FREE_IMAGE` of an image the shown document refers to | T13. The shown document draws UNAVAILABLE until it is replaced (PROTOCOL.md §10.5 bounded fallback). D-131 reference tracking keeps reporting it in checker mode; no change. |
| `STOP`, load failure, `LOAD_TIMEOUT` | ends with `END_DOCUMENT`, as above |
| PROTOCOL_VIOLATION, connection loss | `sw_session_release` (T14): end any paint; L1, then L2, then the table and documents. Accounts return to 0 (M8). |
| A paint interrupted by a GDI failure | the platform calls `sw_paint_end` on every exit path; host builds assert no pins at the next feed |

## 8. Decisions for review (D-134, proposed)

- **E1. L2 storage stays the D-131 sink for every codec.**
  - libsplitweb owns the policy and accounting. The platform owns the bytes: a DIB for RAW,
    a plain block for DEFLATE and JPEG, read back through `sink.read`.
  - IMAGES.md §2 is read this way and gets a clarifying sentence.
  - Alternative: a libsplitweb-owned block for encoded forms. Rejected: a second storage
    path, and no gain, since the sink is implemented and tested.
- **E2. Decoded copies through new copy ops** (`sw_copy_ops`), separate from the checker's
  `decoded_open`/`decoded_close`. The two modes are exclusive.
  - Row access lets the adapter write straight into a bottom-up DIB: no intermediate copy.
  - Alternative: reuse the checker hooks. Rejected: they return a flat buffer, which would
    force a copy into the DIB.
- **E3. Pin-blocked is not a memory failure.** It gives "Image cache full" for that paint,
  with no stamp and no DECODE_NO_MEMORY.
  - Memory failure stays as in IMAGES.md §4.8: the budget is impossible (dc > A − U), the
    copy allocation fails, or the workspace fails.
  - Rationale: F10. This refines IMAGES.md §4.8 and §5 without a wire change.
- **E4. Accounting.** A is enforced in cost units over U + L. W is a nested `sw_mem` capped at
  `ws_max`, outside A. All bytes stay under the session allocator's `mem_limit`.
- **E5. Reports.**
  - DECODE_FAILED once per image.
  - DECODE_NO_MEMORY once per image per painted-document revision. It is on by default
    (`report_nomem`), since §10.5 says MAY.
  - Both are queued in entry flags and drained after the paint.
- **E6. UNREADABLE is permanent (FAILED).** UNSUPPORTED and PARAM are internal errors, handled
  as FAILED with a host assert.
- **E7. `palette_rgb`** joins the session parameters for PAL8 sessions with JPEG.
- **E8. The platform keeps the record walk.** It reports wanted ids in paint order. The store
  owns residency, pins and placeholders.
- **E9.** D-131's status line gets a note that its corrections are implemented and accepted
  (F11).

## 9. Validation

### 9.1 Host paint harness (`tests/test_store.c`, `tests/store_harness.c`)

- A fake platform:
  - a sink and copy ops over the session allocator, with failure injection at the k-th
    allocation of any kind;
  - a recorder of create, destroy and decode calls, and of decode order;
  - guard bytes around each copy.
- Streams are built with the libsplitweb encoders (`sw_encode.c`):
  - HELLO and LIMITS with A, R and the codecs;
  - documents whose `DRAW_IMAGE` and `DRAW_MASK` records refer to registered images;
  - the C2d fixtures as DEFLATE and JPEG payloads.
- A fake renderer walks the shown document's records over a rectangle and calls the paint
  API. A "view" is a rectangle.
- `sw_store_check` (M1–M9) runs after every feed, `sw_paint_*` call and release.

### 9.2 Tests

| Area | Cases |
|---|---|
| Collection | repeated references, and DRAW_IMAGE and DRAW_MASK of one id: one list entry; unregistered ids not listed |
| Order | decode order = first appearance; the same input gives the same order, evictions and placeholders |
| Single decode | an image wanted many times in one paint is decoded once; never decoded in `sw_paint_get` |
| Eviction | LRU tail first; pinned never evicted; T1 evicts only what registration needs; the LRU order after release follows the paint list |
| Fit | dc > A − U gives memory failure; pin-blocked gives CACHE_FULL with no stamp, and is decoded in the next paint where it fits; exact boundaries (dc = A − U − L, one less, one more) |
| Outcomes | each data reason gives FAILED, sticky and reported once; NOMEM from W, from `copy.create` and from `mem_limit` gives A0m; I1 PAL8 index gives FAILED; RAW PAL8 is not checked |
| Retry | blocked until released ≥ dc (frees and evictions counted, allocations not); allowed after END_DOCUMENT; the counter is wide (forced near 2^32) |
| Reports | DECODE_FAILED once per id across paints and documents; DECODE_NO_MEMORY once per revision, again after a new END_DOCUMENT; `report_nomem` 0 sends none |
| Transitions | FREE of an image of the shown document gives UNAVAILABLE; refused ids give CACHE_FULL; images persist across documents; BEGIN without END keeps the shown document paintable |
| Lifecycle | feed during a paint is refused (`SW_EV_BUSY`, §12) and changes nothing; release during a paint; release at every point of a scripted session leaves U = L = 0 and allocator 0 |
| Failure injection | failure at every allocation (sink, copy, W, documents) of a scripted session with registrations, paints, evictions, frees and transitions: no leak; accounts consistent; no FAILED caused by a memory failure |
| Randomized model | a seeded sequence (bounded count, fixed seeds) of register, data, free, documents and paints over random views, checked by M1–M9 and against a simple reference model of U, L and states |
| Repetition | 1 000 paints over alternating views: a constant allocator peak and no drift |
| Checker mode | unchanged: 81/81 vectors, differential and `make test` as before |

### 9.3 Targets

- `make test`, `clang`, `sanitize`, `s390x-run`.
- OpenWatcom 32-bit compile and link.
- `check_exe` on the Watcom test executable (486/387).
- `differential` and the vectors unchanged.

C2e adds no hardware run and no fuzzing campaign (C2i fuzzes these paths).

## 10. Implementation checkpoints

Each step ends with its tests passing and a local commit.

| Step | Content | Done when |
|---|---|---|
| e1 | Entry and session fields; `sw_copy_ops` and the parameters (§3.1) with their PARAM checks; L account; LRU primitives; `sw_store_check`; registration-time eviction (T1); FREE and release paths for copies (T12–T14) | unit tests for T1, T12–T14 and M1–M3, M8; all existing suites unchanged |
| e2 | Paint API: begin, want, prepare (pin, fit, decode through copy ops and W), get, end; classification §6.1; I1; `feed` refused during a paint | §9.2 rows: collection, order, single decode, eviction, fit, outcomes |
| e3 | Retry rule, pin-blocked handling, reports and suppression, document counters | §9.2 rows: retry, reports, transitions, lifecycle |
| e4 | Host paint harness completed: failure injection over scripted sessions, randomized model, repetition; Watcom build and `check_exe` | §9.2 remaining rows; every target of §9.3 |
| e5 | Measurements (entry size, table size at `max_images` 1024, per-paint cost on the host); documentation: IMAGES.md (E1, E3 notes), D-134 outcome, BENCHMARKS, ROADMAP | stop for review |

## 11. Acceptance criteria

1. M1–M9 hold after every operation in every test, including under failure injection at
   every allocation.
2. No double decode in a paint. Selection, eviction and placeholders are deterministic for
   the same input.
3. Pinned copies are never evicted, and no pin exists outside a paint.
4. A memory failure never produces FAILED, and a data failure never produces DECODE_NO_MEMORY.
   FAILED is sticky. Reports respect §6.4.
5. Every account (U, L, W, allocator bytes and blocks) returns to 0 at session release from
   any point.
6. The checker mode, the 81 vectors, the differential tests and the codec adapters are
   unchanged.
7. GCC, Clang, ASan/UBSan, s390x and OpenWatcom 32-bit pass, and `check_exe` reports 486/387
   only.
8. No vendored file, resource cap, protocol rule or expected vector output changes.

## 12. Implementation notes

Where the implementation differs from the plan above, and why. None changes the protocol, a
resource cap or a vector.

- **Copy operations at init (as §3.1, made precise).** The first implementation (e1–e5)
  required `copy.create`, `copy.row` and `copy.destroy` whenever `store` was set, so a
  RAW-only client had to supply decoded-storage callbacks it would never use. It was
  corrected to the plan's conditional rule:
  - the three operations come as a set: all or none (`copy.decoding` stays optional); a
    partial set is PARAM in every configuration;
  - they are required when a compressed codec can be in use: DEFLATE or JPEG in
    `dec.features` (enabled now, or without a handshake), or in `dec.offered` (`HELLO_ACK`
    enables only what the client offered, §6.4), or `dec.offered` = `SW_OFFERED_ANY` (nothing
    is checked, so any codec may be enabled). Negotiation therefore cannot enable a codec in a
    store without the operations;
  - a RAW-only store (none of the three, no codec enabled or offered) initializes and paints
    RAW images from the sink: no copy, no L, no decode, as before.

  The defensive check stays: a non-strict session keeps a registration that names a codec it
  did not enable (a server violation). In a store without the operations, the pre-pass makes
  such an image FAILED (`DECODE_FAILED`, once) and counts `misuse`, as for an unsupported
  codec (E6), before any charge or allocation. `ws_max` is still required as §3.1 says.
- **Palette at init (E7), through negotiation.** PARAM for a palette count outside 1–256
  when `palette_rgb` is given. The closure verification (§13) found that `HELLO_ACK` could
  choose PAL8 in a session that had not offered it, so the init rule did not hold through
  negotiation. Corrected:
  - `sw_params.offered_formats` holds the pixel formats the client offered in `HELLO`
    (`PIXEL_FORMATS`), one bit per format (`SW_FORMAT_BIT(f)`), as `offered` holds the
    features. A `HELLO_ACK` whose format is defined but not in the set is
    `ACK_FORMAT_NOT_OFFERED` (PROTOCOL.md §6.4): fatal in strict mode; in non-strict mode
    reported, and the format is **not activated** (the session keeps its previous format).
    Images that then name the unoffered format are `IMAGE_NOT_SESSION_FORMAT` as before; one
    a non-strict session keeps anyway fails in the store as an internal error (E6);
  - a store requires `palette_rgb` when PAL8 can be the session format (the initial
    `dec.pixel_format`, a bit of `offered_formats`, or `offered_formats` = `SW_OFFERED_ANY`)
    and JPEG can be enabled (`dec.features`, `dec.offered`, or `SW_OFFERED_ANY`, as for the
    copy operations). An RGB-only client with JPEG needs no palette; PAL8 without JPEG needs
    none (DEFLATE and RAW PAL8 keep the D-133 I1 rule);
  - the checker convention is kept: `SW_OFFERED_ANY` (the default) checks nothing at
    `HELLO_ACK`, so the vectors and the differential are unchanged. For the store the
    unchecked set counts as "PAL8 possible", so a permissive configuration makes the palette
    rule stricter, never weaker; a production client sets `offered_formats` to what it sends;
  - the defensive check stays: a JPEG reaching PAL8 decoding without a palette (a state
    negotiation can no longer produce) is FAILED and counted in `misuse`.

  Tests (`test_format_negotiation`) use real `HELLO_ACK` messages: RGB-only JPEG without a
  palette; PAL8 and JPEG offered with and without a palette; several formats offered, the
  ACK choosing either; negotiated PAL8 JPEG decoding to indices inside the palette; an
  unoffered format in strict (fatal, not activated) and non-strict mode (reported, not
  activated, its images failed safely); the unchecked default; init failure at every
  allocation with a palette. Mutations of the ACK check, of the activation guard and of the
  init rule are each detected.
- **Feed during a paint: a new event, `SW_EV_BUSY` (9).** `sw_session_feed` returns event
  codes (`SW_EV_*`, 0–8), not status codes: `SW_E_PARAM` (1) would read as
  `SW_EV_PREAMBLE`, so the plan's "returns PARAM" cannot be expressed. A first implementation
  (e1–e5) instead ended the paint inside the feed, which invalidated the pins and pixel
  pointers the renderer still held; it was corrected before acceptance. Now, while a paint is
  active (`sw_paint_begin` to `sw_paint_end`), `sw_session_feed` returns `SW_EV_BUSY` before
  touching anything:
  - `*used` = 0: no input is consumed, so the caller feeds the same bytes again after
    `sw_paint_end`;
  - the paint, its pins, the copies and RAW pixels handed out by `sw_paint_get`, the queued
    reports, the parser (also in the middle of a frame), the accounts and `s->resp` are
    unchanged; only `sw_session.misuse` is incremented (host diagnostics; every test requires
    it to be 0 unless it commits the error on purpose);
  - the paint continues and ends normally.

  `SW_EV_BUSY` is returned only by `sw_session_feed`, never by `sw_feed`, and only in store
  mode (`painting` is never set otherwise), so the decoder, the checker mode and the existing
  callers (test programs, fuzzer, memory tool; the Win32 client still links the frozen 0.3
  library) are unaffected. A new event was chosen over the alternatives: ending the paint
  (breaks the renderer's ownership), `SW_EV_FATAL` (would end the session for a caller
  error), or a separate "may I feed" query (leaves the unsafe call accepted). A caller that
  ignores `SW_EV_BUSY` and loops on `*used` makes no progress instead of corrupting state.
  `sw_session_finish` touches only the decoder's end-of-stream checks, and
  `sw_session_release` during a paint still ends it before freeing (destruction: the
  renderer's pointers end with the session).
- **Paint order.** Images are decoded in the order of their first record in the walk; the
  "then by image id" tie-break of the original IMAGES.md §5 cannot apply, since each id is
  listed once.
- **Streams in the harness.** The library's encoders write client-to-server messages only;
  `tests/test_store.c` builds server messages with its own small writers, and DEFLATE
  payloads with stored blocks of known content so that decoded copies are compared byte for
  byte.

## 13. Closure verification (2026-12-09)

Final state: e1–e5 (`5a2daa8`, `99705b3`, `b6d9832`, `6fd8380`), feed during a paint
refused with `SW_EV_BUSY` (`083838e`, accepted), copy operations conditional (`63fbe0d`,
accepted). Last full host validation (at `63fbe0d`): `make test`, Clang, ASan/UBSan and s390x
264 154 passed, 0 failed; differential 12 663/12 663 in both modes; OpenWatcom 32-bit without
libsplitweb warnings.

**PAL8 coverage, by kind of evidence.**
- Initialization validation (real `sw_session_init` calls): PARAM for a palette count of 0 and
  257, and for a PAL8 session with JPEG enabled and no palette; init failure at every
  allocation leaves nothing allocated.
- Palette ownership and cleanup (real): the session's copy differs from the caller's array and
  keeps its contents after the caller overwrites it; it is freed at release (allocator back to
  0 in every test) and on every failed init.
- Decoding with the palette (real stream): JPEG to PAL8 yields indices below the palette count;
  DEFLATE PAL8 with an index ≥ the count is FAILED with `PAL8_INDEX` (I1).
- Defensive handling: the test of a JPEG reaching PAL8 decoding without a palette **sets the
  decoder's pixel format directly** after init (`e.s.dec.pixel_format`), standing in for a
  negotiation. It is not negotiation coverage. (Its first version failed with problem 62
  because the registered format was not updated with it; the test was corrected, not the
  library.)
- Real `HELLO_ACK` negotiation is covered for features (the copy-operation tests), **not for
  the PAL8 pixel format.**

**Finding (resolved after this verification, §12 "Palette at init").** `HELLO_ACK` chooses the session pixel
format, and the decoder accepts any defined format: it has no parameter for the formats the
client offered. `sw_session_init` sees only `dec.pixel_format`, so a store with JPEG enabled and
no `palette_rgb`, initialized with another format, can still negotiate PAL8. Every JPEG image
is then FAILED at decode time (`DECODE_FAILED`, `misuse` counted): safe, but the init rule of
E7 does not hold through negotiation, unlike the copy-operation rule. A fix needs a decision
(for example the offered pixel formats as a parameter, or a palette required whenever JPEG can
be enabled in a store) and is left for review. The first was chosen; see §12.

**Image table accounting.** `sw_image` is 80 bytes on the 32-bit target (checked at compile
time with wcc386; 96 on x86-64). The table has `max_images` + 16 entries: at `max_images` 1024,
1 040 × 80 = 83 200 bytes, the 16 being the refusal records (D-131). That is the requested
size. It is one block from the session's accounting allocator, so the allocator charges it
rounded up to `mem_granule` plus `mem_overhead` (defaults 1 and 0: exactly 83 200; the Win32
client's settings add at most granule − 1 + overhead). It is session metadata, outside A, like
the decoder and documents.

**`check_exe` false positive.** At `63fbe0d`, `check_exe.py` reported `cmovns` at 0x446c25 in
the OpenWatcom test executable. The linear objdump disassembly had lost alignment on the zero
padding after a `ret` at 0x446c1a:

```
446c1f: 00 55 89     add %dl,-0x77(%ebp)
446c22: e5 a1        in $0xa1,%eax
446c24: f8           clc
446c25: 0f 49 00     cmovns (%eax),%eax
```

The map places `__CMain` (OpenWatcom runtime, `clib3r.lib`, `cmain386.c`) at 0x446c20.
Disassembled from there (`objdump --start-address=0x446c20`), the bytes are
`55` push %ebp, `89 e5` mov %esp,%ebp, `a1 f8 0f 49 00` mov 0x490ff8,%eax: the `0f 49` is part
of a data address, and the function has no CMOV. Not project code; the flags (`-4r`) are
unchanged. The check was not changed and no exception was added.
Future improvement (not done): disassemble from symbol starts taken from the linker map (or
skip inter-function padding) so that padding and data are not decoded as instructions, while
keeping every instruction of every function checked.
