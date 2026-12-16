# Images: two-level cache, memory budget, codecs and encoding policy

**Status: accepted 2026-12-09 (D-124 to D-129).** The wire rules are normative in
`docs/PROTOCOL.md` (0.4: §4.3–§4.7, §5.6, §9.4, §9.10, §10.5). This document holds what sits on
top of them. Implementation is checkpoint C2 (§10). The C1 candidate,
`docs/c1/PROTOCOL-0.4-CANDIDATE.md`, is a historical reference only.

Every rule here carries one of these tags:

| Tag | Meaning | Changed by |
|---|---|---|
| **[W]** | a wire requirement, quoted from PROTOCOL.md for context | a protocol version |
| **[C]** | client implementation policy (libsplitweb, Win32) | a decision |
| **[S]** | server encoding policy | a decision |
| **[D]** | an initial engineering default | measurement, then a note here |
| **[M]** | an assumption that C2 must measure or validate | C2 results |

## 1. Summary

- **[W]** The codec (RAW, DEFLATE, JPEG; features 11 and 12) is separate from the decoded
  format.
- **[W]** The server manages the encoded resources exactly, under U ≤ A − max(R, D), and never
  frees what a paintable document needs.
- **[C]** L2 is the encoded resources. L1 is a client-local cache of decoded copies, evicted
  least recently used first, within A − U.
- **[C]** A pre-pass decodes and pins images before the band loop. FAILED is sticky.
  Memory-failure retries wait for a real improvement in memory.
- **[C]** The codecs are zlib 1.3.2 inflate and IJG libjpeg 9f decompression, both vendored as
  decoder subsets (§8).

## 2. Ownership and lifetimes [C]

| Object | Owner | Allocated | Freed | Account |
|---|---|---|---|---|
| Encoded form, DEFLATE or JPEG | platform storage through the D-131 sink, as for RAW (D-134 E1); libsplitweb owns the policy and the account | at `REGISTER_IMAGE`, after the §9.4.2 step-1 and budget checks: one block of `encoded_size` | `FREE_IMAGE`, session end | L2: `encoded_cost` |
| RAW form (pixels and masks) | platform, through the sink (`create`/`write`/`destroy`); a bottom-up DIB on Win32 | at `REGISTER_IMAGE`, as in 0.3 | `FREE_IMAGE`, session end | L2: `encoded_cost` (= decoded) |
| Decoded copy of a DEFLATE or JPEG image | platform storage through the copy operations (`sw_copy_ops`, D-134 E2), required only when DEFLATE or JPEG can be enabled; the L1 policy lives in libsplitweb | in the paint pre-pass | eviction, `FREE_IMAGE`, session end, or a failed decode (the partial copy is freed at once) | L1: `decoded_cost` |
| Negotiated palette (the `PALETTE` the client declared, PROTOCOL.md §5.4) | libsplitweb session: its own copy | `sw_session_init`, from `palette_rgb` | session release | session allocator (`palette` × 3 bytes), outside A |
| Decoder workspace | the libsplitweb codec adapter | at the start of a decode | on every exit of that decode | W: capped at W_max |
| Refusal record (id) | libsplitweb | on a refused registration | FIFO overflow at 16 entries (D-131), or session end | fixed table |

Documents (the retained display tree) refer to images by id and look them up at draw time.
They hold no pointers, reference counts or pins. Pins exist only inside one paint (§5).

**[C] The negotiated palette (D-134 E7).** Decoding JPEG to PAL8 maps colours to the palette the
client declared in `HELLO` (PROTOCOL.md §5.4), which is the palette the server dithers PAL8
images to.
- **Ownership and lifetime.** `sw_session_init` copies `palette` × (r, g, b) from
  `palette_rgb` into storage of the session. The caller's array is not kept. The copy is
  freed at session release, after every decoded copy.
- **Stability.** The palette is fixed for the session: capabilities do not change within a
  session (PROTOCOL.md §6.5), and the session offers no way to replace its copy. Every decoded
  PAL8 copy in L1 therefore holds indices into the same palette. A client that needs another
  palette starts a new session; releasing the old one frees all of its L1 copies first, so no
  copy decoded against an earlier palette can remain.
- **Validation.** With the store enabled, `sw_session_init` returns PARAM when `palette_rgb`
  is given with a `palette` count outside 1–256, or when PAL8 can be the session format
  (the initial format, or offered in `dec.offered_formats`, or that set unchecked) and JPEG
  can be enabled, and `palette_rgb` is NULL. An RGB-only client with JPEG passes none.
  `HELLO_ACK` cannot activate a format the client did not offer (`ACK_FORMAT_NOT_OFFERED`,
  D-134). If a JPEG image still reaches PAL8 decoding without a palette (a caller error), the
  decoder answers PARAM and the image is FAILED (D-134 E6).
- **Accounting.** The copy (at most 768 bytes) is charged to the session allocator, like the
  image table. It is not in A.
- **Protocol palette, not the realized one.** The copy is the declared protocol palette. The
  Win32 client's realized system palette and its identity-palette handling
  (`docs/clients/win32.md`) stay separate and may change during the session
  (`WM_PALETTECHANGED`); decoded PAL8 copies are never re-mapped when they do. They are drawn
  as any PAL8 pixels are.

## 3. Image store states [W]/[C]

```
REGISTER ─► RECEIVING ─(complete, structure valid)─► AVAILABLE ◄─► AVAILABLE + decoded copy (L1)
   │             │ structure invalid: PROTOCOL_VIOLATION (fatal)          │ decode error
   │ refused     ▼                                                       ▼
   └─► not registered + refusal record                                FAILED (sticky)
FREE_IMAGE: any state → not registered (L2 and L1 released; never while pinned, §5)
```

**[W] Ids and FAILED** (PROTOCOL.md §9.4.3):
- A FAILED image stays registered and keeps its cost.
- A `DRAW_IMAGE` that refers to it draws "Image decoding failed".
- Registering its id again is a violation. After `FREE_IMAGE` the id is not registered again
  either (ids are never reused, next item).
- Ids are never reused (PROTOCOL.md §9.4.5): a refused or freed id never names a new image.
  The client keeps the highest id registered; `IMAGE_DATA` and `FREE_IMAGE` for a lower id that
  is not registered are ignored.

