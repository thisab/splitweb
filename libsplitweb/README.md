# libsplitweb

Portable C89 library for the Splitweb display protocol 0.5 (`docs/PROTOCOL.md`, which is
normative). Design: `docs/ARCHITECTURE.md` §2. Decisions: `docs/DECISIONS.md` D-057 to
D-062.

**Status: protocol 0.5 (D9, D-194); phases C2b to C2e implemented and accepted** (`docs/IMAGES.md` §10,
D-131, D-133, D-134): wire decoding and session checks (C2b), vendored zlib 1.3.2 inflate and
IJG libjpeg 9f subsets (C2c, `third_party/`), DEFLATE and JPEG decoding through codec adapters
with decoder workspace accounting (C2d, `src/sw_codec.c`, `sw_inflate.c`, `sw_jpeg.c`,
`sw_jmem.c`), and the image store with the L1 cache of decoded copies, pins, the paint
pre-pass and the reports (C2e, `src/sw_store.c`). The Win32 client links the library since C2f.
The servers moved to 0.4 in C2g; the library itself was not changed by that checkpoint. A
controlled decoder benchmark (`make bench`, `tests/bench/`, `docs/d/D-DECODER-BENCHMARK.md`)
exists; its results on the Pentium 233 are in that document and are not repeated here.

**Older text and figures.** Sections below keep text and figures written in earlier phases
(milestones 2.5a and 2.5b, and C2b), and some were not re-measured or re-checked for 0.4:
"Validation implemented, and what is deferred to 2.5b", "Memory" (structure sizes), "Differences
from the Python reference" and "Scope: server to client only"; the counts in "Tests" were
also not re-checked. Where a statement conflicts with `docs/PROTOCOL.md`, the protocol document governs.

**Protocol 0.5 interaction (D9, D-194).** The library decodes and checks the 0.5 additions:
feature 13 `INTERACTION` (requires 8), `INTERACTIVE_REGION` kinds, actions, per-kind flags,
`text` (renamed from `href`), `target_node`, the value rules and the per-document value total,
`BEGIN_DOCUMENT` flag `SAME_PAGE`, `SCROLL_TO` reason `RESTORE`, and `INTERACTION_RESULT`
(sequence, outcome, `NOT_SUBMITTED`, revision and completion checks). Region records keep
`target_node`, kind, action, flags and the text. The encoder writes the 34-byte `CLICK`
(`sw_enc_click`, `sw_enc_click_at`) and `INPUT_TEXT` (`sw_enc_input_text`, with
`sw_input_text_valid` for the entered-text rules). There is no 0.4 compatibility.

**Protocol 0.4 images (C2b).** The library implements the 20-byte `REGISTER_IMAGE` and the
28-byte `LIMITS` layouts, the codec ids and their feature gating (`IMAGE_DEFLATE` 11,
`IMAGE_JPEG` 12), the checks of PROTOCOL.md §9.4.2, bounded refusal records, highest-id
tracking and stale references, accounting of the encoded cost against `image_budget` minus
`decode_reserve` and `max_images`, `IMAGE_PLACEHOLDER` parsing and records, the error codes 12
and 13, and images still incomplete at `END_DOCUMENT`. Image bytes go through an image sink
(`sw_image_sink` in `splitweb.h`: `create`, `write(offset)`, `read(offset, spans)`, `destroy`;
`sw_sink_default` keeps one block of `encoded_size` bytes, `sw_sink_null` keeps nothing, D-131).
`src/sw_image.c` checks the zlib header and walks the JPEG structure: structural validation
only. Decoding of DEFLATE and JPEG data was added in C2d (see Status); `src/sw_image.c` itself
remains the structural check.

