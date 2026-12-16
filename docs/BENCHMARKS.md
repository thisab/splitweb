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

Memory of the differential test (D-150, 2026-12-12). Four of the seeded session-mode mutations
declare images of 0.92 to 3.67 GB with a few encoded bytes; the describer made the declared size
resident, up to 3.17 GB in one process, until D-150. After the correction those four runs peak
at about 2 MiB resident each, and a whole `make differential` run peaks at 66 MiB in its largest
process (the Python harness). The input set is now the seeds
plus `tests/regress/` (12 864 inputs per pass), all equal.

## libsplitweb session (milestone 2.5b), 2026-12-06

Library sources: `libsplitweb/src` (decoder, session, document store, rendering helpers,
encoders). Measurement program: `libsplitweb/tests/sw_mem.c` (`make memory` on the host,
the OpenWatcom build `sw_mem.exe` on the test machine).

### Method

- **Profiles.** The provisional allotments of D-068 for the components built in 2.5b.
  Memory for components not built yet (drawing buffer, UI and GDI objects, network,
  cryptography, code, allocator fragmentation) stays outside the allotment, and its
  allowance is not used:

  | | 2 MiB | 4 MiB | 8 MiB |
  |---|---|---|---|
  | Pixel format, `keep_previous` | PAL8, 0 | RGB555, 1 | RGB555, 1 |
  | `max_message` | 16 KiB | 64 KiB | 64 KiB |
  | `doc_bytes_max` (LIMITS `document_budget` = 0.8 of it) | 384 KiB | 448 KiB | 1 024 KiB |
  | `max_images` | 256 | 1 024 | 1 024 |
  | `image_cache` (cost units, §4.3) | 640 KiB | 896 KiB | 3 072 KiB |
  | **Allotment** (`mem_limit` + the caller-placed `sw_session`) | **1 048 KiB** | **1 882 KiB** | **5 210 KiB** |
  | Allowance for components not built yet (design estimate) | 553 KiB | 1 546 KiB | 1 546 KiB |

- **Heap model.** Every allocation of the decoder, the session and the default image sink
  goes through the session's accounting: its size rounded up to 8 bytes, plus 8 bytes per
  block. This is a model of the platform heap, not a measurement of the Windows 98 heap.
  "Overhead" below is the modelled per-block part.
- **Ceiling.** The host allocator under the session refuses anything beyond the profile
  size (2, 4 or 8 MiB). The session's own limit is lower, so a refusal at the ceiling
  would mean the accounting is wrong; it would make the run invalid. There was none.
- **Workloads.** Synthetic streams from the numeric profiles of the five reference sites
  (D-072), generated for each profile's limits by `gen_workload.py`. They are not
  streams from a real server, which does not exist yet. Three streams per profile: the
  five sites once (wikipedia, hn, github, g1, discourse); seven navigations with revisits
  (g1, wikipedia, g1, discourse, github, hn, wikipedia); and the five sites from a server
  that does not adapt its images or document cost to the client's limits.
- **Input.** Read from the file in 1 460-byte pieces (one TCP segment), so the frame
  buffer is used as over a network. With `-p` the frame buffer is preallocated at
  `max_message − 6` (deterministic runs); otherwise it grows on demand (D-076).
- **Steady** is the largest live charged memory at the end of a document; **peak** is
  the largest at any time, which with `keep_previous` 1 includes the old document while
  the new one arrives.

### Physical runs on Windows 98 SE (Pentium III)

`sw_mem.exe` SHA-256 `ea34097f80d4b8fe4b28b4020db2857d06a20c89544560c1d03ae3b3c9a42441`,
run through W9xRunner from a local directory, with the streams as input files. Same
machine as for 2.5a. Values in KiB of charged memory:

| Profile, stream | Docs | Peak | Steady | After the last document | Allocations | Answers | Time |
|---|---|---|---|---|---|---|---|
| 2 MiB, five sites | 5 | 840.6 | 808.2 | 672.3 | 375 | none | 55 ms |
| 2 MiB, revisits | 7 | 916.8 | 884.4 | 884.4 | 441 | none | 87 ms |
| 2 MiB, not adapting | 5 | 828.9 | 796.5 | 687.9 | 336 | 49 CACHE_OVERFLOW, 1 DOCUMENT_OVERFLOW | 55 ms |
| 2 MiB, five sites, buffer preallocated | 5 | 856.2 | 823.8 | 687.9 | 318 | none | 56 ms |
| 4 MiB, five sites | 5 | 1 233.9 | 1 105.3 | 959.3 | 378 | none | 68 ms |
| 4 MiB, revisits | 7 | 1 394.0 | 1 174.6 | 1 174.6 | 442 | none | 187 ms |
| 4 MiB, not adapting | 5 | 1 150.9 | 1 022.3 | 964.3 | 371 | 17 CACHE_OVERFLOW | 72 ms |
| 4 MiB, five sites, buffer preallocated | 5 | 1 297.4 | 1 168.8 | 1 022.9 | 315 | none | 68 ms |
| 8 MiB, five sites | 5 | 3 137.1 | 3 008.5 | 2 950.5 | 388 | none | 92 ms |
| 8 MiB, revisits | 7 | 3 239.2 | 3 158.6 | 3 158.6 | 396 | none | 112 ms |
| 8 MiB, not adapting | 5 | 3 137.1 | 3 008.5 | 2 950.5 | 388 | none | 85 ms |
| 8 MiB, five sites, buffer preallocated | 5 | 3 200.8 | 3 072.1 | 3 014.1 | 326 | none | 92 ms |

In every run: no refusal by the session limit or at the ceiling, no fatal stop, and
after release 0 bytes live in the host allocator and 0 charged. The times are `clock()`
around the whole run, reading the file included, so they mix decoding with disk reads
(the 187 ms of one run is not reproduced by the others); they are not decoder
throughput. The `sw_session` structure is 2.7 KiB on this platform.

Live memory by component at the end of each document, 4 MiB profile, five sites
(Pentium III, KiB):

| Document | Records | Frame buffer | Documents | Image table | Images (live, cost) | Modelled overhead |
|---|---|---|---|---|---|---|
| wikipedia | 3 259 | 0.4 | 256.3 | 36.6 | 628.2 (27, 644 736) | 0.4 |
| hn | 567 | 0.4 | 48.2 | 36.6 | 629.0 (28, 645 600) | 0.3 |
| github | 908 | 0.4 | 96.2 | 36.6 | 694.9 (113, 717 872) | 1.0 |
| g1 | 2 111 | 0.4 | 176.3 | 36.6 | 892.0 (25, 914 744) | 0.3 |
| discourse | 524 | 0.4 | 48.2 | 36.6 | 874.1 (113, 901 252) | 0.9 |

Documents are whole 16 KiB blocks plus the document structure; the id maps are freed at
`END_DOCUMENT`. Images are kept across documents and fill the cache the server manages.
At 8 MiB the same sites keep up to 2 865 KiB of images (238 live) by the last document.

The frame buffer held 365–446 bytes in 22–64 allocations on demand, against 16 378 or
65 530 bytes in one allocation when preallocated. Preallocation raises the peak by
about 16 KiB (2 MiB profile) or 64 KiB (4 and 8 MiB).

### Host runs (Linux x86-64, GCC)

`make memory`. The same streams give the same documents, records, answers, allocation
counts and frame-buffer figures as on the Pentium III. Charged memory is slightly higher
because some structures hold 8-byte pointers: `sw_session` 3.6 KiB against 2.7 KiB,
`sw_image` 40 bytes against 36 (image table 10.6 against 9.6 KiB at 2 MiB, 40.6 against
36.6 KiB at 4 and 8 MiB), and the document structure. Peaks: 841.8, 918.0 and 830.0 KiB
(2 MiB); 1 238.1, 1 398.2 and 1 155.2 KiB (4 MiB); 3 141.4, 3 243.4 and 3 141.4 KiB
(8 MiB), for the three streams in the order above. The 2.5b test program also passed on
the Pentium III with the final build (`sw_test.exe` SHA-256
`2b7bb76bc3ceba2b884be0b97cb60e90d98c23d85534586cea66a5334299528e`): 54 046 passed,
0 failed, 6.8 s; on the host 54 076 passed. The count differs because the budget sweep
takes a number of steps that depends on each vector's peak, which depends on pointer size.

### Workloads beyond a profile

- **A server that does not adapt** (table above): at 2 MiB the client refuses 49 images
  with `CACHE_OVERFLOW`, and answers `DOCUMENT_OVERFLOW` once for the wikipedia page,
  whose cost exceeds the declared budget; the page's objects still fit `doc_bytes_max`
  and are kept, which §9.8 allows. At 4 MiB 17 images are refused. At 8 MiB the stream
  fits. These answers are the intended degradation, not defects.
- **The 8 MiB stream on smaller profiles** (host): at 4 MiB the client refuses 17 images
  with `CACHE_OVERFLOW` and keeps working. At 2 MiB the first 64 KiB frame exceeds the
  client's 16 KiB `max_message`: the decoder stops with `MESSAGE_TOO_LARGE`, as §7.1
  requires, and everything is released.

### Comparison with the design estimates

- **Documents.** The design estimated 256, 48, 96, 176 and 48 KiB for the five sites'
  display trees; measured 256.3, 48.2, 96.2, 176.3 and 48.2 KiB (Pentium III).
- **Images.** Estimated 630 KiB (RGB555) and 318 KiB (PAL8) for wikipedia; measured
  628.2 and 316.0 KiB. Estimated 2 102 KiB for g1 in RGB555, which the 4 MiB cache
  cannot hold; the adapting server keeps the cache at 892 KiB instead.
- **Image table and session.** Estimated 8 KiB (2 MiB) and 26 KiB (4 and 8 MiB);
  measured 9.6 + 2.7 = 12.3 KiB and 36.6 + 2.7 = 39.3 KiB on the Pentium III. The
  estimate assumed 24 bytes per image slot; a slot is 36 bytes on this platform. The
  difference (4 to 13 KiB) is absorbed by the allotment.
- **Peaks.** All peaks stay below the allotment: at most 917 of 1 048 KiB (2 MiB),
  1 394 of 1 882 KiB (4 MiB) and 3 239 of 5 210 KiB (8 MiB). The configured bound
  (frame buffer + documents + image cache + table) is reached only if the server fills
  every budget at once.

**Not established by these runs:** the real Windows 98 heap overhead and fragmentation
(modelled only); memory with streams from a real server; the components not built yet;
a 486DX-class CPU, Windows 95, a 16-bit runtime, or an operating system with little
memory (the test machine has 150 MB available).

## Win32 client, phase A (milestone 2.5c), 2026-12-06

Client sources: `client-win32/` (OpenWatcom v2, `wlink system win95`). Fixtures and
scripts: `make fixtures` (`tests/gen_scenes.py`). All runs use local fixtures; there is
no network yet.

### Method

- **Program.** `SPLITWEB.EXE`, 83 968 bytes, SHA-256
  `1916785f6aa55f47b478da2de547de3382abf7e6bc741607c803d41296e2b445`. It imports only
  KERNEL32, USER32 and GDI32 functions on the project's list of Windows 95 functions
  (two OpenWatcom runtime imports excepted, as in 2.5a), and contains nothing beyond
  the 486 and 387 instruction sets (`make check`).
- **Machine.** The Pentium III of 2.5a and 2.5b, Windows 98 SE (4.10.2222), screen
  1280 × 1024 at 32 bits per pixel (not a palette device), 96 dpi, code page 1252, the 12
  declared faces present. Run through W9xRunner from a local directory, viewport
  640 × 400.
- **Scripts.** T1: the eight scenes (rectangles and borders, text, images in RGB555,
  PAL8 and RGB888, FIXED and STICKY layers, a 100 000-row document with tall images, a
  malformed stream), 20 offscreen screenshots checked against expected pixels on the
  host (`tests/check_shots.py`), clicks, and 20 open-and-release cycles. TS: scrolling
  and panning in odd steps, 192 comparisons of the window with an offscreen rendering,
  and scroll timings. TA: the address-bar rules of D-078. T2, T4, T8: the synthetic
  workloads of 2.5b (five sites; seven navigations with revisits) under each profile.
- **Memory categories**, kept apart:
  - *library charged*: the session's accounting model (8-byte granule + 8 per block),
    as in 2.5b;
  - *program heap requested*: bytes this program requested from its private heap
    (`HeapCreate`), the library's included; not the heap's own overhead;
  - *GDI*: objects this program holds, counted; the band bitmap's size is computed
    (width × height × bytes per pixel), not measured. Font and other GDI memory inside
    Windows is not measured;
  - *committed private*: pages of the process's private address space below 2 GiB
    committed according to `VirtualQuery`. It is neither the working set nor the
    system's memory use, and on Windows 9x it excludes the shared arena where GDI and
    USER keep their objects;
  - operating system consumption is not measured. `GlobalMemoryStatus` is
    system-wide and moved by 100 MB between runs for reasons outside this program.
- **Times** are `QueryPerformanceCounter` around repeated operations, each followed by
  `UpdateWindow`, so they include GDI and the display driver.

### Results (Pentium III)

Every script ended with 0 errors, 0 bytes live in the program's heap and 0 GDI objects
live; after the open-and-release cycles the committed private pages were within 8 KiB
of their level at the start (316 KiB at the start, 316 to 324 KiB after).

| Profile (cap) | Band | Library charged, peak | Program heap, peak | GDI objects, peak | Committed private, max | Full repaint | Scroll of 300 rows |
|---|---|---|---|---|---|---|---|
| 2 MiB (64 KiB) | 1 024 × 16 | 917 KiB | 963 KiB | 35 | 1 212 KiB | 2.2–7.1 ms | 1.3–7.9 ms |
| 4 MiB (256 KiB) | 1 280 × 51 | 1 394 KiB | 1 462 KiB | 35 | 1 520 KiB | 2.1–6.3 ms | 1.0–7.5 ms |
| 8 MiB (1 MiB) | 1 280 × 204 | 3 239 KiB | 3 519 KiB | 35 | 3 500 KiB | 4.2–8.2 ms | 1.3–11.1 ms |

Ranges are over the documents of the workloads. The program heap's peak above the
library's is this program's own buffers, chiefly the screenshot buffers of the test
mode. GDI objects are the band, its DC, a clip region and up to 32 fonts (the workloads
use that many font ids at once).

Scrolling the layers scene by 13 rows and the five-sites workload by 20 rows (TS,
8 MiB profile, per scroll):

| | Full repaint | By copy (`ScrollWindowEx`, D-083) |
|---|---|---|
| Layers scene, 13 rows down / up | 5.3 / 5.1 ms | 0.37 / 0.34 ms |
| Workload, 20 rows down / up | 5.3 / 5.3 ms | 3.5 / 2.4 ms |

On the workload the copy is dominated by the walk of the whole document that finds the
records of each paint (D-084).

Before D-084, a full repaint under the 2 MiB profile took up to 29 ms (25 bands, each
walking every record); with it, 4.7 ms for the same page.

**Manual visual check.** On the same machine, the client was used by hand on the
physical display with the local fixtures: the browser window and address bar, fixture
navigation, rectangles, borders, the declared fonts and windows-1252 characters, RGB555
images, FIXED and STICKY layers, and the synthetic page S09 (two columns, headings,
paragraphs, navigation links, images) rendered correctly, and the address bar showed each
document's URL (after D-085). This is an observation by a person, not a measurement.

In a later regression run (D-085) the display could be read back, and the 29 window
checks of T1 compared the real screen, all identical; whether the display can be read
back depends on its state, which these runs do not control.

**Not established by these runs:** that the display driver's screen copy is right on
the screen in every state (this display cannot be read back; the window checks compare a shadow of
what the window was given, D-082 and D-083); timings on a 486DX-class CPU or with other
display drivers and color depths; Windows 95; GDI and USER memory inside Windows;
memory or timings with a real server.

## Win32 client, phase B (milestone 2.5c), 2026-12-06

The client over TCP against the synthetic server (D-086): the development plaintext
channel, Winsock 1.1, on the Pentium III of phase A. Network scripts: `make fixtures
SW_SERVER=ADDRESS` (`tests/gen_net.py`); the address is written only into the generated,
untracked files.

### Method

- **Program.** `SPLITWEB.EXE`, 97 280 bytes, SHA-256
  `17bbef9efa9ce9b06ccb1a3937567c5e683ae15efb1a4ef777b656cac1d11086`. Imports as in phase
  A plus `FreeLibrary`, `GetPrivateProfileIntA`, `lstrcmpiA`, `GetQueueStatus`,
  `ClientToScreen` and `SetCursorPos`, all on the project's Windows 95 list;
  `WSOCK32.DLL` is not imported but loaded at run time, and its 14 functions are Windows
  Sockets 1.1 functions (`make check`). Nothing beyond the 486 and 387 instruction sets.
- **Machine and network.** The Windows 98 SE machine of phase A (Microsoft `wsock32.dll`
  of Windows 98 SE, Winsock 1.1 requested); the server on a Linux host on the same
  local network, started with `--plaintext --ping-interval 2`. Two link
  conditions: *normal*, and *fragmented*, where the server sends in 113-byte pieces with
  a 2 ms pause after each (`--write-chunk 113 --write-delay 2`), so frames arrive split at
  arbitrary points.
- **Scripts.** N1: connection and negotiation, the page S09, the address bar (an address
  without a scheme, a query and fragment), two link clicks and two BACKs, a server
  `ERROR`, `RESIZE` both ways, 7 s idle with a 2 s keepalive, a connection closed by the
  server inside a document, reconnection, and five disconnect-and-reconnect cycles. NS:
  the scenes of T1 over the network, 14 screenshots with 99 pixel probes checked on the
  host. NW: the five 2.5b workloads, then two BACKs, under each memory profile. NE, NX,
  NB: no server on the port, a transport this version does not have, and a server that
  refuses with `SERVER_BUSY`.
- **Responsiveness**, measured only while a script waits for the server: the *input
  call* is one handling of network input (read, decode, store); the *timer gap* is how
  late a 50 ms timer arrives (WM_TIMER has the lowest priority, so this bounds every
  stall of the message loop); the *pointer latency* is the time from `SetCursorPos`
  moving the pointer one pixel inside the viewport to the `WM_MOUSEMOVE` reaching it,
  every 50 ms (`inputprobe`). Times are `QueryPerformanceCounter`.
- **Memory categories** as in phase A; the network buffers are static (15 361 bytes)
  and counted separately; the system's socket buffers are not measured.
- **Comparisons**: in these runs the display could be read back, and every window check
  compared the real screen; in one earlier run of the development series the last check
  fell back to the shadow (D-083). The two are reported separately.

### Results (Pentium III)

Every script ended with 0 errors, 0 bytes live in the program's heap and 0 GDI objects
live, and every window comparison was identical (N1 10, NS 26, NW 7 per profile, all
against the screen). All 14 NS shots passed their probes.

Workloads, normal link:

| Profile | Format | Received | Library charged, peak | Program heap, peak | Committed private, max | Longest input call | Pointer latency, max |
|---|---|---|---|---|---|---|---|
| 2 MiB | PAL8 | 2 085 280 B | 841 KiB | 907 KiB | 2 540 KiB | 1.5 ms | 0.16 ms |
| 4 MiB | RGB555 | 2 830 122 B | 1 234 KiB | 1 236 KiB | 2 840 KiB | 25.7 ms | 0.13 ms |
| 8 MiB | RGB555 | 3 907 344 B | 3 183 KiB | 3 199 KiB | 4 744 KiB | 37.2 ms | 0.30 ms |

Fragmented link:

| Script | Input calls | Longest input call | Timer gap, max | Pointer latency, mean / max (moves) |
|---|---|---|---|---|
| N1 | 4 325 | 1.3 ms | 102 ms | 0.05 / 0.11 ms (261) |
| NW, 2 MiB | 17 616 | 1.3 ms | 68 ms | 0.05 / 0.14 ms (539) |
| NW, 8 MiB | 28 048 | 1.4 ms | 85 ms | 0.05 / 0.23 ms (1 035) |

The longest input calls of the normal link are 16 KiB slices that store large images; the
pointer never waited longer than 0.3 ms, because a call yields once to waiting input and
the next slice runs after it. Before the progressive redraw was limited to one every
300 ms (D-086), the fragmented 2 MiB run made a full repaint after almost every read and
the timer gap reached 1 047 ms.

Connection behaviour:
- negotiation: PAL8 with the stand-in palette under 2 MiB, RGB555 otherwise, the
  profile's limits, 12 faces, STICKY_LAYERS and IMAGE_STRETCH; the synthetic page,
  `640 × 2 174` with `WIDTH_CLAMPED`, in 166 528 bytes on first load;
- `scene.invalid/page` typed: the address bar shows `http://scene.invalid/page` as
  announced; a query and fragment are kept; clicks reached the server's hit test and
  BACK returned to the page each time;
- keepalive: still connected after 7 s idle with a 2 s interval, so `PING` and `PONG`
  passed both ways (either side closes after 6 s without receiving);
- the server closing inside a document: the status says so, the previous page stays
  shown, and the next navigation opens a new session;
- five disconnect-and-reconnect cycles: library and heap figures fall with the smaller
  page shown, committed private pages 1 920 → 1 792 KiB, nothing left at exit;
- no server on the port: "the server refused the connection" within 1.5 s; a transport
  this version does not have: nothing sent, no fallback; `SERVER_BUSY`: "the server
  refused the session (status 2: too many sessions)".

Local fixture mode, rerun with the same program: T1 (33 screen comparisons, 20 probed
shots), TA and T2 passed.

**Not established by these runs:** Windows 95 (its Winsock 1.1 is a different
implementation), a 486DX-class CPU (input calls of tens of milliseconds here may take
several times longer there, which the slice size bounds but does not measure), links
slower than the fragmented case, packet loss, or the secure transport. Screen
comparisons depend on the display allowing read-back, which these runs do not control.

## Win32 client, phase C (milestone 2.5c), 2026-12-06

Protocol 1.1 in the client (D-087, D-088): Forward, Reload and Stop, and downloads,
against the synthetic server, on the Pentium III of phases A and B.

### Method

- **Program.** `SPLITWEB.EXE` 0.3-2.5cC, 113 152 bytes, SHA-256
  `46101e0b1ee7147160b4a8c9cdd1b9a07b924ad2e97ab07c232e1ee020ca863c`. New imports
  `MoveFileA`, `GetFileAttributesA`, `lstrcatA`, `IsWindowEnabled`, `GetDlgItem` and
  `GetLastActivePopup`, all on the project's Windows 95 list; `GetSaveFileNameA` is
  resolved from `COMDLG32.DLL` at run time. Nothing beyond the 486 and 387 instruction
  sets (`make check`, which also runs the host test of the file-name rules, 36 cases).
- **Server.** `tools/synthetic/server.py --plaintext --ping-interval 2` on the LAN host;
  `--minor 0` to act as a 1.0 server. Download content is a pattern of the offset, so
  each file's CRC-32 is known in advance (`tests/gen_net.py`).
- **Scripts.** NC: Back, Forward, Reload, the button states, a `FORWARD` with no next
  entry, `STOP` and `RELOAD` during a 5 s load. NV: the same client against a 1.0 server.
  ND: downloads complete with a known and an unknown size, declined, two suggested names
  (path and device), cancelled at 20 000 bytes, failed by the server after 3 000 bytes, a
  simulated write failure at byte 10 000, replacing an existing file, a partial name
  already taken, 4 GiB announced, an offer left to expire, a 3 MB download while a page
  is requested, the real Save dialog answered by the script, and a connection closed
  during a 30 MB download. NL: one 100 000 000-byte download. N1 and T1 of phases A and B
  as regressions. Each file is checked by size and CRC-32 on the test machine.
- **Host checks** of the server (`tools/synthetic/check.py`, loopback): every download
  kind, cancellation with data in flight, stalled credit, `max_size`, a second offer
  while one runs, a download across five documents, the navigation controls, a 1.0
  session, fragmented writes, and one 100 000 000-byte transfer. Peak RSS by
  `/usr/bin/time`, one process at a time.

### Results

Host: every check reported 0 problems. The 100 MB transfer took 0.4 s on loopback with
equal CRC-32 at both ends (`1b869dea`); peak RSS was 18.5 MB for the checker and 23 MB
for the server, the same as for small transfers.

Pentium III, Windows 98 SE: N1, NC, NV, ND, NL and T1 (20 probed shots) ended with 0
errors, 0 bytes live in the program's heap and 0 GDI objects live; every window
comparison was identical.

- **Negotiation.** With the 1.1 server: protocol 1.1, features STICKY_LAYERS,
  IMAGE_STRETCH, NAVIGATION_CONTROLS and DOWNLOADS. With `--minor 0`: protocol 1.0, the
  two 1.0 features, Forward, Reload and Stop disabled and nothing sent for them.
- **Navigation controls.** FORWARD and RELOAD brought the expected documents; the
  ignored FORWARD brought nothing and changed nothing; STOP during the slow load left the
  shown document and its URL, and RELOAD during it brought the last document again.
- **Downloads (ND).** Every saved file had the expected size and CRC-32; the cancelled
  download left no file, the failed one a 3 000-byte partial file with the right
  content, the write failure a partial file and no destination; replacement left no
  `.old` file; a taken `.part` name was skipped and left intact; the 4 GiB offer was
  declined without asking; the expired offer was reported as withdrawn; the page
  requested during the 3 MB download arrived and the file was complete. The real Save
  dialog opened with the Windows 95 structure size and returned the typed path. The
  closed connection kept 1 277 952 bytes in the partial file and said so. The program's
  heap live after the downloads equalled its value before them.
- **100 MB (NL).** 100 000 000 bytes in 32.6 s, about 3 000 KiB/s, CRC-32 `1b869dea`.

| | Before | After |
|---|---|---|
| Program heap, live / peak | 206 674 / 208 178 B | 206 674 / 208 178 B |
| Library charged, live / peak | 203 952 / 205 464 B | 203 952 / 205 464 B |
| Committed private | 1 944 KiB | 1 944 KiB |
| System available physical (system-wide) | 169 400 KiB | 129 616 KiB |

  The fall in available physical memory is the system's file cache, which holds part
  of the written file; the process's own memory did not change. During the transfer the
  longest input call took 7.4 ms over 37 449 calls, and a 50 ms timer was at most 81 ms
  late (507 probes), so the window stayed responsive.