**[C] Fields added to `sw_image`:**
- `codec`, `encoded_size`;
- the encoded block;
- the L1 handle and the LRU links;
- a pin flag;
- `fail_reason`;
- the session's highest registered id;
- the values of the released-bytes counter and of the ended-documents counter at the last
  memory failure (§4.8).

## 4. Memory budget

### 4.1 Quantities

| Symbol | Meaning | Value | Tag |
|---|---|---|---|
| P | physical RAM recognized by the OS | `GlobalMemoryStatus.dwTotalPhys` | [C] |
| V | available physical memory at session start | `dwAvailPhys`, read once per session before image allocations | [C] |
| O | the client's other needs: document budget, band bitmap, two network frames, fonts, GDI, slack | from the memory profile (§4.5) | [C] |
| W_max | the largest decoder workspace, one decode at a time | 384 KiB with JPEG, 48 KiB with DEFLATE only | [D][M] |
| H | headroom left to the OS | max(2 MiB, P/16) | [D] |
| A_safe | the safe image ceiling | min(0.30 P, V − O − W_max − H, manual) | [C][D] |
| A | advertised `image_budget` | A_safe, by the rules of §4.2 | [C] |
| R | `decode_reserve` | A/6 | [D] |
| max_encoded | | A − R | [D] |
| max_decoded | | min(15A/16, 16 MiB) | [D] |
| U | encoded resources held | server-managed; mirrored by the client | [W] |
| L | decoded copies held | L ≤ A − U | [W] |

**Kinds of memory:**
- **Physical RAM:** P.
- **Available memory:** V at session start, and `dwAvailPhys` at the swap guard.
- **Allocated memory:** everything the client's counted allocators hand out, O + U + L + W.
- **Retained cache memory:** U + L.
- **Temporary decoding workspace:** W, which exists only during a decode, with W ≤ W_max.

**[C] Peak image memory** is U + L + W ≤ A + W_max. Each term is charged to its account before
the allocation is made, so a failed charge means no allocation. The 30 % of P is an upper bound,
never a reservation: nothing is allocated before it is needed.

### 4.2 Small machines: no floor [C]

The ceiling is never raised above A_safe.

1. Compute A_safe with W_max for JPEG and DEFLATE. If it is at least A_min, A = A_safe and both
   codecs are listed.
2. Otherwise compute A_safe again with the DEFLATE workspace only. If it is at least A_min,
   A = A_safe and only IMAGE_DEFLATE is listed.
3. Otherwise A = 0, R = 0, max_encoded = 0 and max_decoded = 0, and no image codec is listed.
   - **[W]** A budget of 0 is valid: every image arrives as an `IMAGE_PLACEHOLDER`
     (TOO_LARGE).
   - The client shows "Insufficient memory for images" once in its status strip, and logs the
     values used.

A_min = 128 KiB **[D]**. It is a client constant. The protocol knows only the relations of §5.6.

### 4.3 Shared budget [W]/[C]

- **[W]** U ≤ A − max(R, D). With small images, L2 may reach A − R: 25 % of P when A = 30 %. A
  document with a large decoded image keeps L2 to A − D. This is persistent borrowing by L1.
- **[C]** L1 uses whatever L2 leaves free (`L <= A - U`). Under Strategy E (D-153,
  `docs/d/D5-WIN9X-MEMORY.md` §13), the client may additionally impose a lower local decoded-cache
  soft ceiling `L <= min(L_soft, A - U)` during OS memory pressure while keeping negotiated
  `LIMITS` (`A`, `R`, `max_encoded`, `max_decoded`) immutable and leaving server-managed L2 (`U`)
  untouched. When U grows, the client evicts least-recently-used decoded copies before storing
  the new encoded form. This is temporary borrowing.
- Nothing else rebalances the two levels.

### 4.4 Lifecycle and transitions [W]/[C]

Every step below stays within A for U + L, and within W_max for W. No step allocates first and
checks afterwards.

| Event | What happens |
|---|---|
| `BEGIN_DOCUMENT` N+1 while N is shown | **[W]** Both documents are paintable and both count in U and D. **[C]** Nothing is allocated. |
| `FREE_IMAGE` (the server makes room) | **[C]** The client releases the encoded form and any decoded copy, and adds to the released-bytes counter. If N still refers to the image, N draws "Image unavailable" until N+1 ends. **[W]** This is the bounded fallback for transitions. |
| `REGISTER_IMAGE` | **[C]** In order: step-1 checks; U + cost ≤ A − R and the image count (or refuse); evict unpinned least-recently-used copies until L ≤ A − (U + cost); allocate the encoded block (or refuse with OUT_OF_MEMORY); commit U. A refusal leaves U and L unchanged. |
| `IMAGE_DATA` | The data is copied into the existing block. Nothing is allocated, apart from the network frame buffer in O. |
| completion | The structure walk reads only the block, so nothing is allocated. On failure the session ends with PROTOCOL_VIOLATION, and session teardown frees everything. |
| `END_DOCUMENT` | **[W]** N+1 is now the only paintable document, along with any later one. No image is RECEIVING. **[C]** N's display records are freed by the existing document code; its images stay registered until the server frees them. |
| `STOP`, load failure, `LOAD_TIMEOUT` | **[W]** The document still ends with `END_DOCUMENT`. The same rules apply. |
| connection loss, fatal error | **[C]** Session teardown frees L1, then L2, the workspace (if a decode is running, which cannot happen during message handling) and the refusal records. The accounts return to 0. |
| decoding | Only in the paint pre-pass (§5). |

**[C] Messages are never handled during a paint.** The client handles network messages from its
message loop. The paint pre-pass and the decoders never dispatch messages, so no registration
or free can happen while an image is pinned. A feed attempted during a paint is refused
(`SW_EV_BUSY`): nothing is consumed and the paint is unaffected. Host builds assert that no
pins exist outside a paint.

### 4.5 Memory profiles [C]

- Profiles 2, 4 and 8 keep their document budget, `max_message`, `draw_cap` and `max_images`.
  `cache_kib` is replaced by A.
- The profile is chosen from P: P < 12 MiB gives profile 2, P < 24 MiB gives profile 4,
  otherwise profile 8 **[D]**. `-m` overrides the choice.
- O per profile is the allotment without the old cache, plus `draw_cap`, two frames and 256 KiB
  **[M]**:

| Profile | O |
|---|---|
| 2 | ≈ 0.74 MiB |
| 4 | ≈ 1.59 MiB |
| 8 | ≈ 3.46 MiB |

