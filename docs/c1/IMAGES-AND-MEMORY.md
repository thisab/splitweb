# Image resources, two-level cache and memory budget (checkpoint C1)

**Status: proposed for review.** The wire format is in `PROTOCOL-0.4-CANDIDATE.md`, referred to
below by its numbers (§C.x). The proposed decisions are D-124 to D-129. This design is based
on D-118 to D-123. Nothing here changes code; implementation is phase C2 (§9).

## 1. Summary

- **Wire.** Each image has a transport codec (RAW, DEFLATE or JPEG) that is separate from its
  decoded pixel format. The codecs are negotiated as features 11 and 12.
- **L2, the encoded cache.** It holds the encoded form of every registered image. The server
  manages it exactly, as it manages the 0.3 image cache, and the client never evicts it.
  Active documents therefore keep their resources: the server may not free what the current
  document refers to.
- **L1, the decoded cache.** It is client-local. Images are decoded on demand, just before a
  repaint, into bounded memory, and evicted least recently used first. RAW images need no L1:
  their L2 form is drawable.
- **One aggregate budget A for L1 and L2.** The server keeps the encoded total below
  A − max(R, D), where:
  - R is a decode reserve, nominally 5/30 of A;
  - D is the largest decoded image of the current document.

  L1 uses whatever L2 leaves free, so the two levels borrow from each other with a single
  inequality and no adaptive subsystem.
- **A paint pre-pass.** Before the band loop, it decodes and pins every image the paint needs,
  so a repaint decodes each image at most once, whatever the number of bands. Images that do
  not fit get a placeholder for that paint instead of thrashing.
- **Placeholders.** The server sends an explicit placeholder object for images it does not
  send. The client draws the same placeholders for local failures. FAILED is sticky, and
  out-of-memory is retried only after the memory situation changes.
- **Codecs.** zlib for inflate, and IJG libjpeg 9f as a decoder-only subset, both bounded by
  project allocators (§8).

## 2. Ownership and lifetimes

| Object | Owner | Allocated | Freed | Accounting |
|---|---|---|---|---|
| Encoded form, DEFLATE or JPEG | libsplitweb (image store) | at `REGISTER_IMAGE`, after the checks, as one block of `encoded_size` | `FREE_IMAGE`, session end | L2, `encoded_cost` |
| RAW form (pixels and masks) | platform, through the existing sink (`create`/`write`/`destroy`); a bottom-up DIB on Win32 | at `REGISTER_IMAGE`, as in 0.3 | `FREE_IMAGE`, session end | L2, `encoded_cost` (= decoded) |
| Decoded copy of a DEFLATE or JPEG image | platform storage through the same sink; the L1 policy lives in libsplitweb | in the paint pre-pass | LRU eviction, `FREE_IMAGE`, session end | L1, `decoded_cost` |
| Decoder workspace (libjpeg pools, inflate state and window, scanline, PAL8 table) | libsplitweb codec adapter, from a separate workspace account | at the start of a decode | at its end, successful or not | W, capped at W_max |
| Refusal record (id → reason) | libsplitweb | on a refused registration | FIFO of 64 entries, or a new registration of the id | fixed table |

The documents (the retained display tree) keep referring to images by id and look them up at
draw time (`draw.c` already does this). Documents hold no pointers, reference counts or pins
on images. Pins exist only for the length of one paint (§5).

## 3. Image store states (libsplitweb)

```
REGISTER ──► RECEIVING ──(last chunk, structure valid)──► AVAILABLE ◄──► AVAILABLE+DECODED (L1)
   │                │ (structure invalid: PROTOCOL_VIOLATION, fatal)        │ decode error
   │ refused        ▼                                                      ▼
   └──► refusal record (CACHE_OVERFLOW / OUT_OF_MEMORY)                  FAILED (sticky)
FREE_IMAGE: from any state → gone (L2 and L1 released, pin must be 0)
```