**Not established by these runs:** Windows 95 and a 486DX-class CPU (compatibility
targets, not tested on hardware in this phase); a real disk-full condition (simulated
only); the overwrite confirmation of the Save dialog (the automated run chose a new
name; replacement was tested through the script's answer); downloads over 4 GiB, which
this client refuses by design; packet loss and slow links.

### Connection settings and errors (D-089), 2026-12-06

After the first manual check of phase C: the Settings, Connection dialog and the
connection error messages, on the same Pentium III and Windows 98 SE.

- **Program.** `SPLITWEB.EXE` 0.3-2.5cC, 122 368 bytes, SHA-256
  `a917e2a94149b78c8aa4c4c738489a2b777bdfc7d77f4ba9fadab9803bf3bb3b`. New imports
  `AppendMenuA`, `CreateMenu`, `CreatePopupMenu`, `DialogBoxIndirectParamA`, `EndDialog`,
  `GetDlgItemTextA`, `MessageBeep`, `SendDlgItemMessageA`, `SetDlgItemTextA` and
  `WritePrivateProfileStringA`, all in Windows 95. `make check` passes (486 and 387
  instructions only; host tests of the settings checks, 41 cases, and of the file-name
  rules).
- **Servers.** The synthetic server on non-default ports of the LAN host (two at once on
  some runs), one with `--minor 0` and one with `--max-sessions 0`; a port with nothing
  listening; a port with a program that is not a Splitweb server; an address in a
  documentation range with no machine on it; a name under `.invalid`.
- **Scripts.** NK: six invalid values rejected by the dialog with the dialog left open
  (empty server, bad IPv4 address, bad host name, port 0, port 65536, port with letters);
  a change of port during a session; each error class; a correction back to a working
  endpoint; an endpoint change during a download (confirmed; partial file kept); None
  (fixture mode) and back to the network. NK2: a new process started from the INI file
  NK saved uses the saved server, port and home page. NE and NB check the new messages;
  N1, NX, NV (1.0 server) and T1 with its probed shots as regressions.

**Results.** All eight runs ended with 0 errors, 0 bytes live in the program's heap and 0
GDI objects live. Each error was reported with the expected class: refused (Winsock
10061 in the log), not a Splitweb server, no answer in time, name not resolved, busy
server. The 1.1 server negotiated 1.1 and the 1.0 server 1.0 on non-default ports.

**Not established:** the dialog's look and keyboard use by a person (the runs drive it
from a timer); Windows 95.

### Download progress window (D-090), 2026-12-07

The progress window of D-090 on the same Pentium III and Windows 98 SE; the 100 MB
results above are reused, not repeated.

- **Program.** `SPLITWEB.EXE` 0.3-2.5cC, 133 120 bytes, SHA-256
  `ccd7543ab6ac66f441f131f769c27ccbc3fda08d37ff360ee4d1bb01e7c7a70f`. New imports
  `CreateDialogIndirectParamA`, `IsDialogMessageA`, `GetFocus`, `GetWindowTextLengthA`,
  `IsIconic`, `SetRect`, `SystemParametersInfoA` (USER32) and `lstrcpynA` (KERNEL32), all
  in Windows 95; `COMCTL32.DLL` loaded at run time. `make check` passes.
- **Scripts.** NP: a completed download and its end state; rate and time left during a
  30 MB transfer; closing while running (kept); a page requested during the transfer;
  Cancel in the window; a size not announced; a failure on the server; a destination of
  77 and one of 174 characters; closing when complete after a success and not after a
  failure; the window's size and place; screenshots of the window. T1 (with its probed
  shots), ND and NK as regressions.

