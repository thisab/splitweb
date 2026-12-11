# D3 scalar libjpeg-turbo integration

Implemented for review on 2026-12-11. IJG 9f is the default. The alternate build uses the
libjpeg API from libjpeg-turbo 3.2.1 and disables SIMD. D4 and D5 remain pending.

## Build and provenance

The [official 3.2.1 release](https://github.com/libjpeg-turbo/libjpeg-turbo/releases/tag/3.2.1)
compiled and linked in a scratch OpenWatcom v2 trial. The release archive SHA-256 and
[detached signature](https://libjpeg-turbo.org/Downloads/DigitalSignatures) were verified.
`third_party/libjpeg-turbo/PROVENANCE` records the digest, signing fingerprint, license scope
and subset. `make -C third_party verify` checks both selections' sources and configuration.

The two makefiles use `third_party/codecs.mk` and link explicit object lists. Select
`JPEG=ijg` or `JPEG=turbo`. The turbo selection writes below `build/turbo` by default and
below `B/turbo` when a build directory is supplied. For example:

```sh
make -C third_party verify
make -C libsplitweb JPEG=turbo test clang sanitize differential
make -C client-win32 JPEG=turbo check fixturecheck
```

The Win32 check uses the pinned OpenWatcom on `PATH` with `WATCOM` configured as for IJG.
Project C uses the existing C89 flags. The upstream subset compiles in the tested modes of
OpenWatcom, GCC and Clang. It uses compiler facilities beyond ISO C89, including `long long`
in crop/skip checks and `stdint.h` in the allocator. The local configuration avoids unused
environment hooks and adapts inlining to OpenWatcom. Upstream sources are byte-identical.

The public `JSAMPLE` API is 8-bit. In 3.2.1 the shared controllers still reference internal
12-bit and 16-bit implementations. Linking the upstream precision wrappers satisfied those
references without private error stubs. This increases the executable size, as does the
upstream 64 KiB bit-count table selected by this OpenWatcom build. The release also contains
original i386 MMX sources. D4 will audit the selected assembly, assembler and calling convention.

## Decoder boundary

The protocol session's structure walker still rejects non-SOF0 input, unsupported precision
and multiple scans. Both adapters also check geometry, 8-bit precision and baseline DCT
scan parameters after `jpeg_read_header`, before `jpeg_start_decompress`. The standalone
decode API applies the adapter checks. Full wire-profile validation remains the session
walker's responsibility. The adapter skips APPn and COM and sets the JPEG colour space
explicitly. The IJG build also sets `color_transform = JCT_NONE` using its additional field.

`sw_jmem.c` uses the selected allocator ABI. Turbo's availability callback uses `size_t`.
All requests still go through the existing workspace account, with backing store disabled.
Allocation failure and JPEG errors unwind through `longjmp` and release pools and partial
copies. Both decoders supply an RGB scanline to `sw_conv_row`. Destination format conversion,
padding, the PAL8 tie-break and the 384 KiB workspace limit use the existing project rules.

## Validation and limits

Both Win32 builds passed the Windows 95 import and scalar 486/387 instruction checks. Both
matched the 57 reviewed ambiguous OpenWatcom locations. The checker caught two additional
sites when the link moved a project logging table. Storing the labels as fixed-width strings
removed the pointer table from CODE. The static check still uses a linear sweep.

- GCC, Clang, ASan/UBSan/LeakSanitizer and emulated big-endian s390x passed 264,321 checks
  for IJG and 264,347 for turbo. The JPEG suite exercised 25 fixtures, four output formats,
  split reads and injected memory failures. IJG retained its four existing, narrowly scoped
  signed-shift sanitizer exclusions. Turbo needed no exclusions.
- Both codec selections passed 12,663 decoder and 12,663 session differential inputs. The
  shared reference client passed 95 tests, all 81 vectors checked, and the server passed
  147 tests with Chromium sandboxing verified.
- Both Win32 host suites passed under sanitizers, including 218 capability checks and 412,637
  fixture checks per backend. The OpenWatcom library built both 32-bit configurations and
  the existing codec-free 16-bit small, compact and large targets. The scratch turbo package
  included both upstream notices and verified against its checksum manifest.

| Measure | IJG 9f | libjpeg-turbo 3.2.1 |
|---|---:|---:|
| OpenWatcom `SPLITWEB.EXE`, bytes | 370,176 | 565,760 |
| Host JPEG fixture workspace peak, bytes | 233,928 | 178,062 |
| Host profile 4 combined JPEG pressure peak, bytes | 2,935,184 | 2,936,768 |
| Host profile 4 headroom excluding the 16 KiB slack, bytes | 714,640 | 713,056 |

The pressure test holds a PAL8 map, encoded images, decoded copies and two documents while
decoding JPEG. It checks space for the full 384 KiB workspace reserve against the session
limit excluding the 16 KiB slack. Allocator peaks are charged bytes from host tests. Executable
size measures the linked file. Win98 page faults, working set, legacy performance and physical
execution remain unmeasured for D3.

Two independent OpenWatcom builds of each configuration match byte-for-byte after normalizing
the PE timestamp. The 18 JPEG fixture hashes for turbo are in
`libsplitweb/tests/jpeg_turbo_hashes.h` and can be regenerated with
`libsplitweb/tests/gen_jpeg_hashes.py` and the selected `sw_jpegdec`. The IJG reference is
preserved. Both 192-case benchmark streams use identical encoded bytes and all 60 lossless
case hashes agree. Turbo's reviewed case table is `libsplitweb/tests/bench/cases-turbo.tsv`.
See `docs/BENCHMARKS.md` for the benchmark stream hashes.