Per-image fields to add to `sw_image`:
- `codec`, `encoded_size`;
- an encoded block pointer;
- the L1 handle, and the LRU previous and next indices;
- a pin flag;
- `fail_reason`;
- `nomem_gen`, the store generation at the last decoding-memory failure.

The **store generation** is a counter. It increases on every `FREE_IMAGE`, L1 eviction, L2 free
or new document. A decode that failed for lack of memory is retried only when the generation
differs from `nomem_gen`. It is never retried twice in one paint. That bounds the expensive
attempts with no timers.

## 4. Memory budget

### 4.1 Quantities

| Symbol | Meaning | Source |
|---|---|---|
| P | physical RAM recognized by the OS | `GlobalMemoryStatus.dwTotalPhys` |
| V | physical memory available when the session starts | `dwAvailPhys`, read once per session before image allocations |
| O | the client's other needs: document budget, band bitmap (`draw_cap`), two network frames, fonts, GDI, slack | the memory profile (§4.4) |
| W_max | the largest decoder workspace, one decode at a time | provisional 384 KiB (§8.3) |
| H | headroom left to the OS | max(2 MiB, P/16) |
| A | aggregate image ceiling, L1 + L2, advertised `image_budget` | min(0.30 P, V − O − W_max − H, manual), floor 512 KiB |
| R | decode reserve, advertised | A/6 (the 5 % of a 30 % ceiling) |
| max_encoded | largest single encoded form | A − R |
| max_decoded | largest single decoded image | min(15A/16, 16 MiB single-allocation cap) |
| U | encoded total held (L2) | server-managed, mirrored by the client |
| L | decoded copies held (L1) | client: L ≤ A − U |

- **Allocated memory** is everything the client's counted allocators hand out:
  O + U + L + the current workspace.
- **Retained cache memory** is U + L.
- **Temporary decoding workspace** exists only during a decode, and is at most W_max.
- **Peak image memory** is U + L + W ≤ A + W_max. Every term is charged to its account before
  the allocation is made.

### 4.2 Shared budget, and why it is enough

- **L2.** The server keeps U ≤ A − max(R, D) (§C.8). With small images (D ≤ R), L2 may reach
  A − R, which is 25 % of RAM when A = 30 %.
- **L2 shrinking.** A document with a large decoded image shrinks L2 to A − D, so that image can
  always be decoded on its own. This is persistent borrowing by L1, for the life of that
  document.
- **L1 growing.** L1 may use everything L2 leaves free (L ≤ A − U). This is temporary
  borrowing: when a registration raises U, the client evicts least-recently-used L1 entries
  first. No paint is in progress while messages are handled, so nothing is pinned then.
- **One inequality.** The aggregate ceiling is never exceeded, and no rebalancing logic exists
  beyond that inequality and LRU.

**Rejected alternative:** fixed partitions of 25 % and 5 %. Under them, an image larger than 5 %
of RAM could never be shown, even with L2 nearly empty. With the shared rule, the G1 example
(§7) becomes displayable on 64 MiB.

### 4.3 Allocation failure and the swap guard

- **Encoded block allocation fails** at registration: the registration is refused with
  `OUT_OF_MEMORY`, and the client records the reason "Image cache full".
- **Decoded allocation fails** in the pre-pass, or the guard below trips: the image is drawn as
  "Image cache full" for this paint, `nomem_gen` is set, and `DECODE_NO_MEMORY` is sent once
  per image and revision. The report is queued and sent after the paint, never from inside
  `WM_PAINT`.
- **Workspace allocation fails** (the W account is exhausted, or the heap refuses): the same
  handling as a decoded-allocation failure. The cause is "no memory", not "decoding failed".
- **Swap guard (Win32).** Before allocating a decoded copy of 1 MiB or more, the client reads
  `GlobalMemoryStatus` again. If `dwAvailPhys − size < H`, it treats the request as a memory
  failure. This covers memory taken by other programs after the session started, so the
  policy never relies on swapping.