The tests use `protocol/vectors/` and the 0.4 `refclient/`. Before C2d, vectors that depend on
decoding were compared with the reference's `--no-decode` description (62, 63, 64, 71, 72,
77, 78, 79). Since C2d the checker decodes at completion and all vectors (96 since 0.5) are compared in
full (D-133); no awaiting list remains. Two kinds of whole-stream check are filtered from
the reference text (`tests/reference_only.py`): the decode reserve rule, a server obligation
that a client does not evaluate (73, 78), and a `DRAW_MASK` of a freed mask, rewritten as a
mask not held (52). See D-131 and `../protocol/README.md`.

Frees of referenced images (PROTOCOL.md §10.5) are detected: each held image carries two
flags, named by the document being received and named by the last document. A `FREE_IMAGE`
that breaks the rule is reported as `SW_P_FREE_REFERENCED` at severity `SW_SEV_SERVER_ERROR`,
which never stops a strict session and sends no response; the image is released as usual.

The Win32 client builds against this library; the frozen 0.3 copy used
during the migration was removed in C2g g5.

**Milestone 2.5a (the decoder).** The library contains the decoder for the client's direction
(server to client): preamble, framing, field-by-field decoding of every message and
capability TLV, structural validation, and the session rules that need only constant
state. The display tree, the image cache, the font table and the Win32 backend are later
stages (2.5b and 2.5c).

**Features carried from 0.3** (D-114 to D-116): the library accepts only a server preamble with exactly its
own version (`SW_VERSION_MAJOR`, `SW_VERSION_MINOR`), checks the features against
`params.offered` (repeats, the reserved id 6 and MASKS_2BPP without MASKS are
violations), decodes the navigation and download messages, keeps the state of the
one open download in the decoder (`d.dl`, constant size, 64-bit values as `sw_wide`
halves), checks offers, offsets, credit, sizes and ends (PROTOCOL.md §10.8.5), and
provides `sw_dl_accept`, `sw_dl_credit` and `sw_dl_cancel`, which check the client's
state and the credit bound before encoding the message. No native 64-bit type is used.
`SCROLL_TO` (SCROLL_POSITION, §10.9) is decoded and checked; each message carries its
disposition (`SW_SCROLL_INVALID`, `SW_SCROLL_AT_END` for an INITIAL of the open document,
`SW_SCROLL_NOW` for a FRAGMENT of the last completed document, `SW_SCROLL_IGNORED`), and
the client clamps the position to its viewport.

**Coverage masks** (MASKS and MASKS_2BPP, §9.9; D-116): MASK1 and MASK2 resources are
registered in the image table with their kind, need their feature, are stored at their
compact `data_size` (the default sink keeps them as sent), and are charged the same
`image_cost` against `image_cache` as pixel images. Mask padding is not checked.
`DRAW_MASK` is checked (feature, kind, completeness, size equal to the mask's, `dest`
end within the `fx` range) and stored as an `SW_REC_MASK` record (image id, colour,
destination); a mask record does not make a layer take the pointer in `sw_hit_test`. A
`DRAW_MASK` of an id that is not held is not an error: the session reports
`SW_P_MASK_MISSING` as information for the client's log, and the client draws nothing.
`sw_mask_value` reads a pixel's coverage and `sw_mask_mix` computes the reference value
`R` of §9.9.5. The library draws nothing: rendering belongs to the client (0.x-M2).

## Layout

```
include/splitweb.h   public API (the only header a client includes)
src/sw_decode.c      preamble and frame state machine, payload decoding, session checks
src/sw_tlv.c         capability TLVs (HELLO_ACK)
src/sw_image.c       image sink, zlib header check, JPEG structure walker (no decoding)
src/sw_session.c     session: decoder plus the font, image and display-tree tables, checks
src/sw_doc.c         display tree of one document
src/sw_render.c      rendering helpers (rounding, clipping, layers, hit testing)
src/sw_encode.c      client message encoders
src/sw_codec.c       decode requests, workspace account, adapter dispatch (C2d)
src/sw_inflate.c     DEFLATE adapter (zlib inflate subset); sw_jpeg.c, sw_jmem.c: JPEG adapter
src/sw_store.c       image store, L1 cache, paint pre-pass (C2e)
src/sw_util.c        byte readers, checked and wide arithmetic, UTF-8, costs
src/sw_internal.h    private declarations
tests/               test suite, test tools, fuzz target, differential test (not library)
Makefile             build and test targets (GNU make)
```

