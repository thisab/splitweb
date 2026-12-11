# C2d: codec integration (architecture review and implementation plan)

Status: **accepted 2026-12-09** with the scope correction and decisions of §0;
implemented in steps d1–d6 (results in §11); **formally accepted 2026-12-09**, including the
focused review (`bf4e5e4`, `b52e2b3`). Decision record: D-133.
Inputs: PROTOCOL.md §4.3–§4.7, §9.4, §10.5;
`docs/IMAGES.md` §2–§5, §8, §10; D-129, D-131, D-132; the vendored subsets in
`third_party/` (C2c); libsplitweb as of `7c27270`.

C2d adds the codec adapters and their standalone tests. The image store and L1 cache come in
C2e, and the Win32 integration in C2f. C2d also adds decoding at completion in checker mode
only, so that the eight vectors whose expected output depends on decoding (62, 63, 64, 71,
72, 77, 78, 79) are compared in full.

Contents:
1. Findings of the review
2. Architecture
3. Memory accounting and costs
4. Error handling
5. Portability
6. Validation
7. Licensing and notices
8. Files and interfaces
9. Implementation checkpoints
10. Open issues for review

## 0. Review outcome (2026-12-09)

- **Platform scope.** The production target is Win32 on Windows 95/98: 32-bit flat memory
  model, 486/387 baseline. The portable C89 design, explicit accounting, fixed-width types,
  optional codecs (`SW_NO_CODECS`) and big-endian compatibility stay. 16-bit segmented
  targets are not a supported production target: their codec compilation is not part of
  C2d acceptance, and no segment abstractions, 64 KiB allocation limits or segment rules
  are imposed on the Win32 implementation. The 16-bit libsplitweb compiles keep working where
  that is straightforward (built with `SW_NO_CODECS`); the C2c 16-bit compiles of the codec
  subsets are historical portability evidence only. A future DOS client is a separate line
  of work (possibly serial transport, another memory model, other codecs, a separate
  executable, an adapted or independent protocol); no commitment is made for it here.
- **I4 approved.** A test-only SHA-256 (FIPS 180-4) under `libsplitweb/tests/` only:
  fixed-width types, incremental interface, published known-answer tests including
  block-boundary lengths; verified absent from the library and the clients. This exception
  does not authorize any use for transport security.
- **I1 approved.** A PAL8 index at or above the palette count in decoded DEFLATE data makes
  decoding fail in production clients (FAILED, `DECODE_FAILED`), never clamped. Checker
  diagnostics stay as they are; RGB555 bit 15 and padding stay ignored by receivers.
  Normative clarification recorded for C2e (PROTOCOL.md §4.5); no wire change.
- **I2 approved.** The server never produces JPEG images taller than 65 500 rows; it uses
  DEFLATE or RAW instead. Recorded for C2g as an implementation compatibility restriction,
  not a protocol dimension limit. libjpeg is not modified.
- **I3, I5, I6** as proposed. W caps stay 48 KiB (DEFLATE) and 384 KiB (JPEG) until a
  separate decision based on measurements.
- **Precautions.** JPEG recovery state lives in a caller-owned context, and `setjmp` is
  done in one small helper; cleanup is verified after failures at every initialization and
  decoding stage; header dimensions and component constraints are checked before
  `jpeg_start_decompress`, with the output-geometry check kept; requested sizes, charged
  sizes, stack and decoded storage are reported separately; the PAL8 table reproduces the
  §4.7 rule exactly, ties included.

## 1. Findings of the review

| # | Finding | Consequence for the plan |
|---|---|---|
| F1 | All eight pending vectors depend on **DEFLATE** decoding only. The refclient never decodes JPEG: it checks only the structure (`refclient/splitweb/protocol.py`, `complete`). | Exact vector equivalence covers DEFLATE. JPEG is validated by a corpus against Pillow (§6.3). |
| F2 | The expected text prints `decoded: N bytes sha256=…` for every decoded DEFLATE image. | The C description tool needs SHA-256 (open issue I4). |
| F3 | After decoding, the reference runs the §4.2 pixel checks on the decoded form (vector 64 image 7: RGB555 bit 15). In libsplitweb those checks run only on RAW data as it arrives. | The pixel checks become a row checker that RAW and decoded DEFLATE share. Behaviour in a client that decodes at paint time: open issue I1. |
| F4 | The reference's failure reasons follow a fixed order: invalid data or Adler-32 mismatch, then output overrun, then truncation, then bytes after the end, then short output. PROTOCOL.md §4.5 gives the conditions without an order. | The C adapter uses the same order. The protocol outcome (FAILED, DECODE_FAILED) does not depend on the order (I3). |
| F5 | libjpeg 9f interprets APP0 (JFIF) and APP14 (Adobe). An unknown JFIF major version raises the **warning** `JWRN_JFIF_MAJOR`, which §4.6.2 turns into a decoding failure. Without JFIF or Adobe markers, libjpeg guesses the colour space from the component ids: `R G B` gives RGB, `1 34 35` gives BG_YCC. | Every APPn and COM gets the adapter's own skipping marker processor (`jpeg_set_marker_processor`). After `jpeg_read_header` the adapter sets `jpeg_color_space` explicitly (YCbCr for Nf = 3, grey for Nf = 1) and `color_transform = JCT_NONE` (PROTOCOL.md §4.6.1, rule 2). |
| F6 | `jmemmgr.c` reads the environment variable `JPEGMEM` unless `NO_GETENV` is defined. | `NO_GETENV` is defined in `jconfig.h` (a configuration header). The project jmemsys enforces W in any case. |
| F7 | `JPEG_MAX_DIMENSION` is 65500, set in `jmorecfg.h` (an upstream file, not overridable). The protocol allows JPEG heights up to 65535 (widths are capped at 4096). | A protocol-valid JPEG of height 65501–65535 fails to decode (I2). |
| F8 | `MAX_ALLOC_CHUNK` defaults to 10⁹. It would matter only on 16-bit models. | Not changed (§0: no 16-bit codec target). |
| F9 | Only three files of the subsets reach outside the library. `jmemnobs.c` calls `malloc`. `jerror.c` holds the default `error_exit` (`exit`) and `output_message` (`fprintf`). `jdatasrc.c` holds the stdio source and `jpeg_mem_src`, which inserts a fake EOI. With `Z_SOLO`, zlib has no default allocator and no I/O. Nothing writes to disk except a backing store, which only jmemsys can open. | These three files stay vendored but are **not built**. The adapter fills the error manager itself (no `jpeg_std_error`) and supplies its own source manager. After this, no codec code can call `malloc`, `exit`, stdio or `getenv`. The link map is checked (§6.6). |
| F10 | `zfree` receives no size, but the counted allocator (`sw_allocator.free`) needs one. inflate makes exactly two allocations: its state and a 2^15-byte window. | The zlib adapter records `{pointer, size}` in a 4-entry table in its context. Any further allocation is refused (it never happens). No per-block header is added. |
| F11 | libsplitweb compiles with `-Wextra -Werror`. The libjpeg subset has upstream warnings (C2c). | Third-party objects use their own flags: C89, pedantic, warnings shown, no `-Werror`. |
| F12 | zlib's `avail_in` and `avail_out` are `uInt`. | Each inflate call gets at most `UINT_MAX` bytes of input and output: a type check, with no segment rule (§0). |
| F13 | With output split across calls, zlib copies each piece of output into its 32 KiB window: about one extra `memcpy` of the decoded size. This costs CPU, not memory. | It is measured in C2d (§6.5). |