### 4.4 Memory profiles

The 2, 4 and 8 MiB profiles stop carrying an image cache:
- `cache_kib` is replaced by the computed A;
- each profile keeps its document budget, `max_message`, `draw_cap` and `max_images`.

The profile is chosen automatically from P: P < 12 MiB gives profile 2, P < 24 MiB gives
profile 4, otherwise profile 8. `-m` still overrides the choice. The estimate of O per profile
is the profile allotment without the old cache, plus `draw_cap`, two frames and 256 KiB:

| Profile | O |
|---|---|
| 2 | about 0.74 MiB |
| 4 | about 1.59 MiB |
| 8 | about 3.46 MiB |

### 4.5 Manual overrides (INI and command line)

`ImageBudgetKiB`, `DecodeReserveKiB`, `MaxEncodedKiB`, `MaxDecodedKiB` and `Codecs` (any of
`deflate`, `jpeg`; empty means RAW only) can be set. They can only **lower** the computed
values; raising a limit is not offered (open decision U4). Every effective value is logged at
session start, beside the capability log of checkpoint B.

### 4.6 Worked budgets

**V is measured only for 64 MiB** (21 768 KiB available, Pentium MMX 233, Windows 98, checkpoint
B run). For the other sizes, V is an assumption for a Windows 9x machine with only the client
running. It must be replaced by measurements before it is relied on. All values are in MiB.

| RAM | P (OS) | 0.30 P | V | profile, O | H | V − O − W − H | **A** | R | L2 max (A − R) | max_decoded | JPEG listed |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 8 | 7.6 | 2.28 | 1.5 (assumed) | 2, 0.74 | 2 | −1.6 | **0.5** (floor) | 0.08 | 0.42 | 0.47 | no (§8.3) |
| 16 | 15.6 | 4.68 | 6 (assumed) | 4, 1.59 | 2 | 2.04 | **2.04** | 0.34 | 1.70 | 1.91 | yes |
| 32 | 31.6 | 9.48 | 14 (assumed) | 8, 3.46 | 2 | 8.17 | **8.17** | 1.36 | 6.81 | 7.66 | yes |
| 64 | 63.5 | 19.05 | 21.26 (measured) | 8, 3.46 | 3.97 | 13.45 | **13.45** | 2.24 | 11.21 | 12.61 | yes |
| 128 | 127.5 | 38.25 | 75 (assumed) | 8, 3.46 | 7.97 | 63.2 | **38.25** | 6.38 | 31.87 | 16 (cap) | yes |

- **8 MiB.** At the floor, the cache already depends on swapping. The 0.3 profile 2 cache (640
  KiB) had the same property. The client logs "low memory", lists only DEFLATE, and most large
  images become "Image too large" placeholders.
- **64 MiB.** A is set by available memory, not by 30 % of RAM. This is the intended case of
  "subject to actual available memory".

## 5. Renderer integration (Win32)

The banded GDI renderer, the palette handling, mask drawing and `SetDIBitsToDevice` /
`StretchDIBits` stay as they are. One step is added in front of the band loop.

1. **Pre-pass.** At the start of each `WM_PAINT`, the client walks the display records once and
   collects the `DRAW_IMAGE` and `DRAW_MASK` records that intersect the paint rectangle (after
   clipping). Their images are taken in two passes:
   - images already decoded in L1, or RAW, are pinned first, at no cost;
   - the remaining images are taken in paint order. For each one, the client evicts unpinned
     least-recently-used entries until `decoded_cost` fits A − U − L, then allocates, decodes
     and pins it. If the image cannot fit even with nothing unpinned left, or allocation fails,
     it is marked "cache full for this paint" and is not decoded.
2. **Band loop.** Unchanged. A pinned image is drawn from its decoded copy. Any other image is
   drawn as a placeholder (§6). No decoding happens inside the band loop, so the number of
   bands cannot multiply decodes.
