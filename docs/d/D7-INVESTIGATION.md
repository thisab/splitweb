# D7 investigation: system-level performance and resource management

Status: **investigation and prioritisation (2026-12-12); awaiting review.** No production behaviour
changed. The only code change is receive-path instrumentation (`perf` counters; no effect unless
`perf` is on). Decisions D-001..D-162 are untouched; this document proposes, it does not decide.

Evidence tags: **[hw]** Pentium MMX 233 (64 MB, Windows 98 Lite, 1024x768, 16 bpp), **[host]**
notebook measurement or simulation, **[model]** arithmetic on recorded measurements, **[code]** read
from the sources, **[hyp]** hypothesis not yet measured. Nothing here is a 486, Windows 95 or
16/32 MiB result (D8).

## 1. Summary

| Topic | Finding | Verdict |
|---|---|---|
| Receive path | Input handling is 17-19 % of busy time on a 259 KB image-heavy page; `recv` calls alone 7-9 %; half of all `recv` calls return nothing | One small change worth an experiment (E1); no restructuring |
| Cache-aware fit | Persistent planner over 522 page visits produced **no** placeholder that an isolated page did not | Defer; keep as a D8 check |
| Codec policy | PAL8 policy equals the model optimum; RGB16 on MMX could save about 10-15 % of modelled receive+decode with `k=1`, parity on scalar | Keep; one validation measurement (E3) |
| RAW | Never chosen in the photographic corpus; accounted at its full size, no decoded copy, never evictable by the client | No defect; analysis only (E6, optional) |
| Executable residency | 585 KB zero-initialised data and 445 KB code behind a 560 KB file; 224 KB of start-up probe buffers are written once | Two bounded experiments (E2, E4) |
| Software stretch | A 24 bpp candidate only; 16 bpp already costs 9-26 ms after D6.1 | Defer until after E1-E4; needs a 24 bpp session |
| Controller | No new evidence of a defect | No change |

## 2. Network reception and protocol processing

**Architecture [code].** `WSAAsyncSelect` posts `FD_READ`; `doc_net_input` (client `doc.c`) reads up to
`NET_SLICE_BYTES` = 16 KiB per call into a **4 KiB** buffer, decodes each buffer with `sw_feed`, then
returns to the message loop (one yield for pending user input, D-086). IMAGE_DATA payload is passed
through as a pointer into the receive buffer (no frame assembly copy); the only application copy is
`sink.write` into the image store, plus a byte scan of PAL8 indices (palette checks) and, at
completion, the zlib header or JPEG marker-structure check. The wire protocol has **no CRC**: the
CRC in the logs is test instrumentation, and Adler-32 exists only inside DEFLATE decoding.

**Measurement [hw].** New counters (read-size histogram, empty reads, time in `sw_feed`/`after_input`)
on the production `JPEG=turbo-mmx` build, replay of a recorded 12-image page (259,069 B), two jobs:

| | job 1 | job 2 |
|---|---:|---:|
| wall / busy (ms) | 1220 / 1010 | 1207 / 947 |
| first-to-last byte (ms) | 433 | 531 |
| `recv` calls (empty / data) | 172 (86 / 86) | 170 (85 / 85) |
| data reads: <=512 / <=1460 / <=2920 / <4096 / full | 2 / 1 / 69 / 3 / 11 | 4 / 0 / 60 / 3 / 18 |
| time in `recv` (ms) | 68.7 | 87.6 |
| input calls: total / max (ms) | 170.6 / 30.6 | 180.2 / 34.4 |
| of which `sw_feed` / `after_input` (ms) | 81.0 / 14.7 | 74.9 / 10.3 |
| slices cut at the 16 KiB limit | 2 | 2 |

Pooled over 442 earlier logs with more than 20 KB received: 0.81 ms per KiB of input handling,
46 % of it in `recv`. Two further small cells (24 KB, 5.6 KB) agree on the structure.

**Reading.**
- The client keeps pace with the arrival: only 11-18 of about 85 data reads fill the 4 KiB buffer;
  most return two segments. A larger buffer would remove at most about 10 calls per 259 KB.
- Every slice ends with an extra `recv` that returns "would block". Those 85 calls are half of all
  `recv` calls and, if they cost about as much as a data read, about 35-45 ms of the 69-88 ms.
- Protocol work (`sw_feed`, store copy, checks) is about 0.3 ms per KiB, 8 % of busy time. The other
  80 % of busy time is decoding and painting, not reception.
- Longest input call 31-34 ms: reception does not hurt responsiveness.
- Time between payload arrival and image availability is arrival-limited, not processing-limited, on
  this link; the link speed is the operator's and is not asserted here.

**Not recommended:** a larger receive buffer, a second thread or queue (Win9x message-loop model,
extra memory, no measured queueing), or any change to frame handling.