**Results.** NP, T1, ND and NK ended with 0 errors, 0 bytes live in the program's heap
and 0 GDI objects live; T1's probed shots matched (host check). During the 30 MB transfer the
window showed 2 727-3 456 KB/s and a time left of 5-8 s after 2.6 s. The 77-character
destination was shown as 41 characters (`C:\...\run\` and the name), the 174-character
one as `...` and the end of its name; with the focus, both fields held the whole path.

- **Size and place.** 396 × 269 pixels, centred on the browser window, inside the work
  area (the machine's screen is 1280 × 1024 with small fonts). The size in pixels follows
  the system font, not the resolution: it fits a 640 × 480 screen with a taskbar, and with
  large fonts (125 %) it would be about 495 × 336, which also fits. The resolution of the
  test machine was not changed; these are calculated from the measured size.
- **Responsiveness.** Longest input call 5.4-138 ms and message-loop gap at most
  62-164 ms over NP runs (the gap includes the script's own screenshots); 5.5 ms and
  81 ms in ND. A repeat of NP with logging of input calls over 50 ms logged none; the
  higher values of two earlier runs did not recur and were not traced further.

**Not established:** the window on Windows 95; its look at other resolutions and with
large fonts (calculated only); the question shown when closing a running transfer (the
script answers it); COMCTL32 missing (the text-only fallback is not exercised).

## Browsing server, milestone 2 phase 1, 2026-12-07

The browsing server (`server/browse.py`, D-091 to D-093) against the Win32 client on the
Pentium III (Windows 98 SE, 640x400 viewport, RGB555, `document_budget` 838860,
`image_cache` 3 MiB). Client executable SHA-256 `ccd7543ab6ac66f4...`, unchanged since
2.5c. Server: Linux, Playwright 1.65.3, Chrome Headless Shell 159.0.8154.6 with its
sandbox verified at startup, one Chromium per session; the server and the client on the
same LAN. Script `NR.TXT` (`client-win32/tests/gen_net.py`): two local test pages, then
two public sites typed without a scheme, a resize to 800x500 and back. Two runs, both
`RESULT: ok`, heap 0 and GDI objects 0 at exit; the figures are from the second run,
after images were named by content (the first run sent 2.60 MB in all, the second 1.53
MB). Server times come from the server's log; the client logs no arrival times, so the
time to a visible document is given as the server's time from request to the last byte
written (load, capture, conversion and sending; the client draws when the document is
complete).

**Server side, per session.** Chromium startup 398 ms (plus the startup check, 404 ms,
once per server start). Chromium resident memory, summed over its processes (shared
pages counted in each): 304 MB idle, 347 to 381 MB with the small pages, 559 MB with the
Wikipedia article, 608 MB after the resizes. Server process: 43 to 242 MB; ten
navigations alternating the two sites on the host stayed between 109 and 245 MB (no
growth).

### Local test pages (`server/tests/pages`, test origin)

| Page | Load | Capture | Convert | Objects | Bytes | Request to last byte | Client paint (full) | Client committed |
|---|---|---|---|---|---|---|---|---|
| text.html | 583 ms | 49 ms | 28 ms | 20 text | 2 587 | 664 ms | 0.5 ms | 1 832 KiB |
| boxes.html | 588 ms | 90 ms (screenshot 74) | 74 ms | 25 (7 rects, 16 texts, 2 images) | 6 144 | 757 ms | 0.4 ms | 1 836 KiB |

text.html: 5 characters outside windows-1252 sent as `?`, 2 of them drawn by Chromium
with a fallback font (advances taken from the box width). Text origins on both pages are
within 1/2 px of Chromium's character boxes (`server/tests/test_convert.py`).

### Public sites (results depend on the day's content)

| Site | Load | Capture | Convert | Objects | Bytes | Request to last byte | Client paint (full) | Scroll 300 px | Client committed |
|---|---|---|---|---|---|---|---|---|---|
| news.ycombinator.com | 2 079 ms | 194 ms | 33 ms | 368 (5 rects, 362 texts, 1 image) | 28 350 | 2 311 ms | 1.4 ms | 0.4 ms | 1 856 KiB |
| en.wikipedia.org/wiki/Intel_80486 | 1 146 ms | 1 139 ms (screenshot 738, snapshot 198, fonts 199) | 296 ms | 2 890 (241 rects, 2 625 texts, 17 images) | 776 794 | 2 857 ms | 3.6 ms | 2.1 ms | 2 584 KiB |
| the same, resized to 800x500 | relayout | 938 ms | 289 ms | 2 769 (20 images, 4 new) | 360 213 | 1 687 ms | | | 2 720 KiB |
| the same, back to 640x400 | relayout | 950 ms | 288 ms | 2 890 (1 new image) | 353 774 | 1 745 ms | | | 2 872 KiB |

- Wikipedia: 33 842 characters, 2 sent as `?`; the page is 710 px wide (clamped to the
  viewport) and 18 541 px tall, within the client's document budget (cost 261 946), so
  nothing was truncated. Images are about two thirds of its bytes on first load.
- Hacker News: the vote arrows (CSS background images) are missing; everything else
  matches Chromium's rendering. Wikipedia: the icons drawn with masks are left out, and
  a round button appears as a square.
- Responsiveness during the run: longest input call 33 ms, message-loop gap at most
  60 ms over 202 probes, pointer latency mean 43 us (max 123 us).
- Client memory at the end: library live 1.09 MB, committed 2 872 KiB; 0 after
  disconnecting.
- Legibility (the primary criterion): the client's renderings of both sites (`shot`,
  the client's own drawing of the viewport) are legible and match Chromium's layout. The
  shots are kept with the local records; screenshots of third-party sites are not added
  to the repository.

Not measured here: Windows 95, the 486, low memory, slower links. The positioning model
was validated against Chromium on the host; on the client, Arial, Times New Roman and
Courier New are drawn by Windows at whole-pixel sizes, so glyph shapes differ from
Liberation's while their origins do not (D-091).

### Manual acceptance of phase 1 (2026-12-07)

Observations by the user during manual use, not measurements: Google, g1.globo.com and
the Wikipedia Intel 80486 article were recognizable and legible on the Pentium III;
scrolling the Wikipedia article felt very fast and fluid. Missing background images and
icons, `?` for unsupported characters and incomplete form controls were noted (expected
limits of phase 1). The figures above are the measured results.

## Browsing server, milestone 2 phase 2 (links and navigation), 2026-12-07

Same machines, client executable (`ccd7543ab6ac66f4...`, unchanged) and server versions
as phase 1. Script `NQ.TXT`, written by `server/tests/gen_hwnav.py` with link coordinates
taken from the server's own conversion just before the run (D-094): Wikipedia's Intel
80486 article, an article link in the first screen, Back, Forward, Reload, Back, a link
clicked after scrolling 1 069 px, Hacker News typed, a resize to 800x500 and its "new"
link, Back three times across both sites, back to 640x400, Stop during a 20 s local
page, a local link, a failed navigation (`nosuch.invalid`) and Back.

Two runs. The first reported 2 failed checks of the script itself: Wikipedia's layout
differed between loads (3 665, 3 660 and 3 521 objects for the same article), so after
scrolling the click landed on the neighbouring link, which client and server both
resolved to the same destination and which was followed. The script now accepts any
article there. The second run: `RESULT: ok`, 0 errors, heap 0 and GDI objects 0 at exit.
Figures from the second run.

**Navigation latency** (server: request received to the last byte of the document
written; includes Chromium's load, capture, conversion and sending to the Pentium III):

| Step | Load | Convert | Objects (regions) | Bytes | Request to last byte |
|---|---|---|---|---|---|
| Wikipedia article, typed | 1 431 ms | 407 ms | 3 667 (about 780) | 852 006 | 3 486 ms |
| article link (32-bit computing) | 839 ms | 144 ms | 1 987 | 250 647 | 1 728 ms |
| Back to the article | 863 ms | 315 ms | 3 660 | 295 931 | 2 425 ms |
| Forward | 1 059 ms | 155 ms | 1 990 | 155 484 | 1 894 ms |
| Reload | 837 ms | 152 ms | 1 987 | 155 230 | 1 659 ms |
| link after scrolling | 883 ms | 252 ms | 2 183 | 375 353 | 2 300 ms |
| Hacker News, typed | 1 988 ms | 40 ms | 562 | 47 370 | 2 217 ms |
| resize to 800x500 (no reload) | | 38 ms | 532 | 44 126 | 486 ms |
| HN "new" link | 750 ms | 42 ms | 622 | 52 756 | 969 ms |
| Back (HN) | 745 ms | 41 ms | 532 | 43 258 | 959 ms |
| local page link after Stop | 536 ms | 2 ms | 22 | 2 675 | 569 ms |
| failed navigation (error document) | | | 3 | 471 | 585 ms |

- Back, Forward and Reload load the page again (one history, D-094); images the client
  already holds are not sent again, so revisits cost a third of the first visit's bytes.
- Link regions add about 780 objects to the Wikipedia article (one per link line box);
  its document cost stays within the client's budget.
- **Stop**: the STOP arrived 1.5 s into the 20 s page; no document followed; the next
  link was answered in 569 ms. The address bar kept the shown page's address throughout.
- **Client** (committed memory, VirtualQuery): 1 700 KiB at start, 2 624 KiB with the
  article, 3 164 KiB at most (after the sites), 2 928 KiB at the end; heap and GDI
  objects 0 after exit. Received 3.65 MB in all.
- **Responsiveness**: longest input call 112 ms and message-loop gap at most 104 ms
  over 599 probes (first run: 43 ms and 60 ms); pointer latency mean 46 us, max 170 us.
  The long calls occur while a large document is being received; scrolling itself is
  local and unchanged from phase 1.
- Server: Chromium 368 to 594 MB resident (summed), server process up to 274 MB.

Not measured: hover feedback in the status strip (unchanged client behaviour; not
scriptable in the test mode), Windows 95, the 486.

### Manual acceptance of phase 2 (2026-12-07)

Observations by the user during manual use, not measurements: links worked on real
websites; hovering a link showed its address in the status strip; clicking navigated;
Back, Forward, Reload and Stop behaved as expected; scrolling felt exceptionally fast and
fluid. Resizing worked, but the new layout took about 3 to 4 seconds to appear (by
feel; the measured resize above, Hacker News, took 486 ms from request to last byte, so
the time on larger pages is still to be measured). G1 and Hacker News showed visible
fidelity problems; mathematical expressions and characters outside windows-1252 appear
as `?`. The figures above are the measured results.

## Win32 client: link cursor (D-095), 2026-12-07

Pentium III 933 MHz, Windows 98 SE (4.10.2222), synthetic server on the local network,
client executable `88fa3da549ee1226...`. Script `NH.TXT` (`client-win32/tests/gen_net.py`): the pointer is placed with
`SetCursorPos` and the cursor shown is read back with `GetCursor`, with the status strip's
text. Checked: the hand and "Link: URL" over three different links, the arrow and the
status text over plain text; the footer link brought under a still pointer by scrolling
to the bottom, and gone again after scrolling back; the link under a still pointer gone
with a new document and back after Back; a resize (500x360 and back) with the pointer on
a navigation-bar link; the pointer moved onto the address bar (status text restored);
the cursor after a click that navigates. `NH2.TXT` repeats it with the built-in hand
forced (the Windows 95 fallback).

| Run | Link cursor used | Result |
|---|---|---|
| NH | the system hand (`IDC_HAND`, present on Windows 98) | ok, 0 errors |
| NH2 | the built-in hand (`CreateCursor`, forced) | ok, 0 errors |

Regressions on the same executable: N1 (network) and T1 (scenes, 29 compares and the
screenshot probes): ok. Heap and GDI objects 0 at exit in every run.

Not observed: the cursor's appearance on screen (screen captures do not include the
cursor; the check compares handles); Windows 95, where `LoadCursor` for `IDC_HAND` is
expected to fail and the built-in hand to be used (static reasoning, untested).

## Browsing server, phase 3 checkpoint 3.1 (selective bitmaps, D-096), 2026-12-07

Host only; the client is unchanged.
- **Tool:** `server/tests/compare.py`, one load per page at 640x400. Bitmaps are in
  RGB555 with the Win32 client's 3 MiB image cache as the budget. "Bytes sent" is the
  document as the session encodes it for a fresh client (images, fonts and objects).
- **Comparison:** each capture was converted twice, by the previous converter and by
  the new one, so the comparison excludes live-site variability.
- **Pages:** the deterministic fixture `server/tests/pages/fidelity.html`, g1.globo.com
  and the vitalik.eth.limo article on sub-n-log-n multiplication.

| Page | Bitmaps before → after | By kind (after) | Shared | Over budget | Bytes sent before → after | Image cache used | Document cost before → after |
|---|---|---|---|---|---|---|---|
| fixture | 2 → 7 (6 images) | svg 4, img 1, canvas 1, mask 1 | 1 | 0 | 9 767 → 37 817 | 30 112 | 8 462 → 8 436 |
| G1 | 8 → 20 | img 8, font 8, svg 4 | 0 | 0 | 728 115 → 759 977 | 725 324 | 32 747 → 33 235 |
| vitalik article | 1 → 175 (128 images) | svg 175 | 47 | 7 | 890 445 → 3 139 078 | 3 044 776 of 3 145 728 | 179 247 → 133 523 |

**Visible changes against Chromium**
- **Fixture:** the inline SVG, the masked icon and the SVG diagram appear at their size
  and place. Before, the diagram's labels were drawn as 64 px text across the line. The
  two identical icons share one image, and the visually hidden text is no longer drawn.
- **G1:** the brand bar (nine names in the site's own font), the g1 logo and the search
  and account icons appear. The hero photograph and other CSS background images are
  still missing (checkpoint 3.5).
- **vitalik article:**
  - The FFT diagrams appear as in Chromium, instead of 571 scattered labels.
  - The MathJax formulas (SVG) appear as images at their place in the line, instead of
    `?` runs. One formula image is shared 47 times.
  - The 7 formulas at the bottom of the page that do not fit the client's image cache
    are left out (blank).
  - The document is 3.1 MB, against 0.9 MB before: about 1 s more on the Pentium III at
    the 3 MB/s measured for downloads (estimate, not measured).

**Extraction time on the host**
- The screenshot is now also taken for pages with masks or unmapped fonts (pages with
  images already had it).
- G1: 366–450 ms; vitalik: 713–734 ms.
- Conversion stayed within 80–300 ms, as before.

**Memory**
- The comparison process peaked at 282 MB resident (Python, Pillow, the decoded
  screenshot), and Chromium at 0.7–1.0 GB, as before.
- On the client, image memory stays within the negotiated cache: the bitmaps are
  chosen within it.

## Browsing server, phase 3 checkpoint 3.2 (resize and band captures, D-097), 2026-12-07

Host only; the client is unchanged.
- **Tool:** `server/tests/compare.py`, 640x400, RGB555 bitmaps with a 3 MiB image-cache
  budget.
- **Modes:** each page is extracted in both modes on one load:
  - `full`: one full-page screenshot, as after checkpoint 3.1;
  - `bands`: CDP band captures, the new default.

  The relayout to 800x500 is measured with both waits (`fixed` 300 ms, `settle`) and
  costed in an emulated session that already holds the page.
- **Order effect:** within a load, the first extraction pays for the initial font
  mapping, so the comparison below leaves the `fonts` step out.
- **Variability:** one load per page; live sites vary.

**Extraction (snapshot, capture and conversion, without font mapping), one process:**

| Page | Full | Bands | Band captures | Bitmaps full / bands | Bytes sent full / bands |
|---|---|---|---|---|---|
| fidelity fixture | 161 ms | 67 ms | 1, 59 kpx | 7 / 7 | 37 817 / 37 817 |
| g1.globo.com | 718 ms | 601 ms | 1, 2.7 Mpx | 20 / 20 | 760 154 / 760 154 |
| news.ycombinator.com | 207 ms | 97 ms | 1 | 1 / 1 | 47 197 / 47 197 |
| Wikipedia, Schönhage–Strassen | 1 074 ms | 703 ms | 2, 0.6 Mpx | 17 / 17 | 506 845 / 506 541 |
| vitalik article | 1 285 ms | 1 284 ms | 2, 9.9 Mpx | 175 / 174 | 3 139 078 / 3 109 725 |
| Wikipedia, Intel 80486 | 1 392 ms | 974 ms | 4, 3.1 Mpx | 32 / 35 | 852 861 / 863 568 |

- **Identical output:** where both modes cover the same area, the images and geometry
  are identical.
- **Differences** come from the full screenshot's 16 000 px limit:
  - the 80486 article (18 541 px) gets three more images below it in band mode;
  - on vitalik (17 363 px), one more formula falls outside the image budget, because
    the budget is now shared with the bitmaps below 16 000 px.

**Peak resident memory, each mode in its own process** (sampled every 20 ms):

| Page | Server process, full / bands | Chromium, full / bands | Snapshot + capture + conversion, full / bands |
|---|---|---|---|
| g1.globo.com | 98 / 92 MB | 985 / 980 MB | 828 / 822 ms |
| vitalik article | 132 / 102 MB | 694 / 585 MB | 1 390 / 1 499 ms |
| Wikipedia, Intel 80486 | 121 / 73 MB | 703 / 546 MB | 1 400 / 1 481 ms |

In separate processes, band capture is 6–8 % slower than one full screenshot on the two
bitmap-dense long pages, equal on G1, and faster on sparse pages (above).

**Playwright against CDP:** before the merge rule, the same five G1 bands took 1 101 ms
through Playwright's `page.screenshot(clip)` and 485 ms through CDP
`Page.captureScreenshot`. About 100 ms per call remains on large pages.

**Relayout to 800x500, fixed wait against settle:**

| Page | Wait (fixed / settle) | Relayout total (fixed / settle) | Bytes after resize | Images already held / new |
|---|---|---|---|---|
| fidelity fixture | 305 / 82 ms | 347 / 124 ms | 7 699 | 6 / 0 |
| g1.globo.com | 329 / 133 ms | 1 161 / 904 ms | 1 148 783 | 10 / 11 |
| news.ycombinator.com | 309 / 92 ms | 430 / 193 ms | 43 936 | 0 / 1 |
| Wikipedia, Schönhage–Strassen | 311 / 99 ms | 1 134 / 898 ms | 386 949 | 10 / 8 |
| vitalik article | 322 / 100 ms | 1 820 / 1 529 ms | 3 202 661 | 21 / 28 |
| Wikipedia, Intel 80486 | 314 / 100 ms | 1 344 / 1 174 ms | 426 726 | 25 / 3 |

- **Same layouts:** the layouts after both waits were identical on four pages. On both
  Wikipedia pages, a single small square near the bookmark icon (3.5 px and 18 px) was
  present only after the fixed wait: an animated indicator, not layout.
- **Image reuse after resize:** images whose pixels do not change with the width
  (icons, formulas) are reused (content-hash ids). Those cropped at a new size are sent
  again: G1's photographs, and vitalik's diagrams, which scale with the width.
- **The race (D7):** covered by `server/tests/test_resize.py`. A viewport change during
  the first capture leads to a second capture at the new size, and only that result is
  posted. The session discards an outdated result and lays the entry out again, and
  ignores a RESIZE to the size shown.
- **Remaining resize time on the server:** snapshot, bitmap captures and conversion,
  0.1–1.5 s, plus about 0.1 s of settling. On the client: transfer and decoding (not
  measured in this checkpoint).

## Browsing server, phase 3 checkpoint 3.3 (Unicode and fonts, D-098), 2026-12-07

Host only; the client and the protocol are unchanged.

**Method.**
- **Captures:** `server/tests/compare.py --modes full --save-capture` stored one live
  load of each page at 640x400, with a full-page screenshot and the character
  measurements.
- **Old against new:** each stored capture was converted with the checkpoint 3.2
  converter (HEAD before 3.3, loaded as a separate package) and with the new one,
  using RGB555 and a 3 MiB image budget for the new one. Live pages vary between loads;
  the comparison does not, since both conversions read the same capture.
- **Counts:**
  - `?` counts the question marks in the `TEXT` objects, including those in the page's
    own text;
  - "replaced" counts the characters the converter itself turned into `?`.

**Old against new conversion of the same capture:**

| Page | `?` in text, old / new | Replaced, old / new | Glyph chars (bitmaps) | Compatible | Math letters | Dropped | Bytes, old / new |
|---|---|---|---|---|---|---|---|
| fidelity fixture | 72 / 0 | 72 / 0 | 37 (36) | 9 | 20 | 7 | 38 825 / 55 979 |
| news.ycombinator.com | 2 / 1 | 1 / 0 | 0 | 1 | 0 | 0 | 46 472 / 46 472 |
| Wikipedia, Schönhage–Strassen | 43 / 1 | 42 / 0 | 5 (5) | 1 | 0 | 36 | 506 845 / 509 293 |
| vitalik article | 14 / 11 | 364 / 2 | 5 (3) | 0 | 0 | 0 | see below |
| g1.globo.com | 1 / 1 | 0 / 0 | 0 | 0 | 0 | 0 | 1 029 835 / 1 029 835 |

- **Remaining `?`:**
  - those left on HN, Wikipedia and vitalik are question marks in the pages' own text;
  - vitalik's 2 replaced characters are "≠" at y ≈ 16 500 px, beyond the stored
    screenshot's 16 000 px. In the live band mode below, all 5 glyphs are made.
- **Old vitalik counts:** the old converter's 364 replaced characters on vitalik were
  mostly assistive MathML hidden by `clip: rect(1px, 1px, 1px, 1px)`. Such text is now
  skipped before classification, so it no longer counts.
- **Bytes on vitalik** are dominated by the formula SVG bitmaps and depend on the budget
  (old run without a budget: 3 237 816 B with 89 images omitted by the session; new:
  3 140 419 B, none omitted).
- **Fixture bytes:** the fixture grows by 17 KB, its 36 glyph bitmaps (Greek, arrows,
  operators, emoji, CJK, marks).
- **Wikipedia:** "approximations of ?" now shows π. The 36 dropped characters are U+2060
  word joiners in reference brackets and U+2061.
- **G1:** its numbered list counters are `::before` pseudo-elements in `glbOpenSans`.
  The mapping now reaches them. In this load they were absent from the visible area, so
  the counts are equal.
- **Conversion time without capture** (offline, same process): Wikipedia 289 → 372 ms,
  vitalik 271 → 338 ms. The increase comes from the classification pre-pass and the
  per-cluster work.

**Live band mode** (production path, one load each, `compare.py --modes bands`):

| Page | Snapshot | Convert incl. band captures | Captures | Bitmaps (glyph) | Over budget | Bytes | Peak server / Chromium |
|---|---|---|---|---|---|---|---|
| fidelity fixture | 8 ms | 143 ms | 1 | 43 (36) | 0 | 55 979 | 56 / 377 MB |
| news.ycombinator.com | 38 ms | 105 ms | 1 | 2 (0) | 0 | 46 472 | 75 / 384 MB |
| Wikipedia, Schönhage–Strassen | 317 ms | 1 037 ms | 2 | 22 (5) | 0 | 509 293 | 105 / 579 MB |
| vitalik article | 281 ms | 1 363 ms | 3 | 179 (5) | 8 | 3 111 892 | 186 / 626 MB |

The 8 bitmaps over budget on vitalik are formula SVGs, as in checkpoint 3.2. Glyphs go
first within 1/8 of the budget.

**Compact bitmap study** (`server/tests/maskstudy.py`, investigation only, no format
implemented):
- **Scope:** all bitmaps of four stored captures, as RGB888 crops.
- **Two-colour bitmaps:** a bitmap counts as two-coloured if, after a 3-pixel
  horizontal average (which removes Chromium's subpixel colour fringes), 95 % of its
  pixels lie within 24 units of the line between the border's background and the
  farthest colour.
- **Masks:** for those, 1-, 2- and 4-bpp coverage masks (rows padded to 32 bits) are
  compared with RGB555.
- **Costs:**
  - wire size counts the pixels plus 34 B of image frames per resource, a 4-byte colour
    per resource or draw, and 39 B per `DRAW_IMAGE`;
  - client storage counts 64 + stride × height per resource (`image_cost`);
  - "zlib" is the pixel data compressed at level 6, as a compressing transport would
    carry it.
- **Error:** the mean of the largest channel error against Chromium's pixels (0–255),
  and the share of pixels off by more than 48. RGB555's own error is 0.4–4.4.

| Page | Bitmap area of page | Two-colour / all bitmaps | RGB555 wire (zlib px) | 1-bpp | 2-bpp | 4-bpp | 2-bpp deduplicated pieces | Resources / draws: whole, pieces |
|---|---|---|---|---|---|---|---|---|
| fidelity fixture | 2.1 % | 11 / 42 | 7 134 (1 159) | 1 682 (333) | 1 818 (459) | 2 546 (618) | 1 380 | 11 / 12, 10 / 12 |
| Wikipedia, Schönhage–Strassen | 2.9 % | 12 / 21 | 18 604 (3 763) | 2 412 (823) | 3 648 (1 307) | 5 752 (2 094) | 4 715 | 12 / 12, 31 / 31 |
| vitalik article | 27.1 % | 138 / 147 | 2 783 124 (136 107) | 196 820 (20 521) | 368 484 (37 952) | 713 476 (66 560) | 270 344 | 138 / 176, 361 / 586 |
| g1.globo.com | 16.7 % | 7 / 20 | 98 087 (2 947) | 7 011 (535) | 13 339 (800) | 25 339 (1 256) | 12 811 | 7 / 7, 11 / 11 |

Error of the two-colour bitmaps (mean / share > 48):

| Kind (page) | 1-bpp | 2-bpp | 4-bpp |
|---|---|---|---|
| formula SVGs (vitalik, 135) | 7.5 / 5.2 % | 4.8 / 2.2 % | 2.9 / 1.5 % |
| glyphs (fixture, 6 two-colour of 36) | 13.6 / 10.0 % | 8.3 / 2.5 % | 5.1 / 0.8 % |
| masked icons (Wikipedia, 8) | 5.2 / 4.8 % | 2.1 / 0 % | 0.4 / 0 % |

**Study observations:**
- **Formula bitmaps:** on vitalik (converted here without a budget), 138 of 147
  bitmaps are two-coloured: 2.8 of 6.0 MB of RGB555. The other 9 are large coloured
  diagrams.
  - **Masks:** a 1-bpp mask needs 7 % of RGB555's wire size and client storage, and a
    2-bpp mask 13 %.
  - **Client cache:** those 2.8 MB would take 0.2–0.37 MB of client image cache.
- **Compression:** compression of RGB555 alone gives 20× on these bitmaps on the wire,
  but nothing in client storage. Masks with compression give 70–135×.
- **Deduplicated pieces:** cutting at empty columns and deduplicating 2-bpp pieces saves
  27 % against whole 2-bpp expressions on vitalik, but needs 3.3× the draws (586 / 176).
  It costs more than whole 1-bpp masks. Reuse is limited because glyphs are drawn at
  subpixel offsets and touching glyphs form one piece. On the small sets (fixture, G1)
  pieces are about equal to whole masks; on Wikipedia they cost more.
- **Glyph bitmaps:** most of the fixture's glyph bitmaps are not two-coloured (emoji,
  coloured link text, LCD fringes on small glyphs), so masks fit them less well than
  formulas.
- **Rendering cost on the client** is not measured. A 1-bpp mask maps to a monochrome
  bitmap and a `BitBlt` raster operation, both available on Windows 95. 2- and 4-bpp
  coverage needs software composition into the band being drawn.

## Study 3.4a: mask extraction and Win32 mask rendering (D-099), 2026-12-07

Details and method: `docs/m2/MASK_STUDY.md`; code: `spikes/m2/maskbench/`. The client
and the protocol are unchanged.

**Hardware:** Pentium III 933 MHz, Windows 98 SE, display at 32 bits per pixel. Two
runs of `MASKBENCH.EXE` through W9xRunner, 12 fixture items; the runs agree within
1–2 %.

Scrolling, the whole 640x2473 page of 104 items in 16-row bands, µs per band:

| Empty | RGB555 opaque | 1-bpp `StretchDIBits` ROP | 1-bpp cached bitmap | 2-bpp dithered | 2-bpp via copies | 2-bpp in DIB band | 4-bpp via copies |
|---|---|---|---|---|---|---|---|
| 16 | 198 | 134 | 134 | 133 | 184 | 144 | 287 |

Fidelity on the hardware sheets, mean error against the exact composition, white /
dark / stripes backgrounds:

| Representation | white | dark | stripes |
|---|---|---|---|
| RGB555 opaque | 7.4 | 206.2 | 158.1 |
| 1-bpp | 4.9 | 1.2 | 3.5 |
| 2-bpp | 1.7 | 0.4 | 1.2 |
| 4-bpp | 0.4 | 0.1 | 0.3 |

All mask outputs were identical to the host simulation.

**Storage** of the 12 items: RGB555 196 616 B, 1-bpp 6.6 %, 2-bpp 12.7 %, 4-bpp
25 %.

**Extraction** (host), share of single-coloured items, and how often inference from
flattened screenshots got them wrong:

| Page | Single-coloured, by genuine coverage | Missed by inference | Wrongly accepted by inference |
|---|---|---|---|
| vitalik | 56 of 60 | 0 | 2 |
| Wikipedia | 55 of 59 | 44 | 1 |
| fixture | 9 of 12 | 3 | 1 |

**Host checks:**
- the host build of the composition core is identical to the Python reference;
- `MASKBENCH.EXE` imports only Windows 95 functions, and uses nothing beyond the 486
  and 387 instruction sets.

## Study 3.4a.2: mask benchmark on the Pentium 233 (D-100), 2026-12-07

**Machine:**
- Pentium MMX class, 233 MHz, 64 MB RAM;
- Windows 98 Lite (4.10.2222 "A"; not a Windows 95 verification);
- display 1024x768 at **24 bits per pixel**, where the Pentium III ran at 32;
- timer: QueryPerformanceCounter at 1.19 MHz, 6.7 µs step.

**Runs:** the same `MASKBENCH.EXE` and `MASKS.PAK` as study 3.4a, three runs. Scroll
medians stay within ±2 %, with three outliers. Details: `docs/m2/MASK_STUDY.md` §6.

**Output:** the fidelity sheets are byte-identical to the Pentium III's.

Scrolling, µs per band (median):

| Machine | Empty | RGB555 | 1-bpp | 2-bpp via copies | 2-bpp in 32-bit DIB band (empty DIB band) | 4-bpp |
|---|---|---|---|---|---|---|
| Pentium 233, 24 bpp | 2 288 | 3 363 | 3 109 | 4 349 | 6 077 (5 362) | 4 826 |
| Pentium III, 32 bpp | 16 | 196 | 134 | 184 | 144 (16) | 284 |

Item content only (minus the empty band of the same kind), Pentium 233 / Pentium III:

| Representation | Pentium 233 | Pentium III |
|---|---|---|
| RGB555 | 1 075 µs | 180 µs |
| 1-bpp | 821 µs | 118 µs |
| 2-bpp in band | 715 µs | 128 µs |
| 2-bpp via copies | 2 061 µs | 168 µs |
| 4-bpp | 2 538 µs | 268 µs |

- **2-bpp:** its composition is the cheapest content on the Pentium 233, but the 32-bit
  band costs about 3.1 ms per band to convert to the 24-bit display. So as measured,
  2-bpp is the slowest way to scroll there, and the 3.4a advantage does not hold.
- **1-bpp** stays faster than RGB555 on both machines.
- **The display:** a band copy on the Pentium 233 costs about 140 times the Pentium
  III's, and it dominates scrolling there. A 400-row viewport takes about 57 ms empty,
  78 ms with 1-bpp masks and 84 ms with RGB555 content.

## Study 3.4a.3: 2-bpp masks in a 24-bit band on the Pentium 233 (D-101), 2026-12-07

**Question:** does 2-bpp composition straight into a band of the display's format (24-bit
here) avoid the 32-bit band's conversion seen in 3.4a.2?

**Program and run:**
- `MASKB24.EXE` (`spikes/m2/maskbench/maskb24.c`), with the same `MASKS.PAK`, page and
  16-row bands as 3.4a.2;
- one W9xRunner job, 50.9 s, exit code 0;
- one 3.6 KB summary written at the end, nothing else.

The shared configurations agree with 3.4a.2 within about 1 %. Details:
`docs/m2/MASK_STUDY.md` §9.

µs per band, median of 3 passes:

| Band, method | Fill | Content | Transfer | Total |
|---|---|---|---|---|
| compatible, empty | 367 | 7 | 1 942 | 2 275 |
| compatible, RGB555 | 363 | 1 104 | 1 942 | 3 372 |
| compatible, 1-bpp | 358 | 826 | 1 980 | 3 120 |
| compatible, 2-bpp via 24-bit copies | 366 | 1 514 | 1 939 | 3 789 |
| 32-bit DIB, 2-bpp | 536 | 774 | 4 845 | 6 115 |
| 24-bit DIB, 2-bpp | 358 | 768 | 1 950 | 3 031 |
| 24-bit plain memory, 2-bpp | 172 | 766 | 1 983 | 2 885 |

- **The 32→24-bit conversion** costs about 2.9 ms per band. Without it, the 2-bpp
  blending (about 770 µs) is the cheapest content.
- **A 400-row viewport:**
  - 2-bpp: 76 ms in a 24-bit DIB band, 72 ms in plain memory;
  - 1-bpp: 78 ms;
  - RGB555: 84 ms.
- **Validation in memory:** 540 of 540 cells correct, every mask pixel exact.
- **Resources:**
  - bands of 30 720 bytes;
  - heap peak 678 KB;
  - at most 21 GDI objects alive, none left at exit.

## Study 3.4a.4: masks at 16 bits per pixel on the Pentium 233 (D-102), 2026-12-07

**Program and run:**
- `MASKDEP.EXE` (`spikes/m2/maskbench/maskdepth.c`), with the same `MASKS.PAK`, page and
  16-row bands as 3.4a.2 and 3.4a.3;
- display set to 16 bits per pixel by the operator; the program detected **5-6-5**
  from the raw pixels;
- one W9xRunner job, 56.5 s, exit code 0, one 5.4 KB summary.

Details: `docs/m2/MASK_STUDY.md` §10.

µs per band, totals (median of 3 passes); the Pentium III and 24-bit columns come from
the earlier studies:

| | Pentium III, 32 bpp | Pentium 233, 24 bpp | Pentium 233, 16 bpp |
|---|---|---|---|
| empty band | 16 | 2 275 | 1 500 |
| RGB555 | 196 | 3 372 | 1 947 |
| 1-bpp | 134 | 3 120 | 2 332 |
| 2-bpp in a DIB band of the display's format | 144 | 3 031 | 2 280 |
| 2-bpp in a 32-bit DIB band | 144 | 6 115 | 3 919 |

- **Exactness.** At 16 bits, 2-bpp composed in the display's format (5-6-5) matches
  `maskcore` bit for bit, and costs the same as 1-bpp.
- **Speed.** RGB555 is the fastest content at 16 bits: 447 µs per band, against about
  800 for either mask.
- **Brushes.** 1-bpp drawn with a plain brush comes out non-uniform at 16 bits, with
  errors up to 14. This is consistent with brush dithering. A nearest-colour brush is
  untested at this depth.
- **Resources:**
  - bands of 20 480 bytes;
  - heap peak 632 KB;
  - at most 19 GDI objects alive, none left at exit.

### 8 bits per pixel (D-103)

**Run:**
- the same executable;
- display set to 256 colours by the operator (palette device, 20 reserved entries);
- one W9xRunner job, 41 s, exit code 0, one 4.9 KB summary, 0 validation failures.

Details: `docs/m2/MASK_STUDY.md` §11, and the architecture across depths in §12.

µs per band, totals (median of 3 passes):

| | P233, 24 bpp | P233, 16 bpp | P233, 8 bpp |
|---|---|---|---|
| empty band | 2 275 | 1 500 | 650 |
| RGB555 | 3 372 | 1 947 | 1 172 (halftone palette) |
| 1-bpp | 3 120 | 2 332 | 1 339 (compatible bitmap, coarse colour) / 1 713 (8-bit DIB, accurate) |
| 2-bpp, display format | 3 031 | 2 280 | not composed |
| 24-bit DIB band, RGB555 | – | – | 4 025 |

- **Colour.**
  - RGB555 with the halftone palette: largest error 33, none over 48. With the default
    palette: largest 111, 12.7 % over 48.
  - 1-bpp with a plain brush on the compatible bitmap is dithered (66 % of covered
    pixels non-uniform).
  - On the 8-bit DIB band, 1-bpp is uniform and within 28.
- **Speed.** RGB555 is the fastest content at 8 bits. Masks cost 15–46 % more per band.
  A 24-bit intermediate band is ruled out.
- **PAL8.** Its drawing against RGB555 was not measured.
- **Resources:**
  - bands of 10 240 bytes;
  - heap peak 682 KB;
  - at most 14 GDI objects alive, none left at exit.

## Study 3.4a.5: palettes, PAL8 and brush colours at 8 bits (D-104), 2026-12-07

**Program and run:**
- `MASKPAL.EXE` (`spikes/m2/maskbench/palbench.c`), with the same `MASKS.PAK`, page and
  16-row bands as 3.4a.4;
- the Pentium 233 at 256 colours;
- one W9xRunner job, 27 s, exit code 0, one 7 KB summary, 0 validation failures.

Details: `docs/m2/MASK_STUDY.md` §13.

µs per band, totals (median of 3 passes):

| | none (the client today) | identity palette realized |
|---|---|---|
| empty band | 641 | 643 |
| RGB555 | 1 170 | 1 188 |
| PAL8, colour table | 1 051 (stand-in) | 977 (identity), 1 056 (stand-in) |
| PAL8, index table | – | 916 |
| 1-bpp, palette brush | – | 1 476–1 485 |
| 1-bpp, 8-bit DIB band | – | 1 687 |

- **Storage of the workload** (12 items):
  - RGB555 196 616 bytes of data, PAL8 98 484, 1-bpp 12 940, 2-bpp 24 960;
  - wire bytes within 1 % of the data;
  - PALETTE 776 bytes once.
- **Colour.**
  - With no palette realized, images show only the 20 static colours (errors up to
    102–111).
  - With the identity palette, PAL8 is exact and RGB555 within 33.
  - Palette brushes give exact, uniform 1-bpp colour. Plain brushes are dithered.
- **Palette steps:**
  - first realization 25–29 ms; steady state 10 µs;
  - `GetNearestPaletteIndex` 68 µs per call.
- **Resources:**
  - heap peak 669 KB;
  - at most 12 GDI objects alive, none left at exit.

### 16 bits per pixel: brush colours (D-105)

**Run:**
- the same executable, on the Pentium 233 set back to 16 bits (5-6-5 detected);
- one W9xRunner job, 41 s, exit code 0, one 6 KB summary, 0 validation failures.

1-bpp masks, totals in µs per band (compatible bitmap / 5-6-5 DIB band); 64 115 covered
pixels:

| Brush colour | compatible bitmap | 5-6-5 DIB | uneven pixels | largest / mean error |
|---|---|---|---|---|
| plain | 2 319 | 2 298 | 16 360 | 14 / 6.6 |
| `GetNearestColor` | 2 280 | 2 263 | 0 | 10 / 5.7 |
| snapped, bit replication | 2 314 | 2 298 | 34 135 | 14 / 8.9 |
| snapped, zero low bits | 2 273 | 2 246 | 0 | 14 / 10.8 |

The empty band was 1 499 and 1 490. Details: `docs/m2/MASK_STUDY.md` §14. The study's
consolidated table is in §15.


## Checkpoint 2.5e: Win32 client 8-bit palette (D-108), 2026-12-07

**Host** (no hardware): `make check` in `client-win32`:
- `palcore`: 1222 checks, 0 failures;
- `pal.c` against the palette display mock: 45 checks, 0 failures;
- both under ASan/UBSan;
- imports on the Windows 95 list, instructions within the 486 and 387 sets.

The test log is now kept in memory and written at exit, when its 32 KiB buffer fills,
or on a failure line. This limits disk writes on the flash-storage test machine.

### Direct-colour regression, Pentium 233, Windows 98 Lite, 16 bits per pixel (5-6-5)

Run: one W9xRunner job, script `TR.TXT`, client 0.3-2.5e (exe SHA-256 `897928c12c57ed00…`).
- No screenshots.
- About 370 KB copied: the program, the INI and eight small scene fixtures.
- Only the log collected.
- 10.6 s, exit 0, `RESULT: ok`, 0 errors, 0 checks skipped.

| Check | Result |
|---|---|
| Palette module | inactive at 16 bits (`palette expect off`); solid colours RGB, PAL8 with the stand-in colour table |
| Rendering against the window's shadow | 14 of 14 compares identical: rectangles, text, RGB555, PAL8 (stand-in), RGB888 images, layers at two scroll positions, the page scrolled and panned, after address-bar navigation |
| Address bar | scheme-less address, typed URL and a missing fixture: the expected status and address |
| Broken stream | first document accepted, then the stream stopped, as expected |
| Page repaint, 640×400 | 56.1 ms per full repaint (29 records drawn) |
| Scrolling, 300 rows | 35.2 ms per scroll (copy) |
| 20 open/release cycles | heap back to 0 bytes; GDI objects 5 live before and after |
| Exit | heap live 0, GDI objects live 0 (peak 16, 153 created) |

Not covered by this run:
- network navigation (protocol unchanged; HELLO differs only for PAL8 on a palette
  display);
- the 256-colour path, which waits for the operator's display change: script `TP.TXT`,
  one job.

### 256 colours, Pentium 233, Windows 98 Lite

Run: one W9xRunner job, script `TP.TXT`, same executable as the 16-bit regression
(`897928c12c57ed00…`).
- About 320 KB copied, only the log collected, no screenshots.
- 5.5 s, exit 1: **`RESULT: FAILED`, 2 errors**. Not retried, per the storage
  restrictions.
- Display 1024×768, 8 bits, palette device with 256 entries, 20 reserved.

**Passed:**

| Check | Result |
|---|---|
| Identity palette | from `CreateHalftonePalette`; first foreground realization at start-up: 256 of 256 system entries equal, 256 indices show their colour, 256 on their own entry |
| PAL8 accuracy, foreground | index table and colour table both exact (largest channel error 0) |
| Realization with 256-index verification | foreground mean 340 µs (largest 496); background mean 329 µs (510); verification alone mean 265–275 µs (largest 413) |
| Colour lookups (fills, text) | cold 51.6 µs each (one search of the 256 entries); cached 0.28 µs each; 64 misses then 6 400 hits |
| PAL8 drawing, 640×16 | index table 222 µs, colour table 232 µs per draw |
| Full repaint, PAL8 document, index table | 37.5 ms (640×400) |
| PAL8 fixture, both tables | window (shadow) identical to the offscreen rendering |
| Quiet interval, 500 ms | 0 palette messages, 0 realizations, 0 paints |
| Another window realizes other colours | 1 `WM_PALETTECHANGED`, 1 background realization, 1 viewport paint; the probe found 20 of 256 indices showing their colour, so the colour table was used |
| Activation (`WM_QUERYNEWPALETTE`) | 13.9 ms, including the foreground realization (234 entries mapped) and the verification; then 34.3 ms repaint |
| After activation | 1 realization and 1 paint; the `WM_PALETTECHANGED` caused by this program was ignored; no further cycles. Index table again, error 0 |
| New palette generation (stand-in layout) | the session that declared the old palette used the colour table (largest error 25: nearest colours). The index table would have given error 255. A new session used the index table, with error 0 |
| Resources | heap back to 0 after 5 cycles; GDI objects live 7 before and after; exit heap 0, GDI 0 (peak 18) |

**Failures and findings** (not yet corrected; proposals in ROADMAP 2.5e):

1. **The page fixture's compare differed in 33 669 pixels** (first at 0,64).
   - That fixture's images are RGB555 photographs. At 256 colours GDI converts them to
     palette colours, and the result evidently depends on how the image is cut into
     the calls that draw it: paints draw whole bands, the compare draws 16-row chunks.
     This is a hypothesis, not confirmed.
   - PAL8 images, which the client requests at 8 bits in network mode, compared
     identical with both tables.
2. **`palette other same` could not create its test window.** This is a test-code
   defect: on the second use `CreateWindowExA` was given an uninitialized instance
   handle. The "same colours in another order" case and the second timed activation
   were therefore not measured.
3. **Finding (in the passed rows): background realization did not remap the palette.**
   - With another window's colours in the system palette, every index was still on its
     own system entry after this program's background realization.
   - Both the index table and the colour table therefore showed the other palette's
     colours, with a largest channel error of 255.
   - The colour table did not help, because it resolves through the same stale palette
     mapping.
   - The probe detected the loss correctly. The host mock assumed a remap and does not
     reproduce this behaviour.

### 256 colours, second run (D-109 executable), Pentium 233, Windows 98 Lite

Run: one W9xRunner job, script `TP.TXT` with the RGB diagnostics, client 0.3-2.5e
with the D-109 corrections (exe SHA-256 `97d282ebcd4fcdd3…`).
- About 330 KB copied, only the log collected (17.5 KB), no screenshots.
- 7.1 s, exit 1: **`RESULT: FAILED`, 5 errors**. Not retried, per the storage
  restrictions.
- Display unchanged: 1024×768, 256 colours.

**Passed:**

| Check | Result |
|---|---|
| Identity palette, foreground | 256 of 256 system entries equal, 256 indices show their colour, 256 on their own entry; index and colour tables exact (error 0) |
| Realization with 256-index verification, foreground | mean 340 µs (largest 590); verification alone mean 258 µs (largest 364) |
| Colour lookups | cold 51.0 µs each (64 colours), cached 0.275 µs each; 64 misses then 6 400 hits |
| PAL8 drawing, 640×16 | index table 218 µs, colour table 227 µs per draw |
| Full repaint, PAL8 document, index table | 37.5 ms (640×400) |
| PAL8 fixture, both tables; window after each palette change | window (shadow) identical to the offscreen rendering (4 compares, one of them during another window's palette) |
| Quiet interval, 500 ms | 0 palette messages, 0 realizations, 0 paints |
| Another window realizes a palette (other colours, and the same colours in another order) | each time 1 `WM_PALETTECHANGED`, 1 background realization, 1 viewport paint; the probe found 20 of 256 indices correct and selected the colour table |
| Activation (`WM_QUERYNEWPALETTE`), twice | 11.5 ms and 14.5 ms including the foreground realization (234 and 236 entries mapped) and the verification; repaint 36.3 and 33.8 ms; exact colours restored (error 0, index table) |
| After each activation | 1 realization and 1 paint; the `WM_PALETTECHANGED` caused by this program ignored; no further cycles |
| New palette generation (stand-in layout) | old session: colour table (error 25: nearest colours; the index table would give 255); new session: index table, error 0 |
| Test helper `palette other same` | the window is created on the second use (D-109 fix confirmed) |
| Resources | heap back to 0 after the open/release cycles; GDI objects live 7 before and after; exit heap 0, GDI 0 (peak 19) |

**Failures:**

1. **Background remap (D-109) not effective.** With `UnrealizeObject` before the
   background realization, the result was the same as without it:
   - 20 of 256 indices showed their colour, all 256 still on their own system entry;
   - `palette nearest` (colour table and index table): 22 of 256 indices showed the
     nearest system colour, 234 stale; after the rearranged palette, 20 nearest, 236
     stale;
   - with the same colours in another order, the colour table gave a largest channel
     error of 255, although every declared colour was present in the system palette;
   - the background realization with verification now takes 29.8 ms on average
     (largest 30.1 ms), against 329 µs without `UnrealizeObject` in the first run. The
     verification alone stayed at 265 µs.

   Restoration on reactivation is unaffected. The cause of the kept mapping is not
   established (see ROADMAP 2.5e).
2. **The page fixture's compare differed again in 33 669 pixels** (first at 0,64), the
   same count as in the first run.

**RGB555 diagnosis** (report only; the compare criterion is unchanged):
- **Slicing:** an RGB555 gradient (192×96) drawn in 16-row slices, and split in two at
  rows 1, 7, 16, 37 and 64, gave 0 different pixels from one call.
- **Position:** the whole image moved by 1, 2, 3, 4, 8 and 16 rows or columns gave 0
  different pixels.
- **Mapping:** GDI's conversion is not a pure nearest-colour search: 3 188 of 18 432
  pixels were not the nearest system colour of their source; 86 distinct indices were
  used.
- **Renderer seams:** the page's rows drawn as one area and as two (rows 0–95, 128–223
  and 256–351, split at +1, +16 and +37) gave 0 different pixels.

Conclusions so far:
- The RGB-to-palette conversion is deterministic and does not depend on band
  boundaries, slices or position. That rules out position- or slice-dependent
  dithering, and it means scrolling is not affected by it.
- The renderer draws the same pixels however an area is divided.
- The window copy (shadow) was written at paint time and differs from a fresh offscreen
  rendering. The remaining candidates are the palette state at paint time, or the
  shadow round trip (band → shadow → band). That is, the comparison methodology rather
  than GDI dithering or the renderer. **Not established**; a further diagnosis is
  proposed in ROADMAP 2.5e.

### 256 colours, diagnostic run (report only), Pentium 233, Windows 98 Lite

Run: one W9xRunner job, script `TD.TXT`, client 0.3-2.5e with two report-only test commands
(`palette rgbcmp`, `palette remap`; exe SHA-256 `3ee283f15a3fa894…`).
- About 340 KB copied, only the log collected, no screenshots.
- 6.7 s, exit 0, `RESULT: ok`.
- Heap and GDI objects back to 0 at exit (GDI peak 18).

**Page compare (RGB555 fixture):**

| Measurement | Different pixels |
|---|---|
| 24-bit compare (the existing method), as shown | 33 669 (first at 0,64) |
| Raw 8-bit device indices, window copy (shadow) against a fresh rendering | 0 |
| Rendering inside a paint's palette selection on the window DC, against plain | 0 |
| Round trip band → shadow → band | 0 |
| After a forced repaint: 24-bit compare / raw indices | 33 669 / 0 |

**Cause established: the comparison methodology.**
- The window copy and the offscreen rendering hold identical device indices.
- The difference appears only in the 24-bit read-back: `GetDIBits` through the screen DC,
  which holds the default palette, converts the same 8-bit indices to different colours
  in the two reads.
- It is not GDI dithering, the renderer or the shadow.
- At 8 bits, read-backs through `GetDIBits` with the screen DC are therefore not a
  faithful record of what is displayed.

**Background remap.** Each variant draws indices 0–255 and reads the device indices back.
Each is graded against the declared colours and the current system palette:
- exact colours;
- indices on their own entry;
- indices showing the nearest available colour;
- stale indices (on their own entry although a closer colour exists).

"Window DC (shown)" draws into the window and copies the window's device indices back.
That is what the screen shows; the screen's 24-bit read-back is not used. The
foreground control ran first. Every variant, including the window read-back, was exact
in the foreground: 256 exact, 256 on their own entry.

| Variant (another window's palette in the foreground) | Other colours: nearest / stale / largest error | Same colours, another order: exact / stale |
|---|---|---|
| Band DC as is | 22 / 234 / 255 | 20 / 236 |
| Band DC realized again | 22 / 234 / 255 | 20 / 236 |
| `UnrealizeObject`, then band DC realized (D-109) | 22 / 234 / 255 | 20 / 236 |
| Palette deselected and reselected | 22 / 234 / 255 | 20 / 236 |
| Fresh memory DC | 22 / 234 / 255 | 20 / 236 |
| Fresh palette object (same entries and flags), fresh DC or band DC | 22 / 234 / 255 | 20 / 236 |
| **Explicit map** (index table of the nearest system entries), band DC | **256 / 0 / 51** | **256 / 0** |
| **Palette of the current system colours** (flags 0), colour table | **256 / 0 / 51** | **256 / 0** |

Notes:
- No variant of realizing the identity palette changed its mapping: device index i
  stayed index i. The explicit map works because of that: 256 of 256 indices landed on
  the chosen entry.
- Through the window DC with the identity palette, 64 of 256 indices did not keep their
  own entry with the other colours; the cause is not established. With the system-colour
  palette, the window DC and the band DC gave the same result (nearest 256).
- With the same colours in another order, both working approaches were exact (error 0).
- The largest error of 51 is the best the other palette allows: every index showed the
  nearest available colour.

**Costs** (single measurements, one job):

| Operation | Time |
|---|---|
| `UnrealizeObject` | 18–20 µs |
| The band DC's realization after it | 21–40 ms (this is the extra time of D-109) |
| Realization without it | 25–40 µs |
| Explicit map (system palette read and 256 nearest searches) | 6.7–13.0 ms |
| System-colour palette created and realized | about 21 ms |
| Activation after the diagnostics | 13.9 and 14.7 ms; repaint 34.8 and 35.4 ms; exact restoration (index table, error 0) |
| Notifications | no variant caused a `WM_PALETTECHANGED`; 1 realization and 1 paint per palette change |

Colour lookups after an invalidation cost one cold search per distinct colour (51 µs,
measured above); repeats stay cached (0.28 µs).

### 256 colours, D-110 validation run, Pentium 233, Windows 98 Lite

Run: one W9xRunner job, script `TP.TXT` (revised), client 0.3-2.5e with D-110 (exe
SHA-256 `3e0f3d33abc57ce9…`, 163 328 bytes).
- About 344 KB copied, only the log collected, no screenshots.
- 8.5 s, exit 1: **`RESULT: FAILED`, 4 errors**, all from the new `palette solid` test
  (below). Not retried.

**Passed:**

| Check | Result |
|---|---|
| Foreground colours | identity palette, index and colour tables exact (error 0); 256 of 256 declared colours on their own entry |
| Background, PAL8 (other colours) | system-colour palette, colour table: 256 of 256 indices show the nearest system colour, 0 stale, largest error 51 (the best the other palette allows) |
| Background, PAL8 (same colours reordered) | colour table exact (error 0); 256 nearest, 0 stale; index table not used |
| Background, RGB555 image | largest channel error 43, nearest system colours 37, excess 19; within the bound (nearest + the foreground's GDI excess of 10, so 47) |
| Background, fills | every pixel the nearest system colour of its fill colour (8 colours) |
| Restoration on reactivation, twice | identity palette verified, index table exact (error 0) |
| Raw-index compares | 8 of 8 identical: RGB555 page and PAL8 fixtures, in the foreground and in the background, after 5 scrolls of 300 rows in the background, after each activation |
| Renderer seams (page) | 0 |
| Realization with verification | foreground mean 347 µs (largest 614); background with the palette kept 499 µs; background with a new system-colour palette 38.6 ms (largest 41.1) |
| Colour lookups | cold 54.6 µs, cached 0.26 µs; the cache was emptied at every drawing-palette change (20 resets in the run) |
| PAL8 drawing, 640×16 | index table 222 µs, colour table 232 µs |
| Full repaint, PAL8 document (index table) | 44.5 ms (640×400) |
| Scrolling in the background (page, 300 rows) | 37.9 ms per scroll (copy) |
| Activation | 56.3 ms and 23.1 ms (identity reselected, realized and verified; system-colour palette deleted); repaint 28.5 and 34.7 ms |
| Notifications | quiet interval: 0 messages, 0 paints. Per palette change: 1 `WM_PALETTECHANGED`, 1 realization, 1 paint. Per activation: 1 realization, 1 paint, the program's own `WM_PALETTECHANGED` ignored. No further cycles |
| Generation rule (fallback layout) | old session: colour table; new session: index table, error 0 |
| Resources | heap 0 after the open/release cycles; GDI objects live 7 before and after (9 while the system-colour palette and the other window's palette existed); exit heap 0, GDI 0 (peak 20, 55 created) |

**Failures: `palette solid`, a test defect (4 runs, foreground and background).**
- The test draws its text at y = 0 in a 16-row bitmap through the band's DC, which uses
  `TA_BASELINE` alignment. The glyphs therefore fall above the bitmap and only the fill
  is drawn.
- Every pixel was the nearest system colour of its fill (0 wrong pixels in all four
  runs), but the text colour was never sampled: "8 pairs with a colour missing".
- Text colours go through the same `pal_color` path as fills, but this run does not
  verify them on hardware.
- Correction proposed: draw the test text at its baseline (or with `TA_TOP` inside the
  test), then one more short job.

### 256 colours, D-110 final validation, Pentium 233, Windows 98 Lite

Run: one W9xRunner job, script `TP.TXT`, client 0.3-2.5e with D-110 and the corrected
`palette solid` test (exe SHA-256 `baea5a2386380d92…`, 163 840 bytes; the same
executable was in the manual package until 2026-12-08; it now holds the 0.3-M2 client).
- About 344 KB copied, only the log collected, no screenshots.
- 8.4 s, exit 0, **`RESULT: ok`, 0 errors, 0 checks skipped**.

The production code is unchanged from the previous run; only the test helper changed.
- **Text colours.** `palette solid` now places its text at the band DC's baseline and
  samples the glyph pixels.
  - Foreground and background, twice each: every pixel was the nearest system colour of
    its fill or text colour.
  - At least 106 glyph pixels in the text colour per pair, over 8 pairs. No pair had
    equal nearest colours.
- **Repeated from the previous run with the same results:**
  - foreground exact (error 0);
  - background PAL8 256 nearest and 0 stale, exact when the colours are reordered;
  - RGB555 in the background: largest error 43, within the bound of 47;
  - 8 of 8 raw-index compares identical, including after 5 scrolls of 300 rows in the
    background;
  - restoration exact twice;
  - one message, realization and paint per change; no extra cycles;
  - heap 0, GDI objects 7 before and after the cycles; exit heap 0 and GDI 0 (peak 20).

**Timings** (single run; several differ from the previous run on the same machine):
- Background palette rebuilt: 38.3 ms. Kept: 0.52 ms.
- Colour lookups: cold 54.6 µs, cached 0.25 µs.
- Activation 34.8 and 22.7 ms; repaint 50.9 and 34.7 ms.
- Foreground realization with verification: mean 1.6 ms, because of one 25 ms outlier
  among 20.
- PAL8 bench: index table 287 µs, colour table 811 µs (previous run 222 and 232 µs).
- Full repaint 38.7 ms; scrolling 300 rows 37.9 ms.

The outliers were not investigated: they are single measurements on a machine with
background activity, and no further benchmarks were authorized. Manual acceptance is
pending.

### Manual acceptance observations, 2026-12-07

From the operator's manual browsing; not measurements.
- **256 colours:** G1 shows a significant visual improvement.
- **24 bits** (the palette code of 2.5e is inactive; the client offers RGB888), defects
  on three pages:
  - Noema: blank content;
  - GitHub source view: blank code;
  - KaTeX: incomplete expressions.
- The host investigation is in `docs/m2/PHASE3_PLAN.md` §5. None is attributed to 2.5e:
  - GitHub: a server extraction cause, established;
  - KaTeX: the glyph image budget;
  - Noema: not reproduced on the host.

### Server corrections after the manual findings (D-112), host only, 2026-12-07

Reveal of `content-visibility: auto`, colours resolved by Chromium, transparent text
(details in `docs/m2/PHASE3_PLAN.md` §5.6). Chromium on the host; no hardware runs.

| Page, viewport | Reveal | Page height | Result |
|---|---|---|---|
| GitHub source view, 640x400 | 4 elements, 88 ms | 2 102 px (was 2 882) | code complete (was blank) |
| the same, 800x600 / 1000x600 / 1280x800 | 4, 86–154 ms | 2 009–2 069 px | code complete |
| Noema, KaTeX, G1, 1000x600 | 0, 6–19 ms | unchanged | Noema and KaTeX objects and bitmaps unchanged |

- Colour resolution: 0–16 ms per capture.
- The browsing server with the scripted client (GitHub, RGB888, 640x400 then
  1000x600): 107 270 bytes, 0 problems.

## Protocol 0.1 on hardware (D-114), 2026-12-08

One job of the test script N01 (`client-win32/tests/gen_net.py`) on the Pentium 233
(Intel family 5 model 4, 64 MB, Windows 98 Lite, reported as 4.10.2222 "A"). Client
0.3-2.5e, protocol 0.1, SHA-256 `86170323666d7d6e31711631d5efaf721daf96b8af08046d08affc1f7f84ad93`,
163 840 bytes. Three synthetic servers on the LAN: 0.1, a 0.2 emulation
(`tools/synthetic/other_version.py`) and a 1.1 build from Git (commit 9391363). Log
only, no screenshots; 12 895 bytes collected. Run time 11.6 s, exit 0, `RESULT: ok`
(0 errors).

Display, detected and not changed: 1024x768, 24 bits per pixel, no palette device,
96 dpi, screen read-back available. The 2.5e palette code is inactive at this depth.

| Check | Result |
|---|---|
| Refusal by the 0.2 server, twice | status strip: "incompatible protocol: the server does not support version 0.1. It says: client 0.1 not supported; server speaks 0.2"; no session; program heap 40 224 bytes and 3 GDI objects after each refusal (no growth) |
| Refusal by the 1.1 server | "the server closed the connection" only: that build closes without reading the client's bytes, so the reason is lost (server log: client version 0.1 refused). Recorded, not asserted |
| Reconnection to the 0.1 server | session with features 2, 3 and 7; the home page (103 records) shown |
| Navigation | NAVIGATE, BACK, FORWARD, RELOAD each produced a new document; STOP during `test.invalid/slow` abandoned the load and kept the shown page ("Stopped.") |
| Image cache | `images-rgb555` first visit 16 198 bytes with 2 images registered; the two later visits 386 bytes each, 0 registered (images reused from the client cache) |
| Resource accounting | library charged live 219 664 bytes (peak 236 544) after the first image page, unchanged after Back, the revisit and the end; GDI objects 14 live (11 fonts); private committed memory 1 824 KiB at start, 2 116 KiB at the end |
| Exit | heap live 0, GDI objects live 0 (peak 14) |
| Network | sent 1 872, received 186 133 bytes; longest input call 21.6 ms; the 1 s message-loop gap is a scripted sleep |

### Manual browsing observations, protocol 0.1, 2026-12-08

From the operator's manual browsing with the 0.1 client and the browsing server; not
measurements.
- GitHub SmoothPoincare.lean source view: ordinary text shown correctly, which confirms
  the server correction of D-112 on hardware.
- Wikipedia browsing and link navigation work.
- Wikipedia "Fastest Fourier Transform in the West": main text, links, borders and the
  FFTW logo shown; most infobox text and some other text missing, apparently with their
  layout space kept. Added to the corpus for checkpoint 3.6 (`docs/m2/PHASE3_PLAN.md`);
  cause not established.
- An OpenRouter "state of AI" page took about 20 s to open. The server log showed
  activity, but the client gave little loading feedback. The split between server
  processing, transfer and client rendering was not measured. Feedback improvements are
  in the ROADMAP backlog.

## Scroll position on hardware (protocol 0.2, D-115), 2026-12-08

One job of the test script NF (`client-win32/tests/gen_net.py`) on the Pentium 233
(Intel family 5 model 4, 64 MB, Windows 98 Lite, reported as 4.10.2222 "A"). Client
0.3-2.5e, protocol 0.2, SHA-256 `130d396ac7bed77eed793676af2965657203a98de959f60b6619500838fd64ff`,
165 888 bytes. One synthetic server 0.2 on the LAN, page `scene.invalid/sections`
(640x3200, sections at 400 + 560 n, an anchor `end` at 3150). Log only, no screenshots;
about 8 KB collected. Run time 647 ms, exit 0, `RESULT: ok` (0 errors).

Display, detected and not changed: 1024x768, 24 bits per pixel, no palette device; screen
read-back not available in this run (window checks use the test-mode shadow).

| Step | Result |
|---|---|
| Session | features 2, 3, 7 and 8 (server log) |
| `sections#s3` typed | one document with an INITIAL; shown at 0,1520 |
| Link to `#s4` | FRAGMENT; 0,2080; still one document |
| Back, Forward | FRAGMENTs; 0,1520, then 0,2080; still one document |
| Scroll to the top, then `#missing` | FRAGMENT with URL_ONLY; the view stays at 0,0, the address changes |
| `#end` | FRAGMENT to 3150, clamped to 2800 (document height minus the view height) |
| `#s2` typed | FRAGMENT; 0,960; still one document |
| Reload | a new document (2) with its INITIAL; 0,960 |
| `scene.invalid/rects`, then Back | document 3 at 0,0; document 4 with an INITIAL at 0,960 |
| Resource accounting | library charged live 54 128 bytes after the fragments and at the end; GDI objects 8 live; private committed 1 828 KiB at start, 1 964 KiB at the end |
| Exit | heap live 0, GDI objects live 0 (peak 8) |
| Network | sent 616, received 19 333 bytes; longest input call 8.8 ms |

## Coverage masks in the Win32 client (0.x-M2, D-117), 2026-12-09

Host validation first; the physical validation at 24 and 16 bits and 256 colours follows
below. Client 0.3-M2, protocol 0.3. The host validation is recorded in `ROADMAP.md`
(0.x-M2); it gives no timings.

Prepared for the physical validation, each job one short W9xRunner run on the Pentium
233, log only, no screenshots, about 0.4 MB copied, only after approval:
- **TM** (`TM.TXT`, fixtures S01 and S10): mask self-test and `mask verify` results,
  paint time of S10 with masks on and off (`paint 5`), scrolling time, heap and GDI
  balance after open/release cycles. Compared with the study's per-band cost of
  composition in the display's format (`MASK_STUDY.md` §15: 3 031 µs per band at 24
  bits, 2 280 at 16 bits, against 2 275 and 1 500 for the empty band).