### 4.6 Manual overrides [C]

`ImageBudgetKiB`, `DecodeReserveKiB`, `MaxEncodedKiB`, `MaxDecodedKiB` and `Codecs` (any of
`deflate`, `jpeg`; empty means RAW only) can be set. Each one can only lower the computed safe
value; a larger value is ignored with a log line. After the overrides, the relations of §5.6 are
re-established by lowering R, then max_encoded, then max_decoded. The effective values are
logged at session start.

### 4.7 Worked budgets

**[M] V is measured for 64 MiB** (21 768 KiB available; Pentium MMX 233, Windows 98,
checkpoint B) **and for 32 MiB** (D8.4, the same machine with 32 MiB physical: V as the cache-aware
V_eff of Strategy E, D-153, at each session start; the raw available memory was only 0.2 to 1.5 MiB,
so the raw rule would give A = 0). The other V values are assumptions, to be replaced by
measurements; 16 MiB is physically unvalidated (D-181). All values are in MiB.

| RAM | P (OS) | 0.30 P | V | profile, O | H | V − O − W − H | **A** | R | L2 max | max_decoded | codecs |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 8 | 7.6 | 2.28 | 1.5 (assumed) | 2, 0.74 | 2 | −1.6 (−1.29 without JPEG) | **0** | 0 | 0 | 0 | none: images are placeholders, "Insufficient memory for images" |
| 16 | 15.6 | 4.68 | 6 (assumed) | 4, 1.59 | 2 | 2.04 | **2.04** | 0.34 | 1.70 | 1.91 | DEFLATE, JPEG |
| 32 | 31.5 | 9.45 | 11.8–15.1 (measured V_eff) | 8, 3.46 | 2 | 5.9–9.2 | **5.9–9.2** | 0.99–1.54 | 4.96–7.69 | 5.58–8.65 | DEFLATE, JPEG |
| 64 | 63.5 | 19.05 | 21.26 (measured) | 8, 3.46 | 3.97 | 13.45 | **13.45** | 2.24 | 11.21 | 12.61 | DEFLATE, JPEG |
| 128 | 127.5 | 38.25 | 75 (assumed) | 8, 3.46 | 7.97 | 63.2 | **38.25** | 6.38 | 31.87 | 16 (cap) | DEFLATE, JPEG |

On 64 MiB, A is limited by available memory rather than by 30 % of RAM. On 8 MiB the client
does not pretend: the 0.3 profile-2 cache of 640 KiB depended on swapping, and 0.4 does not.

### 4.8 Allocation failure and the swap guard [C]

| Failure | Result |
|---|---|
| Encoded block, at registration | refused with OUT_OF_MEMORY; refusal record "Image cache full" |
| Budget insufficient: `decoded_cost` > A − U, so the copy cannot fit even with every other copy discarded | memory failure (below), found before anything is allocated |
| Decoded copy or workspace (heap refusal, session limit, or the workspace above W_max) in the pre-pass | memory failure (below) |
| Pinned by this paint: the copy would fit within A − U, but only once copies pinned by the current paint are gone (D-134 E3) | **not a memory failure.** "Image cache full" for this paint only. Nothing is allocated or recorded, no `DECODE_NO_MEMORY` is sent, and the retry rule does not apply: the image is considered again at the next paint |
| Swap guard: before a decoded copy of 1 MiB or more **[D]**, fresh OS availability is checked; under Strategy E (D-153) this runs the pressure controller and checks reliable cache-aware `V_eff` (falling back to `dwAvailPhys` when counters are absent or `DEGRADED`) without double-counting resident client memory, refusing if active pressure is detected or `avail - size < H` | treated as a decoded-copy memory failure |
| Temporary soft-limit refusal (D-153): `U + decoded_cost <= A` but `decoded_cost > L_soft` | treated as a decoded-copy memory failure (`DECODE_NO_MEMORY` once per revision), eligible for retry once `L_soft` recovers to `>= decoded_cost` without fabricating released bytes |

**Memory failure.** The image stays AVAILABLE and draws "Image cache full". The values of the
released-bytes counter and the ended-documents counter are recorded with it. `DECODE_NO_MEMORY`
is queued at most once per image per painted revision, and sent after the paint. A memory
failure never makes an image FAILED.

**Order of the checks.** For each image the pre-pass decides whether the copy can fit
(budget, then eviction of unpinned copies, then pins) before it allocates the copy or opens a
workspace. Only a heap or workspace refusal is found after allocation starts; the partial copy
and the workspace are then freed at once.

**Retry rule.** A memory-failed image is attempted again only when one of these holds:
- the released-bytes counter has grown by at least its `decoded_cost` since the failure
  (frees and evictions count; allocations do not);
- a new document has ended;
- for a temporary soft-limit refusal (D-153), the local `L_soft` ceiling has recovered to at least
  `decoded_cost` since the failure (tracked by a soft-cap generation counter, without fabricating
  released-bytes growth).

This prevents attempts that cannot succeed, without timers. A pin-blocked image (above) is
never under this rule.

## 5. Renderer integration (Win32) [C]

The banded GDI renderer, palette handling, masks and `SetDIBitsToDevice` / `StretchDIBits`
stay as they are (since D-167, stretched RGB555 images, and PAL8 images on a direct-colour display,
are stretched in software into strips on verified 16 and 24 bpp bands; `docs/clients/win32.md`).
One step is added before the band loop.

1. **Collect.** One walk over the display records gathers the `DRAW_IMAGE` and `DRAW_MASK`
   records that intersect the paint rectangle after clipping. Each image appears once.
2. **Pin what is free.** Pin every RAW image, and every image that already has a decoded copy.
   This costs nothing and is done in collection order.
3. **Decode what fits, in a fixed order.** The remaining images are taken in paint order (the
   order of their first record in the walk; each image once). An image is skipped, and drawn
   as a placeholder, when it is FAILED, or when it is memory-failed and the retry rule (§4.8)
   does not hold. Otherwise, before any allocation:
   - if `decoded_cost` > A − U, the image is a memory failure (§4.8);
   - evict unpinned least-recently-used copies until `decoded_cost` ≤ A − U − L;
   - if that cannot succeed because everything left is pinned by this paint, the image is
     pin-blocked: "Image cache full" for this paint, with no memory failure recorded and no
     report (§4.8, D-134 E3); it is considered again at the next paint;
   - otherwise allocate the copy, decode into it and pin it. A heap or workspace refusal is a
     memory failure; bad data makes the image FAILED.

   An image is decoded at most once per paint. Pinned copies are never evicted. Because resident
   images are pinned first, an image that did not fit cannot displace them in the next paint
   either, so there is no decode-and-evict cycle.