**E1 (proposed).** After a read that returned fewer bytes than requested, do not issue the
confirmatory read; rely on the next `FD_READ`. Expected: about 35-45 ms (3-4 % of busy time) per
259 KB on the P233, more on slower processors where each Winsock call costs more. Risk: a lost
wake-up (stall). Mitigation: `FD_READ` is re-armed by `recv` itself, the `TIMER_NET` tick and the
EOF path exist; validate with a fake transport on the host (short reads, EOF with queued data, 1-byte
reads) and three paired P233 jobs with equal decoded-buffer CRCs. Acceptance: CRCs equal, no stall,
empty reads below 5 % of reads, busy time not higher.

## 3. Cache-aware availability prediction

**Server knowledge [code].** The session's `Planner` is the authoritative model of client L2: it
holds every registered image (key, codec, encoded size, decoded cost), reuses by content key,
frees least-recently-used entries not referenced by the paintable documents, and enforces
`U <= A - max(R, D)` and `count <= max_images` at send time. The client never frees on its own, so
the model cannot diverge except through `CACHE_OVERFLOW`, `OUT_OF_MEMORY` and `DECODE_FAILED`
reports, which the planner already applies. No protocol change is needed to read it.

**Experiment [host].** The captured pages (7 of 11 had usable crops) through `Bitmaps.resolve`
(fit against an empty client) and then one persistent planner over sequences (all pages, A-B-A-B,
reversed-then-forward): 522 visits across RGB565 and PAL8, profiles tiny/small/mid, modes
off/availability/balanced. Result: placeholders per visit **equal** those of the same page alone in
every case (0 visits worse, 0 better); about 3,000 image reuse decisions on revisits; the only refusal cause
was `no_room_bytes` on a single oversized page. The predicted demand equals the room needed
whatever is resident, because resident images of other pages are freeable.

**Where a gap can still exist [code, hyp].** (a) The planner's pressure rule counts the previous
document's images as kept, so it may choose smaller forms before it frees them (harmless: forms,
not placeholders). (b) Entries pinned by `OUT_OF_MEMORY` suspicion or pending frees. (c) A reduced
image has a new key, so an image resident at full size is replaced instead of reused when the fit
reduces it: a bandwidth cost, not an availability one. (d) Real client capacity below the negotiated
limits (not visible to the server).

**Proposal.** Do not implement a cache-aware fit now. If E-nav grows to image-sharing sites, the
only candidate is an ordering tweak (reduce non-resident images first) with a read-only snapshot of
the planner's bound keys. Add no speculative client-state tracking. Re-run the experiment in D8 with
the rejected-candidate gallery and a real 16 MiB client. Acceptance for any change: no more
placeholders than the baseline in the sequence experiment, identical for first visits.

## 4. Codec, quality and cache policy

**Policy [code].** `L <= k x J` selects DEFLATE else JPEG (`k=2`, PAL8 `k=4`); RAW when the chosen
form saves under 10 %; quality `q(S)` by decoded size. **Model [model]** over 336 corpus images
(56 RGB565 and 27 PAL8 above 64 KiB decoded), P233 costs from `D-DECODER-BENCHMARK` (DEFLATE
0.54 / 0.27 us per pixel for RGB16 / PAL8), D5 (JPEG MMX 0.29 us per pixel RGB16, about 0.49 PAL8
warm, scalar about 2x), receive plus store 0.4-3 ms per KiB:

- PAL8: the current policy equals the cost-optimal choice at every receive cost and on scalar code;
  no alternative beats it by more than 9 % (the best case, `k=2` at 3 ms per KiB, 2.9 against 3.2 s); all-JPEG is 16-170 % slower, `k=1` up to 100 % slower on scalar code. Keep.
- RGB565, MMX: `k=1` (or always JPEG) saves 10-15 % of modelled time (2.8 -> 2.4 s over 56 large
  images, about 7 ms per image); scalar: parity (3.9 vs 4.0 s). Encoded bytes do not rise.
- JPEG is lossy and DEFLATE exact for the same photograph; the model ignores fidelity, and the
  server does not know whether the client has MMX. The gain is small and costs fidelity on machines
  that gain nothing.
- Quality steps do not change decoded size or decode memory; resolution reduction (D6.2) does, and
  stays the memory lever.

**Verdict.** Keep thresholds. E3: one P233 measurement of decode time for the same photographs
as DEFLATE RGB565 and JPEG (MMX and forced scalar) in the production client, to replace the
model inputs (the DEFLATE figure is from an older build); revisit `k` for RGB16 only if the gain
exceeds 10 % end to end.

## 5. RAW images and memory pressure

[code] RAW is chosen only when compression saves under 10 % or the image is tiny (masks fall back
to RAW when DEFLATE does not save). It is stored in L2 as a bottom-up DIB at its decoded size,
counts in `U` at `64 + size`, adds nothing to `D` (no decoded copy), is drawn directly and is
pinned for the paint. The D7.1 controller changes `L_soft` (L1) only, so RAW residency is unaffected
by pressure and cannot be relieved by the client: only the planner's frees (and D6.2 reductions of
photographs) release it. In the corpus no image chose RAW, so no workload evidence exists; large
noisy RAW images, many small images against `max_images`, and mixed codecs are untested here.
Proposal E6 (host, optional): planner simulation of those mixes against the tiny/small/mid
profiles, checking `U`, `count`, placeholders and `no_room_*` causes; no client change expected.