## 2. Architecture

### 2.1 Layers

```
platform (C2f)       decoded copy storage (L1 block or DIB), W allocator, palette
   │
image store (C2e)    L1/LRU, pins, accounting U/L/W, FAILED/nomem state
   │
sw_image_decode()    C2d: one synchronous decode of one image; the codec adapters
   ├── sw_inflate    zlib 1.3.2 inflate (Z_SOLO), output into the destination rows
   └── sw_jpeg       libjpeg 9f, jmemsys, error and source managers, the §4.7 conversion
```

`sw_image_decode` is a pure function of its request. It keeps no global or static writable
state, and it never touches the session. Callers:
- the session in checker mode, at completion (DEFLATE only, §2.6);
- the image store, in the paint pre-pass (C2e).

### 2.2 Request and result (public, `splitweb.h`)

```c
typedef sw_u8 *(*sw_row_fn)(void *user, sw_u16 y);   /* top-down row y: stride bytes */

typedef struct sw_decode_req {
    const sw_image_info *info;   /* id, width, height, format, codec, stride, sizes */
    sw_read_fn read;             /* encoded spans, as the completion checks use */
    void *read_user;
    sw_row_fn row;               /* destination rows of the decoded form */
    void *row_user;
    const sw_allocator *ws;      /* the W account (counted, capped) */
    const sw_u8 *palette;        /* r,g,b x palette_n: JPEG to PAL8 only */
    sw_u16 palette_n;
} sw_decode_req;

typedef struct sw_decode_result {
    sw_u8 status;    /* SW_DEC_OK, SW_DEC_FAILED, SW_DEC_NOMEM, SW_DEC_UNSUPPORTED */
    sw_u8 reason;    /* SW_DR_*: why it failed (diagnostic) */
    sw_u16 detail;   /* libjpeg msg_code, or 0 */
    sw_u32 produced; /* DEFLATE: output bytes before the failure */
} sw_decode_result;

int sw_image_decode(const sw_decode_req *req, sw_decode_result *res);
```

Reasons:
- DEFLATE: `INVALID`, `ADLER`, `OVERRUN`, `TRUNCATED`, `TRAILING`, `SHORT`;
- JPEG: `JPEG_ERROR`, `JPEG_WARNING`, `GEOMETRY`;
- both: `UNREADABLE` (the sink returned no data; FAILED, as in D-131).

The protocol consequences depend on `status` alone.

**Destination contract.**
- `row(y)` returns a pointer to `stride` writable bytes for rows `0 … height − 1`, numbered
  top-down. It never returns NULL: the caller allocated the whole copy before calling.
- On Win32 the row is `height − 1 − y` of the bottom-up DIB (`IMAGES.md` §8.2).
- The decoder writes only through `row`, and only within `stride` bytes.
- For DEFLATE it writes the decoded form exactly, padding included. For JPEG it writes the
  pixels and sets the padding to 0.

### 2.3 DEFLATE adapter

1. Initialization.
   - `z_stream` lives in the adapter context, on the caller's stack.
   - `zalloc` and `zfree` are the adapter's hooks. `opaque` points to the context.
   - The call is `inflateInit2(&z, 15)`. With `Z_SOLO`, missing hooks would give
     `Z_STREAM_ERROR`; they are always set.
2. `zalloc(items, size)`.
   - The product is computed in `sw_u32` with an overflow check, and refused if it does not
     fit `sw_size`.
   - The bytes are charged to W through `ws->alloc` and recorded in the 4-entry table. A
     refusal sets `ctx->nomem` and returns `Z_NULL`.
3. `zfree(p)`: looks up the size in the table and calls `ws->free(p, size)`.
4. Input.
   - Spans come from `read(offset)`, with no copy, each clamped to `UINT_MAX` bytes (the
     `uInt` range).
   - `next_in` points into the sink's storage.
5. Output.
   - Row by row: `next_out = row(y)`, `avail_out = stride` (a row wider than `UINT_MAX` is
     fed in pieces, F12).
   - The decompressor never has more output space than the rest of the decoded form, as
     PROTOCOL.md §4.5 requires.
6. Overrun probe. When all rows are full and the stream has not ended, inflate gets a single
   1-byte probe in the adapter context as its only output space.
   - If a byte is produced, the result is OVERRUN.
   - The probe is never part of the decoded copy, so nothing is written past it.
7. Classification, in the reference's order (F4):
   - `Z_DATA_ERROR` whose message is zlib 1.3.2's `"incorrect data check"` gives ADLER; any
     other data error gives INVALID;
   - output beyond the decoded size gives OVERRUN;
   - input exhausted before `Z_STREAM_END` gives TRUNCATED;
   - `Z_STREAM_END` with input remaining (`avail_in > 0`, or further spans) gives TRAILING;
   - `total_out < decoded_size` gives SHORT;
   - `Z_MEM_ERROR`, or `ctx->nomem`, gives NOMEM;
   - `Z_NEED_DICT` gives INVALID (FDICT is refused at completion, so this is defensive only).
8. Exit: `inflateEnd` on every path. W returns to its value at entry; host builds assert it.

### 2.4 JPEG adapter

1. The context holds:
   - `jpeg_decompress_struct`;
   - the error manager, filled field by field (no `jpeg_std_error`, F9);
   - the source manager;
   - `jmp_buf`;
   - the nomem flag;
   - the W allocator;
   - the row buffer pointer and the PAL8 table pointers.

   `cinfo.client_data` points to the context. All state that must survive a `longjmp` lives
   in the context, never in non-volatile locals (C89 §7.6.2.1).
2. Error manager.
   - `error_exit` records `msg_code` and calls `longjmp`.
   - `emit_message(level)` with level −1 (a warning) records the code and calls `longjmp`
     immediately. The first warning fails the decode (§4.6.2).
   - Trace levels (0 and above) are ignored.
   - `output_message`, `format_message` and `reset_error_mgr` are no-ops.
   - The message tables are NULL, since only codes are kept.
3. `setjmp` comes before `jpeg_create_decompress`, which can already call `error_exit`.
4. Source manager.
   - `init_source` is a no-op.
   - `fill_input_buffer` gives the next span from `read`. At `encoded_size` it raises an error
     instead of inserting a fake EOI (`IMAGES.md` §8.2).
   - `skip_input_data` advances across spans and raises an error past the end.
   - `resync_to_restart` raises an error. Restart markers never pass the structure walk.
   - `term_source` is a no-op.
5. Marker processors: APP0–APP15 and COM get a processor that reads the length and skips
   the segment without interpreting it (F5).
6. After `jpeg_read_header`:
   - `jpeg_color_space` is YCbCr (Nf = 3) or GRAYSCALE (Nf = 1);
   - `color_transform = JCT_NONE`;
   - `out_color_space = JCS_RGB`, `dct_method = JDCT_ISLOW`;
   - `quantize_colors = FALSE`, `buffered_image = FALSE`;
   - `scale_num` and `scale_denom` are not set: the library default 1:1 applies (editorial
     correction, 2026-12-11).

   Fancy upsampling keeps the library default. Its effect on accuracy is measured (§6.3).