4. **Band loop.** Unchanged. Pinned images are drawn from their copies, and everything else as
   placeholders (§6). Nothing is decoded inside the loop.
5. **Release.** One function clears every pin, updates the least-recently-used stamps and frees
   the workspace. It runs on every exit path of the paint: normal end, a GDI failure, a decode
   failure. Queued `CLIENT_ERROR` reports are then sent from the message loop.

**When decoding happens.** Only in step 3:
- at the first paint after `END_DOCUMENT`;
- when scrolling exposes an image;
- when an evicted image is needed again.

Nothing is decoded speculatively. The client shows the wait cursor during a decode, and the
status line "Decoding image WxH" when `decoded_cost` is above 256 KiB **[D]**.

**Responsiveness.** Decoding is synchronous, as approved in U5.
- **[M]** Latency is measured in C2 (host) and D (P233). Estimates: 1–3 s for the 6.2-megapixel
  G1 image on the P233, and up to tens of seconds on a 486DX-33.
- Incremental decoding is proposed only after these measurements.

## 6. Placeholders

| Message | Server (`IMAGE_PLACEHOLDER`) [W] | Client [W]/[C] |
|---|---|---|
| Image too large | TOO_LARGE: above `max_encoded` or `max_decoded` under every usable codec, including A = 0 | (none: the server decides from the advertised limits) |
| Image cache full | CACHE_FULL | registration refused; no decoding memory now |
| Image unavailable | UNAVAILABLE: capture or encoding failed | not held; freed during a transition; no refusal record |
| Image decoding failed | DECODING_FAILED | FAILED |

**[C] Drawing:**
- the existing grey fill (192) with a 1-pixel border (128), opaque over `dest ∩ clip`;
- the text centred, at document y = `dest.y + 8 + k × 256`;
- solid colours only, so it is safe on palette displays.

**[C] Diagnostics:**
- the client logs `placeholder server:<reason>` or `placeholder local:<reason>`, once per image
  and document;
- **[S]** the server records each omission (codec candidates, sizes, reason) and each
  `CLIENT_ERROR` it receives.

## 7. Worked example: the G1 infographic

964 × 6 472, RGB555, `decoded_size` 12 478 016, `decoded_cost` 12 478 080 (11.90 MiB). JPEG
quality is 18 (above 1 MiB). **[M]** Its encoded size is not measured; the figures below assume
about 0.6 MiB.

| RAM | Outcome |
|---|---|
| 8 MiB | A = 0: TOO_LARGE, like every image; the status strip explains it |
| 16 / 32 MiB | above `max_decoded` (1.91 / 7.66): TOO_LARGE, and the image never crosses the wire |
| 64 MiB | allowed (12.61). While G1 is in a paintable document, U ≤ 13.45 − 11.90 = 1.55 MiB, G1's own 0.6 included. The server's top-down pass (§11) keeps earlier images while they fit, and then G1 if it still fits; otherwise CACHE_FULL. Peak when shown: U + L ≤ 13.45, plus about 0.06 of JPEG workspace for width 964. The OS keeps its 4 MiB headroom. During a transition from or to a G1 page, D = 11.90 holds for both documents, so the other document's images are freed first, and drawn as "Image unavailable" until `END_DOCUMENT`. |
| 128 MiB | displayed; 26.35 MiB of L2 remains |

On 64 MiB, scrolling from G1 to another image may evict G1, which is then decoded again. That
is the cost of L1 holding a single copy at this size **[M]**.

## 8. Codecs [C]

### 8.1 Selected versions (confirmed against upstream, 2026-12-09)

| Library | Version | Licence | Upstream status | Why this version |
|---|---|---|---|---|
| zlib | **1.3.2** (17 Feb 2026), inflate subset: `inflate.c`, `inftrees.c`, `inffast.c`, `adler32.c`, `zutil.c` + headers | Zlib | current is 1.4 (4 Nov 2026) | 1.3.2 has ten months of deployment, and its 1.3.2 cycle still built tests as C89. The 1.4 inflate fixes concern `inflateGetDictionary`, `inflateSync`, `inflatePrime` and `inflateBack`, which the profile never calls (FDICT is refused, and a single `inflate` call runs on a complete buffer). The gz* CVE is outside the subset. Moving to 1.4 is reconsidered after its first maintenance release. |
| IJG libjpeg | **9f** (14 Jan 2024), decompressor subset | IJG | current is release 10 (25 Jan 2026); upstream says more features are coming | 9f is the last and most widely deployed release of the stable 9 series; release 10 is new and still moving. |

At vendoring (C2c), each archive is taken from its primary site (zlib.net, ijg.org/files),
and its SHA-256 is recorded with the URL, version, the files kept and any local changes, in
`third_party/<name>/PROVENANCE`. Notices are kept as they are.

The IJG acknowledgement clause is copied from the README in the distribution; it was not
visible on the web pages. It goes into the client documentation and the package notes.

### 8.2 Integration

- **Build.** The project makefiles build the subsets with OpenWatcom, using the libsplitweb C89
  flags. The libraries' own build systems are not used. Local changes are limited to
  configuration headers, and are documented in PROVENANCE.
- **Workspace.** All codec allocations come from the W account (cap W_max). Codec memory is
  part of peak accounting:
  - zlib through `zalloc`/`zfree`, `inflateInit` with windowBits 15;
  - libjpeg through a project `jmemsys`: `jpeg_mem_available` returns the remaining W, and
    `jpeg_open_backing_store` raises an error, so disk-backed storage is disabled.
- **JPEG output.** `JCS_RGB`, `JDCT_ISLOW`, no buffered-image mode. One scanline at a time goes
  into a single RGB888 row buffer (`width × 3`, part of W), and is converted by PROTOCOL.md §4.7
  straight into the final row of the decoded copy. On Win32 that is the row `height − 1 − y`
  of the bottom-up DIB. No full-size intermediate image ever exists. The PAL8 table (32 768
  entries, filled on demand) is part of W.
