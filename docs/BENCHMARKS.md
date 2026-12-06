# Benchmarks and measurements

Measured values, by milestone. Each section gives the date, the build and how to
reproduce it.

## libsplitweb decoder (milestone 2.5a), 2026-12-05

Library sources: `libsplitweb/src` (decoder only; no display tree or image cache).
Reproduce with `make measure`, `make watcom` and `build/sw_test` (measurements section).

### Code size (bytes of code, no initialized or mutable static data)

| Build | `sw_decode` | `sw_tlv` | `sw_util` | Total |
|---|---|---|---|---|
| GCC 15.2, x86-64, `-O2` | 14 352 | 2 280 | 2 512 | 19 144 |
| GCC 15.2, x86-64, `-Os` | 11 717 | 1 725 | 1 798 | 15 240 |
| GCC 15.2, s390x, `-O2` | 14 496 | 2 344 | 3 272 | 20 112 |
| OpenWatcom v2, 32-bit, `-4r -ox` | 10 405 | 1 181 | 1 449 | 13 035 |
| OpenWatcom v2, 16-bit large model, `-0 -ox` | 12 432 | 1 708 | 1 990 | 16 130 |
| OpenWatcom v2, 16-bit compact model | 12 145 | 1 632 | 1 957 | 15 734 |
| OpenWatcom v2, 16-bit small model | 10 169 | 1 285 | 1 876 | 13 330 |

Constants: 22 bytes (OpenWatcom 32-bit). The library has no `_DATA` or `.data` contents
and no `.bss`: no global state.

### Fixed decoder state

`sizeof(sw_decoder)`, placed by the caller (static, stack or heap):

| Build | Bytes |
|---|---|
| GCC, x86-64 | 736 |
| OpenWatcom, 32-bit | 660 |
| OpenWatcom, 16-bit large model | 638 |

### Heap per stream, and payload copies

Each vector's stream through the decoder in checker mode, with the counting allocator.
"Whole" feeds the stream in one call. "Byte" feeds it one byte at a time, the worst
case for fragmentation.

| Vector | Stream bytes | Peak heap, whole | Peak heap, byte | Allocations, byte |
|---|---|---|---|---|
| 02_server_handshake | 84 | 0 | 60 | 1 |
| 03_version_refused | 57 | 0 | 47 | 1 |
| 07_document | 422 | 0 | 69 | 1 |
| 08_image_pal8 | 155 | 0 | 33 | 2 |
| 09_image_rgb555 | 139 | 0 | 33 | 2 |
| 10_image_rgb565 | 131 | 0 | 33 | 2 |
| 11_image_rgb888_stretch | 139 | 0 | 33 | 2 |
| 12_layers | 443 | 0 | 82 | 3 |
| 13_utf8_text | 255 | 0 | 54 | 2 |
| 15_errors | 213 | 0 | 46 | 3 |
| 17_unknown_messages | 156 | 0 | 66 | 2 |
| 18_document_budget | 755 | 0 | 239 | 2 |
| 19_invalid_values | 464 | 0 | 66 | 4 |
| 21_truncated | 26 | 20 | 20 | 2 |
| 22_too_large | 16 | 0 | 4 | 1 |

- **Peak heap per message** is the payload length of the largest fragmented, buffered
  payload. It is 0 for a payload that arrives whole, and never more than
  `max_message − 6`. `IMAGE_DATA` pixel bytes and skipped frames are never buffered.
  In 21_truncated, the final frame is incomplete, so even the whole feed buffers its 20
  bytes.
- **Allocations** are the frame buffer growing: freed, then allocated larger, with no
  copy. The peak is always one block.
- **Payload duplication**: none when a payload arrives whole. Exactly one copy (input to
  frame buffer) when it is fragmented. `IMAGE_DATA` pixels: none, ever.
- **Maximum message under a heap budget**: with `H` heap bytes available to the decoder,
  a payload of up to `H` bytes is decoded when fragmented, and any payload up to
  `max_message − 6` when it arrives whole. On a 16-bit target, a fragmented payload is
  also limited to 65 535 bytes by `size_t`. The test suite runs every vector with
  budgets from 1 byte to its peak. Below the peak, the decoder reports out of memory
  and leaks nothing. At the peak, the result equals the unlimited run.

### Stack

- GCC x86-64 `-O2` (`-fstack-usage` and `-fcallgraph-info`): the deepest chain in the
  library is `sw_feed` (144) → `sw_frame_complete` (144) → `sw_check` (224) →
  `sw_check_string` (80) → `sw_report` (64): **656 bytes**. Add the caller's
  `on_problem` callback and the allocator. No recursion.
- OpenWatcom 32-bit: the largest single frame is 204 bytes (`sub esp,0xcc`) plus saved
  registers. The whole-chain figure is to be measured on the test machine (2.5d).

### Fuzzing and differential testing

libFuzzer (LLVM 21.1.8) with ASan and UBSan, target `libsplitweb/tests/fuzz_decoder.c`,
seeded with the 15 server-to-client vectors; `-fork=4 -max_total_time=1800
-max_len=8192`:

| Measure | Value |
|---|---|
| Duration | 1 815 s, 4 worker processes |
| Executions | 44 322 579 (each input decoded 5 times: 3 checker feeds, 2 strict feeds) |
| Coverage (edges, features) | 1 096, 4 820 |
| Final corpus | 1 388 inputs, 5.6 MB on disk |
| Crashes, sanitizer reports, timeouts, out-of-memory | 0, 0, 0, 0 |
| Defects found in libsplitweb | none |

Differential test (`tests/differential.py`) against the Python reference, deferred
checks removed from the Python side:

| Input set | Inputs | Equal | Known difference | Mismatch | Python exception |
|---|---|---|---|---|---|
| 15 seeds and 200 seeded mutations each | 3 015 | 3 014 | 0 | 0 | 1 |
| fuzz corpus and 5 mutations each | 8 322 | 8 263 | 58 (43 charset at arrival, 15 empty chunk) | 0 | 1 |

Both Python exceptions are the reference defect recorded in D-061 item 3 (`IndexError` in
`pixel_problems`, short `data_size`).

After the reference corrections of D-063, with no normalization:

| Input set | Inputs | Equal | Mismatch | Python exception |
|---|---|---|---|---|
| 15 seeds and 200 seeded mutations each | 3 015 | 3 015 | 0 | 0 |
| fuzz corpus and 30 mutations each | 42 997 | 42 997 | 0 | 0 |