7. After `jpeg_start_decompress`, the adapter requires `output_width = width`,
   `output_height = height` and `output_components = 3`. Anything else gives GEOMETRY, a
   defensive check that the structure walk makes unreachable.
8. Scanlines.
   - One RGB888 row buffer of `3 × width` bytes (≤ 12 288) comes from W.
   - Each `jpeg_read_scanlines(…, 1)` is converted by §4.7 directly into `row(y)`.
   - The conversion writes bytes explicitly, never a 16-bit store, so it is
     endian-independent.
   - For PAL8, the 32 768-entry index table and its 4 KiB "filled" bitset come from W. They
     are filled on demand by the nearest-entry rule of §4.7 (ties go to the lowest index).
9. `jpeg_finish_decompress` must reach EOI with no warning. `JWRN_EXTRANEOUS_DATA` and
   similar warnings fail the decode (§4.6.2).
10. Exit, normal or by `longjmp`: `jpeg_destroy_decompress`, which frees every pool through
    jmemsys, then the row buffer and the PAL8 table. W returns to its value at entry.

### 2.5 Project jmemsys (`libsplitweb/src/sw_jmem.c`, MIT)

This file replaces `jmemnobs.c` in the build. It implements the jmemsys.h interface:

| Function | Behaviour |
|---|---|
| `jpeg_get_small`, `jpeg_get_large` | charge W through the context's `ws->alloc`; on refusal set `ctx->nomem` and return NULL, so jmemmgr raises `JERR_OUT_OF_MEMORY` |
| `jpeg_free_small`, `jpeg_free_large` | `ws->free(p, size)`; libjpeg passes the size |
| `jpeg_mem_available` | the remaining W (cap − live), never more than `max_bytes_needed` |
| `jpeg_open_backing_store` | sets `ctx->nomem` and raises `JERR_NO_BACKING_STORE`. No file is ever opened. |
| `jpeg_mem_init` | returns the W cap; `jpeg_mem_term` does nothing |

The context is reached through `cinfo->client_data`, so there are no globals. The file is
project code and lives outside `third_party/`. The vendored files stay unchanged.

### 2.6 Session, checker mode only

New session parameters (both default to off, so client behaviour is unchanged):
- `decode_at_completion`;
- a destination provider `{begin(info) → row fn or NULL, end(ok)}`;
- a W cap.

Behaviour:
- When `decode_at_completion` is set, a DEFLATE image that passes its header check is decoded
  at once into the provider's storage.
- JPEG is not decoded at completion, as in the reference (F1).
- Then:
  - success: an info problem `SW_P_IMAGE_DECODED` (id, size), and the pixel checks of §4.2
    run on the decoded rows through the shared row checker (F3);
  - failure: `SW_P_DEFLATE_DECODE` (id, reason, produced, decoded_size), at the severity
    that reports without stopping, and the image becomes FAILED;
  - NOMEM: the checker's own resource line, as the checker sink already does.
- describe prints the lines in the reference's wording and order.
- The SHA-256 of the decoded form is computed by the description tool (tests), never by the
  library.

Client-mode session calls (mark FAILED, queue `DECODE_FAILED` or `DECODE_NO_MEMORY`, record
`nomem_released`) belong to the image store in C2e, which owns those states.

## 3. Memory accounting and costs

### 3.1 Accounts

| Account | Holds | Charged by | Bound | Owner |
|---|---|---|---|---|
| U (L2) | encoded forms | `sink.create` at registration | A − R (refusal) | session, unchanged |
| L (L1) | decoded copies | the caller, **before** calling `sw_image_decode` | L ≤ A − U | image store (C2e); in C2d the test harness |
| W | everything the codecs and the adapter allocate | `ws->alloc`, before each allocation | W_max, independent of image size | one `sw_mem` per decode, `limit = W_max` |

- W reuses `sw_mem` and its charge rule (granule, overhead, limit checked before calling the
  base allocator).
- The static `mem_alloc` and `mem_free` of `sw_session.c` move to `sw_util.c` as
  `sw_mem_init` and `sw_mem_allocator`. Session behaviour stays identical.
- No codec allocation bypasses W:
  - zlib has no default allocator (`Z_SOLO`);
  - libjpeg allocates only through jmemsys;
  - the adapter's own buffers come from W.
- No path uses disk (F9, §2.5).
- `decode_reserve` (R) is the server's guarantee that a decoded copy fits. It does not bound
  W, which lies outside A (PROTOCOL.md §10.5). R and W are not merged.

### 3.2 Expected costs (estimates; C2d measures and reports them)

| Item | Kind | Estimate | Basis |
|---|---|---|---|
| inflate state | W | ≈ 7 KiB (32-bit) | `struct inflate_state`: codes[1444] and lens/work |
| inflate window | W | 32 KiB | 2^15, set by `inflateInit2(15)`, independent of CINFO |
| **DEFLATE total** | W | **≈ 40 KiB**, under the 48 KiB of `IMAGES.md` §4.1 | |
| libjpeg pools, 4:2:0 | W | ≈ 48 × width + 32 KiB (≈ 224 KiB at 4096) | `IMAGES.md` §8.3 item 3; pool slop 1600 and 16 000 bytes |
| RGB888 row buffer | W | 3 × width (≤ 12 KiB) | |
| PAL8 table and bitset | W | 36 KiB, PAL8 sessions only | 32 768 + 4096 bytes |
| **JPEG total, width 4096, PAL8** | W | **≈ 272 KiB**, under the 384 KiB W_max | to be measured |
| adapter context, `jmp_buf`, IDCT locals | stack | < 2 KiB plus library frames | measured with `make measure` |
| code and constant tables | persistent | +70–110 KiB of executable | `IMAGES.md` §8.3 item 2; measured on the Watcom link |
| writable static data | persistent | 0 | no globals (zlib built without BUILDFIXED) |
| decoded copy | L | `decoded_cost` | allocated by the caller, never by the adapter |

- Nothing persists between decodes. The PAL8 table is rebuilt for each decode, as
  `IMAGES.md` §2 requires: the workspace is freed on every exit.
- No full-size intermediate image exists:
  - encoded input is read in place;
  - DEFLATE writes into the destination rows;
  - JPEG goes through one row.
- The only copy proportional to the image is zlib's internal window update, which costs CPU,
  not memory (F13).

## 4. Error handling

| Condition | `status` | Image state (C2e) | Report | Memory |
|---|---|---|---|---|
| invalid data, Adler-32, overrun, truncation, trailing bytes, short output; any libjpeg error or warning; GEOMETRY; UNREADABLE | FAILED | FAILED, sticky | `DECODE_FAILED`, once | W back to entry; the caller frees the partial copy at once (`IMAGES.md` §2) |
| W cap reached, or the base allocator refused (zalloc, jmemsys, row buffer, PAL8 table); a jmemmgr chunk limit; a backing store request | NOMEM | stays AVAILABLE; `nomem_released` recorded; the §4.8 retry rule | `DECODE_NO_MEMORY`, at most once per image per revision | as above |
| invalid request (NULL hooks, unknown codec, RAW) | UNSUPPORTED, or an `SW_E_PARAM` return | none: a caller error | host assert | nothing allocated |
| a build without codecs (§5.3) | UNSUPPORTED | the client does not advertise features 11 and 12 | none | none |