3. **After the band loop.** Pins are cleared, the LRU stamps are updated, and queued
   `CLIENT_ERROR` reports are sent from the message loop.

**When decoding happens:**
- after `END_DOCUMENT`, at the first paint, for the images in the initial viewport;
- when scrolling exposes them (the exposed-strip paint);
- after an eviction, when an image is needed again.

Nothing is decoded speculatively. Decoding is synchronous, with the wait cursor (`IDC_WAIT`,
available on Windows 95). A status line "Decoding image WxH" is shown when `decoded_cost`
exceeds 256 KiB.

**Performance properties:**
- **Repaints and scrolling.** These reuse L1. A steady-state repaint with resident images costs
  what a 0.3 repaint costs, plus one record walk.
- **Thrashing.** It is bounded to at most one decode per non-resident image per paint. When the
  visible images together exceed L1, the overflow is drawn as placeholders rather than evicting
  images that this paint has already pinned.
- **Temporary allocations.** Only the decoder workspace (≤ W_max) and the decoded copy itself
  are allocated. The image is never held as full-size RGB888: JPEG output is converted
  scanline by scanline into the final copy (§C.5), and inflate writes directly into it.
- **Responsiveness (known limit).** A large decode blocks the single thread for its length. On a
  Pentium 233 that is estimated at about 1–3 s for the 6.2-megapixel G1 image. On a 486DX-33 it
  may reach tens of seconds. These are estimates to be measured in C2. Incremental decoding
  between messages is deferred (open decision U5); threads are not introduced.
- **Failure during paint.** A decode error sets FAILED and draws "Image decoding failed". A
  memory failure draws "Image cache full". Paint always completes, and no failure aborts the
  band loop.

## 6. Placeholders

| Message | Server cause (`IMAGE_PLACEHOLDER` reason) | Client cause |
|---|---|---|
| Image too large | 1: above `max_encoded` or `max_decoded` under every usable codec | (none: the limits are advertised, so the server decides) |
| Image cache full | 2: does not fit A − max(R, D) with the document's other images | registration refused (CACHE_OVERFLOW, OUT_OF_MEMORY); no decoding memory at paint time |
| Image unavailable | 3: capture or encoding failed on the server | id not held, refusal not recorded, or still incomplete when the connection closed |
| Image decoding failed | 4: the client reported DECODE_FAILED for the same pixels | FAILED |

Drawing (§C.7.1), using the existing `placeholder()` look:
- grey fill (192) with a one-pixel border (128), opaque over `dest ∩ clip`;
- the text centred horizontally, at document y = `dest.y + 8 + k × 256`;
- solid colours only, so it is palette-safe on 8-bit displays.

Text positions are fixed in document space, so scrolled pixels stay valid. A viewport at least
256 px plus one text line tall always shows a label over any visible part of a tall
placeholder.

Diagnostics keep the two sides apart:
- the client logs `placeholder server:<reason>` or `placeholder local:<reason>` per image and
  document;
- the server records its own omissions per page (codec, sizes, reason), and the client's
  CLIENT_ERROR reports.

## 7. Worked example: the G1 infographic

964 × 6 472, RGB555, stride 1 928, `decoded_size` 12 478 016, `decoded_cost` 12 478 080
(11.90 MiB). This is above the 1 MiB threshold, so JPEG quality is 15–20. Its encoded size is
**not measured**. It is plausibly 0.4–0.9 MiB as JPEG and 1–2.5 MiB as DEFLATE, to be measured
in C2. The figures below assume a JPEG of about 0.6 MiB.