- **Inflate output.** Its output space is exactly the decoded copy.
- **Errors:**
  - libjpeg's `error_exit` is replaced by `longjmp` to the adapter;
  - `emit_message` at warning level marks failure;
  - `output_message` is silenced;
  - the source manager raises an error on any read past `encoded_size`, so the default fake
    EOI is never inserted;
  - nothing calls `exit`, `abort` or `assert` on data;
  - on failure the adapter destroys the decoder (W returns to its prior value), frees the
    partial copy and marks the image FAILED. Other images, the documents and the stream are
    untouched.

### 8.3 Assumptions to validate in C2 [M]

C2d results (host only; `docs/c2/C2D-CODEC-INTEGRATION.md` §11):
- Item 1 holds. The subsets build with OpenWatcom v2 unchanged (`jconfig.h` adds `NO_GETENV`),
  and `check_exe.py` finds only 486/387 instructions.
- Item 2 is above the estimate: the executable grows by 120 KiB (122 880 B).
- Item 3: W at width 4 096 is 233 928 B for 4:2:0 and 270 792 B with PAL8; DEFLATE is
  39 928 B. Both fit the 384 and 48 KiB caps.
- Item 4: subsampled JPEG misses the initial §4.6.4 targets against libjpeg-turbo
  (4:2:0 E_p999 58, E_mean 2.6). 4:4:4 and greyscale meet them.
  - Measured against the original images, neither decoder is closer everywhere (plan
    §11.3.1).
  - **Resolved by D-145 (2026-12-11).** §4.6.4 sets no numerical conformance bound; the
    inter-decoder measures are engineering diagnostics. The figures above are kept as
    measured facts.
- Item 7 is linked but not executed on Windows.

1. Both subsets build with OpenWatcom v2 in C89 mode with configuration headers only, and
   `check_exe.py` finds only 486/387 instructions.
2. Executable growth is about 70–110 KiB on today's 184 832 B. It is measured, and a large
   overrun is reported.
3. Workspace: libjpeg 9f baseline 4:2:0 at about 48 × width + 32 KiB (≈ 224 KiB at width 4096),
   with the PAL8 table 36 KiB and the row buffer; inflate about 40 KiB. W_max is fixed from these
   measurements.
4. libjpeg 7 and later upsample chroma by DCT scaling, so their output differs from
   libjpeg-turbo's, which Pillow uses as the reference. Resolved by D-145: no numerical bound
   (PROTOCOL.md §4.6.4); the difference is an engineering measure.
5. Pillow output at qualities 15–85 fits §4.6.1. The server validates its own output with the
   same walker and falls back to DEFLATE or RAW (§11).
6. Win98 `HeapAlloc` succeeds for single blocks up to 16 MiB when memory is available.
   Otherwise the cap is lowered, or `VirtualAlloc` is used for large copies.
7. `setjmp`/`longjmp` in the OpenWatcom runtime is safe across libjpeg frames.
8. The V values of §4.7, the O values of §4.5, and the G1 encoded sizes.
9. Long synchronous decodes and the connection. During a decode, the client reads no frames,
   answers no `PING` and repaints nothing, while the server may be waiting for `PONG`
   (PROTOCOL.md §10.1: silence for 3 × `ping_interval` may be taken as a lost connection).
   C2j and D measure:
   - the longest decode on the target pages, against `ping_interval`;
   - whether the server or the client declares a live connection lost after a long decode;
   - how long the window is unresponsive.

   The result is recorded as an integration finding. Asynchronous or incremental decoding is
   not introduced here (U5).

**Fallbacks**, if 1, 2 or 7 fails: libjpeg-turbo without SIMD for JPEG, and miniz for inflate.
The alternatives that were rejected are recorded in D-129.

## 9. Validation [W]/[C]

The wire stages are PROTOCOL.md §9.4.2: registration, data, completion and decoding.

- **Protocol violations versus image failures.**
  - Anything wrong with fields, limits, frame order, the lifecycle or the stream structure is a
    fatal `PROTOCOL_VIOLATION`.
  - Errors in entropy-coded or deflated data are found only when decoding. They make one image
    FAILED and are reported with the non-fatal `DECODE_FAILED`.
  - A shortage of memory is never a violation.
- **Malformed streams.**
  - Allocations are sized only from accepted `encoded_size` and `decoded_size`.
  - Output is bounded by the output space handed to the decoder.
  - Workspace is bounded by W_max.
  - Every length and position in the walker is checked against `encoded_size` without
    wrapping.
  - The decoders see only their own image's buffers.
- **Deferred decoding.** Every allocation bound and structural rule is settled before an image
  is AVAILABLE. Only data validity is deferred, and at worst it yields a placeholder.
- **Trade-off.** Verifying every payload on arrival would cost a full decode of every image,
  including those never shown: about twice the CPU on a 486. It gains only an earlier report of
  an error the deferred path handles safely, so it is not done.

## 10. C2 implementation plan

Each phase ends with its tests passing and a local commit. The checkpoint authorization covers
incremental and WIP commits within it. All phases run on the host; physical jobs belong to D,
under the physical-jobs policy (`docs/d/D-READINESS.md` §1.1; larger jobs need separate
authorization).

**Effort** follows the task, not the subsystem:
- **Low** for mechanics;
- **Medium** for ordinary implementation, including parsers, codecs, accounting, cache and
  renderer work;
- **High** only for a security-relevant ambiguity found during the work, and for the final
  independent review (C2k).

The user sets the lead's effort at phase boundaries. The specification is frozen: a phase that
finds a real conflict stops and reports it, and does not redesign.