Rules:
- **Memory is checked first.** A decode that ends with `ctx->nomem` set is NOMEM, whatever
  libjpeg reported. A memory shortage never makes an image FAILED, since FAILED is sticky
  and memory is not data (PROTOCOL.md §10.5; `IMAGES.md` §9).
- No path calls `exit`, `abort` or `assert` on data. Host-build asserts check only the
  adapter's own invariants: W returns to its value at entry, and there are no pins outside a
  paint (C2e).
- Recovery is local. One decode's failure leaves other images, documents and the stream
  untouched. The adapter holds no state after it returns.

## 5. Portability

### 5.1 Targets

| Target | Compile | Runtime evidence in C2d | Status |
|---|---|---|---|
| GCC and Clang, C89 pedantic, x86-64 host | yes | full tests, ASan, UBSan | mandatory |
| s390x (big-endian), qemu-user | yes | full tests (`make s390x-run`), emulated | mandatory |
| OpenWatcom wcc386, flat 32-bit, 486/387 baseline | yes, and linked | **compile and link only**; `check_exe.py` checks the instructions. Running it needs Windows 95/98 hardware, at its own authorized checkpoint. | mandatory |
| OpenWatcom wcc, 16-bit (ms, mc, ml) | libsplitweb with `SW_NO_CODECS` | none | kept where straightforward; not a production target (§0) |

### 5.2 Rules

- **C89.**
  - No `long long`: zlib gets `z_off_t=long`.
  - No `//` comments, no mixed declarations.
  - `setjmp` is used only as the full expression of an `if` (C89 §7.6.1.1), inside one
    helper function whose caller owns the context (§0).
- **Integer widths.** Sizes are computed in `sw_u32` with checked multiplication
  (`sw_mul_u32`), then narrowed to `sw_size` with a check. zlib pieces stay within `uInt`.
  libjpeg's `JDIMENSION` is `unsigned int`.
- **Big-endian.** Neither codec depends on byte order. The adapter reads and writes bytes
  only (§2.4 step 8).
- **x87.** `JDCT_ISLOW` is integer. `jidctflt.c` is linked, because `jddctmgr.c` refers to it,
  but never called. `check_exe.py` confirms 486/387 only.
- **`setjmp`/`longjmp` in OpenWatcom** (`IMAGES.md` §8.3 item 7):
  - compile-time only in C2d;
  - runtime proof needs the Windows 95/98 test executable, later, under separate
    authorization.

### 5.3 Build configuration

- `SW_NO_CODECS` (default: undefined) leaves the adapters and the third-party objects out.
  `sw_image_decode` then returns UNSUPPORTED.
- The 16-bit libsplitweb compiles use it, so they keep working. No 16-bit codec support is
  attempted (§0).
- Third-party objects are built by the libsplitweb and client makefiles with these
  definitions:
  - zlib: `NO_GZIP Z_SOLO z_off_t=long`;
  - libjpeg: none beyond `jconfig.h`.
- The sources built:
  - zlib: the 5 vendored sources;
  - libjpeg: 23 of the vendored sources, leaving out `jmemnobs.c`, `jerror.c` and
    `jdatasrc.c` (F9);
  - the project's `sw_jmem.c`.

## 6. Validation

### 6.1 Vectors (exact)

- `gen_vectors.py` stops substituting the no-decode description, and the "awaiting codec"
  list becomes empty. This removes a temporary accommodation and adds none.
- The reference-only filter (`reference_only.py`) is unchanged: 52 (1 line), 73 (1), 78 (2).
- All 81 vectors must match their `.txt` byte for byte, including vectors 62, 63, 64, 71,
  72, 77, 78 and 79, with their SHA-256 lines.
- No `.txt` changes. A mismatch caused by a genuine specification ambiguity is reported, not
  normalized.

### 6.2 Adapter unit tests (`tests/test_codec.c`)

| Area | Cases |
|---|---|
| valid images | DEFLATE: every pixel format, MASK1 and MASK2, stride padding, 1×1, rows wider than 64 KiB. JPEG: Nf 1 and 3; 4:4:4, 4:2:2, 4:2:0; widths 1, 7, 8, 9, 4096; heights 1 and odd; each session format including PAL8 |
| fragmented input | the same image read with spans of 1 byte, random sizes and whole: identical output and status |
| truncated and malformed | DEFLATE: each reason of §2.3, including the probe case (overrun by exactly 1 byte) and a stored block ending exactly at `decoded_size`. JPEG (the walker bypassed for defence in depth): entropy data cut short, a bad Huffman code, extraneous bytes before EOI, a read past the end, an APP0 with JFIF version 9.99 (must decode: F5), component ids `R G B` and `1 34 35` (must decode as YCbCr) |
| dimensions | a request whose width or height differs from the SOF: GEOMETRY; mismatched `decoded_size` or stride: a parameter error before any allocation |
| excessive output | DEFLATE streams that expand past `decoded_size` by 1 byte and by megabytes: OVERRUN, the output stops at the last row, and a guard band after the copy is unchanged |
| allocation failure | for each image, a fault injected at the k-th W allocation for every k up to the count of a successful decode (`testalloc.c`): always NOMEM, never FAILED; W live back to the entry value; no leak |
| W exhaustion | caps from 0 up to the measured need: NOMEM below the threshold, OK at it; the thresholds are reported (§6.5) |
| cleanup after partial decode | failures at the first, middle and last row: W back to entry; the destination is written only within the copy |
| repetition | 1000 decodes alternating success, data failure and memory failure: W peak constant, live 0, `sw_mem` blocks back to the start value |
| conversion (§4.7) | exhaustive over 2^15 reduced colours for RGB555 and RGB565, and PAL8 against a brute-force reference including ties; RGB888 byte order |

### 6.3 JPEG accuracy against the reference decoder

A host tool, `tests/sw_jpegdec.c`, decodes a JPEG to RGB888 before the §4.7 conversion.
`tests/jpeg_tolerance.py` (Pillow 13, which uses libjpeg-turbo) then compares the result with
Pillow's decode of a Pillow-encoded corpus:
- qualities 15–85 in the server's steps;
- subsampling 4:4:4, 4:2:2 and 4:2:0;
- greyscale;
- widths 1–4096;
- photographic, flat and text-like content.

It reports E_max, E_p999 and E_mean (PROTOCOL.md §4.6.4) for each image and in total. The
initial targets apply: E_p999 ≤ 8 and E_mean ≤ 1.0. A miss is reported; bounds are not
relaxed (§4.6.4). The corpus is generated by a script and not committed. A small fixed
subset with known output hashes is embedded in the unit tests as a regression check.

### 6.4 Existing suites

`make test`, `clang`, `sanitize` (ASan and UBSan), `differential` (refclient against
libsplitweb on vectors and mutated streams, now with DEFLATE decoding on both sides, and no
new normalization), `s390x-run`, `memory`, `watcom` (32-bit link; 16-bit compiles without
codecs, not an acceptance criterion), refclient tests, `vecasm --check`, `client-win32 make check` (still v03).
Fuzzing of the adapters is C2i. A short smoke run of the existing fuzzer is enough here.

### 6.5 Measurements (`IMAGES.md` §8.3 items 1–4 and 7)