| RAM | max_decoded | Outcome |
|---|---|---|
| 8 / 16 / 32 MiB | 0.47 / 1.91 / 7.66 | above `max_decoded`: the server sends TOO_LARGE ("Image too large"); the encoded image never crosses the wire |
| 64 MiB | 12.61 | allowed. With G1 in the document, D = 11.90 and the encoded total must stay ≤ 13.45 − 11.90 = 1.55 MiB, including G1's own 0.6. The server's top-down pass keeps the images above G1 while they fit. If G1 itself no longer fits, it becomes CACHE_FULL ("Image cache full"); images below it that no longer fit become CACHE_FULL too. When shown, peak memory is ≈ 13.45 + 0.06 (JPEG workspace for width 964) and the OS keeps about H = 4 MiB |
| 128 MiB | 16 | displayed; 26.35 MiB of L2 remains for the rest of the page |

On 64 MiB, scrolling from G1 to another image may evict G1, which is decoded again when it comes
back into view. This is the expected cost of a single-copy L1 at this size, and it is measured in
C2.

If the swap guard (§4.3) trips at decode time, G1 becomes "Image cache full" for that paint.
That can happen when available memory has fallen since the session started.

## 8. Codecs

### 8.1 Choice

| Need | Recommended | Licence | Why |
|---|---|---|---|
| Inflate | **zlib** (current release, 1.4 as of 2026-11), inflate subset only: `inflate.c`, `inftrees.c`, `inffast.c`, `adler32.c`, `zutil.c` | Zlib (OSI-approved, MIT-compatible) | the reference implementation; C89; custom `zalloc`/`zfree` with an opaque pointer give bounded allocation; fixed workspace (≈ 7 KiB of state + a 32 KiB window); errors are return codes; fuzzed continuously upstream |
| JPEG decoding | **IJG libjpeg 9f** (2024-01), decompressor subset | IJG (BSD-like, free software; see U1) | the most established portable decoder; written for C89 and older compilers; a pluggable memory manager (`jmemsys`) gives exact budgets; integer IDCT (`JDCT_ISLOW`); errors through `error_exit` and `setjmp`/`longjmp`; reads input row by row into caller buffers |
| JPEG encoding (server) | Pillow 13 (already a dependency; its wheels bundle libjpeg-turbo) | MIT-CMU | no new dependency; `quality`, `subsampling`, baseline only (`progressive=False`) |
| Inflate reference and deflate (server, tests) | Python `zlib` | Python stdlib | already used |

**Not chosen:**
- **libjpeg-turbo**, without SIMD. It is better fuzzed, but it has a CMake build, multi-precision
  (8, 12 and 16-bit) sources compiled several times, more C99 use and a larger size. It remains
  the fallback if 9f fails the C2 checks.
- **stb_image.** It decodes the whole image to RGB888, which D-120 rules out, and has no
  per-call allocator context.
- **picojpeg / TJpgDec.** They have reduced accuracy or are unmaintained, and TJpgDec has a
  non-standard licence.
- **miniz.** It is acceptable, but zlib is the reference; miniz is the fallback.

### 8.2 Integration rules

- **Vendoring.** Each library's decoder subset is vendored under `third_party/<name>/` with its
  notices, and recorded under "Incorporated code" in `THIRD_PARTY.md` in the same commit (D-037).
  The release documentation carries the IJG acknowledgement ("This software is based in part on
  the work of the Independent JPEG Group"). Nothing else is copied.
- **Build.** The project's makefiles compile the subsets with OpenWatcom (C89 flags as for
  libsplitweb), without the libraries' own build systems.
- **Workspace.** All workspace comes from a libsplitweb workspace allocator with cap W_max:
  - for libjpeg, a project `jmemsys` where `jpeg_mem_available` returns the remaining cap and
    backing store is refused;
  - for zlib, `zalloc`/`zfree`.
- **libjpeg settings and errors.**
  - The decoder is configured with `JDCT_ISLOW`, `JCS_RGB` output and buffered-image mode off.
  - Progressive streams are already excluded, by §C.4.1 before any libjpeg call.
  - `emit_message` turns any warning into a failure.
  - The source manager treats any read past `encoded_size` as an error; the libjpeg default of
    inserting a fake EOI is not used.
