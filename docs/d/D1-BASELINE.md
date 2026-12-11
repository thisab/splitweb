# D1: baseline instrumentation and production-server validation (2026-12-11)

Status: **D1 done and accepted (2026-12-11).** Stage D1 of `docs/d/D-READINESS.md`. Nothing here
changes decoder algorithms, codec or cache policy, resource limits or the protocol.

Kinds of evidence are kept apart:
- **[hw]**: observed on the physical test machine (Pentium MMX 233, 64 MB, Windows 98
  "Lite" 4.10.2222 A, 1024x768 at 8 bpp, palette device, no screen read-back). It does not
  establish 486, Windows 95, 16-bit display or low-memory behaviour.
- **[host]**: host tests and dry runs.
- **[calc]**: computed from the figures.

## 1. Instrumentation (`client-win32/src/perf.c`)

**When it is active.** Only while the log is open (`-t` or `-l`). The test script can switch
it off (`perf off`). Without a log, each hook is a test of one static flag and nothing else
changes. Production runs (no log) behave as before.

**What it records.** All counters are fixed-size and use integer arithmetic.

| Area | Counters |
|---|---|
| Message loop (`main.c`) | handling time of each dispatched message; total "busy" time; longest message and its id; histogram (<1, <10, <50, <100, <250, >=250 ms); time blocked in `GetMessage` ("idle") |
| Receive (`doc.c`) | bytes; `recv` calls and the time spent in them (non-blocking sockets: never a wait); span from first to last byte; input slices (read plus protocol decode) with total and max |
| Decodes (`draw.c`) | count and time per codec (RAW, DEFLATE, JPEG); the longest decode with its image; decodes that produced no copy |
| Paints (`view.c`) | count, total and max; time spent decoding per paint and its maximum; number of paints that decoded |
| Store | L1 hits, misses and evictions (`sw_store_stats`, per session) |
| Memory peaks | L1, L2 (`image_used`), library memory and decoder workspace, sampled after each paint and input slice |
| Placeholders | draws by reason, local and server |

Test-script steps (`WM_APP_SCRIPT`) are counted apart from message handling: one step runs
several synchronous repaints that no user message would bundle. Their paints and decodes
are still counted.

**Output.** A summary of about 12 lines (3.8 KB per run [hw]) is written by the script
command `perf [LABEL]` and at exit. `perf reset` restarts the counters.

`perf crc on` logs one line per decoded copy: the CRC-32 of its rows, top to bottom,
without padding. It writes at most 200 lines and is computed after the decode's time is
taken. All output goes through the existing 32 KiB buffered log; nothing is written per
event.

**CPU time.** Windows 9x has no per-thread CPU time (`GetThreadTimes` is NT only). "busy"
is wall time spent handling messages. It is an upper bound on the client's CPU use and
includes preemption by other programs.

**Timing APIs.**
- `QueryPerformanceCounter` / `QueryPerformanceFrequency`, with a `GetTickCount` fallback.
  Both exist on Windows 95.
- Only integer arithmetic is used; the `check_exe.py` import list passes.

**Footprint.**
- Counters: about 0.4 KiB.
- CRC table: 1 KiB, filled on first use.
- Code: about 2.3 KiB (`perf.obj` in the map). [host]
- Total: well under the 16 KiB target.

**Overhead.** One `QueryPerformanceCounter` reading costs 7.2 µs on the P233 [hw]. Each run
reports its reading count and the estimated cost of those readings alone:
- D1 run: about 1,470 readings, about 10.6 ms over 20.3 s, or about 0.05% [hw][calc]. This
  measures **clock-reading overhead only**, not total instrumentation overhead (it excludes
  hook dispatch, counter and peak updates, log formatting, and CRC-32 calculation when enabled).
- A dispatched message costs two clock readings, about 14.5 µs [calc], plus counter updates.
- The CRC-32 is extra work when switched on and is not included in decode times.

## 2. Production-server workload