C2d measures and reports:
- the Watcom build and the instruction check;
- the executable growth of `sw_test.exe` and an estimate for the client;
- W per corpus image (DEFLATE; JPEG by width and subsampling; PAL8), with a fitted formula;
  W_max is then proposed from these numbers;
- the accuracy figures;
- host decode times, for reference only, without hardware;
- the cost of zlib's window copy (F13);
- stack depth.

### 6.6 Acceptance criteria

1. All 81 vectors exact, with no awaiting list. Filter and expected outputs unchanged.
2. Every suite of §6.4 passes. Sanitizers report nothing. W is back to 0 after every test.
3. Every injected allocation failure gives NOMEM with no leak and no FAILED.
4. Accuracy within the initial targets, or a report of the miss.
5. Watcom: links; `check_exe.py` reports 486/387 only. The link map shows no `malloc`,
   `exit`, `getenv`, `fopen` or `fprintf` reached from the codec objects (F9).
6. No vendored file changed (`make -C third_party verify`). `jconfig.h` changes recorded in
   PROVENANCE.
7. The measurement report is in `docs/BENCHMARKS.md` or the C2d notes, with estimates and
   measurements kept apart.

## 7. Licensing and notices

| Where | What | When |
|---|---|---|
| `third_party/*/PROVENANCE`, licence files | unchanged (C2c); `jconfig.h` additions recorded | C2d |
| Client documentation (`client-win32/README.md`, the user help text) | "This software is based in part on the work of the Independent JPEG Group." and "zlib … © Jean-loup Gailly and Mark Adler" with the Zlib licence reference | when the client links the codecs (C2f) |
| Help, About (`client-win32`) | the IJG sentence and the zlib notice line, next to the OWPL notice; `check_exe.py` extended to find them | C2f |
| Release package `NOTICE.TXT` | the zlib licence and copyright notice; the IJG README "LEGAL ISSUES" text with the acknowledgement (`docs/RELEASING.md` §4, already listed) | first release with codecs |
| Release notes | Zlib and IJG in the Licenses section (`docs/RELEASING.md` §5, already listed) | same |
| `THIRD_PARTY.md` | "Not linked yet" changes to "linked into libsplitweb and the client" | the commit that links them (C2d for libsplitweb tests, C2f for the client) |

## 8. Files and interfaces

| File | Change |
|---|---|
| `libsplitweb/include/splitweb.h` | `sw_decode_req`, `sw_decode_result`, `SW_DEC_*`, `SW_DR_*`, `sw_image_decode`; `sw_mem_init` and `sw_mem_allocator`; session parameters for checker decoding; problem codes `SW_P_IMAGE_DECODED` and `SW_P_DEFLATE_DECODE` |
| `libsplitweb/src/sw_codec.c` (new) | dispatch, request checks, §4.7 conversion, PAL8 table |
| `libsplitweb/src/sw_inflate.c` (new) | zlib adapter |
| `libsplitweb/src/sw_jpeg.c` (new) | libjpeg adapter: error, source and marker managers |
| `libsplitweb/src/sw_jmem.c` (new) | jmemsys for libjpeg (replaces `jmemnobs.c` in the build) |
| `libsplitweb/src/sw_util.c`, `sw_session.c` | `sw_mem` helpers moved; the shared row pixel checker; checker decoding at completion |
| `libsplitweb/Makefile` | third-party objects with their own flags; every target; `SW_NO_CODECS` for ms |
| `libsplitweb/tests/` | `test_codec.c`, `sw_jpegdec.c`, `jpeg_tolerance.py`, `sha256.c` (pending I4), describe lines, `gen_vectors.py` (awaiting list removed) |
| `third_party/libjpeg/jconfig.h`, `PROVENANCE` | `NO_GETENV`; the excluded-from-build list |
| `THIRD_PARTY.md`, `docs/IMAGES.md`, `docs/DECISIONS.md` | status, measurements, D-133 |

Not touched: PROTOCOL.md, `protocol/vectors/` (`.vec`, `.bin`, `.txt`), resource limits,
the servers, `client-win32` (still on v03), `libsplitweb/v03`, `refclient`. The last could
change only if I1 or I3 led to an approved clarification.

## 9. Implementation checkpoints

Each step ends with its tests passing and a local commit.

| Step | Content | Done when |
|---|---|---|
| d1 | Build: third-party objects in the libsplitweb makefile; `SW_NO_CODECS`; `jconfig.h` (`NO_GETENV`); `sw_mem` helpers moved | all existing suites unchanged; Watcom 32-bit compile and link |
| d2 | DEFLATE adapter and its unit tests | §6.2 DEFLATE rows; fault injection; s390x |
| d3 | Checker decoding at completion, the shared row checker, describe lines, SHA-256 (after I4), `gen_vectors.py` | 81/81 exact; differential with no new normalization |
| d4 | JPEG adapter, jmemsys, the §4.7 conversion and PAL8 | §6.2 JPEG rows; fault injection; conversion tests |
| d5 | Accuracy corpus and tool, measurements, Watcom link and `check_exe`, map check | §6.6 items 4–7; report |
| d6 | Documentation: IMAGES.md §8.3 results, THIRD_PARTY status, BENCHMARKS, D-133 outcome | stop for review |

## 10. Open issues (resolved 2026-12-09, §0)

- **I1. Pixel rules on decoded DEFLATE in a client (specification).**
  - The checker reports RGB555 bit 15, non-zero padding and PAL8 indices at or above the
    palette count as violations (vector 64). This is kept.
  - A client decodes at paint time, long after the frames. It cannot answer with a frame
    violation then.
  - PROTOCOL.md §4.2 says padding and bit 15 MUST be ignored by the receiver, so a client
    can ignore them.
  - A PAL8 index out of range is not among the decoding checks of §4.5. Drawn as it is, it
    indexes beyond the colour table.
  - Recommendation: a client checks PAL8 indices while decoding (one pass per row). An index
    out of range is a decoding failure: FAILED and `DECODE_FAILED`. §4.5's "Checked at
    decoding" gains this case as a clarification. The wire is unchanged and so are the
    expected outputs, since the checker keeps its line.
  - Alternative: clamp silently. This needs a decision before C2e.
  - C2d implements only the checker behaviour and the row-check hook.
- **I2. JPEG heights 65 501–65 535.**
  - The protocol allows them. libjpeg 9f refuses them (`JPEG_MAX_DIMENSION`, an upstream
    file), so such an image ends FAILED.
  - Recommendation: a server rule (C2g, §11): no JPEG above height 65 500; such images go
    as DEFLATE or RAW. The client keeps the FAILED outcome. The rule is recorded in
    `IMAGES.md` §11 and needs no wire change.
  - Alternative: a protocol cap on JPEG height. That is a protocol change.
- **I3. Order of DEFLATE failure reasons.**
  - §4.5 lists the conditions without precedence. Only the diagnostic text depends on the
    order.
  - C2d follows the reference's order (F4).
  - If the differential finds an input where the two orders legitimately differ, it is
    reported, and nothing is normalized.