## 6. Executable and runtime memory residency

[hw/host] The default executable (`turbo-mmx`): 560,640 bytes on disk; image 1,159,168 bytes mapped.

| Part | Bytes | Note |
|---|---:|---|
| Code (`AUTO`) | 444,852 | file-backed; only touched pages become resident [hyp, Win9x pager] |
| Initialised data | 93,184 on disk | |
| Zero-initialised data (`_BSS`) | 583,585 | private, swap-backed once touched |
| of which `draw` | 337,186 | 224 KB are the four 5-6-5 start-up probe windows |
| of which `test` | 128,599 | script engine, linked into the production executable |
| of which `main`, `net`, `pal` | 45,706 / 15,481 / 13,028 | |
| Read-only tables | 33,536 | PAL8 inverse LUT constants |

The 12-bit, 16-bit and lossless JPEG objects of libjpeg-turbo 3 (about 180 KB of object files, not of code) are linked although only the 8-bit baseline path runs: their pages are never touched. File
size is therefore a poor predictor of physical use; the file size (disk, load time) and the
dirty private pages (physical memory and swap backing) must be measured separately. Heap, decoder
workspace and GDI objects are already accounted by the D5/D7.1 controller and are not part of this
table.

- **E2 (proposed):** reuse one probe window and free or share it, saving about 168-224 KB of dirty
  private pages after start-up on a 16 bpp session; measure free physical memory after start-up
  before and after (3 paired jobs). Acceptance: probe verdict and CRCs unchanged, saving at least
  150 KB.
- **E4 (proposed):** a build without the 12/16-bit and lossless objects (library configuration,
  no source change to upstream), measured by file size, load time and physical free memory at idle.
  Adopt only if physical free memory differs by more than 64 KB; otherwise record "no meaningful
  gain" and keep the single accepted decoder. `check_exe.py` and the Windows 95 import list must stay
  clean.
- Test engine in the production executable: leave unless E2/E4 show a measurable cost.

## 7. Software stretching

D6.1 measured 0.234-0.434 us per destination pixel for GDI against 0.17-0.23 for transient strips
at 24 bpp (1.7-1.9x), 92,160 bytes of workspace, 24 bpp only. At 16 bpp the native 5-6-5 path
makes first-paint stretch 9-26 ms, so no gain is available. At 24 bpp a 960x640 stretched repaint
would drop from about 267 ms to about 143 ms (about 124 ms). The D6.2 automatic policy at 24 bpp is
availability-only, so stretched images appear there only under memory demand. Integration questions
that remain: workspace in the controller's account, clipping and partial repaint in the banded
renderer, the 1:1 24-bit transfer (47.8 ms per 614,400 px), non-integer ratios, scroll boundary
consistency, and a Windows 95-compatible API set. No library is needed (nearest neighbour into a
strip); do not build a separate rendering architecture. **Defer** until E1-E4 are done; it needs a
24 bpp session set by the operator. Acceptance for the experiment: integrated repaint at least 1.4x
faster than the production path on the stretched cells, scroll and CRC unchanged, workspace counted.

## 8. Controller and long sessions

No new evidence of a defect; D7.1 stays as accepted. Long-session cache and recovery behaviour
is a D8 case (many large images, repeated pressure and recovery); the receive counters of section 2
can be reused there.

## 9. Prioritised plan

| # | Item | Expected gain | Cost / risk | Needs |
|---|---|---|---|---|
| 1 | E1 skip confirmatory `recv` | 3-4 % busy on P233, more on slower CPUs | small change, lost-wake-up risk | review of the change |
| 2 | E2 probe-window memory | 170-224 KB dirty pages | small | measurement |
| 3 | E4 unused decoder variants | unknown, likely small physical | build change | measurement |
| 4 | E3 RGB16 codec validation | up to 10-15 % of RGB16 photo cost on MMX | one job | none |
| 5 | Software stretch (24 bpp) | about 124 ms per large stretched repaint | integrated prototype | 24 bpp session |
| 6 | Cache-aware fit | none shown | complexity | D8 re-check |
| 7 | E6 RAW mixes | evidence only | host only | none |

Recommended sequence: E3 and E2 (measurement only), then E1 after review, then E4; decide the
stretch candidate afterwards. Rejected for now: larger receive buffers, concurrency, replacing
codec heuristics, cache-aware fit.

## 10. Preserved D8 requirements

Real 16/32 MiB, Windows 95, scalar processors, other drivers, 15/32 bpp, long sessions, many large
images, server concurrency, the rejected-candidate gallery, SSIM full-size copies. Nothing here
claims them.