**Pages.** `server/tests/pages/d1a.html` and `d1b.html`, served by `server/tests/pagesrv.py`
through its route `/photo?w=&h=&seed=`. The route makes deterministic, photograph-like PNG
images from smooth colour waves and a little noise.

For a PAL8 session the browsing server (`server/browse.py`, real Chromium) sends:
- 320x200 images as DEFLATE;
- the 600x450 images, both below the first screen, as JPEG (DEFLATE is more than k=4 times
  the JPEG size at q50).

Reuse is covered three ways: one image twice in a document, one image shared by both
pages, and Back.

**Scripts.** `client-win32/tests/gen_net.py` writes two scripts. Neither takes screenshots.

D1.TXT (default profile) covers:
- navigation;
- scrolling to the JPEG images;
- repaints and copy-scrolling;
- d1b, then Back;
- disconnection and a new session.

D1T.TXT (with D1T.INI, the NIT budget of 160 KiB) covers:
- server TOO_LARGE placeholders;
- local CACHE_FULL placeholders;
- forced copy failures (`imgfail`) that produce the client's DECODE_NO_MEMORY report;
- Reload;
- a new session.

**Decoded-buffer check.**
- `client-win32/tests/d1_proxy.py` relays the client to the server unchanged and records
  both directions.
- `client-win32/tests/d1_verify.py` rebuilds each image from the recording and compares
  CRCs with the client's `crc:` lines:
  - DEFLATE with zlib;
  - JPEG with `libsplitweb/tests/sw_jpegdec`, given the session palette from the client's
    HELLO.

This shows that the client's decoded buffer is correct. It does **not** show rendering
fidelity: palette realization, GDI stretching and the display driver come later, and this
display has no read-back.

**Setup.** The browsing server listens on loopback only. The relay listens on the
development LAN, in plaintext, with both ends explicit.

## 3. Results

### Physical jobs [hw]

All three jobs used the documented CLI (`run`), one at a time, with a 120 s timeout. Each
job transferred the 335,872-byte executable plus two text files (under 1 KB). Each job
collected one log.

| Job | Script | Exec | Exit | Log |
|---|---|---|---|---|
| 20261211-165444-5ef475b7 | D1 | 20.6 s | 0, 0 errors | 17,525 B |
| 20261211-165619-7dfbf752 | D1T | 7.9 s | 0, 0 errors | 12,816 B |
| 20261211-165654-c800a52b | D1 (after the CRC fix) | 20.5 s | 0, 0 errors | 17,579 B |

- Identity in each log: physical memory 65,020 KiB, Windows 4.10.2222 "A", 1024x768 at
  8 bpp, palette device.
- Every run ended with program heap 0 and GDI objects 0.

### Functional results

- **Decoded-buffer CRCs:**
  - Job 3: 8 of 8 equal (5 DEFLATE and 3 JPEG to PAL8 with the HELLO palette, in 2
    sessions).
  - Job 1: 7 of 7 equal. One line was missing because of an instrumentation ordering
    defect (the hook cleared the copy before the previous decode was closed), fixed in
    `bcbb389`.
  - Job 2: 1 of 1 equal.
- **Navigation, Back, reuse, disconnection and a new session:** as scripted, no errors.
  Store hits rose with reuse (d1a: 4 hits and 2 misses; after Back: 25 hits and 6 misses in
  the session).
- **Placeholders (D1T):**
  - The server sent TOO_LARGE for the 600x450 images (4 draws).
  - The client drew CACHE_FULL locally for pin-blocked images (5 draws).
- **Client reports (D1T):**
  - One forced copy failure produced one DECODE_NO_MEMORY report. It was queued and sent,
    none was lost, and the server logged it.
  - The forced failures set by `imgfail 2` in the first session took effect in the second
    session: in the first, no copy creation was attempted after the command (every image was
    a hit or pin-blocked).

### Baseline (D1, job 3; job 1 in brackets where it differs)

**Session totals.** Wall time 20.3 s: busy 254 ms, test-script steps 5.84 s, idle 14.2 s.