- **I4. SHA-256 in the C test tools.**
  - The expected `.txt` files contain SHA-256 digests (C2a). The self-contained C test
    (also run on Windows 98) must print them.
  - AGENTS.md forbids implementing cryptography before the security milestone. Here the
    hash serves as a content identifier in test output, not as a security mechanism.
  - Recommendation: a test-only SHA-256 written from FIPS 180-4 in `libsplitweb/tests/`,
    with the FIPS known-answer tests. It is never compiled into the library or the client,
    and never used for any security purpose.
  - Alternatives rejected: Python-side hashing of dumped output would normalize the
    comparison and break the self-contained test; a non-cryptographic checksum would change
    the expected outputs.
  - **This needs explicit approval before step d3.**
- **I5. JPEG decoding in the checker.**
  - The reference decodes only DEFLATE at completion, so no vector covers a JPEG decoding
    failure. C2d keeps that model and covers JPEG failures in the unit tests.
  - Adding Pillow-based JPEG decoding to the refclient, to describe JPEG failures in
    vectors, is not proposed. It would make the reference depend on a lossy third-party
    decoder.
- **I6. W_max.** The 384 and 48 KiB values stay until C2d measures W. Any change is proposed
  with the measurements and is not applied unilaterally, because it feeds A_safe.

## 11. Implementation results (d1–d6, 2026-12-09)

Commits: d1 `6605e8d`, d2 `f23acd5`, d3 `0bde8e4`, d4 `f4b1765`, d5 `e064d83`, d6 (this
section). Host measurements only; no hardware run (physical Windows 95/98 validation is
deferred, §0). Estimates (§3.2) and measurements are kept apart below.

### 11.1 Validation

| Target | Result |
|---|---|
| Vectors | 81/81 exact under the D-131 reference-only rules; the awaiting list and `decode=False` are removed; filter and expected outputs unchanged |
| `make test` (GCC C89), `clang`, `sanitize` (ASan, UBSan), `s390x-run` (big-endian, QEMU) | 262 962 passed, 0 failed on each |
| `differential` | 12 663/12 663 equal, in both modes |
| `memory`, refclient (77 tests), `vecasm --check` | pass |
| OpenWatcom 32-bit (`make watcom`) | compiles and links; `-wx -we` on libsplitweb's sources; the vendored objects keep their own warnings (W136 in `jdmarker.c`, `jdmaster.c`, `jquant2.c`) |
| `check_exe.py` on `sw_test.exe` | nothing beyond the 486 and 387 sets. Its client-only checks (Winsock list, notices) do not apply to the test executable |
| `make -C third_party verify` | every vendored file matches its upstream hash |
| SHA-256 placement (I4) | `tests/sha256.c` is in `TESTSUP` and the Watcom test link only; not in `LIB`, `OWLIB`, `sw_mem.exe` or the client build |

The unit tests cover:
- injected allocation failure at every attempt: always NOMEM, never FAILED, with W back to 0;
- caps at the peak (decodes) and at the peak − 1 (NOMEM);
- 1 000 DEFLATE and 999 JPEG repetitions alternating success, data failure and memory
  failure, with a constant peak;
- the §4.7 conversion over all 2^15 reduced colours, and PAL8 against a brute-force nearest
  rule with duplicated palette entries (ties to the lowest index);
- output hashes of the JPEG fixtures, identical on x86-64 and s390x.

### 11.2 Findings during implementation

1. **DEFLATE reason order (d3, adapter bug, fixed).** zlib can write the overrun probe
   byte and return `Z_DATA_ERROR` in the same call. The adapter reported OVERRUN where the
   reference reports INVALID. The error code now takes precedence over the probe; a
   regression fixture (`error_after_probe_byte`) covers it.
2. **Mask FAILED note (d3).** The C session lacked the reference's note "mask N is FAILED:
   nothing drawn" (vector 79). Added as `SW_P_MASK_FAILED`; the size check still follows.
3. **Checker layout (d3).** Decoding at completion runs on registrations whose stride or
   size does not match the format (the reference decodes them). The DEFLATE request now
   requires only `stride ≠ 0`, `decoded_size ≠ 0` and at most 65 536 rows. The checker
   computes the pixel layout itself, and checks pixels only when the layout holds.
4. **libjpeg signed shifts (d4; narrowed in the review, §11.6).** UBSan stops on every JPEG
   in `jdhuff.c` (`get_buffer << 8` on a signed `long`). libjpeg 9f left-shifts signed values
   by design. The sanitize build now silences only `shift-base`, and only in four named
   libjpeg functions. libsplitweb's sources keep every check, and vendored files are
   unchanged.
5. **Accuracy (d5): the initial targets are missed for subsampled chroma.** See §11.3. Not
   resolved here; for review.
6. **Executable growth (d5) above the estimate.** See §11.4.

### 11.3 JPEG accuracy against Pillow (libjpeg-turbo)

`make tolerance`: 768 images (qualities 15, 18, 30, 50, 70, 85; 4:4:4, 4:2:2, 4:2:0,
greyscale; widths 1–4 096, height 40; photographic, flat, text and checker content), all
decoded. Measures of PROTOCOL.md §4.6.4 on the R, G, B samples before §4.7:

| Class | E_max | E_p999 | E_mean | Targets (E_p999 ≤ 8, E_mean ≤ 1.0) |
|---|---|---|---|---|
| 4:4:4 | 1 | 0 | 0.000 | met |
| greyscale | 0 | 0 | 0.000 | met |
| 4:2:2 | 131 | 51 | 1.568 | missed |
| 4:2:0 | 158 | 58 | 2.599 | missed |
| 4:2:0, photographic content only | 59 | 28 | 1.944 | missed |
| all | 158 | 47 | 1.042 | missed |

- The difference is chroma upsampling. With fancy upsampling (the library default),
  libjpeg 9f scales chroma by the IDCT inside each block; libjpeg-turbo interpolates across
  blocks with a triangle filter.
- Images with constant chroma, or MCU interiors two pixels from the edges, give E_max ≤ 2.
  The luma alone, recomputed from R, G, B, gives E_mean ≤ 0.16 for every subsampling.
- With fancy upsampling off (replication; a scratch build, not committed), the error is
  larger: 4:2:0 E_mean 3.924, all 1.585. The adapter keeps the default.
- The bounds are not relaxed (§4.6.4). The review asked for a comparison against the original
  images (§11.3.1).

#### 11.3.1 Subsampling study against the original images (review, 2026-12-09)

`make jpeg-study` (`tests/jpeg_study.py`) uses four classes:
- photo: synthetic photographic content, 640 × 400. No real photograph is in the repository.
- text: a page screenshot from the Win32 client, 640 × 400.
- ui: a dialog screenshot, 396 × 269.
- flat: flat rectangles, 640 × 400.

Each class is encoded at qualities 18, 30, 50, 70 and 85, in 4:4:4, 4:2:2, 4:2:0 and
greyscale (Pillow encoder, baseline). Both decoders are measured against the original
uncompressed image. Greyscale is measured against the greyscale of the original. Host
times are for reference only. W is the charged peak (granule 8, overhead 8).

Selected rows, q50 (all 80 rows: run the target):