- **TR** (`TR.TXT`) with the DIB-section band: compared with the 2.5e 16-bit record above
  (14 of 14 compares, 56.1 ms per full repaint, 35.2 ms per 300-row scroll).

### Physical validation at 24 bits per pixel, Pentium 233, Windows 98 Lite, 2026-12-09

Target checked first with `SYSINFO.EXE`: Intel family 5 model 4, 65 020 KB, Windows
4.10.2222 "A", 1024x768 at 24 bits per pixel, no palette device. Client 0.3-M2, SHA-256
`d4fcd3af3ff43ce8…`, 182 784 bytes. Two jobs, log only, no screenshots; the screen could be
read back, so every compare was against the real screen. Both `RESULT: ok`, 0 errors.

Band: 24-bit BGR DIB section, 1024x341 (1 047 552 bytes, cap 1 MiB); masks detected from
the probe pixels; features 9 and 10 offered.

**TM** (41.9 s; S10 at 640x400):

| Check | Result |
|---|---|
| `mask selftest` | 150 cases, 37 800 pixels: 0 wrong, worst level error 0, 0 changed outside the clip, parts = whole |
| `mask verify`, each mask against the paint just before it | sy 0: 10 mask parts, 126 453 pixels (4 over earlier masks); sy 37 (under the fixed header): 9, 139 402 (4); sy 250: 4, 106 400 (2); sy 640: 2, 8 800; sy 1100: 119 glyph masks, 17 544; panned 160: 95, 11 280; after `mask display`: 10, 126 453 (4). Every run: 0 wrong, worst level error 0, 0 changed outside masks |
| Full coverage | equal to the band's solid fill of the colour in every checked pixel (part of the checks above) |
| Window against rendering | 6 compares identical (masks, scrolled, panned, rects, after the display-change path) |
| Full repaint, S10 top | 102.1 ms without masks, 134.9 ms with them (10 masks, 126 453 mask pixels visible), 2 bands |
| Band transfer, 640x400 viewport (2 band copies) | DIB-section band 47.4 ms, compatible bitmap of the same size 47.6 ms |
| Scrolling, 300 rows | 62.4 ms per scroll (copy) |
| Document without masks | none drawn (`mask expect none`) |
| `mask display` (`WM_DISPLAYCHANGE` path, no real change) | band, palette and mask state made again; same format detected |
| Memory | 5 open/release cycles: heap live 0 before and after, committed 584 KiB unchanged, GDI objects 6 live; at exit heap 0, GDI 0 (peak 7). Heap peak 2.7 MB is `mask verify`'s band copies (test mode) |

**TR** (14.0 s; ordinary rendering with the DIB band): 13 of 13 compares identical
(rectangles, text, RGB555, PAL8 and RGB888 images, layers, the page scrolled and panned,
after address-bar navigation); broken stream as expected; page full repaint 92.0 ms,
300-row scroll 56.9 ms; heap live 0 and GDI objects 0 at exit (peak 17, 155 created).

Comparison: the earlier TR record is at 16 bits (56.1 ms repaint, 35.2 ms scroll) and is
not an equivalent workload at 24 bits. The transfer comparison above is made in the same
run: copying the DIB-section band costs the same as copying a compatible bitmap. Masks
add about 33 ms to a full repaint of S10's top, about 0.26 µs per visible mask pixel.
Not covered: 16 bits and 256 colours (after the operator changes the display), a real
mode change, Windows 95.

### Physical validation at 16 bits per pixel, Pentium 233, Windows 98 Lite, 2026-12-09

Same package as the 24-bit run, unchanged: client 0.3-M2, SHA-256 `d4fcd3af3ff43ce8…`,
182 784 bytes. Target checked from the client's own `info` lines (no separate `SYSINFO`
job): Windows 4.10.2222 "A", 65 020 KiB physical, 1024x768 at 16 bits per pixel, no
palette device, 96 dpi; the 24-bit run had identified the CPU (family 5 model 4). Probe
pixels (red, green, blue, white) read back as words F800 07E0 001F FFFF: 16-bit 5-6-5.
Band 1024x512 at 16 bits (one band per 640x400 viewport; two of 1024x341 at 24 bits);
features MASKS and MASKS_2BPP offered; palette inactive (RGB). The screen could not be
read back at 16 bits: compares were against the test-mode shadow (at 24 bits, against
the screen).

Two jobs, log only: TM 30.6 s, TR 11.3 s. Both exit 0, `RESULT: ok`, 0 errors, 0 checks
skipped; heap live 0 and GDI objects live 0 at exit (TM peak 7, 15 created; TR peak 17,
155 created).

**TM:** `mask selftest` 150 cases, 37 800 pixels, 0 wrong; every `mask verify` exact;
7 of 7 compares identical; the `mask display` path and 5 open/release cycles clean.

| TM, µs | 16 bits | 24 bits |
|---|---|---|
| Paint, masks scene (`paint 1`) | 109 524 | 134 342 |
| `paint 5`, masks off | 84 208 | 102 109 |
| `paint 5`, masks on | 109 285 | 134 944 |
| Mask cost, on minus off (computed) | 25 077 (29.8 %) | 32 835 (32.2 %) |
| Paint, rectangles (no masks) | 57 465 | 80 546 |
| `scrolltime`, 10×300 rows | 41 319 | 62 412 |
| `mask blit 2` per viewport, DIB band | 31 740 | 47 356 |
| `mask blit 2` per viewport, compatible bitmap | 11 | 47 645 |

Masks drawn after the scroll sequence: 25 135 at 16 bits, 25 190 at 24 bits.

**TR:** 13 of 13 compares identical; expected fatal-stream stop on the broken fixture.

| TR, ordinary rendering, µs | Full repaint (`paint 3`) | `scrolltime` 10×300 |
|---|---|---|
| 2.5e, 16 bits | 56 073 | 35 159 |
| 0.3-M2, 16 bits | 82 105 (+46.4 %, computed) | 43 246 (+23.0 %) |
| 0.3-M2, 24 bits | 92 022 | 56 873 |

Records drawn/culled: 29/60 in both 16-bit runs. The 2.5e record is the 16-bit TR run of
2.5e (executable 897928c1, compatible-bitmap band).

**Transfer against drawing.** `paint` is end to end (`InvalidateRect` + `UpdateWindow`,
transfer included). `mask blit` times `BitBlt` of the whole viewport from the DIB band and
from a compatible bitmap of the same size, with `GdiFlush` around each. At 24 bits both
cost the same (47.4 and 47.6 ms per viewport): the driver copies either at the same rate.
At 16 bits the DIB band costs 31.7 ms per viewport and the compatible bitmap 11 µs. The
second figure is consistent with an accelerated blit from video memory that `GdiFlush`
does not wait for, so it is a lower bound, not a transfer time; the driver's behaviour is
not established. Computed: the 0.3-M2 16-bit full repaint minus the DIB transfer is
50 365 µs, against 56 073 µs for the whole 2.5e repaint including its own transfer. The
+26.0 ms per full repaint at 16 bits is therefore of the order of the DIB band's
transfer. Drawing alone cannot be compared exactly, because the compatible bitmap's own
transfer time is not known. Scrolling grew less (+8.1 ms per 300-row scroll, computed); proportion alone does
not explain it and it was not analysed further. Confounder: the 2.5e run had 7.9 MB of
available physical memory (load 53 %), the M2 runs about 23 MB (38–39 %); this would slow
the 2.5e run if anything.

Not covered: a one-level colour difference between the DIB engine and the driver at 16
bits (D-117) cannot be seen, because compares use the shadow, which also goes through the
band; it needs screen read-back or an observer. Still open: 256 colours (after the
operator changes the display), a real mode change, Windows 95 and the 486.

The 16-bit regression of ordinary rendering was accepted on 2026-12-09 as a known,
temporary limitation of D-117. Optimization is deferred to the mask workload
characterization (`docs/ROADMAP.md`, 0.x-M3); there are no new measurements here.

### Physical validation at 256 colours, Pentium 233, Windows 98 Lite, 2026-12-09

Same executable as the 24- and 16-bit runs: client 0.3-M2, SHA-256 `d4fcd3af3ff43ce8…`,
182 784 bytes. `TP.TXT` was added to the run directory; it is byte-identical to the 2.5e
palette script (regenerated by `tests/gen_scenes.py`). The fixtures carry the current 0.3
preamble. Target from the client's `info` lines: Windows 4.10.2222 "A", 65 020 KiB
physical, 1024x768 at 8 bits per pixel, palette device (256 entries), 96 dpi. The graphics
adapter is a SiS 6326 with its native Windows 98 driver; this applies to all depths of
these runs.

Palette: identity palette from the halftone palette (`CreateHalftonePalette`), generation
1; foreground realization verified, 256 of 256 declared colours exact and 256 on their own
entry. Band: a compatible bitmap of 1024x768 at 8 bits (one band per viewport). The screen
could not be read back: compares were against the test-mode shadow, on raw 8-bit indices
(D-110).

Two jobs, log only: TM and TP. Both exit 0, `RESULT: ok`, 0 errors, 0 checks skipped.

**Capabilities.** `mask_caps()` is 1: MASKS (MASK1) only; MASKS_2BPP is not offered (3 at
16 and 24 bits). The first `masks:` start-up line reads "offered: none" because it is
logged before the palette is activated; `mask_caps()` and the HELLO feature list are
computed when used. TM uses local fixtures, so no HELLO was exchanged on hardware; the S10
fixture enables features 2, 3, 9 and 10 regardless, and its MASK2 masks are counted "not
drawable" and not drawn, as D-117 specifies. The HELLO feature list at 8 bits is covered
by host tests only.

**TM** (20.1 s): heap live 0 (peak 2 614 860 B), GDI objects live 0 (peak 9, 46 created).
`mask selftest`: 150 cases, 37 800 pixels, worst level error 0, 0 wrong, 0 changed outside
the clip (18 900 MASK2 pixels not drawable). `mask verify` exact (worst error 0, 0 wrong,
0 changed outside) at every position: paint 1 (7 parts, 126 453 pixels, 3 masks over
earlier ones), scroll 37 (7 parts, 3 over), 250 (4 parts, 2 over), 640, 1 100 (119
parts), pan 160 (95 parts), and after `mask display`. Only MASK1 pixels are checked; MASK2
is counted not drawable (paint 1: 126 453 pixels of which 112 800 MASK2, so 13 653 MASK1
pixels, computed). All compares identical (raw indices) at sy 0, 37, 1 100 and 2 000 and
at sx 160. `mask expect drawn` (227 drawn) and `mask expect none` passed.

The MASK1 brush is one cached `PALETTEINDEX` brush, remade when the colour changes (26
brushes created over the first paint) and deleted before the next one. This explains GDI
objects created 46 against 15 at 16 bits, while the peak stays 9.

| TM, µs | 8 bits | 16 bits |
|---|---|---|
| Paint, masks scene (`paint 1`) | 45 578 | 109 524 |
| `paint 5`, masks off | 44 922 | 84 208 |
| `paint 5`, masks on | 45 460 | 109 285 |
| Mask cost, on minus off (computed) | 538 (1.2 %) | 25 077 (29.8 %) |
| `scrolltime`, 10×300 rows | 24 516 | 41 319 |
| `mask blit 2` per viewport, band | 15 944 | 31 740 |
| `mask blit 2` per viewport, compatible bitmap | 10 | 11 |

The 8-bit mask cost is not comparable with the 16-bit one: at 256 colours only the MASK1
masks are drawn (13 653 of 126 453 mask pixels at `paint 1`), the MASK2 ones are skipped.
At 8 bits the band is itself a compatible bitmap; the compatible-bitmap figure is again a
lower bound (see the 16-bit section). Band boundaries within a viewport are not exercised
on hardware at 8 or 16 bits (one band per viewport); they were at 24 bits, with two bands,
and on the host with eleven band and tile sizes.

**TP** (palette regression, the same script as the 2.5e final run; 8.6 s): heap live 0
(peak 403 289 B against 403 285), GDI objects live 0 (peak 20, 56 created against 20 and
55). Every palette check, expect, nearest, solid, rgbnear, seams, events and compare
result is identical in outcome and count to the 2.5e final run. One log line differs
without a check: "cursor: links use the system hand" is logged lazily on the first hover
over a link, so it depends on the pointer position.