## Rules the code follows

- C89 (`-std=c89 -pedantic`, OpenWatcom `-za`). Standard headers used: `stddef.h`,
  `limits.h`, `string.h` (`memcpy`, `memset`). No OS call, I/O, global or static mutable
  state, floating point or recursion. This describes the library's own code (`src`,
  `include`). The vendored libjpeg subset linked with it is not covered; see "Floating point".
  One exception to portable C: `src/sw_cpu.c` holds OpenWatcom inline assembly (the EFLAGS ID
  test and `CPUID`) for the `JPEG=turbo-mmx` build only; elsewhere it compiles to a function
  that returns 0. The MMX choice is made per decode, so no state is kept between calls.
- Fixed-width types (`sw_u8`, `sw_u16`, `sw_u32`, `sw_i32`) are chosen from `limits.h`
  with compile-time checks. Nothing assumes the size of `int`, `long`, `size_t` or a
  pointer. 64-bit quantities (stream offsets, cost sums, image sizes) use `sw_wide`, a
  pair of 32-bit halves, so no 64-bit integer type is required.
- Every wire field is read byte by byte. No structure is cast onto wire bytes. The code
  is correct on little- and big-endian hosts with no configuration.
- Every computation on wire values that can overflow is checked. Every length is
  checked against what remains before it is used. Every conversion from a 32-bit length
  to `size_t` is checked; it fails on 16-bit targets when the value does not fit.
- Memory comes only from the caller's allocator (`sw_allocator`), and every allocation
  can fail.

## API in brief

```c
sw_params p;  sw_decoder d;  sw_allocator a = { my_alloc, my_free, my_user };
sw_params_default(&p);               /* strict (client) mode, preamble expected */
p.max_message = 65536;               /* the client's LIMITS value */
p.on_problem = my_problem_fn;        /* optional */
if (sw_init(&d, &a, &p) != SW_OK) ...
for (each chunk received) {
    sw_size off = 0, used;
    while (off < len) {
        int ev = sw_feed(&d, buf + off, len - off, &used);
        off += used;
        switch (ev) {
        case SW_EV_NEED_INPUT:  break;           /* all of this chunk consumed */
        case SW_EV_PREAMBLE:    ... d.pre ...    /* server preamble complete */
        case SW_EV_MESSAGE:     ... d.msg ...    /* one decoded, checked message */
        case SW_EV_IMAGE_CHUNK: ... d.chunk ...  /* IMAGE_DATA bytes, in the input */
        case SW_EV_IMAGE_END:   ...
        case SW_EV_DOWNLOAD_CHUNK: ... d.chunk ... /* DOWNLOAD_DATA bytes, in the input */
        case SW_EV_DOWNLOAD_END:   ...
        case SW_EV_SKIPPED:     ...              /* unknown 0xF000-0xFFFF frame skipped */
        case SW_EV_FATAL:       ... d.fatal ...  /* terminal: send CLIENT_ERROR, close */
        }
    }
}
sw_finish(&d);   /* at end of stream: reports truncation */
sw_release(&d);
```

- **Events, not callbacks**, carry messages. Pointers in an event (strings, TLV lists,
  image chunks) point into the caller's input or the frame buffer and stay valid until
  the next `sw_feed`.