| Class, sub | Bytes | 9f vs original: E_mean / E_p999 / PSNR | Pillow vs original | 9f vs Pillow: E_max / E_p999 / E_mean | Host µs 9f / Pillow | W charged, RGB565 / PAL8 |
|---|---|---|---|---|---|---|
| photo 4:4:4 | 36 596 | 3.53 / 17 / 35.03 dB | 3.53 / 17 / 35.03 dB | 1 / 0 / 0.000 | 2 680 / 1 741 | 42 376 / 79 256 |
| photo 4:2:2 | 28 156 | 4.45 / 22 / 32.94 dB | 4.31 / 21 / 33.27 dB | 16 / 9 / 0.600 | 2 208 / 1 533 | 42 376 / 79 256 |
| photo 4:2:0 | 22 956 | 5.20 / 25 / 31.58 dB | 4.99 / 23 / 31.98 dB | 22 / 10 / 0.772 | 2 160 / 1 525 | 57 736 / 94 616 |
| photo grey | 16 425 | 1.83 / 8 / 40.80 dB | identical | 0 / 0 / 0.000 | 1 160 / 890 | 25 280 / 62 160 |
| text 4:4:4 | 45 421 | 3.32 / 64 / 29.25 dB | identical | 1 / 0 / 0.000 | 2 053 / 1 433 | 42 376 / 79 256 |
| text 4:2:0 | 40 879 | 3.54 / 74 / 28.69 dB | 3.54 / 75 / 28.70 dB | 46 / 9 / 0.129 | 2 245 / 1 451 | 57 736 / 94 616 |
| ui 4:2:0 | 14 859 | 3.87 / 63 / 28.56 dB | 3.85 / 63 / 28.72 dB | 55 / 26 / 0.286 | 891 / 535 | 45 488 / 82 368 |
| flat 4:4:4 | 11 038 | 0.18 / 25 / 43.33 dB | identical | 0 / 0 / 0.000 | 1 347 / 1 293 | 42 376 / 79 256 |
| flat 4:2:0 | 7 332 | 0.70 / 69 / 33.88 dB | 0.65 / 75 / 33.55 dB | 85 / 34 / 0.343 | 1 616 / 1 106 | 57 736 / 94 616 |

PSNR against the original, libjpeg 9f minus Pillow, over the five qualities:

| Class | 4:4:4 | 4:2:2 | 4:2:0 | grey |
|---|---|---|---|---|
| photo | 0.00 | −0.40 to −0.23 dB | −0.56 to −0.40 dB | 0.00 |
| text | 0.00 | −0.13 to 0.00 dB | −0.15 to 0.00 dB | 0.00 |
| ui | 0.00 | −0.54 to −0.03 dB | −0.38 to −0.02 dB | 0.00 |
| flat | 0.00 | −0.43 to +0.06 dB | +0.21 to +1.00 dB | 0.00 |

Size of 4:4:4 relative to 4:2:0 / 4:2:2 (the bandwidth cost of restricting the server to
4:4:4):

| Class | q18 | q50 | q85 | DEFLATE level 6 (RGB555) |
|---|---|---|---|---|
| photo | 1.49× / 1.26× | 1.59× / 1.30× | 1.63× / 1.32× | 364 589 B |
| text | 1.13× / 1.09× | 1.11× / 1.08× | 1.13× / 1.09× | 9 766 B |
| ui | 1.14× / 1.10× | 1.11× / 1.07× | 1.10× / 1.07× | 3 349 B |
| flat | 1.54× / 1.30× | 1.51× / 1.28× | 1.44× / 1.25× | 1 067 B |

Findings:
- With 4:4:4 and greyscale, the two decoders agree (E_max ≤ 1). With subsampled chroma
  they differ only in how chroma is upsampled. That difference (inter-decoder E_mean 0.1–0.9)
  is small next to the encoding loss both share (E_mean 3.5–5.2 at q50 against the original for
  photo, text and ui).
- Neither reconstruction is more accurate everywhere. Pillow's triangle filter is closer to
  the original for photo, text and ui (by up to 0.56 dB). libjpeg 9f is closer for flat 4:2:0
  (by up to 1.0 dB), where its blockwise scaling smears colour edges less. The 4.6.4
  inter-decoder measure therefore measures the choice of upsampling algorithm, not decoder
  correctness. Across the 20 rows per subsampling, Pillow is closer in 18 (4:2:2) and 14
  (4:2:0).
- Restricting the server to 4:4:4 costs 1.44–1.63× the 4:2:0 size for photographic and flat
  content, and 1.10–1.14× for text and ui.
- For text, ui and flat content the server's rule (IMAGES.md §11: L when L ≤ 2 J) already
  picks DEFLATE: 1–10 KB, against 7–74 KB of JPEG at q50 and q85. JPEG matters for photographic content,
  where the penalty is largest.
- Greyscale is the smallest and is exact across decoders, but only an achromatic image keeps
  its colours in it.
- W: 4:4:4 needs less workspace than 4:2:0 (42 376 against 57 736 B at 640 wide; 135 688
  against 233 992 B at 4 096).
- Limits of the study: one synthetic photographic image, not a real photograph; host times
  only.

#### 11.3.2 Proposal (not implemented; PROTOCOL.md §4.6.4 and IMAGES.md §11 unchanged)

*Superseded by D-145 (2026-12-11): `PROTOCOL.md` §4.6.4 sets no numerical bound; the §4.6.4
measures in this document are engineering measurements of the libjpeg 9f configuration.*

Validation:
1. Non-subsampled JPEG (4:4:4, greyscale): keep the inter-decoder targets of §4.6.4 against
   the reference decoder (E_p999 ≤ 8, E_mean ≤ 1.0). Both decoders meet them with margin.
2. Subsampled JPEG (4:2:2, 4:2:0): judge fidelity against the original image, not against
   another decoder's upsampling. On every corpus image, a receiver's PSNR against the
   original must be at least the reference decoder's minus a margin Δ. A gross error
   still fails, such as a wrong colour matrix or a misplaced chroma plane (several dB). The
   worst value measured here is −0.56 dB. Δ = 1.0 dB is a candidate, to be fixed by a recorded
   decision after a corpus of real photographs is measured (licence-clean sources). The
   inter-decoder measures are still reported, not bounded.
3. libsplitweb's own regression: the fixed fixtures and output hashes (§11.7).

Server encoding:
- Keep 4:2:0 for JPEG candidates (IMAGES.md §11). Restricting to 4:4:4 would cost 1.5–1.6×
  on photographic images, the content for which JPEG is chosen, to buy exact agreement
  between decoders. It would not bring the result measurably closer to the original.
- Add one rule for C2g: an achromatic image (R = G = B in every pixel) is encoded as
  greyscale JPEG. It is smaller and exact across decoders.
- 4:4:4 stays a server option, for example when a test or diagnostic needs decoder-exact
  output.

### 11.4 Measurements

