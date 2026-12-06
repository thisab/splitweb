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

- **Peak heap per message.** A payload that is complete within one `sw_feed` input
  needs no heap. When a payload is not complete within the input, the decoder allocates
  the frame buffer at the payload length announced in the frame header, after checking
  it against `max_message − 6`, and copies the bytes present. The peak is therefore
  the announced length of the largest such payload, never more than `max_message − 6`.
  `IMAGE_DATA` pixel bytes and skipped frames are never buffered.
- **The exception in the whole-feed column, 21_truncated.** The stream is 26 bytes: a
  complete 10-byte PING frame, then a frame header announcing 20 payload bytes, followed
  by only 10. Even fed in a single call, that payload is not complete within the input,
  so the decoder allocates the full announced 20 bytes, copies the 10 present, and waits
  for the rest. At end of stream it reports the truncation and `sw_release` frees the
  buffer. It is the only vector with a payload that never completes, and the only one
  with whole-feed heap. A peer can always make the decoder allocate up to
  `max_message − 6` bytes by announcing a length and not sending the payload; that bound
  is what the client advertises in LIMITS.
- **Allocations** are the frame buffer growing: freed, then allocated larger, with no
  copy. The peak is always one block.
- **Payload duplication**: none when a payload is complete within one input. Exactly one
  copy (input to frame buffer) when it is fragmented or truncated. `IMAGE_DATA` pixels:
  none, ever.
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

### Physical run on Windows 98 SE (Pentium III)

`make w98` package, run by hand on 2026-12-05 from a local directory on the test
machine (`RUN.BAT`, not from a network drive). The package's `SW_TEST.EXE` has SHA-256
`d64b46ee72ac6a91e079393a1a4daadc32e1290106d7482cf4ca12aa72e68a69`. The hash of the copy
that ran was not checked on the machine. Its output has the `platform:` and `time:`
lines that only this build prints.

| Item | Value |
|---|---|
| Machine | Intel Pentium III, 933 MHz (initial test platform, not the minimum CPU), on the development LAN |
| Memory | 512 MB installed; Windows configured to use 150 MB |
| Windows | Windows 98 SE, `ver`: 4.10.2222 (Portuguese edition) |
| Result | 30 168 passed, 0 failed; exit code 0; standard error empty |
| Platform line | `int` 4, `long` 4, `size_t` 4, pointer 4 bytes; little-endian |
| Conformance | all 15 applicable vectors ok; 8 deferred lines in vector 19, none in the others |
| `sizeof(sw_decoder)` | 660 bytes |
| Peak decoder heap | 239 bytes (18_document_budget, byte at a time) |
| Run time | 2 780 ms by `clock()`; 2 910 ms between the `time` stamps in `RUN.BAT` |

Comparison of the three full outputs (`sw_test` without `-q`): every line is identical
on Windows 98 (OpenWatcom, 32-bit), Linux x86-64 (GCC) and s390x under qemu-user (GCC),
including each conformance line, every test count and the whole heap and allocation
table. Only these lines differ, as expected:

| Line | Windows 98, Pentium III | Linux x86-64 | s390x, qemu-user |
|---|---|---|---|
| `platform:` | 4/4/4/4 bytes, little-endian | 4/8/8/8 bytes, little-endian | 4/8/8/8 bytes, big-endian |
| `sizeof(sw_decoder)` | 660 | 736 | 736 |
| `time:` | 2 780 ms | 174 ms | 3 605 ms (emulated) |

The same executable (SHA-256 checked) was later run through the remote test runner
W9xRunner, as part of that project's hardware validation: exit code 0,
`RESULT: 30168 passed, 0 failed`, empty standard error, 2 742 ms of execution, and the
same differences from the Linux output as above.

**Not verified by these runs**, and still open:
- execution on a 486DX-class CPU, the minimum x86 target (D-064). Compatibility with the
  486 instruction set rests on the compiler target (`-4r -fpc`) and the disassembly check
  of D-062, a static assessment. The program uses no floating point, and the link map
  contains no floating-point runtime, so it would also run without an FPU, which is no
  longer required;
- Windows 95 compatibility (no Windows 95 run yet);
- any 16-bit runtime: the 16-bit builds are compiled, never run;
- stack use measured on the machine (planned for 2.5d);
- behavior with less memory available to the operating system than on the test machine.

### Big-endian run

`make s390x-run`: the static s390x build of `sw_test` under `qemu-s390x` (qemu-user
10.2.1), on 2026-12-05: 30 168 passed, 0 failed, exit status 0, 3.3 s. Byte order,
`int`, `long` and `size_t` sizes are printed on the `platform:` line of the output.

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