- **Problems** go to the optional `on_problem` callback: a code, a scope (frame or
  stream), a severity (`VIOLATION`, `RESPONSE`, `INFO`, `FATAL`, `END`) and up to six
  numeric parameters. In **strict mode** (the client), the first `VIOLATION` or `FATAL`
  stops the decoder with `SW_EV_FATAL`. `RESPONSE` problems (such as an unknown message
  id inside a critical range) tell the client to answer with a non-fatal
  `CLIENT_ERROR`. In **checker mode** (`strict = 0`, used by the tests) every problem is
  reported and decoding continues where the protocol allows, as the Python
  `StreamChecker` does. The library contains no message text. The canonical English
  wording is produced by the test tool `tests/describe.c`.
- After a fatal stop, `sw_feed` consumes and counts every further byte and returns
  `SW_EV_NEED_INPUT`.
- Rendering helpers (2.5b, D-075): device edges and clipping (`sw_rect_device`,
  `sw_drect_intersect`, `sw_border_px`), layer and scroll mapping (`sw_layer_offset`),
  device advances of a stored text run (`sw_text_dx`, or in pieces with the cursor
  `sw_text_begin` and `sw_text_next`, D-077), the rows of a record for culling
  (`sw_rec_rows`; text from the backend's metrics with `sw_text_rows`) and hit testing
  with the `CLICK` point (`sw_hit_test`, D-071).
- Helpers: `sw_text_advance` (the `fx` advance of a decoded text run), `sw_object_cost`,
  `sw_image_data_size`, `sw_fx_round`, the UTF-8 and charset helpers, the TLV iterator and
  parser (`sw_tlv_next`, `sw_tlv_parse`) and the `FONT` strike walker
  (`sw_font_strike_next`).

## Memory

Figures in this section date from milestone 2.5a and were not re-measured for 0.4.

- The fixed state is the `sw_decoder` structure, which the caller places anywhere:
  736 bytes on x86-64 (GCC), 660 bytes on 32-bit OpenWatcom, 638 bytes on 16-bit
  OpenWatcom (large model).
- **Payloads are not copied when they arrive whole.** If a frame's payload is contiguous
  in one `sw_feed` input, it is decoded in place, with no allocation.
- **A fragmented payload is copied once** into the frame buffer. When a payload is not
  complete within the input, the buffer is allocated at the length announced in the
  frame header (checked first against `max_message − 6`), even if the stream then ends:
  a truncated payload holds that buffer until `sw_release`. The buffer only grows, to
  the largest such payload seen. Growing frees the old block first and copies nothing, so the peak
  is one block. `params.reserve` allocates it at `sw_init` instead, for a client that
  wants all memory fixed at session start.
- **`IMAGE_DATA` pixel bytes are never buffered.** After the 8-byte chunk header they are
  passed through as `SW_EV_IMAGE_CHUNK` events that point into the input, so 2.5b can
  write them straight into the image block.
- **`DOWNLOAD_DATA` bytes are never buffered either.** After the 12-byte header
  they arrive as `SW_EV_DOWNLOAD_CHUNK` events in the input, so a client writes them to
  its file and nothing grows with the size of the file. The client ignores chunks when
  `d.dl.state` is not `SW_DLS_ACTIVE` (a cancellation in progress).
- Skipped frames (unknown platform-specific or experimental, undefined in checker mode, wrong direction)
  are discarded as they arrive, without buffering.
- Allocation failure stops the decoder with `SW_STOP_NOMEM`. The caller answers with
  `CLIENT_ERROR OUT_OF_MEMORY` and closes. Nothing leaks, and `sw_release` frees
  everything.

## Validation implemented, and what is deferred to 2.5b

This section describes milestone 2.5a; the deferred checks were implemented in 2.5b (session
and tables) and later phases. The text and the "8 lines" figure were not updated or re-measured.

Implemented in 2.5a, using only constant state:
- preamble (magic, status, reason, version), frame header, `max_message`, truncation;
- every field of every server-to-client message and HELLO_ACK capability: lengths,
  counts, reserved bits and bytes, enumerations, ranges, charsets and UTF-8, rectangles,
  `fx` values, image dimensions and `data_size`, `IMAGE_DATA` chunk structure (including
  empty chunks);
- the session rules that need no table: handshake order, messages only valid after
  HELLO_ACK or inside a document, `BEGIN_DOCUMENT`/`END_DOCUMENT` pairing, revision order,
  paint-order rules, object counts and cost totals against `BEGIN_DOCUMENT`
  (checked at `END_DOCUMENT`), the client's `document_budget`, the negotiated features,
  and the direction of every message.

Deferred to 2.5b, because each needs a table that 2.5b builds:

| Check | Needs |
|---|---|
| `font_id` defined or redefined; `face_id` declared by the client; strike declared for the face; strike 0 needs a scalable face; IMPLICIT runs need a matched strike with an advance table | font table and the client's FONT capability |
| image registered twice; image cache budget; `IMAGE_DATA` for an unregistered image; chunk offsets; data beyond `data_size`; padding, PAL8 indices and RGB555 bit 15 in pixel data; `FREE_IMAGE` of an unknown image; drawing an image that is not registered or not complete; stretch without `IMAGE_STRETCH` when the size differs | image table |
| `object_id` used twice; `parent_id` is a LAYER sent earlier; `visual_id` refers to an earlier object | display tree |
| `CACHE_OVERFLOW`, `DOCUMENT_OVERFLOW` and `OUT_OF_MEMORY` answers for the tree and the cache | memory accounting |

The conformance test removes the problem lines for these checks from each expected
`.txt` and recomputes the problem count (`sw_filter_deferred` in `tests/describe.c`,
which lists the exact patterns). Vector 19 is the one most affected: 8 lines are
deferred.

## Scope: server to client only

This section dates from 2.5a. The client encoders exist since 2.5b (`src/sw_encode.c`).

The library decodes what a client receives. The vectors in `protocol/vectors/` that are
server-to-client are tested; the client-to-server ones describe what a server receives and do
not apply to a client decoder (the list is in `tests/test_main.c`). The client's encoder (HELLO, NAVIGATE, CLICK and
the others) belongs to 2.5c.