| Phase | Content | Done when | Effort |
|---|---|---|---|
| **C2a** | Vectors and Python reference for 0.4: the refclient codec (new LIMITS and REGISTER_IMAGE layouts, codec ids, states, refusal records, IMAGE_PLACEHOLDER, error codes 12 and 13), the JPEG structure walker and DEFLATE header check in Python, DEFLATE decode with SHA-256 in the canonical description; every existing vector regenerated at 0.4; new vectors for each rule of PROTOCOL.md §4.4–§4.6.1, §5.6, §9.4, §9.10, §10.5 and §11.1, positive and negative | refclient matches every `.txt`; expected results reviewed against the specification, never adjusted to the code | Low (vector sources); Medium (refclient parser and walker) |
| C2b | libsplitweb decoding for 0.4: layouts, the §9.4.2 checks, the C89 walker and zlib-header check, refusal records, the A − R and count checks; no codecs yet | all vectors; `make test`, `clang`, `sanitize`, `differential` | Medium |
| C2c | Vendor zlib 1.3.2 and libjpeg 9f subsets with PROVENANCE, notices and THIRD_PARTY.md | sources and hashes recorded; nothing beyond configuration headers changed | Low |
| C2d | Codec adapters: W account, jmemsys, zlib allocators, error and warning hooks, the scanline conversion of §4.7; standalone decoder tests (a Pillow-encoded corpus at each quality step, subsampling and size; exact DEFLATE; tolerance against Pillow); Watcom build; size and workspace measurements (§8.3 items 1–4 and 7) | check_exe 486/387; tolerance and size report | Medium |
| C2e | Image store: L2 blocks, the L1 least-recently-used cache with pins, the released-bytes retry rule, sticky FAILED, U/L/W accounting, the transition steps of §4.4; a host paint harness | no double decode per paint; deterministic selection; eviction order; failure injected at every allocation; all accounts back to 0; no pins outside a paint | Medium |
| C2f | Win32: budget computation (§4.1–§4.2), automatic profile, overrides, pre-pass and release path, placeholder text and repetition, swap guard, the "Insufficient memory" status, counters and test commands (`imgstat`, forced failures) | `make check`; scripted fixture runs | Medium (placeholder drawing Low) |
| C2g | Server: codec choice and pressure rule (§11), quality steps, top-down planner under U ≤ A − max(R, D) including transitions, IMAGE_PLACEHOLDER, DECODE_FAILED memory, per-image records; synthetic server | server unit tests; synthetic checker | Medium |
| C2h | Placeholders in refclient and diagnostics: complete and accepted 2026-12-11 (h1 to h5) (`docs/c2/C2H-PLAN.md`) | diagnostics snapshots; session-level tests of every placeholder reason; violation tests | Low |
| C2i | Differential tests (refclient against libsplitweb on vectors and generated streams); fuzzing of the REGISTER and completion paths and both adapters under sanitizers (clang libFuzzer), with a fixed recorded budget | no crash, leak or accounting drift | Medium |
| C2j | Host integration and regression on existing workloads (navigation, scroll, downloads, masks, palette); the measurements below; BENCHMARKS entry | the criteria below | Medium; documentation Low |
| C2k | Final independent review of protocol parsing, decompression, resource lifetimes and memory safety | review notes, fixes as separate commits | **High** |

**Status.** C2a implemented and host-validated: 58 existing vectors migrated to 0.4, 23 new
vectors (59–81); the refclient matches every expected `.txt`. C2b implemented and
host-validated: libsplitweb decodes the 0.4 wire format and checks the session rules
(structural validation of DEFLATE and JPEG images, accounting of the encoded cost, placeholders,
refusals); C2d added decoding (below). Until
C2g, components not yet migrated implemented 0.3 against frozen copies, removed in C2g g5;
every component now implements 0.4 only (`PROTOCOL.md`, "0.4 implementation status"). C2b was accepted with corrections (D-131); the corrections (reference tracking for frees of
referenced images, filter and refusal-record changes, `docs/c2/C2B-REFERENCE-TRACKING.md`)
are implemented and accepted. C2c accepted (`b999517`, `7c27270`): the zlib 1.3.2 and libjpeg
9f subsets are vendored unchanged in `third_party/` with PROVENANCE files, hash manifests and a
compile-only check (`make -C third_party check`); at C2c nothing linked them yet (libsplitweb links them since C2d, the Win32 client since C2f). C2d: architecture and
plan accepted with a scope correction (Win32 32-bit flat is the production target; 16-bit
codec builds are not a C2d target) and decisions I1, I2, I4 (`docs/c2/C2D-CODEC-INTEGRATION.md`
§0, D-133); implemented in d1–d6 and **formally accepted 2026-12-09**, including the focused
review (`bf4e5e4`, `b52e2b3`). It delivered the adapters, checker decoding at completion
(81/81 vectors exact, no awaiting list) and the measurements of §8.3, items 1–4 and 7
(`docs/c2/C2D-CODEC-INTEGRATION.md` §11). The JPEG tolerance mismatch for subsampled images
is outstanding (§8.3 item 4, §11). For C2e (D-133, I1): a PAL8 index at or above the
palette count in decoded DEFLATE data is a decoding failure in a client (FAILED,
`DECODE_FAILED`), never clamped; RGB555 bit 15 and padding stay ignored; PROTOCOL.md §4.5
gains this as a clarification, with no wire change. C2e (the image store and L1 cache in libsplitweb,
`docs/c2/C2E-IMAGE-STORE.md`, D-134) is implemented and **formally accepted 2026-12-09**
(final correction `936f0d8`: offered pixel formats checked at `HELLO_ACK`). C2f (Win32
integration): architecture review and plan in `docs/c2/C2F-WIN32-INTEGRATION.md`; implemented
(f1 to f6, D-135, D-136) and formally accepted 2026-12-10 (host-validated at that time).
C2g (server migration to 0.4, encoding policy, JPEG study, removal of the frozen 0.3 copies):
plan accepted 2026-12-10 (`docs/c2/C2G-SERVER-MIGRATION.md`); g1 (encoder candidates, quality
steps, greyscale detection), g2 (planner), g3 (wire switch of the browsing and synthetic
servers to 0.4), g4 (network test scripts), g5 (removal of the frozen copies) and g6 (the
photograph JPEG study, `docs/c2/C2G-JPEG-STUDY.md`, 32 CC0 or public-domain photographs) are
accepted. The g6 fidelity criteria are an experimental reference (D-145, 2026-12-11): no
normative thresholds have been adopted, and the study changes no policy of §11. g7 (documentation
and status) is done: C2g is complete and accepted. The servers choose RAW, DEFLATE or JPEG per
image under §11, with JPEG through Pillow's bundled libjpeg-turbo and DEFLATE through zlib.
Physical validation of the 0.4 client on 2026-12-11 (one Pentium MMX 233, Windows 98, 64 MB,
through the 0.4 synthetic server on an isolated LAN): the RAW path at 24 bpp (C2G report §15),
DEFLATE and JPEG decoding to RGB555 at 24 bpp with 0 decode failures (§16), and DEFLATE and
JPEG decoding to PAL8 at 8 bpp (§17, PAL8 pixels on screen **not verified**: no read-back),
and the controlled decoder benchmark (192 cases, outputs identical to the host reference;
`docs/d/D-DECODER-BENCHMARK.md`). Not validated physically: the 0.4 browsing server with
real websites (host-tested only), Windows 95, any 486, low-memory machines, the Pentium III
with 0.4, and the items of checkpoint D. C2h (stages h1 to h5; D-143, D-144) is complete and
accepted (2026-12-11); it is host-only, with no hardware run. The JPEG fidelity normative review is
closed by D-145 (2026-12-11; proposal in `docs/d/D-JPEG-FIDELITY-REVIEW.md`): `PROTOCOL.md`
§4.6.4 no longer sets numerical bounds or an IDCT floor, and the g6 criteria are an
experimental reference. C2i onwards and checkpoint D: not started.