**Receive.**
- 129,502 bytes in 87 `recv` calls, 43 ms in `recv` (62 ms).
- First to last byte: 18.4 s, dominated by the server's page loads.
- 46 input slices, 105 ms in total, longest 13.4 ms (29.0 ms).

**Decodes.**
- DEFLATE 320x200 PAL8: 30–35 ms each; 5 decodes, 100 ms in total.
- JPEG 600x450 to PAL8 (270,000 bytes decoded):
  - 1,350–1,360 ms for a decode in a new session or before other large copies;
  - 2,250–2,277 ms for the d1b image in the first session.
  - The same image in session 2 decoded in 1,349–1,350 ms with an identical CRC. The
    difference repeats across both runs and is **not explained** (§4).
- Longest synchronous decode: 2.26 s (2.23 s).

**Paints.**
- 36 paints, longest 2.31 s: the paint that decoded the d1b JPEG.
- 7 paints decoded; the most decode time in one paint was 2.26 s.
- Full repaint without decoding: 24–95 ms. Copy-scroll of 100 rows: 7.5 ms.

**Responsiveness.**
- 319 dispatched messages, longest 29.7 ms (`WM_PAINT`).
- Histogram: 292 under 1 ms, 21 under 10 ms, 6 under 50 ms, none at 50 ms or more.
- The 50 ms timer probe saw gaps of at most 93 ms.
- In this scripted run, the long decoding paints ran inside script steps. In interactive
  use the same decode would be one `WM_PAINT` of about 2.3 s, during which no input is
  handled.

**Memory peaks.**
- L1: 676,064 bytes.
- L2: 84,167 bytes.
- Library: 946,128 bytes (limit 11.4 MB in the 8 MiB profile).
- Decoder workspace: 85,992 bytes (W_max 384 KiB).
- Program heap peak: 965,239 bytes.
- Committed private memory: 2.9 MB at most.

## 4. Open points and remaining gaps

1. **The two JPEG decode times.** The same 600x450 JPEG takes 1.35 s or 2.27 s depending
   on when it is decoded. This repeats across runs and has not been investigated. It is to
   be measured in D2/D3 before conclusions are drawn from single decode times.
2. **Interactive responsiveness was not measured.** The scripts drive paints synchronously.
   A user-input run (scrolling onto a JPEG) would show the WM_PAINT block directly; the
   decode time already bounds it.
3. **On-screen fidelity was not verified.** The display has no read-back, and screenshots
   were not taken (storage policy). Only the decoded buffers are verified.
4. **Coverage limits.**
   - Not covered: Windows 95, 486, 16-bit displays, other memory profiles.
   - The 8 bpp mode is the operator's setting.
5. **Browsing-server observation (not investigated; outside D1).** In an earlier layout of
   d1b.html, a 600 or 640-pixel image straddling the bottom edge of a 640x400 viewport was
   left out of the document, with no placeholder. The same image was sent with a 640x900
   viewport, and when placed fully below the first screen. The fixture now places it below
   the first screen. The behaviour is recorded for review.
6. **Pre-existing log wording (corrected after D1).** During the D1 runs, a forced copy failure
   logged "image N: decoded ... in 0 ms" although no decode ran (the perf counters already
   recorded it as a decode without a copy). `draw.c` now logs "decode failed or copy not
   allocated" when no copy exists at completion.
7. **Host regression [host], after `bcbb389`.** All suites pass:
   - refclient: 95 tests.
   - vecasm: `--check` passes.
   - libsplitweb: test, clang and sanitize, 264,255 checks each; differential, 12,663 of
     12,663 equal in both passes.
   - server: 146 tests.
   - client-win32 `make check`: all host tests pass; the static ISA allow-list check passes
     with 0 disallowed instructions and 57 ambiguous instructions in the OpenWatcom run-time
     library (linear-sweep static check; see `docs/clients/win32.md`, "Instruction-set check").