## Differences from the Python reference

This section dates from 2.5a and 2.5b and was not re-checked for 0.4.

The protocol specification is authoritative. Differential testing found three defects
in the Python codec (`refclient/splitweb/protocol.py`): the charset used to describe
frames that arrived before a HELLO_ACK, empty `IMAGE_DATA` chunks for unregistered
images, and an `IndexError` on images whose `data_size` differs from
`stride × height`. They are corrected in the reference (D-061, D-063), and the two
descriptions are now identical on every input tried.

One known limitation remains, and is shared by both: object cost totals are checked at
`END_DOCUMENT`. PROTOCOL.md says the client detects an excess. Detecting it at the
object that crosses the total needs the 2.5b display tree.

## Tests

`JPEG=turbo-mmx`, the default since D5 closure (D-154), selects libjpeg-turbo 3.2.1 with its
original-MMX routines, chosen at run time (outputs under `build/turbo-mmx`, or `B/turbo-mmx`
when `B` is supplied; NASM 3.02 on `PATH`; host builds compile no SIMD backend and always take
the scalar path). `JPEG=turbo` selects the scalar libjpeg-turbo decoder (`build/turbo`).
`JPEG=ijg` selects the IJG 9f decoder (`build/`). Run the same host and OpenWatcom targets for each
configuration, for example `make JPEG=turbo test sanitize differential`. `make test` also
verifies the generated PAL8 LUT. The decoder settings, validation and requirements are in
`docs/d/D3-LIBJPEG-TURBO.md` and `docs/d/D4-MMX.md`. Host compilers build `JPEG=turbo-mmx`
without the assembly (every decode is scalar); the MMX routines run in the OpenWatcom builds.