**Measurements and acceptance** (host in C2; P233 in D and E, under the physical-jobs policy of
`docs/d/D-READINESS.md` §1.1):
- **Memory.** U + L ≤ A and W ≤ W_max at every allocation (asserted on the host); heap and GDI at
  0 on exit; peak recorded per page.
- **Compression.** Per image: codec, encoded and decoded sizes, ratio and encode time. Per page:
  image wire bytes compared with 0.3 RAW (reference sites; the NVIDIA, G1 and Microsoft triage
  pages). The goal is at least 3× fewer image bytes **[D]**; it is reported, not enforced.
- **Decoding latency.** ms per megapixel for each codec.
- **Repaint and scroll.**
  - A steady-state repaint with resident images stays within 10 % of the 0.3 repaint **[D]**.
  - A scripted down-and-up scroll whose decoded total fits L1 performs zero decodes on the
    return pass.
- **Cache reuse.** Hits, misses, evictions and decodes per paint are logged. Decodes per paint
  never exceed the distinct non-resident visible images.
- **Failures.** Every placeholder reason is produced by a test. A FAILED image is decoded at most
  once per session. A memory-failed image is retried only under the retry rule.

## 11. Server encoding policy [S]

For each crop in the session format F, with decoded size S:

1. **Masks.** Always lossless: DEFLATE at level 9, or RAW if DEFLATE does not save at least 10 %.
2. **Candidates for pixel images.**
   - L is DEFLATE (level 6) of the exact F bytes.
   - J is JPEG, when JPEG is enabled and width ≤ 4096: baseline, 4:2:0, at quality q(S).
     q(S) is 85 up to 64 KiB, 70 up to 256 KiB, 50 up to 512 KiB, 30 up to 1 MiB, and 18 above
     **[D]** (configurable 15–20).
   - The server validates J with the §4.6.1 walker. A J that fails is dropped.
   - No J is produced for an image taller than 65 500 rows (D-133, I2): such an image uses L
     or RAW. This is an implementation compatibility restriction of the selected decoder
     (libjpeg 9f, `JPEG_MAX_DIMENSION`), not a protocol dimension limit. For C2g.
   - A genuinely achromatic image (R = G = B in every pixel), when JPEG is selected, is
     encoded as greyscale JPEG (D-133, approved 2026-12-09). For C2g.
   - **Real-photograph study (C2g, before final JPEG acceptance thresholds; D-133).** This
     is bounded.
     - Corpus: a diverse, reproducible set of appropriately licensed photographs.
     - Settings: the q(S) quality steps, with 4:4:4, 4:2:2, 4:2:0 and greyscale.
     - Measures, for both libjpeg 9f and the reference decoder against the original image:
       PSNR, SSIM and the per-image error distribution; encoded size, decoding cost and
       workspace.
     - DEFLATE as a compression baseline.
     - Pixel-level inter-decoder errors (§4.6.4 measures) are kept as diagnostics.
     - The study ends with proposed, justified acceptance thresholds for a recorded
       decision. D-145 (2026-12-11) adopted no numerical threshold: the g6 criteria are an
       experimental reference, and PROTOCOL.md §4.6.4 sets no bound.
3. **Preference.** L if L ≤ k × J, else J, with k = 2, or 4 in PAL8 sessions **[D]**. RAW if
   the preferred form does not save at least 10 % on S **[D]**, or if no codec is enabled.
4. **Pressure rule** (per document, deterministic, no optimization).
   - First, the images whose `decoded_cost` exceeds `max_decoded` are removed as TOO_LARGE, and
     so are those whose smallest form exceeds `max_encoded`.
   - Then the server sums the preferred forms of the remaining images and compares the sum with
     the room, A − max(R, D), less the images kept for the paintable documents.
   - If the sum fits, the preferences stand.
   - If it does not, every image with a J switches to the smaller of L and J. Masks never
     switch. The order of images is not changed.
5. **Planner.**
   - Images are taken top to bottom, as the existing `bitmaps.py` does.
   - An image is accepted while U + `encoded_cost` ≤ A − max(R, D including this image).
   - Otherwise it gets CACHE_FULL.
   - Before deciding CACHE_FULL, images that no paintable document needs are freed, least
     recently used first.
   - Identical crops share one image, as today.
6. **Quality and memory.** JPEG quality bounds neither the encoded size nor the decoded memory.
   The planner uses the measured encoded sizes and the decoded costs, never predictions.
   Original JPEG files are not passed through (D-120).

**Formats.** RGB555 stays the Win32 session format. PAL8 sessions map on the server for RAW and
DEFLATE (nearest entry, unchanged) and on the client for JPEG (PROTOCOL.md §4.7). Masks are
never JPEG.

### Legibility and content-aware codec choice (guidance)

- Text is sent as text.
- Images whose information is in edges or small detail (text in images, diagrams, line art,
  informational graphics) are preferably sent in a lossless form when one fits the client's
  limits. JPEG is mainly for photographic and decorative content.
- Lower photographic fidelity is acceptable where it materially improves client
  responsiveness, CPU time or memory (D-139, D-141, D-145).
- This guidance does not change the current selection rules of this section (codec policy
  unchanged).

## 12. Resolved decisions (2026-12-09)