| TP, µs | 0.3-M2 | 2.5e final |
|---|---|---|
| Foreground realize + verify, mean | 365 | 1 599 (largest 25 010, an outlier already recorded) |
| Verify alone | 301 | 282 |
| Lookup, cold (ns) | 56 125 | 54 609 |
| Lookup, cached (ns) | 255 | 254 |
| Bench, index | 218 | 287 |
| Bench, colour | 235 | 811 (outlier already recorded) |
| Activation / repaint | 28 602 / 53 372 and 23 570 / 32 382 | 34 763 / 50 949 and 22 686 / 34 733 |
| Background realize | 531 | 516 |
| Background rebuild | 37 976 | 38 295 |
| `paint 3` | 44 646 | 38 737 (earlier 2.5e TP runs: 37 504–44 489) |
| `scrolltime`, 5×300 rows | 47 168 | 37 925 |

The `scrolltime` figure is +24 % (computed) against the 2.5e final run; the run before it
measured 37 906 µs, about the same. It is a single sample and the cause was not investigated;
the 2.5e run had about 5 MB of available physical memory, the M2 run 23 MB. `paint 3` is
within the spread of the earlier 2.5e TP runs.

Physical validation of 0.x-M2 is complete at 24, 16 and 8 bits. Still not covered: a real
mode change during a session, Windows 95 and the 486, end-to-end reconnection (0.x-M3),
and the 16-bit colour difference against the driver.

Closure, 2026-12-09: 0.x-M2 is accepted. The 8-bit scrolling observation above is kept as a
data point for the 2.5d performance investigation; it is not investigated now. The manual
package now holds the tested executable (client 0.3-M2, SHA-256 `d4fcd3af…`, 182 784
bytes), copied from the hardware job record. The 2.5e manual palette acceptance remains
pending and separate.

## Manual browsing triage, client 0.3-M2, 2026-12-09

Context: the operator browsed with the validated 0.3-M2 client (Pentium 233, Windows 98
Lite, display at 24 bits; viewport 1004x634, RGB555, image cache 3 145 728 bytes, document
budget 838 860 bytes). The triage was done on the host only: code inspection and one
diagnostic load per URL with the production capture and conversion (sandboxed Chromium
behind the network guard, same viewport and budgets), instrumented to time each in-page
script and to record the HTTP status, the redirect chain, main-frame navigations, bitmaps
refused or over budget and network-guard events; plus one extra NVIDIA load to test the
cause. Live sites change; the results are of 2026-12-09. They are host measurements, not
hardware observations.

| URL | HTTP | load (ms) | capture (ms) | convert (ms) | total (ms) |
|---|---|---|---|---|---|
| https://www.nvidia.com/pt-br/ | 200 | 2 641 | 68 351 | 1 832 | 75 880 |
| https://www.cnn.com/ (to edition.cnn.com) | 302, then 200 | 140 | 15 | 1 | 665 |
| https://www.chatgpt.com/ (to chatgpt.com) | 301/307, then 403 | 448 | 14 | 28 | 3 503 |
| G1 article (URL below) | 200 | 4 176 | 892 | 1 168 | 9 285 |
| https://g1.globo.com/ | 200 | 3 378 | 751 | 592 | 7 759 |
| https://www.microsoft.com/pt-br | 200 | 3 515 | 337 | 641 | 6 647 |
| https://pt.wikipedia.org/wiki/Wikip%C3%A9dia:P%C3%A1gina_principal | 200 | 425 | 299 | 541 | 1 969 |

A comparison page, https://www.wikipedia.org/, in a smoke test: 200, capture 191 ms,
convert 319 ms.

### Findings

1. **NVIDIA, font stage.** `fonts_ms` (part of the capture) covers two in-page scripts:
   `MAP_FONTS_JS` (maps each element's font to a client face by setting an inline
   `font-family`, also for pseudo-elements and open shadow roots) and `document.fonts.ready`.
   Measured: `MAP_FONTS_JS` 68 093 ms, `document.fonts.ready` 21 ms (fonts status "loaded", 0
   loading, 80 faces), 4 871 elements. It is not a font-loading deadline: the cause is the
   mapping loop, which alternates writes (an inline style per element) with reads
   (`getComputedStyle` of the next element and its `::before`, `::after` and `::marker`), so
   the engine recalculates style for each element, and on this page each recalculation is
   expensive. Test on the same page: the same reads without writes took 158 ms; reads first
   and then all writes (two phases) took 119 ms. Other pages: 141 to 328 ms for the same
   script (G1 article 328 ms with 5 470 elements).
   Related: `document.fonts.ready`, `MAP_FONTS_JS`, DOMSnapshot, colour resolution,
   measurement and band screenshots have no time bound; STOP and a new navigation only cut
   network connections (the worker finishes the abandoned capture first, so a new
   navigation waited behind it); only completed timings are logged, not the start of a
   stage. The snapshot and the band screenshots are not checked for consistency (a layout
   change between them is not detected).
2. **CNN.** www.cnn.com answered 302 to https://edition.cnn.com/, which answered HTTP 200
   with a 5-element document whose body is "Unknown Error" and whose title is empty; no
   network-guard refusal or failure (all requests allowed). The document comes from the
   site (an HTTP 200 response), not from Chromium (no error page) or from Splitweb. Why the
   site served it to this browser (for example a reaction to the headless browser) is not
   established.
   Window title: the client sets the title before it stores the new effective URL
   (`after_input()` in `client-win32/src/doc.c` calls `sww_title()` before updating the
   URL); for a document with an empty title the window then shows the previous page's
   address, here the home address `scene.invalid/page`. This is a client defect present
   since the network client (2.5c), not related to 0.x-M2.