- **zlib settings.** `inflateInit` with windowBits 15, and output space exactly the remaining
  `decoded_size`.

### 8.3 Assumptions to validate in C2 (before integration is accepted)

1. Both subsets build with OpenWatcom v2 in C89 mode without source changes beyond
   configuration headers; `check_exe.py` finds only 486/387 instructions. libjpeg contains a
   float IDCT, which is x87 and acceptable, but it is not selected.
2. Executable growth is estimated at 70–110 KiB (184 832 B today). It is measured, and a large
   overrun is reported before going further.
3. libjpeg 9f workspace for baseline 4:2:0 is estimated at about 48 × width + 32 KiB:
   - width 4 096 gives ≈ 224 KiB;
   - with the PAL8 table (36 KiB) and the scanline, W_max = 384 KiB;
   - inflate is ≈ 40 KiB.

   These are measured, and W_max is fixed from them. A machine that cannot afford W_max does
   not list IMAGE_JPEG (the 8 MiB row of §4.6).
4. libjpeg 7 and later produce chroma upsampling by DCT scaling. Its output differs slightly
   from libjpeg-turbo's, which Pillow uses as the reference. The tolerance T of §C.4.4 is set
   from this measurement.
5. Pillow's JPEG output fits the §C.4.1 profile at qualities 15–85: SOF0, 8-bit DQT (quality 15
   requires clamped baseline tables), no DRI, no EXIF or ICC. The server runs the same
   structure validator on its own output and falls back to DEFLATE or RAW otherwise.
6. Win98 `HeapAlloc` of single blocks up to 16 MiB succeeds when memory is available. If it
   does not, the cap is lowered, or `VirtualAlloc` (present on Windows 95) is used for large
   copies.
7. `setjmp`/`longjmp` in the OpenWatcom runtime is safe across the libjpeg frames.

## 9. Validation rules (security and correctness)

| Stage | Checks | Failure |
|---|---|---|
| `LIMITS` (server side) | R ≤ A, max_encoded ≤ A − R, max_decoded ≤ A | UNSUPPORTED_CAPABILITY |
| `REGISTER_IMAGE` | id rules; codec enabled; codec × format; JPEG width ≤ 4096; `stride × height` = decoded_size in checked 32-bit arithmetic; RAW sizes equal; DEFLATE ≥ 7; encoded ≤ max_encoded; decoded_cost ≤ max_decoded | PROTOCOL_VIOLATION |
| | U + encoded_cost ≤ A − R (checked addition); count ≤ max_images | CACHE_OVERFLOW (refused) |
| | encoded block allocation | OUT_OF_MEMORY (refused) |
| `IMAGE_DATA` | registered, RECEIVING, offset = filled, offset + length ≤ encoded_size without wrapping | PROTOCOL_VIOLATION |
| Completion | DEFLATE header; JPEG marker walk §C.4.1 (bounds-checked lengths, linear time) | PROTOCOL_VIOLATION |
| First decoding | output exactly decoded_size or width × height; any codec error or warning; trailing input; Adler-32 | FAILED + DECODE_FAILED |
| | decoded allocation, workspace cap, swap guard | "Image cache full" + DECODE_NO_MEMORY; retried after a generation change |
| Draw | reference to RECEIVING, or wrong kind | PROTOCOL_VIOLATION (as 0.3) |
| Lifecycle | REGISTER of a held id, FREE of an unknown id, data after completion | PROTOCOL_VIOLATION |

- **Decompression bombs.** The output buffer is allocated from the validated `decoded_size` and
  handed to the decoder as its exact output space, so no stream can write more. CPU time is
  linear in `decoded_size + encoded_size`, which the limits bound.
- **Deferred decoding.** Every memory-safety property (allocation sizes, bounds, workspace caps)
  is established before decoding, and every structural rule before the image becomes usable.
  Only entropy-data validity is deferred, and that cannot cause more than a placeholder.