| Item | Estimate (§3.2) | Measured |
|---|---|---|
| DEFLATE W | ≈ 40 KiB | 39 944 B charged (39 928 requested), 2 blocks; 7 168 B charged for a 1 × 1 image (no window) |
| JPEG W, 4:2:0, width 4 096 | ≈ 224 KiB + row | 233 992 B charged (233 928 requested), RGB888 and RGB565 |
| JPEG W, 4:2:0, width 4 096, PAL8 | ≈ 272 KiB | 270 872 B charged (270 792 requested); 122 344 B under the 384 KiB cap |
| JPEG W formula, 4:2:0 | 48 × width + 32 KiB | 51 × width + 25 032 B requested, + 64 B charged (exact at widths 16 to 4 096) |
| JPEG W, 4:4:4 and 4:2:2 | — | 27 × width + 25 032 B requested, + 64 B charged (4 096 → 135 688 B charged) |
| JPEG W, greyscale | — | 11 × width + 18 200 B requested, + 40 B charged (4 096 → 63 296 B charged) |
| PAL8 table and bitset | 36 KiB | + 36 864 B (32 768 + 4 096) |
| Allocation calls per decode | — | JPEG 8 (5 greyscale), + 2 for PAL8; DEFLATE 2 |
| Executable growth (Watcom, `sw_mem.exe` with and without codecs) | 70–110 KiB | 122 880 B (120 KiB): 111 503 B code and 6 674 B constants in the codec objects, 0 B writable data. `jidctint` alone is 37 760 B. About 15 KiB is code that the decoder never runs (quantizers, float and fast IDCT, arithmetic decoding) but the library references |
| Stack | adapter < 2 KiB plus library frames | `sw_jpeg_decode` frame 1 232 B (the decoder context lives there); deepest chain ≈ 3.2 KiB below `sw_image_decode` (through `jpeg_make_d_derived_tbl`, 1 472 B). Host GCC x86-64 `-fstack-usage`; Watcom frames not measured |
| Writable static data | 0 | 0 |
| Codec objects' C library references | no `malloc`, `exit`, `getenv`, `fopen`, `fprintf` | `memset`, `strcmp`, `strncpy`, `setjmp`, `longjmp` and the `-fpc` floating-point helpers (Watcom); `memcpy`, `memset` (GCC) |

Host decode times are for reference only, with no bearing on the target machines (mean of
5, one host):

| Image | RGB888 | RGB565 | PAL8 |
|---|---|---|---|
| JPEG 4:2:0 q50, 640 × 480 | 2.7 ms | 2.8 ms | 12.2 ms |
| JPEG 4:2:0 q50, 1 024 × 768 | 6.8 ms | 7.2 ms | 18.3 ms |
| DEFLATE level 6, RGB555, 640 × 480 / 1 024 × 768 | 3.2 ms / 8.1 ms | | |

- PAL8 adds the table fill (up to 32 768 nearest-entry searches over 256 entries) to each
  decode.
- zlib's window update (F13) copies each decoded byte once more into the 32 KiB window. That
  is a copy of `decoded_size` bytes per decode, included in the DEFLATE times above.
- §8.3 item 7 (`setjmp`/`longjmp` across libjpeg frames in the OpenWatcom runtime) is
  compiled and linked, not executed: the Watcom test executable has not run on Windows in
  C2d.

- **Charging rule.** "Charged" is the client's accounting rule (`client-win32/src/doc.c`:
  granule 8 and 8 bytes per block), applied to the same decode. It adds 8–85 B per decode
  (8 B per block plus rounding). The real `HeapAlloc` overhead on Windows 98 is not measured
  (hardware deferred). The stack is separate from W and not charged (row "Stack").
- **Allocation failure and cleanup.**
  - Failure is injected at every allocation attempt of three JPEG decodes (23 points, PAL8
    and RGB555) and of the DEFLATE fixtures (19 points). Every point gives NOMEM, never
    FAILED, with W and the base allocator back to 0 live bytes, no size or pointer error,
    and intact guards.
  - Caps at the peak decode; at the peak − 1 they give NOMEM, clean.
  - 999 JPEG and 1 000 DEFLATE repetitions keep a constant peak.
  - These ran under GCC, Clang, ASan/UBSan and s390x.

### 11.5 Review outcome (2026-12-09)

- Accuracy (§11.3): the server keeps 4:2:0, and the §4.6.4 targets stay as written; they
  are met for 4:4:4 and greyscale only. The subsampled mismatch is outstanding.
  - Measuring against the original image is the accepted direction. The 1.0 dB margin of
    §11.3.2 remains a candidate.
  - A real-photograph study in C2g sets the thresholds (IMAGES.md §11, D-133).
  - Greyscale JPEG for achromatic images is approved for C2g.
- UBSan exception (§11.6): accepted, and kept as an item for the security review.
- Executable growth: 120 KiB against 70–110 KiB. Accepted in the review (2026-12-09); the
  unused libjpeg modules stay.
- W_max (I6): measured W fits the 48 and 384 KiB caps, which are kept (review 2026-12-09).

### 11.6 Sanitizer exemption (review, 2026-12-09)

All `shift-base` sites that the unit tests and the 768-image corpus reach were collected with
a recovering build (scratch only): 8 sites in four functions.

| Function | Site | Behaviour |
|---|---|---|
| `jpeg_fill_bit_buffer` (`jdhuff.c:529`) | `get_buffer = (get_buffer << 8) \| c;` | `bit_buf_type` is `INT32` (a signed `long`). Shifting moves old bits into and past the sign bit, a result `long` cannot represent |
| `jpeg_idct_islow` (`jidctint.c:213, 236, 237`) | `DEQUANTIZE(...) << PASS1_BITS`, `z2 <<= CONST_BITS` | left shift of a negative coefficient |
| `jpeg_idct_16x8` (`jidctint.c:2903, 2926, 2927`) | the same, in the IDCT that scales 4:2:2 chroma | left shift of a negative value |
| `jpeg_idct_16x16` (`jidctint.c:2625`) | the same, in the IDCT that scales 4:2:0 chroma | left shift of a negative value |

- C99 and C11 leave both forms undefined. UBSan applies those rules, although the build
  uses `-std=c89`.
- The exemption hides the reports. It does not make the shifts defined. The behaviour relied
  upon is that of the compilers in use: two's complement shifting, and no optimization that
  assumes the shift cannot occur.
- The JPEG output hashes compare the result on GCC, Clang, the sanitize build and s390x.
- The exemption is narrowed without changing vendored files: `tests/ubsan_vendored.ignore`
  (clang `-fsanitize-ignorelist`, section `[shift-base]`, four `fun:` entries) is passed to
  the vendored objects only.
  - Every other check stays on for them.
  - `shift-base` stays on in every other libjpeg and zlib function. For example,
    `decode_mcu*` and the other 25 scaled IDCTs keep their checks, as the object code shows.
  - libsplitweb's own sources are compiled without the list.
- These four are the only IDCTs reachable: the adapter accepts luma sampling 1×1, 2×1 and
  2×2 with 1×1 chroma.
- A signed-shift site that the tests have not reached would still stop a sanitize run. It
  would then be examined and recorded, not silenced in advance.

### 11.7 Fixed JPEG regression fixtures (review, 2026-12-09)

- The 14 encoded JPEG fixtures are committed in `libsplitweb/tests/jpeg/` (20 945 B). They
  were made once with Pillow 13.0.0 (libjpeg-turbo 6.2) by `gen_codec_data.py --write-jpeg`.
  The 9 variants (markers, component ids, entropy damage) are byte edits of these files.
- The fixtures no longer depend on the installed Pillow. Every output hash in
  `test_codec.c` is always compared, and a fixture whose bytes differ from the recorded
  SHA-256 fails.
- Pillow is optional at build time: it only supplies its decoding of the fixtures as the
  accuracy reference.
  - Without Pillow, the generator says so on stderr, and the two 4:4:4/greyscale accuracy
    checks are left out (262 960 instead of 262 962 checks). All 18 output hashes are still
    compared.
  - A one-byte change to a fixture fails as intended.