| Target | What runs |
|---|---|
| `make memory` | `build/sw_mem`: generates the workload streams and measures the 2, 4 and 8 MiB profiles (`docs/BENCHMARKS.md`) |
| `make test` (GCC), `make clang` | `build/sw_test`: unit tests for arithmetic and helpers; conformance of the server-to-client vectors against the reference description (filtered or compared without decoding, see D-131); every vector fed whole, one byte at a time and in 1 000 random chunkings each; every prefix of every vector (truncation); allocation failure injected at every allocation point; heap budgets from 1 byte up to each vector's peak; strict mode; 3 025 synthetic malformed streams fed three ways each; limit and boundary cases; 1 000 init/release cycles with a leak check (every other run also checks that all memory is freed); resource measurements |
| `make sanitize` | the same under AddressSanitizer and UndefinedBehaviorSanitizer (Clang), and with GCC's sanitizers |
| `make fuzz` | builds `build/fuzz_decoder` (libFuzzer, ASan, UBSan) and its seeds. Each input is decoded in checker mode whole, one byte at a time and in random chunks, and the three descriptions must be identical. Strict mode, whole and chunked, must stop at the same byte. The allocator checks that everything is freed with the right size. Run with `build/fuzz_decoder -max_total_time=N build/corpus build/seeds` |
| `make differential` | `tests/differential.py`: the C description against the Python reference's (see `tests/reference_only.py` and D-131 for the filtering) on the vectors and seeded mutations. Also accepts a fuzz corpus directory |
| `make s390x`, `make s390x-run` | static big-endian build of `sw_test`, run under `qemu-s390x` |
| `make w98` | packages the OpenWatcom test executable and `tests/run98.bat` for a manual Windows 98 run (below) |
| `make watcom` | OpenWatcom v2: `build/ow/sw_test.exe` (Win32 console, 486, no inline x87) and a 16-bit compile of the library in the small, compact and large models |
| `make owlinux` | OpenWatcom v2 build of `sw_test` and `jsimd_probe` for Linux with the Win32 compiler flags (and, in `JPEG=turbo-mmx`, the MMX objects), run on the development host |
| `make owlinux-qemu`, `make owlinux-trace` | the `owlinux` tests under `qemu-i386` for each CPU model of `QEMU_CPUS`; `owlinux-trace` classifies every translated instruction of `jsimd_probe` (`tests/qemu_trace_isa.py`): no MMX for a model without MMX, MMX with `EMMS` for one with it. Emulation only |

`sw_test.exe` embeds the vectors (`tests/gen_vectors.py`), so it needs no files on the
test machine. Its exit code is 0 only if every test passed, 1 if any failed and 2 for a
usage error. `-o FILE` and `-e FILE` send standard output and standard error to files,
because the Windows 98 command interpreter cannot redirect standard error. The output
starts with a `platform:` line (type sizes and byte order) and ends with the run time
measured by `clock()`, which `test_main.c` prints using integer arithmetic only. Other test
tools (`sw_bench.c`, `sw_jpegdec.c`, `test_codec.c`, the last compiled into `sw_test.exe`) do
use floating point.

### Manual run on Windows 98

`make w98` puts `SW_TEST.EXE`, `RUN.BAT` (from `tests/run98.bat`) and `SHA256.TXT` in
`build/w98`. On the test machine, copy the first two to a local directory such as
`C:\SPLITWEB`, never a network drive, and run `RUN.BAT` from an MS-DOS Prompt in that
directory. It writes:
- `INFO.TXT`: the `ver` output, start and end date and time, and the exit code;
- `OUT.TXT` and `ERR.TXT`: standard output and standard error.

Record the CPU and installed RAM from Control Panel, System, General tab; the command
interpreter does not report them. Automated runs are the subject of a separate project,
W9xRunner.

## Toolchain settings (OpenWatcom)

- `wcc386 -bt=nt -4r -fpc -ox -za -wx -we`. `-4r` targets the 486 instruction set with
  register calling. `-fpc` compiles floating point to calls to run-time helper routines
  instead of inline x87. `wlink system nt` produces a PE32 console program with subsystem 4.0,
  which Windows 95 accepts.