- **Trade-off.** Verifying every compressed payload on arrival would cost a full decode of every
  image, including those never scrolled into view: about twice the CPU on a 486. It would buy
  only an earlier report of an error that the deferred path already handles safely, so it is
  not done.

## 10. C2 implementation plan

Each phase ends with its own tests passing and a local commit. All phases are host-only; physical
jobs belong to checkpoint D with separate authorization.

| Phase | Content | Test or acceptance | Effort |
|---|---|---|---|
| C2a | Merge the approved candidate into PROTOCOL.md; regenerate all vectors for 0.4; new vectors: codec handshake, RAW / DEFLATE / JPEG register, each REGISTER violation, completion violations (bad zlib header, SOF2, DRI, trailing bytes, SOF size mismatch, a mask with JPEG), budget refusals, IMAGE_PLACEHOLDER (each reason, bad reason), LIMITS relations | vecasm builds; refclient expectations reviewed | Medium |
| C2b | Python reference: 0.4 codec, JPEG structure walker, DEFLATE decode with SHA-256, placeholder object, budget mirror | all vectors equal in refclient | Medium |
| C2c | libsplitweb decoder: new layouts, the §9 validation table, JPEG walker and zlib header check in C89, refusal record | vectors; `make test`, `clang`, `sanitize`, `differential` | High (security-sensitive parsing) |
| C2d | Codec integration: vendor the subsets with notices and THIRD_PARTY.md; Watcom build; workspace allocator, jmemsys, error and warning hooks; standalone decoder tests (a corpus of Pillow-encoded images at every quality step and sampling, tolerance against Pillow; DEFLATE exact); measure size and workspace (§8.3 items 1–4, 7) | check_exe 486/387; tolerance report; executable size | High |
| C2e | Image store: L2 blocks, the L1 LRU with pins, generations, sticky FAILED, accounting (U, L, W) and the A − U rule; a host harness simulating paints | unit tests: no double decode per paint, eviction order, refusal paths, allocation failure injection at every allocation, accounting returns to 0 | Medium (High review of accounting) |
| C2f | Win32: budget computation (§4), automatic profile, INI overrides, pre-pass, placeholder text and repeat, swap guard, counters in the log, test commands (`imgstat`, forced failures) | `make check`; scripted host-fixture runs | Medium |
| C2g | Server: codec choice (§11), JPEG quality steps, the §C.8 top-down budget planner, IMAGE_PLACEHOLDER emission, DECODE_FAILED memory, per-image records (codec, sizes, ratio, encode ms); synthetic server support | server unit tests; synthetic checker | Medium |
| C2h | Placeholder rendering in refclient and diagnostics | snapshot checks | Low |
| C2i | Differential tests (refclient against libsplitweb on every vector and on generated streams); fuzzing of the REGISTER and completion paths and both codec adapters under sanitizers (clang libFuzzer, already a listed tool), with a fixed iteration budget recorded | no crash or leak; corpus kept local | Medium |
| C2j | Host integration and regression: existing workloads (navigation, scroll, downloads, masks, palette); the measurements below on the reference sites and the triage pages; BENCHMARKS entry | the acceptance criteria below | Medium; docs Low |

Low effort applies to vendoring mechanics, regenerating existing vectors, documentation and
log formatting.

### Measurements and acceptance criteria (host in C2; P233 in D/E)

- **Memory.** At every allocation, U + L ≤ A and W ≤ W_max (assertions in the host builds);
  heap live 0 and GDI 0 at exit; the peak is recorded per page.
- **Compression.** Per image: codec, encoded and decoded sizes, ratio, encode ms. Per page: the
  image wire bytes compared with 0.3 RAW on the reference sites and the triage pages (NVIDIA,
  G1, Microsoft). The provisional goal is at least 3× fewer image bytes overall. It is reported,
  not enforced.