| Decision | Resolution |
|---|---|
| U1 | IJG licence accepted under the permissive free-software clause. Notices and the acknowledgement are kept; the version is confirmed upstream (§8.1). |
| U2 | Vendoring approved, with provenance, versions, hashes, licences and local changes recorded. |
| U3 | Constants approved as initial defaults. The 512 KiB floor is replaced by §4.2 (A_min 128 KiB, never above A_safe; A = 0 with a visible message below it). |
| U4 | Manual limits only lower the limits. |
| U5 | Decoding is synchronous; responsiveness is measured first. |
| U6 | JPEG profile as specified (PROTOCOL.md §4.6). |
| U7 | Factors 2 and 4, subordinate to the pressure rule of §11. |

## 13. Deferred investigation: adaptive image resolution [M]

Recorded 2026-12-11 for checkpoint D and the later image-policy work. Nothing here is a decision:
no production resolution limit, protocol field, resource cap or downsampling is introduced. The
question is how much the server alone can achieve with the existing protocol (0.4), including
`IMAGE_STRETCH` where the client offers it.

### 13.1 Measured basis

On the Pentium MMX 233 (`docs/c2/C2G-SERVER-MIGRATION.md` §16), JPEG decoding to RGB555 took
1.28–1.57 µs per decoded pixel (eight photographs from 180 × 180 to 400 × 300; the client's
millisecond clock). Decoding is synchronous and happens when an image is first drawn (§5, U5):
one paint that decoded five photographs spent 405 ms preparing them. Linear extrapolation,
**not measured at these sizes**:

| Decoded size | Pixels | Estimated JPEG decode |
|---|---|---|
| 640 × 480 | 307 200 | 393–482 ms |
| 1920 × 1080 | 2 073 600 | 2.65–3.26 s |
| 3840 × 2160 | 8 294 400 | 10.6–13.0 s |
| 964 × 6 472 (the G1 infographic, §7) | 6 239 008 | 8.0–9.8 s |
| 8 Mpx (the capture limit C3 of one document, D-137 U6) | 8 388 608 | 10.7–13.2 s |

An image can therefore stall the client for seconds while its encoded form fits the negotiated
budget comfortably. A lower JPEG quality shrinks the encoded size but not the decoded size or the
per-pixel work.

### 13.2 Existing capture behaviour (inspected 2026-12-11; code, not measurement)

- Source of pixels: every image-like box (`<img>`, `<svg>`, `<canvas>`, `<video>`, small masked
  icons, glyph bitmaps, background-clip text) is a crop of Chromium's own rendering
  (`Page.captureScreenshot` with a clip at `scale` 1, `captureBeyondViewport`;
  `server/browsing/bitmaps.py`). Since D-191 (C2), each box is scrolled into the viewport in
  tiles of at most one viewport and captured without `captureBeyondViewport`; fixed and
  sticky elements that did not cover it are kept out of the crop. The resource bytes are never fetched; intrinsic sizes
  (`naturalWidth`), `srcset` and `<picture>` are never read.
- Dimensions: the browser context uses `device_scale_factor` 1 and the client's viewport, so one
  CSS pixel is one captured pixel. Captured size = rendered box size (rounded to whole pixels,
  cut by ancestor clips); encoded size (`REGISTER_IMAGE`) = captured size; presentation size
  (`DRAW_IMAGE` destination) = encoded size. `IMAGE_STRETCH` is never needed on this path.
- Consequence: a source image larger than its rendered box (a 4000 px photograph shown 600 px
  wide, a large `srcset` candidate) is **already** transmitted at the rendered size; no path
  preserves the intrinsic resolution. What remains costly is content *rendered* large: images as
  wide as the viewport, long infographics (a side up to 65 535 px; one box at most half the page
  area), and many images in one document (up to C3).
- No server-side resizing exists (no resize, thumbnail or reduce in the capture, encoder,
  candidate store or planner). `TOO_LARGE`, `CACHE_FULL` and `UNAVAILABLE` are decided from
  the limits (capture limits C1–C3, `max_encoded`, `max_decoded`, the pressure rule) with the
  RAW, DEFLATE and JPEG forms of the same pixels as the only alternatives.
- Masks: no `DRAW_MASK` is produced by the browsing server; masked boxes up to 48 px are
  captured as RGB crops, larger ones are not drawn.

### 13.3 Candidate policies (to evaluate; none adopted)

- Keep capturing at the rendered size (current behaviour) and verify it on pages that use
  `srcset`, CSS scaling and zoom.
- Additional server-side downsampling when the decoded size or the estimated decode latency of
  an image is excessive, shown at its document size with `IMAGE_STRETCH` when negotiated
  (geometry preserved); without `IMAGE_STRETCH` the image keeps its size or becomes a
  placeholder, as now.
- Downsampling as an alternative tried before `TOO_LARGE` or `CACHE_FULL`.
- A decoded-pixel budget derived from the client's measured decoding speed, in addition to the
  encoded size and the memory budget: a machine with enough memory may still be too slow to
  decode a large image responsively; processing capability and installed or available memory
  are separate inputs.
- Aggregate latency: the decoding cost of all images that enter the viewport in one paint, not
  only per image.
- Content classes evaluated separately, each with its own acceptable reduction: photographs;
  decorative images; graphics and diagrams; maps; rasterized text and interface elements; masks;
  long infographics. Text and diagram legibility is preserved.
- Excluded: an unconditional limit on image height relative to the viewport (long infographics
  and other vertically scrolled content legitimately exceed it); mask scaling; image tiling;
  asynchronous decoding or threads; new protocol fields.

### 13.4 Outstanding measurements

- Representative 1080p and 4K sources rendered and transmitted at smaller sizes, and content
  rendered large (full-width images, long infographics such as G1, §7).
- Per case: encoded bytes; decoded memory; decode latency; total paint latency; GDI stretching
  cost (`StretchDIBits` on the Pentium 233); visual fidelity at the final presentation size;
  cache behaviour (L1 hits, evictions, repeated decoding); effect on responsiveness (message-loop
  gaps during decoding paints, which the current sampled probe does not capture).
- RGB555 and PAL8 separately (in PAL8 the server prefers DEFLATE unless L > 4 J, §11, so JPEG
  decoding to the palette is reached only by content that compresses poorly).
- The JPEG fidelity study (C2g g6) keeps its methodology and corpus requirements; resolution
  effects are measured in addition to it, not in place of it.

### 13.5 Interactions (added 2026-12-11)

Physical PAL8 timings, the LAN deployment assumption and the deferred codec-selection
investigation bear on this policy; they are recorded in `docs/d/D-PLANNING-NOTES.md` §3, §5
and §6. Nothing here changes capture, the protocol or the selection rules.