- Checked on the build: the library's own objects disassemble (`wdis`) to integer instructions
  of the 386 set only, with nothing newer than the 486, except `CPUID` in `sw_cpu.obj` of the
  `JPEG=turbo-mmx` build, behind the EFLAGS ID test. The MMX objects of that build are upstream
  libjpeg-turbo code, audited separately (`docs/d/D4-MMX.md`). Linked programs (the tests and the
  client) do contain real x87 instructions, in the OpenWatcom C run-time library (floating-point
  helpers and the FPU probe and initialization). The executable imports only from `KERNEL32.DLL`
  and `USER32.DLL` (the C runtime's needs: console, file, heap, code page and
  exception-handler functions, plus `CharUpperA`).
- Running on Windows 98 shows the program works on that machine. It does not show 486
  compatibility. That rests on the compiler target and the instruction checks above.

### JPEG decoder configuration

- IJG libjpeg 9f subset; `JDCT_ISLOW`; library-default fancy upsampling (for 4:2:0 and 4:2:2
  libjpeg 9f produces chroma through its scaled IDCT); scale 1:1 (default); no quantization or
  dithering. Colour conversion to the session format is done by libsplitweb (PROTOCOL.md §4.7).
- Regression: `make test` checks the recorded SHA-256 of 18 JPEG fixtures for this
  configuration and, for non-subsampled fixtures, E_p999 ≤ 8 and E_mean ≤ 1.0 against Pillow,
  as a regression guard of this configuration (not a protocol bound, D-145).

### Floating point

Audit: [`docs/d/D-UPSTREAM-REUSE.md`](../docs/d/D-UPSTREAM-REUSE.md) §5.
- The library's own code (`src`, `include`) uses no floating point.
- The vendored libjpeg 9f subset linked with it does contain floating-point code: the float
  IDCT (`jidctflt.c`) and the `JDCT_FLOAT` table setup in `jddctmgr.c`. The library configures
  `dct_method` as `JDCT_ISLOW`, which does not select it (from reading the source, not traced).
  The configured decode path is integer: the islow IDCT, the 16-point scaled chroma IDCT for
  subsampled chroma (libjpeg 9f fancy upsampling) and fixed-point YCbCr to RGB conversion.
- Because of `-fpc`, the vendored floating-point code appears in OpenWatcom builds as calls
  to helper routines, not as inline x87 instructions.
- Running without an FPU is not established. The baseline assumes an x87 (D-064).

## Limitations

- **16-bit targets**: `size_t` is 16 bits, so a fragmented payload larger than 65 535
  bytes cannot be buffered, and the decoder stops with `SW_STOP_NOMEM`. A 16-bit client
  advertises `max_message` ≤ 65 535 (less the allocator's overhead). The library
  compiles for 16-bit; the test suite has not run on a 16-bit target.
- The `on_problem` callback runs on the decoder's stack and must not call `sw_feed` for
  the same decoder.
- Checker mode is for tests and tools; a client uses strict mode.

## Licence

libsplitweb's own code is MIT ([`LICENSE`](../LICENSE)). It also compiles code under other
licences, which a copy of the library must carry with it:

- `src/sw_pal8_inverse.c` is derived from libjpeg-turbo 3.2.1 `src/jquant2.c` and is under
  the IJG License (its header; `../third_party/libjpeg-turbo/README.ijg`). It is built in every
  JPEG configuration;
- the vendored decoders in `../third_party/` (zlib: Zlib; IJG libjpeg 9f: IJG; libjpeg-turbo:
  IJG and, for the MMX routines, Zlib), with their notice files.

A binary that links the library needs the IJG acknowledgement in its documentation ("This
software is based in part on the work of the Independent JPEG Group."). See
[`THIRD_PARTY.md`](../THIRD_PARTY.md) and [`CONTRIBUTING.md`](../CONTRIBUTING.md).