3. **G1 article**
   (https://g1.globo.com/rj/rio-de-janeiro/noticia/2026/12/09/infografico-veja-a-cronologia-de-assassinatos-e-atentados-contra-familias-do-jogo-do-bicho-no-rio.ghtml).
   The infographic is one image (AMP `img`, loaded, complete) of 964x6 472 px at y 1 764,
   over a skeleton placeholder of the same size with a grey gradient background. As an
   RGB555 bitmap it costs about 12.5 MB (computed), more than the whole 3 MiB image cache,
   so it is refused as over budget; the placeholder's grey background is drawn and nothing
   over it. The other two over-budget bitmaps are two 452x254 advertising placeholders
   lower on the page. It is not an iframe (the 23 frames not shown are advertising and
   empty frames), not lazy loading (the image was loaded) and not a CSS background.
   Classification: existing resource-budget limitation; the drop is silent. Page
   1004x15 286 px, 24 bitmaps (2 953 048 bytes), document 3 009 905 bytes on the wire
   (close to the operator's 3 011 960).
4. **ChatGPT.** www.chatgpt.com to chatgpt.com (301, 307, 301), then HTTP 403 "Just a
   moment..." (a Cloudflare verification page). Its verification frame loads from
   challenges.cloudflare.com; a request to brunhild.challenges.cloudflare.com failed with
   "Network is unreachable" (Errno 101): that host resolves only to IPv6 addresses and the
   server host has no IPv6 route. The network guard behaved as specified (no IPv4 address
   to use). There was no navigation after the load event within the measured time; the
   server captures whatever document is current after the load event and at most 3 s of
   network idle, with no detection of later client-side navigations. Classification: site
   verification that the server does not and must not bypass, made impossible here by
   missing IPv6 connectivity; not a regression.
5. **Pixel format.** The client offers one pixel format chosen by display depth: PAL8 (with
   its palette) at 8 bits or with the 2 MiB profile, RGB555 otherwise; the server takes the
   first offered format. The manual session ran at 24 bits, so RGB555 was correct. The
   server's log line lists the enabled features (offered and implemented: 2, 3, 7, 8); the
   client offered 2, 3, 7, 8, 9, 10 at 24 bits. The startup `masks:` log line at 8 bits is
   written before the palette is active and may say "offered: none" (cosmetic; the HELLO
   is built later).
6. **Default home.** The client has no compiled-in home; an INI without `home` starts with
   an empty window and a status line. The manual package's INI sets
   `home=scene.invalid/page` (a synthetic-server fixture), set by hand for testing.

### Classification

| Finding | Class |
|---|---|
| Font-mapping layout thrashing (NVIDIA, 68 s) | existing defect (server), performance |
| Unbounded in-page waits, non-interruptible capture, no stage-start log | existing limitation (server robustness) |
| Snapshot and bitmap consistency not checked | existing limitation |
| Empty-title window title shows the previous address | existing defect (client, since 2.5c) |
| CNN "Unknown Error" | upstream response; cause on the site's side not established |
| G1 infographic over the image cache budget, dropped silently | existing limitation (budget) |
| ChatGPT verification page; IPv6-only challenge host unreachable | upstream verification and host connectivity; not a defect |
| HTTP status of the main document not logged | existing limitation (diagnostics) |
| RGB555 at 24 bits | expected behaviour |
| Startup `masks:` log line at 8 bits | cosmetic |
| Manual package home `scene.invalid/page` | release packaging item |

None of the findings is a regression of 0.x-M2. Proposed corrections are listed in the
ROADMAP backlog (not authorized, not implemented).

## Checkpoint A: server corrections (P1-P4), host validation, 2026-12-09

Commits 09c1646 (P1), ecf9aee (P2), 6e1d1cb (P3), f58cc26 (P4); decision D-122. Host
measurements, not hardware observations.

**What changed.**
- P1: `MAP_FONTS_JS` works in three passes: collect the document and open shadow roots
  without style reads; read every element's computed font and the fonts of its `::before`,
  `::after` and `::marker` (content set) within a time budget (5 000 ms; elements not read
  keep their own fonts and are counted as "unread"); then all writes. A pseudo-element with
  content is marked whenever its family has a kind. Elsewhere the final computed fonts equal
  those of the previous form.
- P2: each request has a deadline (`--page-deadline`, default 60 s); the stages load,
  layout, capture, convert and layout check are checked against STOP and the deadline before
  they start, and logged at start and end. `document.fonts.ready` is raced against 2.5 s. A
  watchdog thread per session ends the session's own renderer processes when a stage stays
  blocked 2 s after its request was abandoned, or 5 s past its deadline. A timeout gives an
  error document; the next request opens a new tab.
- P3: a layout fingerprint (document size; position and size of every replaced element) is
  taken before the DOM snapshot and after the band screenshots, for pages with bitmaps. On a
  difference the page is captured once more (at most one recapture); a second difference is
  shown as captured and logged.
- P4: the main document's HTTP status and redirect chain are logged; every converted page
  gets an outcome line (content; upstream error; HTTP 200 with almost no content, fewer than
  64 characters and no images); failures are logged as network or internal.

**Tests.** 46 server tests, all passing. New: `test_fontmap` (3: final computed fonts equal to
the previous form's, kept in the test as reference, except for the pseudo-element case
above; no style read after the first write; past the budget nothing is read or written),
`test_deadline` (a page whose script never yields: error document at a 4 s deadline and the
next page served; STOP while blocked abandons the request and the next page is served
within the grace; 2 watchdog interventions), `test_consistency` (`pages/shift.html` inserts a
block on its first resize: one recapture, stable second capture), `test_http` (redirect,
403, a near-empty page, a refused address). Mechanism of P3: a band screenshot
(`Page.captureScreenshot` with `captureBeyondViewport`) resizes the viewport and wakes a
page's resize handler; on the test page its image moved 38 px between snapshot and bitmaps
before the fix.

**Live validation.** One browsing-server session with the reference checker, each URL once,
viewport 1004x634, RGB555, image cache 3 145 728 bytes, document budget 838 860 bytes: 8
documents, 10 027 592 bytes, 3 610 frames, 0 problems; no watchdog intervention, no
deadline, no internal error; no layout change detected on these pages; no Chromium process
left.

| URL | load (ms) | capture (ms) (reveal / fonts / snapshot) | convert (ms) | outcome |
|---|---|---|---|---|
| https://www.nvidia.com/pt-br/ | 5 539 | 438 (55 / 218 / 153) | 1 796 | HTTP 200, content (before: capture 68 351, fonts 68 115) |
| https://www.cnn.com/ (to edition.cnn.com) | 642 | 18 | 1 | HTTP 200 with almost no content (13 characters) |
| https://www.chatgpt.com/ (to chatgpt.com) | 3 513 | 17 | 11 | upstream error, HTTP 403 (3 redirects; challenge host unreachable over IPv6, as in the triage) |
| G1 article (infographic) | 7 808 | 753 (59 / 222 / 444) | 1 259 | HTTP 200, content; 3 bitmaps over budget (unchanged, checkpoint C) |
| https://g1.globo.com/ | 6 314 | 590 | 529 | HTTP 200, content |
| https://www.microsoft.com/pt-br | 4 454 | 242 | 649 | HTTP 200, content |
| https://pt.wikipedia.org (main page) | 1 119 | 209 | 548 | HTTP 200, content |
| https://www.wikipedia.org/ | 1 749 | 142 | 238 | HTTP 200, content |

Wire bytes per document are unchanged by checkpoint A (NVIDIA 2 513 418, G1 article
3 010 171, Microsoft 2 085 786); image transport belongs to checkpoint C. Load times vary
with the sites and the network between runs.

**Limits.** Text reflow that moves no replaced element and does not change the document size
is not detected by the P3 fingerprint. The watchdog ends renderer processes only; a stage
blocked outside the renderer is bounded by the deadline checks between stages.

## Checkpoint B: client corrections (P5, transport indicator, P9), host and hardware validation, 2026-12-09

Commit 64c3674 (client 0.3-B); decision D-123.

**What changed.** The window title is taken from the shown document (title, else its URL,
else the address requested) after the effective URL is stored (P5). The plaintext title
prefix is replaced by a permanent "Unencrypted connection" indicator beside the status
strip. The renderer's mask capabilities are logged after the palette is set up; HELLO
logs the features offered and HELLO_ACK the features enabled (P9).

**Host validation.**
- `make check` with OpenWatcom: all host tests pass (new `test_uitext`: 32 checks, title
  selection with empty titles and redirects, title texts, indicator, feature lists and
  their bounds, under the sanitizers); `check_exe.py`: nothing beyond the 486 and 387
  instruction sets. Executable 184 832 bytes.
- The expectations of the hardware script `NT.TXT` were checked against the browsing
  server on the host (scripted reference client, test pages on the test origin): the
  documents announced for links, an empty-title page, two redirects, the site's 404 page,
  the server's error page, Back, Back, Forward and Reload carry the URLs and titles the
  script expects; 0 problems from the reference checker.

**Hardware run (2026-12-09).** `NT.TXT` on the Pentium MMX 233 (64 MB, Windows 98 4.10.2222
"A"), executable sha256 `e2203550eb1b0e6d9b096937340c77b9d5b91d61f1c53e98d219f75e757660e3`
(the host-validated build), browsing server over development plaintext on the LAN, test
pages on the test origin. The display was 1024x768 at 24 bits per pixel, 96 dpi, screen
read-back available (the operator's setting; the 8-bit palette path was not exercised in
this run). Result: `RESULT: ok (0 errors, 0 checks skipped)`, run 7.1 s.
- Titles and effective URLs: document title, empty title falling back to the URL, two
  redirects (title and address of the final URL, no stale title), the site's 404 page and
  the server's error page for an unreachable origin all matched.
- Back, Back, Forward and Reload restored the expected titles.
- The "Unencrypted connection" indicator stayed present through navigation, errors,
  history and disconnect, never in the title; after switching to local fixture mode it was
  hidden and the title showed "(local fixture mode)".
- Capability log: masks probe and renderer support (MASKS, MASKS_2BPP) logged after the
  drawing setup; HELLO logged the offered features (SEMANTIC_TEXT, STICKY_LAYERS, 6,
  DOWNLOADS, SCROLL_POSITION, MASKS) and HELLO_ACK the enabled ones (SEMANTIC_TEXT,
  STICKY_LAYERS, 6, DOWNLOADS).
- Exit: program heap live 0 bytes, GDI objects live 0 (peak 16).

**Not done.** The indicator's look has been checked by script only, not by eye on a real
display; the 8-bit palette display was not covered. Protocol 0.3 is unchanged.


## C2d: codec adapters, host measurements, 2026-12-09

libsplitweb with zlib 1.3.2 (inflate) and libjpeg 9f (decompressor), D-133. Host
measurements only: no hardware run. The full report, with the estimates kept apart, is in
`docs/c2/C2D-CODEC-INTEGRATION.md` §11. Reproduce with `make -C libsplitweb tolerance`
(accuracy, workspace, host times), `make -C libsplitweb measure` (stack) and
`make -C libsplitweb watcom` (size).

**Workspace W per decode**: peak bytes charged under the client's accounting rule
(granule 8, 8 bytes per block). That is 8–85 B above the bytes requested. The real
Windows 98 heap overhead is not measured.

| Codec | Width 320 | 1 024 | 4 096 |
|---|---|---|---|
| JPEG 4:2:0 | 41 416 | 77 320 | 233 992 |
| JPEG 4:2:0, PAL8 session | 78 296 | 114 200 | 270 872 |
| JPEG 4:4:4 or 4:2:2 | 33 736 | 52 744 | 135 688 |
| JPEG greyscale | 21 760 | 29 504 | 63 296 |
| DEFLATE (any width) | 39 944 | 39 944 | 39 944 |

**Size.** OpenWatcom 32-bit: the executable grows by 122 880 B. The codec objects hold
111 503 B of code and 6 674 B of constants, and no writable data.

**Stack.** Deepest chain about 3.2 KiB below `sw_image_decode` (host GCC x86-64,
`-fstack-usage`).

**Accuracy against Pillow** (libjpeg-turbo; PROTOCOL.md §4.6.4; 768 images):

| Class | E_max | E_p999 | E_mean |
|---|---|---|---|
| 4:4:4 | 1 | 0 | 0.000 |
| greyscale | 0 | 0 | 0.000 |
| 4:2:2 | 131 | 51 | 1.568 |
| 4:2:0 | 158 | 58 | 2.599 |

The subsampled classes miss the initial targets (chroma upsampling, open for review).

**Against the original images** (`make -C libsplitweb jpeg-study`):
- Classes: synthetic photo, page and dialog screenshots, flat colour.
- Neither decoder is closer to the original everywhere:
  - libjpeg 9f minus Pillow PSNR is −0.56 to 0 dB for photo, text and dialog content;
  - it is +0.21 to +1.00 dB for flat 4:2:0.
- 4:4:4 is 1.44–1.63× the 4:2:0 size for photo and flat content, and 1.10–1.14× for text
  and dialog content.
- Details and the proposed policy: `docs/c2/C2D-CODEC-INTEGRATION.md` §11.3.1–§11.3.2.

**Host decode times** are for reference only, with no bearing on the targets:
- JPEG 4:2:0 q50 640 × 480: 2.7 ms to RGB888, 12.2 ms to PAL8;
- DEFLATE RGB555 640 × 480: 3.2 ms.

## C2e: image store and L1 cache, host measurements, 2026-12-09

libsplitweb image store, L1 cache of decoded copies and paint API (D-134). Host
measurements and checks only: no hardware run. Reproduce with `make -C libsplitweb test`
(checks) and `libsplitweb/build/sw_test` without `-q` (measurements).

**Structure sizes** (bytes):

| Item | Before | After | Platform |
|---|---|---|---|
| `sw_image` | 48 | 80 | OpenWatcom 32-bit (checked at compile time with wcc386) |
| `sw_image` | 56 | 96 | host GCC x86-64 |
| Image table, max_images 1024 (1040 entries with 16 refusal slots) | 49 920 | 83 200 | OpenWatcom 32-bit |
| Image table, same | 58 240 | 99 840 | host GCC x86-64 |
| `sw_session` | 3 784 | 3 944 | host GCC x86-64 (+160) |

The added `sw_image` fields are the decoded-copy handle, the retry-rule stamps (a 64-bit
released-bytes value and the ended-documents count), the revision of the last
DECODE_NO_MEMORY, three 16-bit list links, the store flags and the failure reason. The
image table is allocated once at session init; nothing else in the store allocates
metadata.

**Workspace per decode** is unchanged from C2d (W capped at ws_max: 384 KiB with JPEG,
48 KiB DEFLATE only).

**Paint API host cost** (GCC -O2, x86-64 host): with 32 resident images (begin, 32 wants,
prepare, 32 gets, end, report drain; no decoding, no drawing), about 1.5 µs per paint,
roughly 48 ns per image, over 20 000 paints. A host figure only; no P233 or 486 estimate
is derived from it.

**Harness totals** (identical on GCC x86-64, Clang and s390x big-endian):

| Counter | Total |
|---|---|
| paints | 2 930 |
| hits | 3 076 |
| misses | 3 132 |
| decode attempts | 3 105 |
| evictions | 3 018 |
| cache-pressure placeholders (pin-blocked, D-134 E3) | 2 |
| memory failures | 11 |
| data failures (planted bad images) | 13 |
| skipped by the retry rule | 14 |

- Failure injected at each of the 39 allocations of a scripted session.
- Randomized model: 8 seeds × 300 operations, 0 mismatches.

**Checks**:
- `make test` (`-q`): 264 056 passed, 0 failed, with GCC, Clang, ASan/UBSan and s390x at e5;
  264 154 after the two accepted corrections (`SW_EV_BUSY`, conditional copy operations). The
  run without `-q` adds the measurements and their 3 checks.
- The table sizes are the requested block (entries × size; at 1024, 1 024 image entries and 16
  refusal entries). The allocator charges it rounded to its granule plus its per-block
  overhead (none with the defaults); it is session metadata, outside A.
- At `63fbe0d`, `check_exe.py` flagged `cmovns` in the test executable: a false positive from
  linear disassembly through padding before the OpenWatcom runtime's `__CMain`; evidence and
  the proposed improvement in `docs/c2/C2E-IMAGE-STORE.md` §13.
- Differential: 12 663/12 663 in both modes.
- OpenWatcom 32-bit builds with no libsplitweb warnings; `check_exe.py` instruction check
  reports 486/387 only.

## C2g: server image-processing memory per session, calculated estimate, 2026-12-10

A calculated estimate, not a measurement (D-137 U7; `docs/c2/C2G-SERVER-MIGRATION.md` §12 U7).
It covers only the server's image capture, encoding and candidate store for one session, at the
capture limit C3 (8 Mpx of distinct crops per document) with incompressible content. Chromium's
memory, the page screenshot bands and the rest of the server process are not included.

| Session pixel format | Transient (one crop at a time) | Two pinned pages | LRU | Total |
|---|---|---|---|---|
| RGB555 / RGB565 | 72 MiB | 64 MiB | 16 MiB | about 152 MiB |
| RGB888 | 88 MiB | 96 MiB | 16 MiB | about 200 MiB |
| PAL8 | 56 MiB | 32 MiB | 16 MiB | about 104 MiB |

The total multiplies by the number of live sessions (`--max-sessions`, default 4); there is no
global resource manager. Typical photographic pages keep only the JPEG form, about 4 MiB pinned
per 8 Mpx page in RGB555 (estimate). Kept as the reference for the future concurrency and
scalability benchmarks, which are to measure it.

Host measurement (development host, Python 3.14, Pillow 13.0.0 with libjpeg-turbo 3.2.0, zlib
1.3.1): with two threads, `zlib.compress` ran in 0.51 of the serial time (it releases the GIL);
Pillow's JPEG encoder ran in 1.07 of it (it does not), so JPEG encoding of concurrent sessions is
serialized.

## D1 baseline, Pentium MMX 233, Windows 98 Lite, 2026-12-11

Hardware observations; details, method and open points in `docs/d/D1-BASELINE.md`. Machine:
Pentium MMX 233, 64 MB, Windows 98 "Lite" 4.10.2222 A, 1024x768 at 8 bpp (palette device, no
screen read-back). Client 0.4 with the D1 instrumentation, against the production browsing
server (real Chromium) through a recording relay; no screenshots. Three W9xRunner jobs, one at a
time: exit 0 in each, 20.6 s, 7.9 s and 20.5 s, logs of 17.5, 12.8 and 17.6 KB. None of this
establishes 486, Windows 95, 16-bit display or low-memory behaviour.

| Measure | Value |
|---|---|
| JPEG 600x450 to PAL8 | 1.35 to 2.28 s per decode (the same image took 1.35 s or 2.27 s, not explained) |
| DEFLATE 320x200 PAL8 | 30 to 35 ms |
| Longest paint | 2.31 s (the paint that decoded the JPEG) |
| Longest message handling | 29.7 ms (`WM_PAINT`) |
| Peak L1 cache | 676,064 bytes |
| Peak library memory | 946,128 bytes |
| Peak decoder workspace | 85,992 bytes |
| Clock reading (`QueryPerformanceCounter`) | 7.2 µs; estimated clock-reading overhead alone ~0.05% of a 20.3 s run (excludes counter updates, logging and CRC-32) |

The decoded buffers were compared by CRC with host decodes of the same streams (8 of 8 equal in
the final job); that checks the decoded data, not the rendering on screen.

## Stage D2: PAL8 JPEG colour-mapping optimization (2026-12-11)

Measured on the same Pentium MMX 233 (64 MB, Windows 98 Lite 4.10.2222 A, 1024×768 at 8 bpp,
palette device, QPC 1,193,180 Hz). Full report: `docs/d/D2-PAL8-MAPPING.md`. Three lightweight
W9xRunner jobs (one at a time, all exit 0, 0 errors).

### Controlled 6-decode PAL8 session benchmark (`PAL8_D2.EXE`, job `20261211-183718-680927b6`) [hw]

Four deterministic 4:2:0 q50 JPEGs (`d1_seed3`/`d1_seed5` 600×450, `d1_seed1`/`d1_seed2`
320×200) plus repeats of both 600×450 images. CRCs matched within each palette and against
the host run. The `halftone` entries use a generated synthetic palette from `PAL8D2.DAT`.
The end-to-end run below used the realized Win98 session palette.

| Strategy (palette) | Init | Cold 1 (600×450) | Cold 2 (600×450) | Warm repeat (600×450) | 6-decode total | Persistent heap (charged) | `W` peak (charged) |
|---|---|---|---|---|---|---|---|
| Baseline, per-decode `W` (`halftone`) | 0 ms | 1,339 ms | 1,373 ms | 1,318–1,320 ms | 6,584 ms | 0 B | 85,984 B |
| Persistent lazy (`halftone`) | 0.338 ms | 1,327 ms | 439 ms | 345–347 ms | 2,644 ms (2.49× paired) | 36,872 B | 49,112 B |
| Complete per-session (`halftone`) | 1,854 ms | 313 ms (2,168 ms incl. init) | 313 ms | 313–318 ms | 3,256 ms (2.02× paired) | 32,776 B | 49,112 B |
| Persistent lazy (`standin`) | 0.341 ms | 1,321 ms | 438 ms | 345–347 ms | 2,641 ms | 36,872 B | 49,112 B |
| Build-time static LUT (`standin`) | 0.034 ms | 312 ms (4.24× vs paired lazy step 0) | 311 ms | 311–315 ms | 1,393 ms (1.90× vs paired lazy) | 0 B (+33,536 B static exe data) | 49,112 B |

Note on pairing and memory categories: halftone comparisons are strictly paired (identical
streams and palette); stand-in comparisons are strictly paired between `static_standin` and
`lazy_standin` (4.24× on cold step 0, 1.90× over 6 decodes), whereas `static_standin` vs
`baseline_halftone` (4.73×) is cross-palette (`lazy_standin` and `lazy_halftone` were within
0.09% of each other). The 33,536 B static stand-in data (32 KiB LUT + 768 B palette) is linked
into `SPLITWEB.EXE` (+34,304 B executable size). The dynamic path skips static LUT lookups
and charges 36,872 B of persistent heap separately from `W`. Win98 demand paging and image-page
residency were unmeasured.

Selected production default (`SW_PAL8_MAP_AUTO`): build-time 32 KiB static LUT when the session
palette matches the fixed stand-in palette byte-for-byte, else persistent lazy (36 KiB) allocated
on first PAL8 JPEG decode and freed on `sw_session_release`.

### End-to-end `D1.TXT` / `D1T.TXT` with D2 client (`SPLITWEB.EXE`, 370,176 B) [hw]

- `D1.TXT` (job `20261211-184131-0370039e`, 19.2 s, 8/8 CRCs equal, paired 8-bpp Win98 halftone
  identity palette): total JPEG time 4,944 ms → 4,070 ms; `d1b` `image 6` 2,277 ms → 1,386 ms
  (−891 ms); longest paint 2,307 ms → 1,417 ms; workspace `W` peak 85,992 B → 49,112 B
  (−36,880 B); persistent metadata +36,872 B; heap/GDI live 0 at exit.
- `D1T.TXT` (job `20261211-184432-219761ad`, 7.6 s, exit 0): verified `"decode failed or copy not
  allocated"` on forced copy failure; 0 B PAL8 map allocated when no JPEG is decoded.
- 1.35 s vs 2.27 s difference: did not reproduce in isolated `PAL8_D2.EXE` (1,313–1,318 ms ±3 ms
  with fresh or +640 KiB heap) and was observed as an approximately constant additive ~920–935 ms
  excess on `d1b` session 1 in both D1 and D2 (unexplained; not a proven root cause).

## D3 scalar decoder integration on the host (2026-12-11)

Both JPEG selections used the same pinned OpenWatcom toolchain and scalar 486/387 flags.
The IJG client was 370,176 bytes and the libjpeg-turbo 3.2.1 client was 565,760 bytes.
In the host codec fixture suite, charged JPEG workspace peaked at 233,928 bytes for IJG
and 178,062 bytes for turbo. The separate profile 4 pressure test kept two documents and
the PAL8 map live with JPEG and had 714,640 bytes (IJG) or 713,056 bytes (turbo) of headroom,
excluding the 16 KiB slack. Its bound also covers a full 384 KiB workspace charge.
The executable sizes describe disk files. Physical residency and page faults remain unmeasured.

The host benchmark runner verified 192 cases per selection. These `BENCH.DAT` files are
3,964,249 bytes each and differ only in 78 JPEG output hashes. The other 54 JPEG hashes
and all 60 RAW/DEFLATE hashes match across the two selections. The data and both reference
tables can be used to compare the same streams in future benchmarks. This validation
produced no legacy hardware timing.

| Configuration | `BENCH.DAT` SHA-256 | Case table |
|---|---|---|
| IJG 9f | `04bae65650a76295f476cad1e97e064e10d64bc284b1847f52619f2d32625a9b` | `libsplitweb/tests/bench/cases.tsv` |
| libjpeg-turbo 3.2.1 scalar | `adb1782b284fa4a66ae8de61b2fff318490f6422e29f4177a627c1bc51ece493` | `libsplitweb/tests/bench/cases-turbo.tsv` |

## D3 physical validation on Pentium MMX 233 (2026-12-11)

Measured on the Pentium MMX 233 reference machine (64 MB RAM, `phys_kib=65020`, Windows 98
Lite 4.10.2222 A, 1024×768 at 8 bpp palette device, no screen read-back, QPC 1,193,180 Hz).
Three sequential lightweight W9xRunner jobs ran within the §1.1 limits (all exit 0, zero
retries, zero screenshots). Full report: `docs/d/D3-LIBJPEG-TURBO.md`.

### Paired AB/BA scalar decoder benchmark (`D3_PAIR.EXE` + `D3BENCH.DAT`) [hw]

Payload per job (951,750 B): `D3_PAIR.EXE` (33,792 B), `D3_IJG.EXE` (245,248 B),
`D3_TURBO.EXE` (440,832 B), and `D3BENCH.DAT` (231,878 B; 12 JPEGs plus a 360×360 PAL8
DEFLATE control).
- **Job 1 (AB: IJG → Turbo):** `20261211-205051-9d33101f`, exit 0, exec 36,779 ms,
  `D3_AB.TXT` 5,597 B, `mismatches=0 failures=0`.
- **Job 2 (BA: Turbo → IJG):** `20261211-205222-546adc1d`, exit 0, exec 36,772 ms,
  `D3_BA.TXT` 5,596 B, `mismatches=0 failures=0`.
- **DEFLATE control (360×360 PAL8):** IJG binary 41.64 ms (AB 41.43, BA 41.86) vs turbo binary
  41.88 ms (AB 41.47, BA 42.29), `W` peak 39,904 B, exact hash match.
- **Cross-backend output check:** 100% of per-backend SHA-256 checks passed; 4:4:4 and
  greyscale outputs are bit-identical between backends, while 4:2:0 and 4:2:2 differ as
  allowed under D-145.

Mean of AB and BA runs on P233 (RGB555 and static-LUT PAL8; JPEG decoder time separated from
D2 PAL8 mapping):

| Stream | RGB555 IJG (ms) | RGB555 Turbo (ms) | RGB555 ratio | PAL8 static IJG (ms) | PAL8 static Turbo (ms) | PAL8 static ratio | `W` peak IJG / Turbo (B) |
|---|---:|---:|---:|---:|---:|---:|---:|
| `s_180_420` | 41.40 | 32.67 | 1.27× | 41.04 | 31.84 | 1.29× | 27,888 / 26,736 |
| `s_180_422` | 36.98 | 33.86 | 1.09× | 36.68 | 33.44 | 1.10× | 23,344 / 23,664 |
| `s_180_444` | 36.28 | 36.98 | 0.98× | 35.63 | 36.60 | 0.97× | 23,216 / 24,752 |
| `s_180_grey` | 18.92 | 20.49 | 0.92× | 17.54 | 19.28 | 0.91× | 20,048 / 21,448 |
| `m_360_420` | 151.33 | 114.17 | 1.33× | 148.36 | 112.08 | 1.32× | 36,872 / 33,416 |
| `m_360_422` | 132.40 | 116.12 | 1.14× | 130.87 | 114.54 | 1.14× | 28,104 / 27,496 |
| `m_360_444` | 120.80 | 121.32 | 1.00× | 117.26 | 120.13 | 0.98× | 27,976 / 29,512 |
| `m_360_grey` | 62.46 | 67.23 | 0.93× | 58.13 | 60.85 | 0.96× | 21,992 / 23,392 |
| `l_640_420` | 332.37 | 247.32 | 1.34× | 326.87 | 243.08 | 1.34× | 50,896 / 43,344 |
| `l_640_422` | 294.40 | 247.54 | 1.19× | 292.21 | 246.14 | 1.19× | 35,536 / 33,104 |
| `l_640_444` | 255.87 | 262.80 | 0.97× | 253.29 | 257.55 | 0.98× | 35,536 / 36,880 |
| `l_640_grey` | 138.92 | 147.60 | 0.94× | 129.33 | 137.73 | 0.94× | 25,072 / 26,408 |

**Separate D2 PAL8 colour-mapping results:**
- Static stand-in LUT init: 36–38 µs, 0 B persistent heap, 33,536 B static executable data.
- Dynamic lazy isolated (`persist_ch=36,872 B`, `eq=1`, mean of AB and BA):
  - `s_180_420`: IJG cold 78.27 ms / warm 43.89 ms (fill 34.38 ms) vs Turbo cold 68.26 ms / warm 34.90 ms (fill 33.36 ms), warm 1.26×
  - `m_360_420`: IJG cold 223.27 ms / warm 159.47 ms (fill 63.80 ms) vs Turbo cold 182.77 ms / warm 123.52 ms (fill 59.25 ms), warm 1.29×
  - `l_640_420`: IJG cold 430.24 ms / warm 354.95 ms (fill 75.29 ms) vs Turbo cold 345.80 ms / warm 272.74 ms (fill 73.05 ms), warm 1.30×
  - `l_640_grey`: IJG cold 159.19 ms / warm 155.74 ms (fill 3.46 ms) vs Turbo cold 167.72 ms / warm 165.97 ms (fill 1.75 ms), warm 0.94×
- 4-image cumulative dynamic lazy session: IJG 797.08 ms vs Turbo 677.95 ms (1.18×, −14.9%), `W` peak 50,896 B vs 43,344 B.

### Production browsing-server smoke test and D-146 physical verification (`SPLITWEB.EXE` turbo) [hw]

- **Job 3:** `20261211-205429-62d6e443`, `SPLITWEB.EXE` (turbo, 565,760 B vs IJG 370,176 B, +195,584 B static linked executable size; SHA-256 `dbb2914a31973ce05300bd3b9be02b55519d3c6bcb88971267b98e7142ca0319`), payload 566,568 B, exec 13,912 ms, `SPLITWEB.LOG` 13,875 B, exit 0, `RESULT: ok (0 errors, 0 checks skipped)`.
- **Browsing server & verification:** Real Chromium (sandboxed) serving isolated test pages `d1a.html`, `d1b.html`, Back, and `image-at-fold.html` on the 8-bpp Win98 halftone identity palette. `d1_verify.py` against `libsplitweb/build/turbo/sw_jpegdec`: 5/5 decoded-buffer CRCs equal, 0 not (checks decoded buffers, not screen read-back).
- **Timings and memory:**
  - DEFLATE 320×200: 29–36 ms.
  - JPEG 600×450: cold `image 5` 1,307 ms (`perf` 1,291.9 ms; still includes both D2 first-use lazy fill and the separate unexplained ~920 ms client-context excess), second `image 6` 406 ms, warm Back `image 5` 321 ms; cached repaints 24.1–27.7 ms.
  - `W` peak: 42,136 B (`W_max` 393,216 B); peak library memory 661,520 B; heap live 0 B and GDI objects live 0 at exit.
  - `VirtualQuery` committed private: 2,236 → 2,940 KiB (does not measure Win98 demand-paged image residency or page faults, which remain unmeasured).
- **D-146 physical verification:** `image-at-fold.html` logged `placeholder server:Image unavailable` with `perf: placeholders drawn, local/server by reason 1-4: 0/0 0/0 0/4 0/0`.

**Scope limits:** Static `make check` verification (486/387 instructions and Windows 95 imports) is distinct from physical execution. These P233/Win98 Lite measurements do not establish 486DX, Windows 95, 16-bit display, AMD K6-family, Pentium III or low-memory (16/32 MiB) behaviour, and P233 ratios must not be extrapolated to other processor families. Both first-decode PAL8 lazy-fill cost and the unexplained ~920 ms client-context excess remain tracked as separate issues.

## D4 original-MMX decoder on Pentium MMX 233 (2026-12-11)

`JPEG=turbo-mmx` (libjpeg-turbo 3.2.1 original-MMX routines, D-149) on the Pentium MMX 233
reference machine (`phys_kib=65020`, Windows 98 Lite 4.10.2222 A, 1024×768 at 8 bpp palette
device, QPC 1,193,180 Hz). Three W9xRunner jobs (exit 0, no screenshots; the third was a
user-authorised repeat of the smoke test). Status: implementation, host validation and isolated P233 benchmark accepted; awaiting final acceptance. Full report: `docs/d/D4-MMX.md`.

### Paired MMX / forced-scalar benchmark (`D4_MMX.EXE`, job `20261211-221718-afd6c5af`) [hw]

Payload 1,099,718 B, exec 44.6 s (benchmark 26.9 s); `D3_TURBO.EXE` then `D4_MMX.EXE`, both
`mismatches=0 failures=0`. The 12 D3 streams decode with MMX forced off and in automatic mode,
interleaved; every verified decode matched the scalar libjpeg-turbo hash (64 of 64) and reported
MMX only in the automatic mode. RGB555, median of 4 per mode (ms); IJG 9f figures are from the D3
job `20261211-205051-9d33101f` (an earlier job: indicative only).

- MMX vs forced scalar: 2.14–2.46× on colour, 1.61–1.63× on greyscale; sum of the 12 streams
  1,452.3 → 671.9 ms (2.16×).
- `l_640_420`: IJG 9f 331.9, forced scalar 244.8, MMX 99.6 (3.33× over IJG 9f). `s_180_420`:
  41.3 / 32.8 / 14.7. `m_360_420`: 151.6 / 115.8 / 47.5.
- Greyscale (only the IDCT in MMX): the D3 scalar regression against IJG 9f becomes a
  1.52–1.57× gain.
- PAL8 static stand-in LUT (minimum of 2): 2.30× over the 12 streams (1,420.9 → 618.6 ms);
  `l_640_420` 239.9 → 91.3 ms.
- PAL8 dynamic lazy map, `l_640_420`: cold 341.2 → 189.9 ms, warm 269.3 → 118.7 ms. The lazy
  fill (~71–72 ms) is unchanged and is now about 37% of a first decode of that image.
- Forced scalar in the MMX build is within −2.4% to +3.2% of the D3 scalar build (no consistent
  direction).
- `W` peak: equal in both modes and 0–1,200 B above the D3 scalar build; at most 43,904 B
  against `W_max` 393,216 B.

### Client size and production smoke test (job `20261211-221614-27b1bb32`) [hw]

- `SPLITWEB.EXE`: `turbo` 566,784 B, `turbo-mmx` 519,680 B (−47,104 B): the unused 64 KiB encoder
  table `jpeg_nbits_table` is not linked in the MMX build; the MMX code and constants add about
  17.5 KiB. Residency and Win98 page faults are not measured by file size.
- The `turbo-mmx` client ran the browsing-server script (payload 520,488 B, exec 5.4 s, exit 0,
  `RESULT: ok`, heap and GDI live 0) and logged that it detected and selected MMX. It decoded no
  image: available physical memory (7.45 MB) left a negative image budget, so the client chose
  tier 0 and showed server placeholders, as designed. MMX decoding in the production client on
  hardware is therefore not shown.
- Authorised repeat, job `20261211-231122-ffd22b7c` (client with MMX call counting, `c340855`):
  available physical memory 7,303,168 B (7,324 KiB at start, 6,960 KiB at end), image budget
  again negative (tier 0, `W_max` 49,152), 0 decodes, `perf: JPEG MMX routines ran in 0 of 0
  decodes`; exit 0, `RESULT: ok`, heap and GDI live 0, committed private 2,188 → 2,384 KiB, exec
  5.0 s. Stopped as instructed; no further retry. MMX decoding inside the production client on
  hardware remains unshown; the isolated benchmark ran the same decoder code.

### Host and emulated checks (not hardware)

- `check_exe.py`: dispatched regions of six MMX objects, original MMX only, EMMS before every
  RET after MMX code: 5,073 instructions, 2,906 MMX, 29 functions, 15,104 bytes; 57 of 57 reviewed
  OpenWatcom ambiguities. Output equals the scalar build exactly on all fixtures and all 12
  benchmark streams (RGB555, PAL8 static, PAL8 lazy).
- QEMU user-mode traces (emulation only): the `486` model translated no MMX; the MMX models
  used MMX with EMMS.

**Scope limits:** no processor without MMX (486, Pentium without MMX), Windows 95 or early-486
no-CPUID branch (inspection only) has run this build, and Win98 page residency is unmeasured. P233
ratios must not be extrapolated to other processor families. Deferred (not in D4): first-use PAL8
cost, the ~920 ms client-context excess, faster IDCT and merged upsampling, adaptive server-side
resizing, nearest-colour search optimisations, static common-palette LUTs, memory residency and
binary footprint, project RGB555/PAL8 SIMD.

## D5 decoder settings on Pentium MMX 233 (2026-12-12)

Hardware: the Pentium MMX 233 (Windows 98 4.10.2222 A, 65 020 KiB), the D3 benchmark streams
(`D3BENCH.DAT`), paired runs with order alternation and medians of three. Settings
(`sw_decode_req.jpeg_opts`): s0 accurate IDCT with fancy upsampling (the default), s1 fast
integer IDCT, s2 no fancy upsampling (merged upsampling and colour conversion for 4:2:0 and
4:2:2), s3 both. 4:4:4 and greyscale streams have only s0 and s1. Fidelity of these settings is
not yet measured (corpus evaluation pending); nothing here is a recommendation. These are isolated
decoder timings (RGB555 output, and PAL8 through the static stand-in LUT): no client, no GDI and no
system-palette search, so the display mode does not enter them (evidence classes: "D5 closure"
below).

### Settings benchmark (`D5_DIAG.EXE`, `D5_PERF.EXE`, job `20261212-050041-bd81bd95`) [hw]

The diagnostic build verified, for every stream and setting, MMX against scalar equality, the
host reference hashes and the MMX routines selected: mismatches 0, failures 0. The performance
build (COUNT=0) timed the six 4:2:0 and 4:2:2 streams, total decode time against s0:

| Output | Path | s1 fast IDCT | s2 no fancy | s3 both |
|---|---|---|---|---|
| RGB555 | turbo scalar | −1.7% | −26.4% | −28.2% |
| RGB555 | turbo MMX | −8.0% | −10.3% | −18.2% |
| PAL8 (static map) | turbo scalar | −1.9% | −27.5% | −29.1% |
| PAL8 (static map) | turbo MMX | −8.6% | −11.9% | −19.9% |

Largest stream `l_640_420`, MMX: RGB555 100.2 / 93.0 / 89.0 / 82.2 ms (s0..s3); PAL8 92.1 /
85.1 / 80.0 / 73.5 ms. Over all 12 streams, s1 saves 2.1% (scalar) and 8.5% (MMX) in RGB555.
In scalar code the merged upsampling gives most of the gain and the fast IDCT little; the cause
of the small IDCT gain is not measured.

### OpenWatcom target option (`D5_4R.EXE`, `D5_5R.EXE`, job `20261212-051520-e30dcc01`) [hw]

The same compiler-comparison benchmark (`make COUNT=0 D5CC=1 d5-bench-w32`: RGB555, s0 and the
fastest setting) built with `-4r` (the project baseline) and `-5r` (Pentium scheduling), run
back to back: total s0 times 1 455 841 vs 1 456 909 µs (forced scalar) and 674 568 vs
671 676 µs (MMX), within 0.4%; mismatches 0 in both. `-5r` gives no measurable gain on this
workload, so the 486 baseline costs nothing measurable on the Pentium MMX here.

### Corpus fidelity of the settings (host, 2026-12-12)

`libsplitweb/tests/jpeg_corpus/d5_fidelity.py` over the 32-photograph g6 corpus: 94 crops (two
724 px crops do not fit their images), 6,768 decodes, IJG and libjpeg-turbo at every applicable
setting, RGB555 and PAL8. Sequential run in a 2 GiB memory scope: 852 s, peak 388 MB resident,
no failed or skipped inputs apart from the two crops. 4:2:0 against libjpeg-turbo s0, mean / worst:
RGB555 s1 −0.24 / −1.00 dB, s2 −0.29 / −1.01 dB, s3 −0.52 / −1.41 dB; PAL8 s1 −0.04 / −0.38,
s2 −0.07 / −0.45, s3 −0.11 / −0.50 dB. Luma SSIM: s2 unchanged; s1 and s3 worst −0.022 (RGB555)
and −0.036 to −0.038 (PAL8), on signs with lettering. Note: `l_640_420` and `l_640_grey` in
`D3BENCH.DAT` are 640×480 streams (`_420` denotes 4:2:0 subsampling). Exact vs near-equivalent
IJG/turbo tables, equivalent-workload workspace tables and the accepted decoder configuration
(D-152) are in `docs/d/D5-DECODER.md`.

## D5.1 VCache reclamation experiment and decoder candidate validation (2026-12-12)

### Physical VCache reclamation experiment on Pentium MMX 233 (`MEMDIAG.EXE --touch`, job `20261212-070956-083cd965`) [hw]

Single separately authorised lightweight W9xRunner job on the Pentium MMX 233 (`phys_kib=65020`,
Windows 98 Lite 4.10.2222 A, uptime 79,025 s ≈ 22.0 h, QPC 1,193,180 Hz). Payload `MEMDIAG.EXE`
40,960 B (`check_diag.py` ok: Win95 imports only, 9,790 instructions decoded, 0 outside 486/387);
exec 15,640 ms, exit 0, output `TOUCH.TXT` 14,228 B, no screenshots, no OS changes, no retries.
Full report and policy comparison: `docs/d/D5-WIN9X-MEMORY.md` §11–§12.

- **Verified baseline counters:** `VMM\cpgFree` = `dwAvailPhys` = `7,577,600 B` (7.23 MiB);
  `VMM\cpgDiskcache` = `VCACHE\cCurPages × 4096` = `40,984,576 B` (39.09 MiB);
  `VMM\cpgDiskcacheMin` = `VCACHE\cMinPages × 4096` = `2,592,768 B` (2.47 MiB); reclaimable cache
  `R = 38,391,808 B` (36.61 MiB); `cpgSwapfile = 16.0 MiB`; `cpgSwapfileInUse = 0`;
  `cPageOuts = 39`. Target `T = 15,966,208 B` → 30 steps × 512 KiB (`15.00 MiB`).
- **Grow phase (0 → 15.00 MiB in 745 ms, `stop=target_reached`):**
  - Steps 1–14 (0–7.0 MiB, from free RAM): 10.1–11.0 ms per 512 KiB (~20.5 ms/MiB; spikes 56.4
    and 40.4 ms); `cpgDiskcache` unchanged.
  - Step 15 (7.5 MiB): `cpgFree` reached 0; VCache began shrinking (17.0 ms).
  - Steps 16–30 (8.0–15.0 MiB, from VCache): every 512 KiB step shrank `cpgDiskcache` by 512 KiB
    (total **7.73 MiB** reclaimed, `vcur` 10,006 → 8,026, `FailedRecycles = 0`) at 24.0–25.8 ms per
    512 KiB (~50 ms/MiB; spikes 48.1 ms at step 21 and 103.5 ms at step 29). During all 30 steps,
    `cPageOuts` stayed 39 (+0) and `cpgSwapfileInUse` stayed 0 (+0).
- **Hold and partial-release swap observation:** By `hold0`, `cpgSwapfile` doubled from 16 to
  32 MiB. Starting ~1.5 s into hold with `cpgFree = 0`, `cpgSwapfileInUse` rose asynchronously to
  192 KiB, peaking at **1,856 KiB** (464 pages) during early Phase 4 before settling once partial
  release restored `cpgFree = 7.51 MiB`, while **`VMM\cPageOuts` stayed 39 (+0)** throughout.
- **Full release and responsiveness:** Full release immediately dropped `cpgSwapfileInUse` from
  1,856 to 256 KiB (releasing 400 pages) and left `cpgFree = 15.01 MiB` (stable for 10 s; VCache
  stayed 31.35 MiB). `50 × Sleep(1)` median wakeup latency: **4.995 ms** (max 7.29 ms) during
  hold vs **4.990 ms** (max 5.17 ms) post-release; 1 MiB re-touch took **20.48 ms**.

### Production decoder candidate host validation (`JPEG=turbo-mmx`, `s2` default, `fa03dba`) [host]

Bounded sequential host validation (`make -j1`, 2 GiB user cgroup memory scope; production build
default remains `JPEG=ijg` pending physical production-client verification):

- `libsplitweb` `JPEG=turbo-mmx`: GCC `test` 265,055/0 (peak RSS 77.6 MiB); Clang ASan/UBSan
  `sanitize` 265,055/0 (peak RSS 907 MiB); `differential` 12,864/12,864 equal × 2 (`describe_memory`
  9.2 MiB, peak RSS 52.3 MiB); `owlinux` 264,942/0 (actual MMX execution across settings `s0..s3`,
  exact scalar/MMX equivalence in `test_codec` and `test_store`, peak RSS 20.5 MiB);
  `owlinux-trace` (`486` 0 MMX; `pentium`/`pentium2` 1,108 original MMX, 3 `EMMS`); `watcom`
  Win32 and 16-bit (`ms`/`mc`/`ml`) clean.
- `client-win32` `JPEG=turbo-mmx`: `SPLITWEB.EXE` 521,728 B (reproducible across clean builds
  ignoring PE timestamp, normalized SHA-256 `4b05fd8c6713c1dbcdca43cab1059e2740bd47aa231075adaf92f2c5c3055b47`);
  `check` ok (`caps` 258/0, `prepass` 53/0, `hello` 12/0, `test_isa486` 17/17, `audit_mmx` ok,
  `check_exe --jpeg turbo-mmx` RESULT ok: 122,663 instructions, 57/57 reviewed ambiguities, 6 MMX
  regions / 2 `CPUID` / `EMMS` verified, all notices present); `fixturecheck` 412,637/0 (peak RSS
  146.1 MiB); profile-4 pressure headroom 717,856 B (+ 16,384 B slack).
- Unchanged `JPEG=ijg` default and `JPEG=turbo`: `libsplitweb` `test` 264,551/0 (`ijg`, peak RSS
  78.2 MiB) and 264,577/0 (`turbo`, peak RSS 77.9 MiB); `client-win32` `ijg` `check` ok
  (`SPLITWEB.EXE` 372,736 B, peak RSS 166.4 MiB); `third_party verify` ok.

## D5.2 Strategy E memory controller and production `JPEG=turbo-mmx` validation on Pentium MMX 233 (2026-12-12)

Hardware: Pentium MMX 233 (`phys_kib=65020`, Windows 98 Lite 4.10.2222 A, 1024×768 8 bpp halftone
identity palette, QPC 1,193,180 Hz). Client binary: `client-win32/build/turbo-mmx/SPLITWEB.EXE`
(`529,920 B`, `-4r`, default `s2` accurate IDCT + non-fancy merged upsampling, auto MMX, Strategy E
memory advisor/controller, D-153; `JPEG ?= ijg` remains the build default in `third_party/codecs.mk`
pending review). Server: sandboxed Chromium `server/browse.py` + `d1_proxy.py` + `pagesrv.py`
(`d1a.html`, `d1b.html`, Back, reconnect). Full reports: `docs/d/D5-WIN9X-MEMORY.md` §14 and
`docs/d/D5-DECODER.md` §8.

### Physical P233 jobs (`[hw]`, 6 jobs, all exit 0, `RESULT: ok`, 30/30 CRCs equal, 0 heap/GDI live)

| Job | Mode / scenario | Policy A counterfactual → Strategy E `A` | `image 5` cold (600×450) | `image 6` (600×450) | Warm `image 5` | MMX / JPEG | Advisor avg / max |
|---|---|---|---:|---:|---:|---:|---:|
| `j1` (`20261212-093229-7a87a8b0`) | MMX `s2`, 2 sessions | 5.70 → **19.05 MiB** (tier 1) | 1,095.6 ms | 1,162.0 ms* | — | 6,704 | 255 / 360 µs (13q) |
| `j2a` (`20261212-093402-e9c50972`) | Scalar `s2` (`JpegMmx=0`) | 5.56 → **19.05 MiB** (tier 1) | 1,214.3 ms | 326.4 ms | — | 0 | 1,091 / 5,943 µs (7q) |
| `j2b` (`20261212-093838-f9d7e09c`) | MMX `s2` (paired w/ `j2a`) | 5.42 → **19.05 MiB** (tier 1) | 1,110.3 ms | 1,249.9 ms* | — | 6,704 | 266 / 400 µs (7q) |
| `j2c` (`20261212-094151-f0f17d0c`) | MMX `s3` (`JpegIdct=fast`) | 5.28 → **19.05 MiB** (tier 1) | 1,092.1 ms | 1,075.9 ms* | — | 6,704 | 387 / 971 µs (7q) |
| `j2d` (`20261212-094426-50a505c5`) | MMX `s2`, `ImageBudgetKiB=450` | 450 KiB → **450 KiB** (lowered) | 1,097.0 ms | **229 ms** prep | **134 ms** prep | 6,704 | 1,035 / 4,695 µs (6q) |
| `j3` (`20261212-094622-a9e70490`) | MMX `s2`, 16 MiB live pressure | 4.99 → **19.05 MiB** (tier 1) | 1,097.4 ms | 1,114 ms* prep | **129 ms** prep | 6,704 | **203 / 400 µs** (74q) |

- **Exact hardware scalar/MMX equivalence:** `j2a` (0 MMX calls) and `j1`/`j2b`/`j2d`/`j3` (6,704
  MMX calls/JPEG) produced identical CRCs (`5520aed5`, `1d984c66`) matching host `sw_jpegdec -j 2`;
  `j2c` (`s3`) matched `sw_jpegdec -j 3` (`dcb30361`, `fa8d50a4`). Peak decoder workspace `W`:
  `39,904 B` (`W_max = 393,216 B`); peak L1 `668,256 B`, L2 `84,167 B`.
- **Bounded live pressure & recovery (`j3`):** `mempress grow 16` touched 16.0 MiB in 695 ms
  (`max_step = 235.1 ms`), reclaiming 4.25 MiB VCache (`free → 0`, `cPageOuts +0`). ~1.8 s later,
  async `cpgSwapfileInUse` rose `224 → 928 KiB` (`cPageOuts` still +0) while `free` stayed below
  512 KiB with VCache not shrinking; both triggers fired (`reason 0x5`) for
  `NORMAL → PRESSURED`: `L_soft` dropped `19.05 MiB → 334,128 B`, evicting 2 unpinned L1 copies
  (`soft_evictions = 2`, `L: 668,256 → 334,128 B`, `U = 84,167 B` untouched). Swap rose to
  `1,940 KiB` during the cooldown and settled at `1,976 KiB` after it without a second escalation;
  the recovery samples were scripted `memctrl check` calls, not natural paints; after release (`free = 16.33 MiB`, swap stabilized at
  `1,976 KiB`), controller stepped `PRESSURED → RECOVERING` twice (`334 KiB → 2.83 MiB → 5.33 MiB`)
  and `back` cleanly re-decoded evicted images (`image 5` MMX warm **129 ms**, 6/6 CRCs equal).
- **Cold PAL8 & `image 6` variance (`*`):** `image 5` (`seed=3`) has 16,904 distinct 15-bit colours
  (~980 ms lazy LUT fill on P233), while `image 6` (`seed=5`) adds 1,635 new colours; `image 6`
  took 229 ms in `j2d` (vs 326.4 ms scalar in `j2a`) but 1,076–1,250 ms in `j1`/`j2b`/`j2c`/`j3`
  (unexplained client-context variance, preserved as an open investigation).

### Host validation (`[host]`, sequential `make -j1`, 2 GiB cgroup scope)

- `client-win32/tests/test_memctrl.c` (ASan/UBSan): 231/0 (8–128 MiB profiles, dual-reliability
  gate, historical/stabilized swap, `cPageOuts`, low-free/non-shrinking VCache, alloc fail, reset,
  32-bit wraparound, `MC_DEGRADED`, guard, integrated `sw_store` pins/L2/RAW/recovery retry).
- `libsplitweb` `JPEG=turbo-mmx`: `test` 265,076/0, Clang `sanitize` 265,076/0, `differential` ok,
  `owlinux` 264,969/0, `owlinux-trace` (`486` 0 MMX; `pentium`/`pentium2` 1,129 original MMX, 3
  `EMMS`), `watcom` Win32 + 16-bit (`ms`/`mc`/`ml`) clean (peak RSS 915,332 KiB). `JPEG=ijg` `test`
  + `differential` ok; `JPEG=turbo` `test` 264,598/0 (peak RSS 81,252 KiB).
- `client-win32`: `JPEG=turbo-mmx` `check` + `fixturecheck` ok (`529,920 B`, 124,569 instructions,
  dynamic `ADVAPI32.DLL` verified, `fixtures` 412,637/0, peak RSS 150,040 KiB); default `JPEG=ijg`
  `check` + `fixturecheck` ok (`380,416 B`, 85,043 instructions, `fixtures` 412,637/0, peak RSS
  170,456 KiB); `third_party verify` ok.

## D5 closure: evidence classes, display colour depth and post-review validation (2026-12-12)

**Display mode of every P233 production-client figure.** D1–D5.2 client runs on the Pentium MMX
233 used Windows 98 at **1024×768, 256 colours (8 bpp)**, a palette device with a system-dependent
PAL8 palette (the halftone identity palette observed there). Earlier checkpoint-B runs at 24 bpp
covered other code paths and are not comparable. Four evidence classes are kept apart
(`docs/d/D5-DECODER.md` §10.2):

| Class | Includes | Figures |
|---|---|---|
| Physical production-client PAL8 [hw] | receive, decode, RGB→PAL8 via the session LUT (dynamic searches on first use), copies, GDI | D1/D2/D3 client runs, D5.2 `j1`–`j3` |
| Isolated RGB555 decoder benchmark [hw] | decoder plus RGB555 packing only | D3/D4/D5 benches, `SW_BENCH` |
| Static stand-in palette benchmark [hw]/[host] | decoder plus mapping through a fully precomputed LUT | D2 and D5 PAL8 columns |
| Dynamic system-palette PAL8 [hw] | first-use nearest-colour searches | cold `image 5`: about 980 ms for 16,904 new colours (vs about 116 ms warm MMX decode) |

PAL8 production timings do **not** carry over to 15/16/24/32 bpp displays: the palette search
disappears there, and the GDI and driver paths change. The planned 8 vs 16 bpp comparison
(`docs/d/D-PLANNING-NOTES.md` §6.9, D5.3) changes the display mode only through the operator. It
will not perfectly isolate PAL8 costs, and will be reported as such.

**Open timing excess.** `image 6` decoding: 340 ms scalar with `A` = 19 MiB, 1,090–1,264 ms MMX with
`A` = 19 MiB (4 jobs), 229 ms MMX with `A` = 450 KiB. One job per combination, so MMX and budget are
confounded with run-to-run variance. The session LUT is never reset between `image 5` and
`image 6`. The cause is not established (`docs/d/D5-DECODER.md` §10.3).

**Post-review host validation [host]** (`docs/d/D5-WIN9X-MEMORY.md` §15.4; each suite alone in a 2 GiB
scope, `make -j1`): default `JPEG=turbo-mmx` libsplitweb `test`/`sanitize` 265,090/0 (peak RSS
82 MiB / 849 MiB), `differential` 12,864/12,864 ×2 (56 MiB), `watcom` clean, `owlinux` 264,983/0
(MMX running); client `check` ok for `turbo-mmx`, `turbo` and `ijg` (144/144/138 MiB), `fixturecheck`
412,637/0 (150 MiB). Default `SPLITWEB.EXE` 529,920 B, 124,566 instructions, reproducible apart from
the PE timestamp. No physical job was run for the default switch.

## D5.3: phase-level timing attribution and 8 vs 16 bpp comparison (2026-12-12)

Full analysis: [`docs/d/D5.3-TIMING-ATTRIBUTION.md`](d/D5.3-TIMING-ATTRIBUTION.md).

**Evidence & stream control.** P233, Windows 98 (4.10.2222 A), `1024×768` at 8 bpp (`PAL8`,
halftone identity palette) and 16 bpp (`RGB555`), default `JPEG=turbo-mmx` (`s2`, SHA-256 prefix
`8f6fad064da3b5e5`), `n = 3` repetitions × 4 cells (`mmx/scalar × large/small` `ImageBudgetKiB`) in
seeded randomized order per depth (24 runs total, 24/24 `RESULT: ok`, 0 heap/GDI leaks, 100%
`d1_verify` CRC equality). Live 16 bpp `browse.py` naturally chose `q=30` (`540,000 B > 512 KiB`)
for `600×450` and switched `id=1,2,4` to JPEG (`U = 43,107 B` vs `83,783 B`); the 16 bpp campaign
replayed a controlled `RGB555` stream (`d64b3ac5036dc7a0`, `U = 56,236 B`) with identical `q=50`
JPEG payloads for `image 5` and `image 6`, and recalculated `small` `ImageBudgetKiB` from `450` (8 bpp)
to `900` (16 bpp) to preserve single-copy eviction and warm re-decode. Instrumented runs add ~909 QPC
readings (~6.5 ms) inside `decode_all` (no QPC calls when logging is off; branch/counter checks
remain).

**Physical P233 phase medians (`600×450` `q=50` JPEG, `n=3`) [hw]:**

| Depth & Path | Decode | Total ms | Scan ms | Conv ms | PAL8 new | Cached paint / `BitBlt` |
|---|---|---:|---:|---:|---:|---|
| 8 bpp MMX (`large`) | `img5` cold | 1117.2 | 56.7 | 1056.0 | 16904 | 232.0 ms (`n=9`) / 249.1 ms (`n=13`) |
| 8 bpp MMX (`large`) | `img6` | 223.9 | 55.3 | 166.4 | 1635 | — |
| 8 bpp MMX (`small`) | `img5` warm | 129.3 | 55.7 | 71.2 | 0 | — |
| 8 bpp scalar (`small`) | `img5` warm | 237.9 | 163.1 | 72.3 | 0 | — |
| 16 bpp MMX (`large`) | `img5` cold | 104.3 | 50.1 | 51.7 | 0 | 449.2 ms (`n=9`) / 468.4 ms (`n=13`) |
| 16 bpp MMX (`small`) | `img5` warm | 103.1 | 49.8 | 51.6 | 0 | — |
| 16 bpp scalar (`small`) | `img5` warm | 199.0 | 145.2 | 51.3 | 0 | — |

The historical ~920 ms `image 6` excess was **not reproduced** (`0/24` runs; root cause unknown).
8 vs 16 bpp is not a pure PAL8 isolation: 16 bpp doubles L1 copy memory (`540 KB` vs `270 KB`),
shrinks the band bitmap (`1024×512` vs `1024×768` under the 1 MiB cap), and nearly doubles
`SetDIBitsToDevice` and `BitBlt` costs. **Host validation [host]:** `libsplitweb` `test` 265,098/0;
client `check` (`turbo-mmx`, 125,264 decoded instructions, `RESULT: ok`); `fixturecheck` 412,637/0.

## D5.4: exact PAL8 inverse-colormap acceleration on Pentium MMX 233 (2026-12-12)

Full analysis: [`docs/d/D5.4-PAL8-INVESTIGATION.md`](d/D5.4-PAL8-INVESTIGATION.md) (§7; `D-156`).

**Evidence & integrated configuration.** Same P233 hardware (`1024×768`, `8 bpp`), integrated
`SPLITWEB.EXE` (`90020f43a99a0c13`, `535,040 B`, `s2`, `libsplitweb/src/sw_pal8_inverse.c` derived
from `libjpeg-turbo 3.2.1` `jquant2.c`), toggled via `[images] Pal8Map=auto|lazy` across 24
randomized paired runs (`12` large `600×450` `ImageBudgetKiB=450` seed `5401` + `12` small/sparse
seed `5402`; 24/24 `RESULT: ok`, 0 heap/GDI leaks, 100% `d1_verify` CRCs equal).

**Physical P233 paired medians (`n=3` per cell, ms) [hw]:**

| Suite & Decode | Mode / Workload | `LAZY` (`pk=2`, `36 KiB`) Total / `LUT` / `Conv` (`pal_new`) | **C2b** (`pk=3`, `32 KiB`) Total / `LUT` / `Conv` (`pal_new=0`) |
|---|---|---|---|
| Large `img5` cold | MMX (`auto`) | 1,120.5 / 0.2 / 1,054.4 (`16,904`) | **207.7 / 104.1 / 43.7** (**5.39×**, `-4,096 B`) |
| Large `img6` | MMX (`auto`) | 223.4 / 0.0 / 167.7 (`1,635`) | **100.7 / 0.0 / 44.0** (**2.22×**) |
| Large `img5` warm (evict) | MMX (`auto`) | 129.6 / 0.0 / 71.7 (`0`) | **98.7 / 0.0 / 42.7** (warm `Conv` **1.68×**) |
| Large `img5` cold | Scalar (`JpegMmx=0`) | 1,283.2 / 0.2 / 1,091.3 (`16,904`) | **316.8 / 103.8 / 44.7** (**4.05×**, `-4,096 B`) |
| Large `img6` | Scalar (`JpegMmx=0`) | 337.1 / 0.0 / 168.7 (`1,635`) | **211.1 / 0.0 / 43.7** (**1.60×**) |
| Large `img5` warm (evict) | Scalar (`JpegMmx=0`) | 242.0 / 0.0 / 73.2 (`0`, `n=1`) | **203.0 / 0.0 / 44.6** (`n=2`) |
| Sparse `256×256` (4 cols) | MMX (`auto`) | 32.7 / 0.2 / 16.1 (`4`) | **133.0 / 104.6 / 10.3** (`+100.3 ms` once) |
| Small #1 `64×64` (3,027 cols) | MMX (`auto`) | 186.6 / 0.2 / 179.3 (`3,027`) | **112.8 / 104.5 / 1.3** (**1.65×**) |
| Small #2 `128×96` (warm LUT) | MMX (`auto`) | 310.6 / 0.0 / 304.9 (`5,118`) | **10.4 / 0.0 / 3.0** (**29.9×**) |

Full session decoding paints on the large stream dropped **`1,917.2 → 883.6 ms`** (MMX) and
**`2,059.5 → 1,173.9 ms`** (scalar). Pre-integration prototype host numbers remain in
`D5.4-PAL8-INVESTIGATION.md` §2.2, separate from the hardware results above. **Host validation
[host]:** `libsplitweb` `test` 265,112/0, `sanitize` 265,112/0, `differential` 12,864/12,864 ×2,
`watcom` + `owlinux` 265,005/0; `client-win32` `check` (`125,735` instructions, `RESULT: ok`),
`fixturecheck` 412,637/0; `third_party verify` ok.

## D7.1: memory-pressure controller correction on Pentium MMX 233 (2026-12-12)

Hardware: Pentium MMX 233 (`phys_kib=65020`, Windows 98 Lite 4.10.2222 A, 1024×768 at 16 bpp,
unchanged). Client: `JPEG=turbo-mmx`, `SPLITWEB.EXE` sha256 `8d9c4fd0…`, D-158 controller. Server:
deterministic replay of recorded D6 RGB555 streams (keepalive answered); 960×640 photograph
(1,228,800 B decoded) unless noted. Full report: `docs/d/D7.1-MEMORY-CONTROLLER.md` §16–§18.

### Physical P233 jobs (`[hw]`, 17 jobs, `RESULT: ok`, 0 heap/GDI live, CRCs equal where decoded)

| Jobs | Scenario | Evidence steps | Capacity clamps | Recovery steps | Idle samples | Soft refusals / evictions | Unattended repaints |
|---|---|---:|---:|---:|---:|---:|---:|
| V1 ×3 | 60 s idle, 12 repaints | 0 | 0 | 0 | 51–52 | 0 / 0 | 0 |
| V2 ×6 | D6 cells that collapsed under D5.2 | 0 | 0 | 0 | 0 | 0 / 0 | 0 |
| V3a | `mempress grow 16`, hold, release, 40 s idle | 0 | 1 | 2 | 40 | 0 / 0 | 0 |
| V3b | same (swap +1.15 MB, then +1.4 MB) | 2 | 0 | 6 | 39 | 1 / 1 | 1 |
| V4 ×2 | `imgfail 1` | 0 | 0 | 0 | 2 | 0 / 0 (hard failure, not retried) | 0 |
| V5a | 4 × `grow 8` / release | 0 | 0 | 0 | 61 | 0 / 0 | 0 |
| V5b | 3 × `grow 16` / release | 0 | 3 | 4 | 69 | 0 / 0 | 0 |
| V7a | `memadv off` mid-session | `DEGRADED` (2 invalid samples, `L_soft = A/2`) | — | — | 8 | 0 / 0 | 0 |
| V7b | `memadv off` before the session | Policy A budget, no change | — | — | 4 | 0 / 0 | 0 |

- Advisor: 206–323 µs average, 642 µs maximum per query (under 0.07 % CPU at 1 Hz).
- Invalid samples: 0 outside the 2 forced in V7a.
- The D6 trigger state (free 36 KiB, VCache 50.6 MB; free 0 during every hold) produced no step.
  A background swap rise of 872 KiB with 0 page-outs during V1a's idle minute was not evidence
  (D5.2 would have escalated).

### Host validation (`[host]`, sequential `make -j1`, 2 GiB cgroup scope)

- `test_memctrl` 278/0 (ASan/UBSan). The replay of the 94 D6 escalation snapshots gives 0
  reductions (minimum `(V_eff − H)/A = 1.175`). Idle recovery at 1 Hz takes 17 s from `A/2` to
  `A` and 32 s from 0 to `A` (P233 `A`).
- libsplitweb `test`/`sanitize` 265,120/0 (sanitize peak 915 MB); OpenWatcom-Linux 265,013/0;
  `differential` 12,864 equal; client `make check` `OK`; `check_exe.py`: imports unchanged,
  486/387 allow-list.


## D6.1: native 5-6-5 image rendering on Pentium MMX 233 (2026-12-12)

Hardware: Pentium MMX 233 (`phys_kib=65020`, Windows 98 Lite 4.10.2222 A, 1024×768 at 16 bpp,
5-6-5, unchanged). Client: `JPEG=turbo-mmx`, D-159. Server: deterministic replay (keepalive
answered) of the D6 stage-2 streams, JPEG bytes identical in both formats. 8 cells × 2 runs ×
2 formats per campaign; the control is the same executable with `[images] PixelFormat=rgb555`.
All 64 jobs `RESULT: ok`, 0 heap/GDI live, CRCs equal. Full report:
`docs/d/D6.1-NATIVE-RENDERING.md` §7–§8.

| Cell | Cached repaint 5-6-5 session (ms) | Cached repaint 5-5-5 session (ms) | First-paint GDI stretch 565 / 555 (ms) | Scroll 40 rows 565 / 555 (ms) |
|---|---:|---:|---:|---:|
| grid 12 × 320×240, 1:1 | 129.9 | 135.1 | 0 / 0 | 13.7 / 13.7 |
| grid f=2 | 127.4 | 346.5 | 26 / 240 | 13.8 / 21.3 |
| 320×240 f=2 | 110.5–115.9 ¹ | 197.3 | 9 / 91 | 17.3 / 17.3 |
| 640×480 f=2 | 120.7 | 269.2 | 16 / 165 | 17.3 / 19.8 |
| 960×640 1:1 | 134.9 | 137.8 | 0 / 0 | 17.4 / 17.3 |
| 960×640 f=1.5 | 129.4 | 384.6 | 26 / 337 | 17.3 / 28.2 |
| 960×640 f=2 | 128.4 | 341.9 | 25 / 242 | 17.3 / 25.3 |
| 960×640 f=3 | 127.1 | 309.8 | 22 / 202 | 17.4 / 23.6 |

¹ One run of the final campaign measured 748 ms with 24 KiB of Windows free memory (system paging
stall; client heap identical); one control scroll measured 337 ms. Kept in the records.

- Decode time equal in both formats. Heap after the first paint equal to within 33 bytes.
- On-device read-back test: 824 cases, 23,072,000 pixels; 480/480 integer-ratio cases exact; green
  LSB differences in 648 cases (1,256,476 pixels, the rendering difference of §7.1); 1,124 pixels
  in the 37→25 shrink's first column; 0 unexpected.
- Host: client `make check` OK (caps 278/0, imgmem 560/0, test_memctrl 278/0, mask suites),
  Windows 95 imports unchanged, 486/387 allow-list.

### D6.1 review follow-up (2026-12-12): edge cases, 24 bpp, 8 bpp

Same machine (`phys_kib=65020`); the operator switched the display mode for the 24 bpp and 8 bpp
parts. Full report: `docs/d/D6.1-NATIVE-RENDERING.md` §7.1.1, §7.4, §10.1.

**16 bpp edge cases.** 680 edge cases with the whole band scanned after each of 4 draws
(1,426,063,360 pixels read): 0 failed; the compensation forced on the 5-5-5 and 5-6-5 paths
changes nothing; of 64,240 visible edge pixels 848 (non-integer ratios only) differ between the
two paths beyond the green LSB, and 0 are none of the source pixels around their place (±1). Scene suite with RGB565 scenes: `T1` 39
compares identical, `TR` 16 identical.

**24 bpp (1024×768, band 24-bit BGR), microbenchmark** (µs per destination pixel, 960×640
destination unless stated, minimum):

| Source | 5-5-5 StretchDIBits | 24-bit StretchDIBits | 24-bit DIB section StretchBlt | device bitmap StretchBlt | transient strips |
|---|---:|---:|---:|---:|---:|
| 640×427 | 0.434 | 0.418 | 0.407 | 0.378 | 0.233 |
| 480×320 | 0.371 | 0.359 | 0.354 | 0.335 | 0.207 |
| 320×213 | 0.314 | 0.310 | 0.299 | 0.291 | 0.180 |
| 240×160 | 0.292 | 0.290 | 0.282 | 0.274 | 0.167 |
| 320×240 → 640×480 | 0.374 | 0.362 | 0.350 | 0.331 | 0.202 |

1:1 960×640: `SetDIBitsToDevice` 98.0 ms from 5-5-5, 47.8 ms from 24-bit. One-time 5-5-5 → 24-bit
conversion 0.25 µs per source pixel. The transient-strip method changes the pixel mapping on
non-integer ratios (12,736 and 12,885 of 61,440 pixels differ by more than 8 in a channel in the two
such cases) and has a 92,160-byte workspace per draw.

**24 bpp integrated** (RGB555 production session against the measurement-only RGB888 session, 2 runs
per cell, CRCs equal, heap and GDI 0), median ms:

| Cell | Cached repaint 555 / 888 | Scroll 555 / 888 | Heap after first paint 555 / 888 |
|---|---:|---:|---:|
| 960×640 f=1 | 248.1 / 196.8 | 30.5 / 30.3 | 1,393,698 / 2,008,114 |
| 960×640 f=2 | 393.8 / 390.1 | 33.5 / 33.1 | 454,273 / 607,873 |
| 960×640 f=3 | 362.4 / 355.5 | 32.0 / 31.9 | 275,901 / 344,028 |
| grid f=2 | 411.6 / 406.7 | 29.1 / 26.6 | 145,553 / 154,193 |

**8 bpp PAL8 regression** (1024×768, identity palette): `T1` 39 compares identical, `TP` palette
tables error 0, seams 0, `TI` ok, new pixel check 1,672 cases / 5,589,196 pixels / 0 wrong. Cached
repaint D6 baseline → D6.1 build (ms): 960×640 1:1 70.6 → 74.8; f=2 62.3 → 61.6; f=3 61.1 → 64.8; grid
f=2 63.0 → 62.8; 320×240 f=2 62.4 → 58.0; scroll 6–8 ms in both (one 14.4 ms run); heap +4 bytes.


## D6.2: adaptive image resolution (2026-12-12)

Host: the development notebook only (8 cores; every memory-heavy run in a 2 GiB cgroup, peak RSS
749 MiB). P233: 64 MiB, Windows 98 Lite 4.10.2222 A, 1024×768, `JPEG=turbo-mmx`, unmodified D6.1 client,
deterministic replay of the policy's own output. Full report: `docs/d/D6.2-ADAPTIVE-RESIZING.md`.

### Host (`[host]`)

| Measurement | Result |
|---|---|
| SSIM_y implementations, 256 pairs, ms/Mpx | float64 581; NumPy float32 252; scikit-image 94; OpenCV 54; **banded NumPy float32 73** (exact; no dependency) |
| Banded vs whole-image SSIM | ≤ 1e-6 (same arithmetic); ≤ 2.8e-5 against float64, 16 heights × 5 widths × 4 factors × 2 band heights |
| Classifier, 273 images | protected passing 0/21; sampled vs full decision disagreements 0; 25 % sampling median 17 ms vs 70 ms |
| Captured pages, 112 images, `balanced` | 4 reduced; decoded −23 % (all formats); encoded −23 % PAL8, −6 % RGB565/RGB555 |
| Same, `speed` | 12 reduced; decoded −30 %; encoded −32 % PAL8, −12 % RGB565 |
| 0.75 MiB image budget, RGB565 | `TOO_LARGE` 4 → 1 under `availability` |
| Per 960×640 photograph, PAL8, total server work | 1 829 ms full size → 705 ms reduced ×2 (classify 20, fidelity 52, reduce 3, encode 628) |
| Same, RGB565 | 105 → 102 ms |
| Failing the floor / protected image | +62 ms / +4–5 ms |
| Throughput, 1/2/4 threads | RGB565 8.9/15.7/18.8 images/s; PAL8 1.1/1.6/2.0 |
| Review: SSIM non-monotonicity, 64 corpus images | ×2 scores above ×1.5 for 15 (by ≤ 0.016); 0 violations among ×2/×3/×4 and ×1.5 vs ×3 |
| Review: SSIM memory per measurement, 960×640 / 1600×1200 / 3000×2000 | uint8 RGB original 1.8 / 5.5 / 17.2 MiB; band workspace 2.8 / 4.6 / 8.7 MiB (∝ width, ~2.9 KiB per column); peak of one call 5.0 / 11.5 / 34.4 MiB; 79–96 ms/Mpx |
| Review: gallery, 17 failing 800×600 photographs, `balanced` | 34 SSIM runs (was 68), analysis 1.28 s (was 2.5), `resolve` 2.59 s (was 3.84; `off` 1.10) |
| Review: same, passing photographs | `balanced` 17 runs, `resolve` 1.52 s (`off` 1.28); `speed` 34 runs, 1.67 s |
| Review: grey gate (128 levels for exact grey) | 1 decision changed in 252 (a 254-level grey photograph); grey protected controls all fail the ratio test |

### P233 (`[hw]`), median of 2 runs, 32 jobs `RESULT: ok`, CRCs equal, 0 heap/GDI live

| Display, session | Cell | First paint ms | Cached repaint ms | Heap B |
|---|---|---:|---:|---:|
| 8 bpp PAL8 | page 12 `off` → `balanced` | 608 → 413 | 69.9 → 65.5 | 1 081 579 → 471 691 |
| 8 bpp PAL8 | page 14 `off` → `balanced` | 535 → 379 | 61.7 → 60.6 | 951 298 → 495 760 |
| 16 bpp RGB565 | page 12 `off` → `balanced` | 834 → 621 | 188 (140) → 138 | 1 647 805 → 669 016 |
| 16 bpp RGB565 | page 14 `off` → `balanced` | 976 → 473 | 126 → 127 | 1 422 773 → 713 940 |
| 16 bpp RGB555 fallback | page 12 `off` → `balanced` | 846 → 835 | 146 → **336** | 1 627 379 → 645 790 |
| 16 bpp RGB555 fallback | page 14 `off` → `balanced` | 730 → 738 | 124 → **244** | 1 422 773 → 713 940 |

Limits: two photograph pages and a control page; 2 runs per cell; one driver per depth.

### P233 review run (`[hw]`): PAL8 on a 16 bpp display, median of 2, 8 jobs `RESULT: ok`, CRCs equal

Client option `-m 2` (2 MiB profile) at 1024×768 16 bpp 5-6-5; `PAL8` negotiated with the stand-in palette;
streams built for the profile's limits. Matched control: same profile and images, mode differs.

| Cell | First paint ms | Decode ms | GDI per repaint ms | Cached repaint ms | Heap B | Encoded B |
|---|---:|---:|---:|---:|---:|---:|
| page 12 `availability` → `balanced` | 712 → 635 | 212 → 62 | 86 → 265 | 134 → **288** | 1 004 767 → 394 864 | 323 476 → 189 077 |
| page 14 `availability` → `balanced` | 674 → 642 | 232 → 154 | 89 → 181 | 127 → **204** | 874 506 → 418 959 | 199 651 → 92 176 |

Result: the RGB555-fallback pattern; `auto` uses availability for `PAL8` (D-162).

## D7 E2 and 1a: executable image and process commit on Pentium MMX 233 (2026-12-13)

Single production executable (`turbo-mmx`); 1024×768, 16 bpp; the E2 network replay; commit from
`VirtualQuery` (committed pages below 2 GiB, image pages included), identical in every job of a build.
Full report: `docs/d/D7-INVESTIGATION.md` §6 (D-163, D-164).

| Build | File B | `SizeOfImage` B | `_BSS` B | Commit at start, test mode KiB | Ordinary session KiB |
|---|---:|---:|---:|---:|---:|
| pre-E2 baseline (static diagnostics) | 561,152 | 1,159,168 | 583,625 | 2,560 | 2,560 |
| E2 (`2158e34`, 5 + 1 jobs) | 561,664 | 901,120 | 326,861 | 2,308 | 2,308 |
| 1a (`9689b8e`, 2 jobs + 1 long) | 563,200 | 741,376 | 160,533 | 2,280 (incl. 96 + 32 KiB test-mode blocks) | 2,152 (2,184 with `-l`) |

The ordinary-session figure for 1a is the measured commit less the two test-mode blocks, read in the same
process. Diagnostic blocks while running: E2 252 KiB, 1a 260 KiB (PAL8 check 32 KiB, 8 bpp, not yet run on
hardware); released afterwards in both. Program heap at start 0 in all builds; `dibcheck` and `dibmap` outputs
unchanged. Physical residency not measured (Windows 98 file cache).


## D7 E1: confirmatory `recv` in the receive slice on Pentium MMX 233 (2026-12-13)

Single production executable (`turbo-mmx`), 1024×768, 16 bpp; one executable for both rules (`netrx confirm` = A,
the production rule; `netrx short` = B). 6 pairs of jobs in ABBA order, 8 connections per job from a local replay
server with seeded send schedules (the same within a pair); `[hw]`, 12 jobs `RESULT: ok`, 0 heap/GDI live, all decoded
CRCs equal, received bytes equal to the stream. Full report and workloads: `docs/d/D7-INVESTIGATION.md` §2 (D-165).

| Per 259,069 B 12-image page (30 paired loads) | A | B | B − A (± SD) |
|---|---:|---:|---:|
| `recv` calls / of them would block | 186 / 93 | 111 / 19 | -75 ± 5 |
| would-block `recv` time (ms) | 14.4 | 2.8 | -11.6 ± 2.1 |
| all `recv` time (ms) | 50.5 | 39.8 | -10.7 ± 19.5 |
| messages / `FD_READ` slices | 120 / 92 | 119 / 92 | -1 / -1 |
| handler busy time (ms) | 388.3 | 381.1 | -7.2 ± 34.3 |

| Other windows (6 pairs) | A | B |
|---|---:|---:|
| 11,418 B page at once: busy (ms) | 138.3 | 143.7 (+5.4 ± 3.5) |
| 11,418 B page in 1-64 B fragments: would-block time (ms) | 9.6 | 0.2 (busy not resolved: 284-446 ms with arrival) |
| steady idle, per 3 s (60 windows): `recv` / busy (ms) / messages | 0 / 4.6 / 56 | 0 / 4.6 / 56 |
| pointer move to `WM_MOUSEMOVE` during bursts: mean / max (µs) | 268 / 881 | 297 / 983 |
| bulk page go-to-document (ms, 18 loads) | 499-965 | 493-892 |

A would-block `recv` costs about 155 µs and a data read about 390 µs on this machine. Not a 486, Windows 95 or other-stack
result.

These physical figures are unaffected by the D8.2 transport-model correction (D-173). The host-model comparison in
`docs/d/D7-INVESTIGATION.md` §2 that accompanied them is qualified there and revised in `docs/d/D8-VALIDATION.md` §5.7.

## D7 E4: 8-bit-only libjpeg-turbo link on Pentium MMX 233 (2026-12-13, adopted, D-166)

`turbo-mmx` production (HEAD `e6416f2`) against the same sources linked without the 12-bit, 16-bit and 8-bit
lossless objects plus a compatibility unit (D-166); 1024×768, 16 bpp; `[hw]` unless marked. Full report:
`docs/d/D7-INVESTIGATION.md` §6.1.

| | Production | 8-bit-only | Difference |
|---|---:|---:|---:|
| File B `[host]` | 564,736 | 454,144 | -110,592 |
| `SizeOfImage` B `[host]` | 741,376 | 630,784 | -110,592 |
| Commit at start, test mode, KiB (2 jobs each) | 2,280 | 2,172 | -108 |
| Commit after decoding a page, KiB (8 pairs) | 3,036-3,444 | 2,928-3,336 | -108 in every pair |
| Commit after a rejected 12-bit or lossless stream, KiB | 2,460 | 2,352 | -108 |
| Codec time per image, MMX, µs (28 pairs) | | | +16 ± 1,136 |
| Codec time per image, forced scalar, µs (28 pairs) | | | -408 ± 1,632 |
| Decoder harness, whole valid set, automatic / scalar, ms (1 run) | 3,872 / 6,443 | 3,938 / 6,496 | within ±2 % noise |

Decoded output: 56 of 56 client CRCs equal (pages e3ja-e3jd, 7 images each, RGB565), and the harness's
95 valid inputs in every format and option identical on the host and the P233; 131 invalid inputs rejected
identically. 16 client jobs and 2 harness jobs `RESULT: ok`, heap and GDI 0. Commit counts image pages as
Windows 98's `VirtualQuery` reports them; physical residency not measured. Not a 486 or Windows 95 result.

Adopted build (the `turbo-mmx` executable equals the candidate above except for its PE time stamp):

| Configuration | File B before → after | `SizeOfImage` B before → after | Commit at start, test mode KiB | Ordinary session KiB (derived) |
|---|---:|---:|---:|---:|
| `turbo-mmx` | 564,736 → 454,144 | 741,376 → 630,784 | 2,280 → 2,172 | 2,152 → 2,044 |
| `turbo` (5 jobs on the adopted build) | 611,840 → 500,224 `[host]` | 786,432 → 675,840 `[host]` | 2,216 | 2,088 |
| `ijg` | 415,744 (sources unchanged) | 589,824 | not run | |

`turbo` on the P233: 14 of 14 decoded CRCs equal to production, 12-bit and lossless streams stopped with
problem 152 and 0 decodes, heap and GDI 0. The ordinary-session figures subtract the 128 KiB of test-mode
blocks from the measured commit, as for 1a. No physical-memory or start-up time claim.

## D7 E5: software stretch into transient strips, feasibility on Pentium MMX 233 (2026-12-13)

Experimental client build (not committed), 1024x768, 16 bpp, 5-6-5 band; each job paints the same decoded image with
the production path and with 8 KiB strips in one session (median of 4 paired jobs per cell unless stated; order
alternated; all CRCs equal; heap and GDI 0). Report and method: `docs/d/D7-INVESTIGATION.md` §7.

| Session, cell (source to destination) | Cached repaint production to strips, ms | Scroll 40 rows, ms | Pixels differing by more than 12 (of 614,400) |
|---|---:|---:|---:|
| RGB555, 640x427 to 960x640 (1.5) | 384.2 to 191.1 (2.01x) | 28.1 to 17.4 | 74,077 |
| RGB555, 480x320 to 960x640 (2) | 345.6 to 174.0 (1.99x) | 25.6 to 17.3 | 0 (max 4) |
| RGB555, 320x213 to 960x640 | 309.7 to 177.6 (1.74x) | 23.7 to 17.3 | 7,359 |
| RGB555, 240x160 to 960x640 (4) | 292.6 to 153.4 (1.91x) | 22.4 to 17.4 | 0 (max 4) |
| RGB555, 427x320 to 640x480 (1.5) | 297.9 to 160.7 (1.85x) | 21.8 to 17.3 | 6,874 |
| RGB555, 320x240 to 640x480 (2) | 267.7 to 147.6 (1.81x) | 19.7 to 17.4 | 0 (max 4) |
| RGB555, 213x160 to 320x240 (1.5) | 209.1 to 128.8 (1.62x) | 17.4 to 17.2 | 6,007 |
| RGB555, grid of 12 at 2:1 | 373.4 to 175.4 (2.13x) | 11.2 to 6.8 | 0 (max 4) |
| PAL8 on 16 bpp (`-m 2`), pages 12 / 14 | 246.8 to 166.4 / 252.8 to 165.7 (1.48x / 1.53x) | 26.2 to 26.1 / 11.3 to 9.7 | 0 (max 8) / 16,731 of 671,328 |
| RGB565 native, strips forced (scale only), 2:1 / 1.5 | 123.9 to 158.0 (0.78x) / 125.2 to 167.7 (0.75x) | 17.3 to 17.3 | 0 / 71,899 |
| RGB555 policy stream `off` (no stretch) | 134.7 to 134.7 | 28.6 to 28.9 | 0 |
| RGB555 policy stream `balanced` / `speed` | 287.1 to 170.6 / 308.9 to 170.3 | 29.1 to 28.5 / 27.3 to 23.4 | 0 (max 4) |

Strip workspace sweep (RGB555, 640x427 to 960x640, cached repaint ratio): 2 KiB 1.62x, 4 KiB 1.89x, 8 KiB 2.00x,
16 KiB 2.03x, 32 KiB 2.02x, 64 KiB 2.04x. Cost split, us per destination pixel (repaint phase): map 0.0003-0.0007 (PAL8
0.0025), build 0.036-0.094 (scale only 0.041-0.056), transfer 0.048-0.054 (1:1 `SetDIBitsToDevice` 0.051); GDI about
0.47. Host test of the strip core: 848,141 checks, 0 failures; device negative controls detected (465k, 502k and 101k
pixels). First-paint wall time shows no difference outside a 15-20 % spread. Not a 24 bpp, 8 bpp, 486, Windows 95 or
low-memory result.

### D7 E5 at 24 bpp (Pentium MMX 233, 1024x768, 24 bpp 24-bit BGR band)

Same method; RGB555 session unless stated; 8 KiB strips; median of 4 paired jobs. The first column is the first strip
builder; the packed builder (four pixels into three DWORD stores) was run on four cells. Report: D7 §7.5.1.

| Cell (source to destination) | Cached repaint prod to strips, ms | Packed builder | Scroll 40 rows, ms | Pixels > 12 (of 614,400) |
|---|---:|---:|---:|---:|
| 640x427 to 960x640 (1.5) | 434.1 to 307.7 (1.41x) | 435.4 to 282.8 (1.54x) | 36.3 to 30.1 | 115,643 |
| 480x320 to 960x640 (2) | 390.4 to 292.3 (1.34x) | 391.2 to 271.6 (1.44x) | 33.4 to 30.2 | 0 (max 7) |
| 320x213 to 960x640 | 360.0 to 281.7 (1.28x) | | 32.0 to 30.2 | 20,496 |
| 240x160 to 960x640 (4) | 345.1 to 275.0 (1.25x) | | 30.7 to 30.0 | 0 (max 7) |
| 427x320 to 640x480 (1.5) | 348.9 to 244.7 (1.43x) | | 30.2 to 30.1 | 48,417 |
| 320x240 to 640x480 (2) | 318.9 to 230.2 (1.39x) | | 30.2 to 30.1 | 0 (max 7) |
| 213x160 to 320x240 (1.5) | 260.4 to 194.6 (1.34x) | 258.3 to 187.5 (1.38x) | 29.8 to 29.9 | 19,692 |
| grid of 12 at 2:1 | 434.9 to 267.0 (1.63x) | 433.4 to 249.6 (1.74x) | 14.0 to 11.7 | 0 (max 7) |
| PAL8 (`-m 2`) pages 12 / 14 | 343.7 to 254.3 (1.35x) / 341.3 to 256.6 (1.33x) | | 40.1 to 39.7 / 19.5 to 17.7 | 0 / 78 of 671,328 |
| RGB555 policy `off` (1:1 control) | 242.2 to 241.9 | | 41.7 to 41.9 | 0 |
| RGB555 policy `balanced` / `speed` | 346.4 to 259.0 / 365.1 to 262.2 | | 42.1 to 41.8 / 37.6 to 36.2 | 0 (max 7) |

Image draw (client per-paint counter, 1.5 cell, packed builder) 283.5 to 136.2 ms, scroll-step draw 21.6 to 8.6 ms; the
band blit (117 ms) is unchanged. Strip sweep on the 1.5 cell: 4 KiB 1.29x, 8 KiB 1.40x, 16 KiB 1.37x, 32 KiB 1.35x,
64 KiB 1.35x. Cost split, us per pixel: build 0.083-0.168 (packed 0.083-0.131), transfer 0.075-0.082. Device negative
controls detected (469k, 510k and 126k pixels above 12; baseline 0). Not a 486, Windows 95, 8 bpp or low-memory result.

## D7 E5: software stretch in production on Pentium MMX 233 (2026-12-13, adopted, D-167)

Committed executable `224f87a` (RGB555 rows at 24 bpp also on `a114345`, whose RGB555 path is identical), 1024x768,
`[hw]`. Each job paints the same decoded images with GDI forced (`stretch gdi`) and in automatic mode (`stretch auto`) in
one session, order alternated. Medians of 2 paired jobs per cell (RGB565 and 8 bpp controls) or 4 (PAL8, policy, and the
24 bpp RGB555 cells of `a114345`). Every decoded CRC is equal, heap and GDI objects are 0 at exit, and no GDI fallback
occurs in any automatic phase. "Draw" is the client's image-draw time per full repaint; the band blit is the remainder
and does not change. Pixel counts compare the GDI and software results of the same page (2 tiles). Report:
`docs/d/D7-INVESTIGATION.md` §7.10.

**16 bpp (5-6-5 band, odd-column workaround engaged)**

| Cell (source to destination) | Cached repaint GDI to software, ms | Draw per repaint, ms | Scroll 40 rows, ms | Pixels > 12 |
|---|---:|---:|---:|---:|
| RGB555, 640x427 to 960x640 (1.5) | 385.2 to 187.5 (2.05x) | 286.8 to 89.6 | 28.4 to 17.4 | 74,077 of 614,400 |
| RGB555, 480x320 to 960x640 (2) | 341.5 to 163.7 (2.09x) | 242.9 to 65.8 | 25.5 to 17.3 | 0 (max 4) |
| RGB555, 213x160 to 320x240 (1.5) | 204.5 to 128.1 (1.60x) | 106.0 to 26.9 | 17.3 to 17.3 | 6,007 |
| RGB555, grid of 12 at 2:1 | 374.9 to 168.2 (2.23x) | 275.2 to 66.3 | 22.4 to 13.6 | 0 (max 4) |
| PAL8 (`-m 2`), pages 12 / 14 | 248.5 to 157.2 (1.58x) / 257.3 to 156.1 (1.65x) | 140.3 to 50.3 / 149.1 to 49.2 | 26.3 to 26.2 / 22.5 to 19.2 | 0 (max 8) / 16,731 of 671,328 |
| RGB565 native (GDI in both phases), 1.5 / 2 | 128.7 to 127.7 / 126.5 to 122.7 | 27.1 to 27.0 / 28.3 to 24.8 | 17.3 / 17.4 | 0 |

**24 bpp (24-bit BGR band)**

| Cell (source to destination) | Cached repaint GDI to software, ms | Draw per repaint, ms | Scroll 40 rows, ms | Pixels > 12 |
|---|---:|---:|---:|---:|
| RGB555, 640x427 to 960x640 (1.5) | 433.4 to 266.4 (1.63x) | 286.1 to 119.4 | 36.4 to 30.3 | 115,643 of 614,400 |
| RGB555, 480x320 to 960x640 (2), `a114345` | 395.0 to 251.2 (1.57x) | 247.7 to 104.1 | 33.6 to 30.2 | 0 (max 7) |
| RGB555, 213x160 to 320x240 (1.5), `a114345` | 262.9 to 182.5 (1.44x) | 114.1 to 35.4 | 29.9 to 29.9 | 19,692 |
| RGB555, grid of 12 at 2:1 | 433.7 to 240.2 (1.81x) | 285.7 to 91.0 | 28.0 to 23.4 | 0 (max 7) |
| PAL8 (`-m 2`), pages 12 / 14 | 342.6 to 226.0 (1.52x) / 343.0 to 226.9 (1.51x) | 181.2 to 66.3 / 177.9 to 64.7 | 40.3 to 40.1 / 38.9 to 34.5 | 0 / 78 of 671,328 |

The packed PAL8 24-bit builder of `224f87a` replaced a byte-wise one (`a114345`): PAL8 draw 82-84 to 64-67 ms per
repaint, repaint 1.38x/1.43x to 1.51x/1.52x.

**8 bpp (palette display, compatible bitmap): PAL8 stays on GDI.** Workspace 0 and 0 software draws in every session.
Pages 12 / 14: 70.8 to 68.4 / 73.5 to 67.0 ms, both phases GDI. The band blit, which no image touches, moves alike
(43.4 to 42.3 / 46.1 to 42.5 ms), so the difference is phase order. Scroll is equal.

**Explicitly selected server resizing modes** (RGB555 policy page; these modes are set in the test streams and are not the
production automatic defaults, which keep native RGB565 on GDI and request availability for RGB555, PAL8 and RGB888, D6.2):

| Display | `off` (1:1 control) | `balanced` GDI to software | `speed` GDI to software |
|---|---:|---:|---:|
| 16 bpp | 134.9 to 134.8 | 287.7 to 166.0 (vs `off`: 2.13x to 1.23x) | 308.7 to 168.7 (2.29x to 1.25x) |
| 24 bpp | 242.1 to 241.7 | 348.0 to 246.5 (1.44x to 1.02x) | 364.4 to 249.8 (1.50x to 1.03x) |

**Memory and footprint.** Workspace 11,264 B of program heap (1,024-pixel band) in sessions that stretch an eligible image,
0 otherwise. Plus a transient 72-byte block for the start-up check. Code +2,409 B; file 454,144 to 463,360 B; image
+8,192 B. First paint: no claim, the spread is larger than the difference. Not a 486, Windows 95, 15/32 bpp or low-memory
result.

## D7 consolidated review (2026-12-13, D-169)

Report: `docs/d/D7-CLOSURE.md`. No new performance measurement; the D7 conclusions above are retained as scoped
there (isolated repaint and draw operations, not whole-page load time; explicit server modes are not the automatic
defaults; forced-scalar P233 code is not a 486 result; commit counts are `VirtualQuery` on Windows 98, not physical
residency).

**TR at 8 bpp with the corrected palette expectation** (`6ee7c29`, `[hw]` P233 1024x768x8, one job): RESULT ok,
0 errors, 0 skipped; heap and GDI 0 at exit; every compare, status, cycle and expect line equal to the E5 8 bpp run.
The image budget A differs (17,158,400 vs 16,603,392 B) because it follows available memory at session start.

**8 bpp replays built for another palette** (`out-pal8_e5F8`, pages 12 and 14): timings, path selection and decoded
CRCs stay valid (index-table GDI path, same bytes and pixel counts); colours of DEFLATE images are not valid visual
evidence. Nothing is withdrawn.

**Executable (`turbo-mmx`, exact)**

| Stage | File, B | SizeOfImage, B |
|---|---:|---:|
| before D7 | - | 1,159,168 |
| E2 | - | 901,120 |
| 1a, E1 | 564,736 | 741,376 |
| E4 | 454,144 | 630,784 |
| E5 (`224f87a`) | 463,360 | 638,976 |
| `6ee7c29` (test-command text) | 463,872 | 643,072 |

Fixture-harness commit at start (`TR`, `VirtualQuery`, `[hw]`): 904 KiB (`224f87a`, 8/16/24 bpp), 908 KiB (`6ee7c29`,
8 bpp). `turbo` 510,464 / 684,032 B and `ijg` 425,984 / 602,112 B (file / image) at `6ee7c29`.

## D8.2 host transport model corrected (2026-12-13, D-173)

`[host]` `client-win32/tests/test_rxloop.c`, not a hardware measurement and not evidence of Windows behaviour. The
model no longer drops events silently: its queue is bounded by `PostMessage`'s documented 10,000-message limit and
fails on overflow, posted messages are retrieved before input, the race injection stays within one `recv`, and
one-byte segments arrive 0-3 ms apart. Before, 546,481 posts were dropped in seven runs of rule A on the 205 KB
stream (true high-water 92,421).

| S10, 196 schedules | A recorded | A corrected | B recorded | B corrected |
|---|---:|---:|---:|---:|
| `recv` / would block | 937,926 / 32,052 | 3,964,612 / 1,978,371 | 654,924 / 5,262 | 2,002,338 / 23,775 |
| `FD_READ` dispatched | 360,480 | 1,986,433 | 649,813 | 1,978,773 |
| timer slices | 353 | 24,078 | 23,741 | 10,906 |
| queue high-water / dropped | 8,192 / 546,481 | 63 / 0 | – / 0 | 49 / 0 |
| input wait mean / max | – | 21 µs / 70 ms | – | 14 µs / 43 ms |

Overload experiment (one byte every 0-200 µs, streams under 10 KB): A queues up to 3,842 messages with input waits up
to 1.21 s of model time; B at most 3 messages and 60 µs. Details and the small streams: `docs/d/D8-VALIDATION.md` §5.7.

## D8.5 note: memory scopes and Chromium (2026-12-14)

Host runs that started Chromium inside a "2 GiB cgroup scope" did not bound Chromium. On the
development notebook, Playwright's Chromium (build 1255) moves itself into its own systemd unit
when a user session bus is reachable (`docs/d/D8-VALIDATION.md` §9.4, §9.6; `docs/RUNNING.md`
§5.8). For those runs, the scope limited the server, the drivers and the test processes, and
cgroup figures (`memory.peak`, `memory.current`) were partial. Per-process resident-memory
figures in this file (Chromium "resident, summed", server process, test processes) were read per
process and are unaffected. So are runs that start no Chromium (client and library suites, codec,
corpus and resizing-worker measurements) and all functional results. The verified aggregate for
four contained sessions is in `docs/d/D8-VALIDATION.md` §9.7.

## D-203: scroll by copy with fixed layers on Pentium MMX 233 (2026-12-16, adopted)

`[hardware]` Pentium MMX 233, 64 MB, Windows 98, 1024x768 at 16 bpp, viewport 612x366; local test pages
`fixedlayers.html` (a fixed header, a fixed bottom banner and three other fixed elements) and `fixedlayers.html?flat`
(the same objects without layers). Two sequential jobs with the same script: the D-202 client, then the D-203 client
(repaint rows planned per layer record as disjoint spans). Test mode `scrolltime`, average per step (n = 20 for 13 and
24 rows, 4 for 120, 3 for 300); rows = the update region before the paint; the D-203 client also logs what the paint
drew (rectangles; records summed over rectangles).

| Page, step | D-202 | D-203 | rows redrawn | D-203 paint per step |
|---|---:|---:|---|---|
| layers, copy 24 down / up | 39.8 / 39.8 ms | 16.6 / 16.4 ms | 366 → 114 | 2 rectangles, 8-9 records |
| layers, copy 13 down / up | 39.9 / 40.1 ms | 15.8 / 15.5 ms | 366 → 103 | 2 rectangles, 8-9 records |
| layers, copy 120 down / up | 40.0 / 39.9 ms | 25.0 / 24.6 ms | 366 → 210 | 2 rectangles, 9-10 records |
| layers, copy 300 down / up | 39.3 / 39.4 ms | 39.2 / 39.6 ms | 366 → 366 | 1 rectangle (spans join the strip) |
| layers, full repaint 24 | 39.4-39.7 ms | 39.5-39.6 ms | 366 | 1 rectangle |
| flat, copy 24 / 13 / 120 / 300 (down) | 6.9 / 6.2 / 13.0 / 29.6 ms | 6.9 / 6.2 / 13.1 / 29.7 ms | unchanged | 1 rectangle |
| flat, full repaint 24 | 37.5 ms | 37.7 ms | 366 | 1 rectangle |

Every flat-page average lies within the other client's per-step minimum and maximum (largest difference +1.4 %, a
300-row step up); a difference of 1-2 % cannot be excluded at these counts. Pixel check: 22 of 22 `compare` identical
for each client, against the shadow (the client's copy of what it gave the window; this display cannot be read
back), not the physical screen. Both jobs: heap and GDI objects 0 at exit, memory checkpoints identical. Not
measured: large documents with many scattered fixed records, where each repainted rectangle walks the whole document.