- **Decoding latency.** ms per megapixel for each codec on the host. P233 figures come in D.
- **Repaint and scroll.** Steady-state repaint with resident images within 10 % of the 0.3
  repaint on the same page. A scripted scroll down and up over a page whose decoded total fits
  L1 performs zero decodes on the second pass.
- **Cache reuse.** L1 hits, misses, evictions and decodes per paint are logged. Decodes per
  paint never exceed the number of distinct non-resident visible images.
- **Failures.** Every placeholder reason is produced by a test: server-side through the planner
  and synthetic server, client-side through forced failures. A FAILED image is decoded at most
  once per session, and a memory failure at most once per generation.

## 11. Server compression policy

For each image crop, in the session format F, with decoded size S:

1. **Masks:** DEFLATE at level 9. RAW if the DEFLATE form is not at least 10 % smaller.
2. **Pixel images:**
   - L = DEFLATE (level 6) of the exact F bytes.
   - If JPEG is enabled and the width is at most 4096, J = JPEG at quality q(S): 85 up to 64 KiB;
     70 up to 256 KiB; 50 up to 512 KiB; 30 up to 1 MiB; 18 above (configurable 15–20). The
     subsampling is 4:2:0, baseline. S is the decoded size in the session format, so a PAL8
     session gets the higher quality steps for the same pixel count.
   - Choose L if L ≤ 2 × J, since lossless is preferred where it costs at most twice the JPEG.
     Otherwise choose J. If the choice does not fit the budget but the other one does, take
     the other one.
   - RAW if the chosen form is not at least 10 % smaller than S, or if no codec is enabled.
   - PAL8 sessions: JPEG output is mapped without dithering (§C.5), so the factor becomes 4
     (choose L if L ≤ 4 × J).
3. **Budget planner** (per document, top to bottom, in the order of the existing
   `bitmaps.py`):
   - drop every image whose `decoded_cost` exceeds `max_decoded`, or whose smallest encoded
     form exceeds `max_encoded`: TOO_LARGE;
   - then accept images in order while U + encoded ≤ A − max(R, D ∪ this image); otherwise
     CACHE_FULL;
   - identical crops share one image, as today;
   - images of earlier documents not referred to by this one are freed least-recently-used
     first, before any CACHE_FULL is decided.

JPEG quality bounds neither the encoded size nor the decoded memory. The decoded cost depends
only on the dimensions and the format, so it is the decoded cost that the budget uses, and the
encoded sizes are recorded, not predicted. Passthrough of original JPEG files is not done
(D-120 allows it only with established equivalence).

**Formats:**
- RGB555 stays the Win32 session format.
- PAL8 sessions convert on the server for RAW and DEFLATE (nearest palette entry, unchanged),
  and on the client for JPEG (§C.5).
- Masks are never JPEG.

## 12. Open decisions for the user

- **U1.** Accept the IJG licence (BSD-like with an acknowledgement clause; not OSI-approved; free
  software) for incorporated code under AGENTS.md's "well-known permissive, FSF-free" clause.
  Alternative: libjpeg-turbo (IJG + BSD-3 + Zlib), which carries the same IJG terms for its
  libjpeg parts.
- **U2.** Vendor the decoder subsets into `third_party/`, or fetch them at build time with
  pinned hashes. Vendoring is recommended: offline builds, and reviewed sources.
- **U3.** The budget constants: H = max(2 MiB, P/16), R = A/6, max_decoded = 15A/16 capped at
  16 MiB, a floor of 512 KiB, and the profile thresholds 12 / 24 MiB.
- **U4.** Manual overrides only lower the limits (recommended), or may also raise them up to a
  hard bound.
- **U5.** Synchronous decoding in the paint pre-pass is accepted for C2, with incremental decoding
  deferred until P233 measurements show a need.
- **U6.** The JPEG profile is limited to width ≤ 4096 and 4:4:4 / 4:2:2 / 4:2:0 / grey, with no
  restart markers.
- **U7.** The selection factor of lossless over JPEG: 2, or 4 for PAL8.
