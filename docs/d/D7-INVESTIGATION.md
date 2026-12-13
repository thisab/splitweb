# D7 investigation: system-level performance and resource management

Status: **investigation and prioritisation (2026-12-12), E3 and E2 measured, E1 reviewed, E4 assessed (2026-12-13);
E2 adopted with two instruction-verifier corrections and a build-separation feasibility study (2026-12-13), accepted;
1a (allocation on use of the remaining test-mode, log and diagnostic statics) implemented (2026-12-13), accepted;
E1 (confirmatory `recv`) measured: the existing receive loop is retained (2026-12-13, D-165), accepted;
E4 (8-bit-only libjpeg-turbo link) validated, then adopted in `turbo` and `turbo-mmx` (2026-12-13, D-166), accepted;
E6 (RAW and mixed-codec workloads) evaluated on the host: no defect, current implementation retained (2026-12-13, section 5);
E5 (software stretching for RGB555 and PAL8 on 16 and 24 bpp bands) implemented and validated at 24, 16 and 8 bpp,
adopted (2026-12-13, D-167, section 7.10). Consolidated D7 review complete (2026-12-13, `docs/d/D7-CLOSURE.md`, D-169):
no blocking defect; D7 accepted and closed by the operator (2026-12-13).**
Production code changes: receive-path instrumentation (`perf` counters; no effect unless `perf` is on) and the
E2 on-demand diagnostic workspace and the 1a follow-up (section 6), which touch no production path except that the
log buffer of `-l` is committed when the log opens; the E4 8-bit-only libjpeg-turbo link (section 6.1); for E1, the receive slice moved unchanged into a portable
function (`rxloop.c`) with a test-script-only experimental rule (section 2). Sections 4 and 6 supersede the first version of this document: the 224 KB
buffers are diagnostic, not part of the start-up probe. Decisions D-001..D-162 are untouched; the changes adopted from this document are recorded in D-163 (E2, verifier) and D-164 (1a); the E1 decision in D-165; the E4 assessment in D-166; E5 in D-167; the display support classes in D-168.

Evidence tags: **[hw]** Pentium MMX 233 (64 MB, Windows 98 Lite, 1024x768, 16 bpp), **[host]**
notebook measurement or simulation, **[model]** arithmetic on recorded measurements, **[code]** read
from the sources, **[hyp]** hypothesis not yet measured. Nothing here is a 486, Windows 95 or
16/32 MiB result (D8).

## 1. Summary

| Topic | Finding | Verdict |
|---|---|---|
| Receive path | Input handling is 17-19 % of busy time on a 259 KB image-heavy page; `recv` calls alone 7-9 %; half of all `recv` calls return nothing | One small change worth an experiment (E1); no restructuring |
| E1 confirmatory `recv` (measured) | A "would block" `recv` costs about 155 µs on the P233, not the cost of a data read: 11.6 ms per 259 KB page (3 % of that load's handler time); stopping after a short read saves that but no end-to-end time is measurable, small documents cost more slices, and the margin against a missing re-enable goes | Existing loop retained (D-165); no recovery probe |
| Cache-aware fit | Persistent planner over 522 page visits produced **no** placeholder that an isolated page did not | Defer; keep as a D8 check |
| Codec policy (E3, measured) | `k=2` confirmed: for images with `L/J` in 1-2 JPEG is no faster on MMX (+2 %) and 41 % slower on scalar code, and costs fidelity | Keep `k=2` / PAL8 `k=4`; no change |
| RAW | Never chosen in the photographic corpus; accounted at its full size, no decoded copy, never evictable by the client | E6 (host, section 5): 90 mixed runs, no accounting or ownership defect, no placeholder except `max_images` exhaustion; policy unchanged |
| Executable residency (E2, adopted) | 258 KB of static buffers belong to the `dibcheck`/`dibmap` diagnostics, never touched in a session; on-demand memory cuts the image by 258,048 B and process commit by 252 KiB | Adopted; physical gain not demonstrable on Win98. Two latent verifier defects found and corrected on the way |
| Build separation (feasibility) | A narrow `SW_NODIAG` fence removes up to 209 KB of image (F2); most of its data part is static data that allocation on use removes without a second build | One shipped and tested executable kept (accepted); revisit only at release packaging |
| Test-mode statics (1a, implemented) | 166,328 B of zero-initialised data (script engine 95 KB, log buffer 32 KB, D6.1 sources 38 KB) move to blocks committed on use | Image 901,120 → 741,376 B; an ordinary session commits 2,152 KiB at start instead of 2,308 (test mode 2,280, blocks included) |
| Unused JPEG objects (E4, adopted) | No upstream option or linker setting removes the 12/16-bit and lossless code; leaving the objects out plus one unit that makes the 19 initialisers fail with `JERR_NOT_COMPILED` gives identical 8-bit output and rejections, -110,592 B file and image, -108 KiB commit as counted by Windows 98 | Adopted in `turbo`/`turbo-mmx` (D-166); `ijg` unchanged; physical gain not shown |
| Software stretch (E5, adopted) | Stretched RGB555 and PAL8-on-high-colour draws built in strips with a clip-independent pixel-centre map: cached repaint 1.6-2.2x (16 bpp), 1.5-1.8x (24 bpp); every GDI path unchanged; 11,264 B workspace on use (s7.10) | Adopted (D-167); native RGB565, 8 bpp, 1:1, RGB888 stay on GDI |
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

**E1 review (2026-12-13; not implemented).**

*Current behaviour [code].* `doc_net_input` reads while its 4 KiB buffer is consumed and the slice has not
reached 16 KiB; a read returning 0 ("would block") ends the slice, a read below the buffer size does not.
`FD_READ` is posted by `WSAAsyncSelect`; `FD_CLOSE` sets `peer_eof` and keeps reading until `recv` itself reports the
end (bounded by 5 s); a slice cut at the limit, or with bytes left in the buffer, is resumed by a 1 ms
`TIMER_INPUT`; the 250 ms `TIMER_NET` tick runs `doc_net_tick` (no read) and checks keep-alive silence
(three intervals closes the session). So **no timer re-reads the socket today**: the empty read at the end of
every slice is the only thing that guarantees the socket was drained and `FD_READ` re-armed.

*What the documentation says, and what is not established.* The current Winsock reference for
`WSAAsyncSelect` (checked 2026-12-13, learn.microsoft.com, with the `WSPAsyncSelect` and `WSAEventSelect` pages)
states: `FD_READ` is re-enabled by a call to `recv`/`recvfrom`/`WSARecv`/`WSARecvFrom`, even one that fails or peeks;
posting is level-triggered (if the condition still holds after the call, a message is posted; data arriving later
post one); one `recv` per `FD_READ` message is "appropriate"; several `recv` calls for one message can yield
further `FD_READ` messages (so the confirmatory read may itself cause a duplicate message); a graceful close is
signalled by `FD_CLOSE` only after all received data have been read. On these texts a short `recv` is not proof of
an empty queue, but it re-enables the notification, so omitting the confirmatory call is safe by the documentation.
That is modern documentation. The behaviour of the Windows 95/98 `WSOCK32`/`AFD` stack is established only by test;
**equivalence on the actual runtime is therefore a hypothesis to be tested, not a premise.** The E1 measurement below
adds the original specification and the P233 result.

*Cases the change must keep correct.*
1. Partial frames and several frames in one buffer: unchanged; decoding is per buffer and `sw_feed` keeps its state.
2. Data arriving just after a short read: needs the re-armed `FD_READ`; the case at risk.
3. Duplicate or already-pending `FD_READ`: harmless today and after (a read returns 0 and the slice ends).
4. `FD_CLOSE` with unread data: the rule is not applied once `peer_eof` is set (the loop keeps reading until the
   `recv` that reports the end); no loss.
5. Slice limit (16 KiB): unchanged; the 1 ms timer continues a cut slice. Latency per call stays bounded
   (max 31-34 ms measured).
6. Output buffer full / user input waiting: the existing guards stay; the extra read was never what
   resumed them.
7. Event-loop overhead: if data arrive between the last read and the return to the loop, one `FD_READ`
   message is posted, as today when data arrive after the empty read; no additional messages otherwise.

*Proposed change (for review).* After a read that returned fewer bytes than the buffer and once that buffer is
consumed, end the slice without another `recv`, unless `peer_eof` is set. In addition, a stall guard that costs
nothing on the normal path: in `net_tick` (every 250 ms), when a session is `NET_READY`, the last receive is
older than one tick and a probe `recv` returns data, process it and count a "tick recovery" in `perf`. A lost
notification then costs at most 250 ms and is visible as a counter, never a silent stall.

*Latency and throughput.* The change saves the work of the empty reads, estimated at 35-45 ms per 259 KB on the
P233 (3-4 % of busy time); it does not change the bytes per slice, the 4 KiB buffer, the limit or the order of
processing. Expected effect on first-byte-to-paint latency: none beyond the saving.

*Deterministic test strategy.* (a) Host: a fake transport in a unit test that returns scripted read sizes
(short, 1 byte, exactly the buffer, 0, error) with scripted "arrival after read k" and `FD_CLOSE` positions,
driving the slice loop; assert that all bytes are consumed and that an arrival after a short read is
discovered only through a posted `FD_READ` (the fake re-arms only on a read call, as documented), so an
implementation that relied on a missing re-arm fails. (b) Hardware: the replay server sends a fixed stream in
bursts from a seeded schedule (burst sizes 1, 1460, 2920, 4095, 4096, 4097 bytes; gaps 0, 1, 5, 20, 100 ms,
including a gap that falls right after the client's read) over at least 2,000 bursts; the client logs total
bytes, the tick-recovery counter and per-burst completion. Pass: decoded-buffer CRCs equal, the tick-recovery
counter 0, total completion time not above the baseline build for the same schedule. A stall is detected even
though all bytes eventually arrive, because recovery by the tick is counted and a stall without recovery
exceeds the job's completion deadline. (c) The tick guard is turned off in one run to show that the
schedule would expose a lost notification.

*Acceptance.* CRCs equal; recoveries 0 in all seeded schedules; empty reads below 5 % of reads; busy time
not above baseline in three paired jobs; no change to hostile-input validation or error paths (the change is in
`doc_net_input` only). Win95 and other stacks stay D8.

**E1 measurement and decision (2026-12-13; D-165: existing loop retained).**

*The original specification [code, spec].* *Windows Sockets 1.1* (20 January 1993), `WSAAsyncSelect`: a
`recv` re-enables `FD_READ` "even one which fails"; the message is posted again while data remain (its example:
100 bytes queued, `recv` of 50, a new `FD_READ`); one `recv` per message is "appropriate", and several per message
may produce extra messages; messages can still be queued after the selection is cancelled or the socket closed;
only `FD_CLOSE`, never `FD_READ`, signals the close. Unlike the modern page, 1.1 does not require data to be read
before `FD_CLOSE` is posted: `FD_CLOSE` may arrive with data still queued, which the client already handles
(`peer_eof`, reading on until `recv` reports the end). A bounded literature search found no report of a lost
`FD_READ` on the Windows 95/98 `WSOCK32` stack. Microsoft knowledge-base articles cover notifications stopping
after a socket was re-selected with messages still queued (Q94088) and a lost `FD_WRITE` on 16-bit Winsock (Q129974),
neither of which applies. A short read therefore re-enables the notification by specification. Neither form of
the loop takes a short read as proof that the socket is empty.

*Socket progress and parser progress [code].* The slice is now `rx_slice` (`client-win32/src/rxloop.c`), driven by
`doc_net_input` through operations for the read, the decode and the wait conditions; under the production rule
(`RX_CONFIRM`) it behaves exactly as the inline loop did: limit, alive, room, read when the buffer is used,
decode. Bytes can remain unread in the socket only when the slice ends for one of these reasons:
- the 16 KiB limit, continued by the 1 ms `TIMER_INPUT`;
- a decode wait or a wait for output room, resumed by the timer or `FD_WRITE`;
- an empty read, which the next `FD_READ` resumes;
- in the experimental rule, a short read, resumed by the `FD_READ` that read re-enabled.

Bytes can remain *undecoded* in the 4 KiB buffer only behind a decode or room wait, and the timer or `FD_WRITE`
resumes those. A yield to user input posts the 1 ms timer first. No path depends on the 250 ms `TIMER_NET`, which
never reads. The per-slice reasons and sources are counted by `perf` and logged by the new `rxstats` script command.

*Candidates.* A, the existing loop. B, end the slice after a short read once its bytes are decoded, unless
`FD_CLOSE` was seen (test-script command `netrx short`; the default `netrx confirm` is A). C, B with a recovery
probe: not built, because neither the host model nor the P233 produced a stall that a probe would recover.

*Host model [host].* `client-win32/tests/test_rxloop.c` (`make check`) drives the real `rx_slice` and the real
`libsplitweb` decoder through a discrete-event model of a Winsock 1.1 socket and the Win9x message queue:
- **Socket model.** Notification is level-triggered and every `recv` re-enables it. Reads come back short,
  1 byte at a time or exactly 4,096 bytes. Arrivals are placed just before or just after a read, and
  duplicate and stale `FD_READ` messages occur.
- **Close model.** `FD_CLOSE` is posted either at the close (1.1) or after the drain (modern documentation).
  A reset and reconnection with stale messages from the previous socket are covered.
- **Message queue.** Timers are dispatched only when nothing else is queued; there is one continuation timer, and
  decode waits are resumed by `FD_WRITE`.
- **Scope.** Five recorded streams, 196 schedules each per rule. The tails are silence after the last byte, a
  graceful close and a reset.

Results:
- **Both rules.** 0 stalls, 0 wrong outputs and 0 premature closes. The output is byte- and frame-exact against
  a whole-stream reference.
- **B in the model.** Under adversarial short reads B cuts empty reads (205 KB stream: 32,052 → 5,262) but
  raises `FD_READ` messages (360,480 → 649,813) and timer slices (353 → 23,741). That is the work moving into
  message handling that the brief asked about.
  *Superseded 2026-12-13 (D8.2, D-173):* the model's queue had silently dropped 546,481 posts in seven of A's runs
  on this stream, and its one-byte and race schedules outran the client. In the corrected model `FD_READ` messages
  are equal within 0.4 % (1,986,433 and 1,978,773) and A has more timer slices (24,078 and 10,906); see
  `docs/d/D8-VALIDATION.md` §5.7. The other results stand qualitatively; the corrected negative controls are A 0 and B 116 stalls (re-enable only
  after a failure), A 46 and B 70 (one `FD_READ` lost).
- **Negative controls, 200 runs each.** With re-enabling only on a failed read, A stalls in 0 runs and B in
  111. With one `FD_READ` lost, A stalls in 33 and B in 65. The model detects stalls, and A tolerates a stack
  that re-enables only on failure; B does not.

The model is not evidence of Windows 98 behaviour.

*P233 [hw].* Single `turbo-mmx` executable, 1024×768×16, 6 pairs of jobs in ABBA order (A and B alternate first),
the same seeded schedules within a pair. Each job ran 8 connections from a local replay server:
- the 259,069-byte 12-image page sent at once (3 connections; one with pointer activity and one ending in a
  graceful shutdown);
- the same page in seeded bursts of 1 B to 20 KB with gaps of 0-150 ms (2 connections, one with pointer activity);
- an 11,418-byte page in fragments of 1-64 B with gaps of 0-3 ms;
- the small page in 6 parts 700 ms apart, ending in a shutdown;
- the small page at once, ending in a shutdown.

Each silent tail was followed by two 3 s idle windows and a local disconnect. A `wait` deadline of 20 s, below
the 30 s ping interval, exposes any stall. All 12 jobs passed: `RESULT: ok`, heap and GDI objects live 0,
96 documents per rule, all 26 decoded-image CRCs per job equal to the recording, received bytes equal to the
stream, every document before its server's close.

Conditions exercised under B: 2,844 slices ended by a short read, 37 at the limit, 34 timer continuations,
10 yields to input, 47 `FD_WRITE` resumptions, and the end of the stream found both by a read in an `FD_READ` slice (before `FD_CLOSE`
was dispatched; 12 of 18 shutdowns under A) and in the slice that `FD_CLOSE` started (all 12 bulk-page and
idle-gap shutdowns under B).
Read sizes on the bulk page were mostly 1,461-2,920 B with 12-29 full reads, as in the first measurement.
Per 259 KB load, means over 30 paired loads (B − A ± SD of the paired difference):

| | A | B | B − A |
|---|---:|---:|---:|
| `recv` calls (would block) | 186 (93) | 111 (19) | -75 ± 5 |
| time in would-block `recv` (ms) | 14.4 | 2.8 | **-11.6 ± 2.1** |
| time in all `recv` (ms) | 50.5 | 39.8 | -10.7 ± 19.5 |
| messages handled / `FD_READ` slices | 120 / 92 | 119 / 92 | -1 ± 5 / -1 ± 4 |
| busy time in handlers (ms) | 388.3 | 381.1 | -7.2 ± 34.3 (not resolved) |
| longest input call (ms) | 32.9 | 35.6 | max of 30 |

Results by workload and window:
- **Small fragments (11 KB).** The number of arrivals varied with the network (44-104 `FD_READ` per load in
  either rule) and dominated busy time (284-446 ms). Would-block time fell by 9.4 ms; the difference in busy
  time is not resolved.
- **Small page sent at once.** B costs more: +5.4 ± 3.5 ms busy (6 of 6 pairs higher), from 2-3 slices
  becoming 3-4.
- **Idle-gap page.** No difference.
- **Steady idle (60 windows of 3 s).** 0 `recv` and 0 input calls in both rules, 4.6 ms of handler time and
  56 messages per window; idle overhead is unchanged.
- **Pointer latency.** Time from the move to its `WM_MOUSEMOVE` during bursts: mean 268 µs for A and 297 µs for
  B (B higher in 6 of 6 pairs); maxima below 1 ms in both.
- **End-to-end time.** Go-to-document time is set by arrival: the test network varied by up to 470 ms between
  jobs of the same rule (bulk page 499-965 ms for A, 493-892 ms for B). The 7-12 ms saving cannot be seen in it.

*Reading.*
- **Cost of the confirmatory read.** On the P233 a would-block `recv` costs about 155 µs, against about 390 µs
  for a data read. The confirmatory read is therefore 11.6 ms of a 259 KB load, about 3 % of the load's handler
  time and about 1-2 % of its wall time. The earlier 35-45 ms estimate assumed equal costs.
- **What B gives.** B removes that cost and adds no `FD_READ` messages on the hardware, unlike the adversarial
  model.
- **What B costs.** B adds slices when a short read precedes data that are about to arrive (the small page),
  and gives up the tolerance the negative control shows. Every short-stop depends on the re-enable that the
  specification guarantees and Windows 98 honoured here.
- **C.** A 250 ms probe would cost about 4 × 155 µs = 0.6 ms per second, about 40 % more than the measured
  steady idle handler time in test mode [model]. It would recover nothing that was observed, and it would turn
  a lost notification into a silent delay of up to 250 ms. An activity-conditioned probe, armed after a
  short-stop, would arm about 76 times per page, so its timer cost would be of the order of the saving.

*Decision.* A practical benefit was not shown: the CPU saving is real but small, no end-to-end gain is
measurable, small documents get slightly worse, and correctness would rest on one more property of the
stack. A stays the production rule. The experiment remains available through `netrx short`, so the measurement
can be repeated on other processors and stacks (D8); nothing here is a 486 or Windows 95 result.

*Independent observation (not changed) [code].* `pt_event` discards messages whose socket handle differs from
the current one. If Winsock reused a closed socket's handle value for the next connection while a stale
`FD_CLOSE` from the old socket was still queued, that message would set `peer_eof` on the new connection, and
the 5 s bound would then close a healthy session. This is unlikely: the selection is cancelled before
`closesocket`, a new connection needs a later user or script action, and queued messages are dispatched before
it. Handle reuse on Windows 95/98 is not documented. The issue is recorded for D8; a per-connection message
number would remove it.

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

**Evidence limits.** Host-only simulation of the planner on 7 captured pages (the other 4 had no usable crops), one image set per site, no image shared between different sites, no real client; it shows that the planner copes with navigation under these workloads, not that every workload is covered.

**Proposal.** Do not implement a cache-aware fit now. If E-nav grows to image-sharing sites, the
only candidate is an ordering tweak (reduce non-resident images first) with a read-only snapshot of
the planner's bound keys. Add no speculative client-state tracking. Re-run the experiment in D8 with
the rejected-candidate gallery and a real 16 MiB client. Acceptance for any change: no more
placeholders than the baseline in the sequence experiment, identical for first visits.

## 4. Codec, quality and cache policy (E3 measured, 2026-12-13)

**Policy [code].** `L <= k x J` selects DEFLATE else JPEG (`k=2`, PAL8 `k=4`); RAW when the chosen form
saves under 10 %; quality `q(S)` by decoded size. The first version of this section used a cost model
over historical numbers; it is replaced by the measurement below.

**Method [hw].** P233, 1024x768, 16 bpp, native RGB565 session, production `JPEG=turbo-mmx` build, decoder
settings `JpegIdct=accurate`, `JpegUpsampling=merged`. Photographs of 64 KiB decoded or more were taken from
the captured pages, each made both ways from the same pixels (`pixel_candidate`: JPEG at `q(S)`, 4:2:0, and
DEFLATE level 6 of the exact RGB565 words), at the original size (no resizing), and packed into the first
viewport at identical positions for both codecs. Four strata by `L/J`: a (>= 4), b (2-4), c (1-2), d (< 1);
7 images each (payloads 11-257 KB). Per stratum: DEFLATE and JPEG, MMX and forced scalar (`JpegMmx=0`), 3
repetitions, 48 jobs, one at a time, all `RESULT: ok`, all 336 decoded-buffer CRCs equal to the host decoder,
no contaminated block. Medians in ms (range over 3 runs about +-5 % for decode, +-15 % for input and
presentation):

| stratum (policy now) | payload D / J (KB) | decode D | decode J MMX / scalar | input calls D / J (MMX run) | decode+input D | decode+input J MMX / scalar |
|---|---|---|---|---|---|---|
| a, L/J >= 4 (JPEG) | 256.6 / 53.4 | 224-228 | 156 / 252 | 115 / 61 | 339 | **217** / 301 |
| b, 2-4 (JPEG) | 111.6 / 38.2 | 142 | 136 / 197 | 67 / 56 | 209 | **192** / 237 |
| c, 1-2 (DEFLATE; `k=1` would pick JPEG) | 59.2 / 42.8 | 227-228 | 216 / 333 | 48 / 66 | **275** | 282 / 389 |
| d, < 1 (DEFLATE) | 11.2 / 20.0 | 114-116 | 132 / 172 | 21 / 31 | **135** | 163 / 200 |

(Input calls = `recv`, protocol decode and storage; the time between the first and last byte was
arrival-limited and equal for the two codecs at the same payload.)

- **Decoded memory** is identical (2 B per pixel, same L1 copy, same 39,904-byte decoder workspace, D5);
  cached repaint 108-118 ms in every cell. **Encoded-cache occupancy** differs by the payload column:
  JPEG needs 5x less in stratum a, 1.4x less in c, and more in d.
- **First presentation** (busy time of the first load, 400-800 ms) is dominated by painting and its run-to-run
  range (up to 15 %) exceeds the codec difference except in stratum a (MMX 602 against 731 ms).
- **Fidelity (host, same decoded words)**: JPEG against the exact DEFLATE result, PSNR median / SSIM_y median
  (minimum): a 31.9 dB / 0.950 (0.772), b 31.8 / 0.978 (0.934), c 34.8 / 0.970 (0.969), d 47.9 / 0.999 (0.962).

**Result.** Where the current policy picks JPEG (a, b) JPEG is the cheaper total on MMX (36 % and 8 %) and
about equal on scalar code (a: 15 % cheaper, b: 7 % dearer, inside the run-to-run range). In stratum c, the only
one `k=1` would change, JPEG costs 2.5 % more on MMX and 41 % more on scalar code, uses 28 % less cache and
loses fidelity; in d DEFLATE wins by 17-33 %. **Keep `k=2` (PAL8 `k=4`).** No threshold change is proposed.
Limits: 28 photographs of at most 960x650 from 11 captured pages, one display and link, no 486 or non-MMX
Pentium result (forced scalar on a P233 is not a 486 measurement).

## 5. RAW images and memory pressure (E6 evaluated, 2026-12-13)

**Architecture [code, verified].** RAW is chosen when the best compressed form saves under 10 % (masks fall back
to RAW when DEFLATE does not save; tiny images). It is stored in L2 as a bottom-up DIB at its decoded size,
counts in `U` at `64 + size`, adds nothing to `D` (the planner's `needs_decode` is false), is drawn directly from
L2 (`sw_store.c`: `SW_CODEC_RAW` is pinned and drawn without a copy and never enters the L1 LRU list) and is
released only by the planner's frees (and D6.2 reductions). The D7.1 controller changes `L_soft` (L1) only; client
eviction (`evict_for`, `trim_l1_now`) walks the LRU list of copies, which RAW images are never on. RAW is therefore
not "unreleasable by the client" through a defect but by design: L2 ownership is the server's (PROTOCOL.md §10.5).

**RAW cost against compressed forms [model, arithmetic on the rule].** RAW needs `S` bytes of L2 and no L1. A form
chosen instead needs `L` (or `J`) of L2 plus, while painted, `S + 64` of L1 (on a 16 MiB client the L1 is further
limited by `L_soft`). Because RAW is chosen only when the codec form saves under 10 %, `RAW = S <= L/0.9` while the
compressed alternative costs `L + S` when decoded: RAW is the smaller combined residency whenever the image is
painted, and the larger one only for images that are resident but not painted. It also needs no decode (no
registration decode cost, no workspace, no `DECODE_NO_MEMORY` path). The price is the larger transfer when the
codec form would have saved under 10 % (bounded by that threshold) and no server encoding saving (the codec
forms are tried anyway). No physical measurement is inferred from these host runs; E3's measured decode and input
costs apply unchanged to the DEFLATE and JPEG images in the mixes.

**Host evaluation [host].** A local, untracked script (deterministic seeds): real
`pixel_candidate` encodings of synthetic classes (16x16 noise icons and 24x24 flat icons, 48x20 buttons, 300x200
diagrams, 400x300 and 960x650 photographs, 256x256 and 512x384 noise) through the production `Planner`, with the
planner test's independent `Model` checking after every document that `U <= A - max(R, D)`, `count <= max_images`,
free-before-use rules, id monotonicity and that its own table equals the planner's. Five workloads (many small RAW
graphics; large noisy images; one RAW set repeated on 8 pages; mixed RAW/DEFLATE/JPEG pages; 10-visit image-heavy
navigation with revisits), profiles `ram16`/`ram32`/`ram64` (the design table's A, R, max_decoded), formats RGB555,
RGB565 and PAL8, `max_images` 1024 and a constrained 48: 90 runs, 0 invariant failures.

| Finding | Result |
|---|---|
| Placeholders with `max_images` 1024 | 0 in all 45 runs, including `mixed/ram16` where `U + D` peaked at 96.6 % of A (RGB) and 97.2 % (PAL8) |
| Placeholders with `max_images` 48 | only `does not fit (count)`: 72 in the 360-icon workload, 24 in the mixed workload; no other cause (`bytes`, `decoded`) in any run. This is the expected exhaustion of an explicit image-count limit, not a policy defect |
| Largest RAW residency | PAL8 noise 256x256 + 512x384 on `ram16`: RAW 82.8 % of A (17 of 20 resident), 0 placeholders, older images freed LRU-first; RGB555/RGB565 noise chooses JPEG, so RAW stays under 1 % there. 360 small RAW icons: 17.6 % (`ram16`, RGB), 9.3 % (PAL8) |
| Repeated RAW images | 280 reuse decisions per 8-page run, no re-registration, RAW share 0.1-1.7 % |
| Navigation with revisits | 195 reuses in 10 visits, 0 placeholders; with `max_images` 48 the planner frees LRU entries and re-registers (113 reuses) rather than refusing |
| Pressure rule | not engaged in any of the 90 runs (the preferred forms always fitted; the count limit, not bytes, was the binding one). Its RAW behaviour is covered by the planner's existing unit cases (a RAW preference is never inflated by the switch). Untested here: a byte-limited mix that forces the switch |

**Client store [host, C].** `test_raw_mixed_pressure` (`libsplitweb/tests/test_store.c`, permanent) holds 3 RAW and
3 DEFLATE images in one document and moves `L_soft` through `A`, one copy, 0 and back: RAW images are drawn at every
step, `L` counts copies only, `U` (`image_used`) is unchanged by every soft trim, copies are refused with
`CACHE_FULL` at `L_soft = 0` and redecoded after recovery, and the store's invariant audit passes after each step.
The existing `soft cap` RAW-only case and the `RAW drawn from L2` case cover the sink side. Suite: 265,456 passed,
0 failed (turbo-mmx host).

**Classification of the observations.** Expected resource exhaustion: `max_images` refusals. Conservative admission
decision: none observed beyond the planner's documented pressure rule. Missed optimisation: none shown that would pay
(a reduction of many tiny RAW images to fewer objects would need a protocol or capture change; not proposed).
Accounting or ownership defect: none. **Verdict: no RAW policy, threshold, ownership or accounting change is
justified; E6 is closed with the implementation unchanged.** Limits: synthetic images (noise and flat classes bound
the cases; real images are in the D6 corpus where RAW never occurred), host only, no 486, Win95, 16/32 MiB client
or physical L1 evidence (D8). The D7.1 controller was exercised only in the C store test (planner and controller
act on disjoint quantities).

**E6 acceptance (2026-12-13).** E6 is accepted and closed with the existing RAW architecture, ownership, memory
accounting and codec-selection policy retained (`876d0d9`, `5675c98`, `0349a91`); `test_raw_mixed_pressure` stays as a
permanent regression; the 90-run host campaign is not repeated. **Recorded for D8:**

1. **A byte-limited mixed workload that actually engages the planner's pressure rule.** The 90 runs never did (the
   count limit bound first). Method: a profile whose `A` is small enough that the preferred forms of the mixed
   workload cannot all be admitted (scale `A` down in the workload script's `limits(profile, max_images, scale)`, keep
   `max_images` at 1,024), then check the same invariants and that RAW preferences are never inflated by the switch.
2. **Integrated physical validation of mixed RAW and compressed images under memory pressure** (real client, server
   replay, RAW plus DEFLATE plus JPEG images, bounded pressure per the standing P233 rules), with the D7.1 controller
   active.
3. **Store-level soft-cap testing is not controller validation.** `test_raw_mixed_pressure` drives `L_soft` directly in
   the C store; it shows ownership and accounting hold, not that the D7.1 controller's sampling, escalation and recovery
   choose sensible limits for a RAW-heavy mix. The integrated D7.1 behaviour is item 2.

The deterministic workload script is preserved with its reproduction notes in the local `d7e6` record
(seeds fixed; real `pixel_candidate`, `Planner` and the planner test's `Model`; five workloads x `ram16/32/64` x
RGB555/RGB565/PAL8 x `max_images` 1,024 and 48).

## 6. Executable and runtime memory residency (E2 measured, E4 assessed, 2026-12-13)

**Layout [host, link map].** `turbo-mmx` before any change: 560,640 bytes on disk (baseline with counters
561,152), image 1,159,168 bytes mapped.

| Part | Bytes | Note |
|---|---:|---|
| Code | 423,170 in modules (444,852 with runtime) | file-backed; only touched pages become resident [hyp, Win9x pager] |
| Initialised data | 92,908 | |
| Zero-initialised data | 583,604 | private, committed at load |
| `draw` | 337,186 | **261 KB are diagnostic buffers** (`dibcheck`, `dibmap`, `dibedge`: four 56,000-byte read-back windows and 32,768 bytes of edge tables) |
| `test` (script engine) | code 29,740, data 11,672, zero-init 128,599 | includes the 32 KiB log buffer and 16 KiB script buffer |
| 12-bit objects | code 85,287, data 4,844 | precision-specific libjpeg-turbo variants, not used |
| 16-bit objects | code 15,265, data 1,920 | not used |
| lossless objects | 8-bit set plus 12/16 | not used (baseline JPEG only) |

**Correction.** The first version attributed the 224 KB buffers to the RGB565 start-up probe. The probe
(`native565_blit_check`) uses 18-word stack arrays; the buffers belong to the diagnostics called only from
the test script engine. No ordinary session touches them.

**E2 measurement [hw].** Experimental build B (unchanged logic; the diagnostic workspace is `VirtualAlloc`ed
on entry to `dibcheck`/`dibmap` and freed on exit, `VirtualAlloc`/`VirtualFree` already in the import list) against
the baseline A, 5 paired start-up jobs in alternating order and one full `dibcheck` job each:

| | A (static) | B (on demand) |
|---|---:|---:|
| `SizeOfImage` (bytes) | 1,159,168 | 901,120 (-258,048) |
| file size (bytes) | 561,152 | 561,664 (+512) |
| process committed pages, `VirtualQuery`, at start (5 of 5 jobs) | 2,560 KiB | 2,308 KiB (**-252 KiB**) |
| same after `dibcheck` | 2,560 KiB | 2,308 KiB (released again) |
| `dibcheck` output | 824 cases, 23,072,000 px, 680 edge cases, negative control found | identical in every figure |

System-wide available physical memory read 0-880 KiB in all jobs (Windows 98 keeps free RAM in its file cache),
so physical residency cannot be read this way; an untouched zero-initialised page is expected to cost
commit charge and image size but no physical page [hyp]. The measurable, deterministic gains are the image
size, address-space and commit charge (swap-backing capacity), 252 KiB on every session; touched pages
(only when a diagnostic runs) are now released afterwards.

**Adoption (2026-12-13).** Independent review of the workspace before adoption [code]: the four read-back
windows and the edge tables (`struct dws`, 256,768 bytes) are reached only from `draw_dibcheck_in`, `de_scan`
and `dibedge` (called only from it) and `draw_dibmap_in`; the public entry points `draw_dibcheck` and
`draw_dibmap` are called only by the `dibcheck` and `dibmap` script commands. Each entry point allocates
(`VirtualAlloc`, commit and reserve), runs the diagnostic, which returns normally on every path, and releases
(`VirtualFree`, `MEM_RELEASE`); the pointer is cleared, so a repeated command allocates afresh and no allocation
persists. `VirtualAlloc` returns zeroed pages, which matches the first run of the static version; no code
relies on contents left by an earlier run. On allocation failure the diagnostic is skipped with a log line and
reports failure (`dibcheck` then fails the script, so a check that could not run never passes). The 8 bpp
`dibcheck` uses its own buffers and now allocates nothing. The block is outside the program heap and the memory
controller's account by design: it exists only while a test-script command runs, never in a session. The
start-up probe (`native565_check`, `native565_blit_check`), `G.native565`, `G.odd565`, repeated `draw_init` and
the RGB555 fallback are untouched; the smaller diagnostic statics (`dc_a`, `dc_b`, `p8_src`, `p8_sent`,
`dm_*`, about 38 KB) stay static for now.

Physical validation of the committed build [hw]: one start-up job (the long `dibcheck` job was not repeated: the
committed build differs from the measured B only in the 8 bpp early exit, not reached at 16 bpp). Start-up
probe as before (odd-column workaround), committed pages 2,308 KiB at start and at both idle points, as B;
`RESULT: ok`. Host: `make check` for `turbo-mmx`, `turbo` and `ijg`, the MEMDIAG check, libsplitweb `test` and
`sanitize` (265,120 checks each), 81 protocol vectors current, REUSE clean.

**Instruction-verifier failure: root cause.** The E2 layout made `check_exe.py` report an unreviewed `insb` at the
first dword of the five-entry switch table of `mc_state_name_` (memctrl): the first entry's low byte became 0x6c.
It is data, not a false positive of the ambiguity review: OpenWatcom emits a switch table *before* the function
that dispatches through it, the linear sweep ran through the table and desynchronised, and the resulting
`and eax, imm32` swallowed the `jmp [eax*4+table]` (`FF 24 85 disp32`). The old rule only left out tables that
the first decoding indexes, so this table was decoded as code. The same defect was latent in the accepted
baseline (the memctrl table there decoded as harmless instructions by chance). The correction (commit
`c759ddd`) is structural, without address exceptions or opcode exclusions:

- the indexing jumps are also found in the bytes (`FF 24 SIB disp32`, index register scaled by 4, no base),
  where the disp32 is a PE base relocation site naming a code address; the HIGHLOW relocations are read from
  the file (OpenWatcom's `.reloc` has a virtual size of 0) and an image without them fails;
- every dword of a table run must itself be a relocation site, so a run cannot extend into the following code
  (an instruction never starts at a relocation site);
- a table is left out only when an instruction of the final decoding indexes it; otherwise it is decoded as
  code, and a relocated indexing site whose table is never confirmed fails the check.

Baseline and E2 builds now confirm 15 of 15 relocated indexing sites (14 left-out regions, 604 bytes; one table
adjoins another). Regression tests use the real bytes of the failing site, with negative controls: no
relocations (the old behaviour, the `insb` reappears), a non-instruction after the table, an unconfirmable table
(reported), and the jump pattern inside another instruction (not taken as a table).

**Second verifier defect (found by the feasibility build).** The F2 build below produced an unreviewed `outs`
inside the runtime banner of `_wstart_` (`cstrtwwt`). Cause: the 0x00 alignment byte after the preceding
module's `RET` decodes as `add cl, ch` and swallows the `jmp rel32` that opens `_wstart_`; where the sweep
resynchronises depends on the jump's displacement, that is, on the layout. Every build had this desync. The
correction (commit `42f9286`) restarts decoding at the start of every module's code contribution from the
verbose map; the data rules still use the segments, so a module start is not treated as a place execution cannot
reach. Every build (three JPEG configurations, the pre-E2 baseline, F1, F2) now decodes the same 54 ambiguous
runtime sites; three reviewed entries were artefacts of the sweep entering a module (`chipd32` +1,
`wmainwnt` +2 and +4) and are removed, which narrows the review. A test shows an instruction the old sweep hid
behind such an alignment byte.

**Build separation: feasibility [host, link map].** Scratch builds outside the tree, no change to the build:

| | file | `SizeOfImage` | code | data + zero-init |
|---|---:|---:|---:|---:|
| current (E2 adopted) | 561,664 | 901,120 | 445,460 | 421,072 |
| F1: `SW_NODIAG` fences the D6.1 diagnostics in `draw.c` and their two script commands | 542,720 (-18,944) | 843,776 (-57,344) | -14,304 | -42,336 |
| F2: F1, and the script engine (`test.c` without its log and clock) and `tmask.c` replaced by 17 no-op hooks | 489,984 (-71,680) | 692,224 (-208,896) | -50,172 | -156,344 |

Both pass the instruction and import checks (F2 imports 6 USER32, 3 GDI32 and 1 KERNEL32 functions fewer).
Expected commit reduction, by the E2 relation (image and commit fell by the same 252 KiB): about 56 KiB (F1) and
204 KiB (F2) [model]; physical residency unknown, and code pages that never run are not expected to become
resident [hyp]. The F2 data saving is almost all test-mode statics (`dg_img` 36,864 bytes, `script` 16,384,
image and palette scratch, `tmask` buffers): about 114 KB, plus the 38 KB of D6.1 statics.

Assessment. A second executable adds a build variant to verify on every change (instruction and import checks
for both), raises the question of which binary the hardware scripts test (the scripts need the engine, so
they could no longer run the shipped binary), adds packaging choices, and keeps the hooks spread over `main`,
`view`, `doc`, `dl`, `draw`, `settings` and `tmask` in two forms. Licensing does not change (no third-party
code is touched). The memory part of the gain does not need a second build: allocating the test-mode statics
when a script starts (`script_start`) and the remaining D6.1 statics in the existing workspace would remove
about 150 KB of image and commit from every session while the shipped binary stays the tested one; only the
50 KB of code and some strings would remain, which cost file size but no residency unless run. The 32 KiB
log buffer is needed with `-l` and could likewise be allocated by `log_open`.

**Recommendation.** (1) Next, a small E2 follow-up: allocate test-mode and remaining diagnostic statics on use
(one shared code path, no build variant), with one long `dibcheck` job and the start-up pair to validate.
(2) Revisit a `SW_NODIAG` build only at release packaging (checkpoint E), if file size matters then; F2 shows it
is a narrow fence plus a stub file, not a restructuring. Production self-tests, protocol validation, the
memory controller and the normal log stay in every build either way.

**Test engine.** In the production executable it adds 29.7 KB of code, 11.7 KB of data and 128.6 KB of
zero-initialised data (with the draw diagnostics, about 390 KB of the 584 KB zero-initialised data before E2).

**1a: allocation on use of the remaining test-mode and diagnostic statics (2026-12-13).** One executable is kept for
production and the hardware scripts (accepted after E2); only the storage moves. The estimates above (about 150 KB of
test-mode data, 38 KB of D6.1 data) were checked against the object files (`wdis` segment listings of every client
module, label offsets and the functions that reference them) and the link map.

Inventory [code, link map], zero-initialised data of the E2 build (`_BSS` 326,861 bytes), the items of 256 bytes or more
that only the script engine or a diagnostic reaches:

| Owner | Items | Bytes | Reached from | Lifetime needed |
|---|---|---:|---|---|
| script engine (`test.c`) | script text 16,384; `palette rgbdiag`/`rgbnear` image 36,864; `palette bench` image and headers 11,856; other palette and remap tables 10,836; `run()` text buffers (`type`, `address`, `hovertext`, `title`, `dlwin`) 11,442; CRC table and file buffer 5,120; settings and download names 2,837 | 95,340 | `script_step` → `run()` only, and three hooks (download choice, Save dialog timer, Connection dialog timer) that act only on script commands | the script: `script_start` to exit |
| log (`test.c`) | buffer | 32,768 | `log_line`, with `-l` or `-t` | `log_open` to `log_close` |
| D6.1 diagnostics (`draw.c`) | `dibcheck` sources `dc_a`, `dc_b` 4,408; `dibmap` sources `dm_*` 4,664; PAL8 check `p8_src`, `p8_sent` 29,160 | 38,232 | `dibcheck`, `dibmap` script commands only | one command |
| coverage-mask checks (`tmask.c`) | `mask verify` tables | 5,748 | `mask verify` only | one command |

Not convertible or not worth it, kept static: the engine's strings and constant tables (`CONST` 11.6 KB in `test.c`,
1.5 KB in `tmask.c`; initialised data in the file, not zero-initialised storage), the `tmask.c` tables (5.9 KB,
one or two pages, a separate module: a per-command allocation or a handle into the test workspace for so little
was judged not worth the extra failure path), about 500 bytes of script state that hooks on production paths read
(`script_kick`, `test_input_seen`, the wait and probe counters), the `perf` record (9.8 KB, benchmark
instrumentation, out of scope) and everything the production paths use: the odd-column workaround buffers
(`col_*`, 32 KB, used on the P233), palettes and bitmap headers, the visible list, network buffers, the fixture
section of local fixture mode (8 KB) and the palette self-test buffers of `pal.c`.

Design [code]:
- **Test-mode workspace** (`struct tws`, 95,340 bytes, 24 pages): one `VirtualAlloc` in `script_start` after the
  script file opens, released by `test_release` at exit, which first clears `line_at` (it points into the block) and
  the wait state. Function-local statics became members, so values kept between commands (the CRC table, built
  once) behave as before, and the pages come zeroed as static storage did. `run()` is reached only through
  `script_step`, which returns at once without `line_at`; `line_at` is set only after the allocation. A call-graph
  check of the compiled object confirms that, besides `run()`, the 16 functions that dereference the block are reached
  only from `script_step`; the three hooks return without acting if there is no block. Allocation failure: `script_start`
  returns -1, the log says `error: no memory for the 95340-byte test-mode workspace`, the run fails (`RESULT:
  FAILED`, exit 1).
- **Log buffer** (32,768 bytes): committed by `log_open`, released by `log_close`, which also clears the output
  handle so nothing can be buffered afterwards. Without it every line is written at once (a log line says so):
  logging stays complete, only the number of writes grows.
- **D6.1 diagnostics**: `dc_a`, `dc_b`, `dm_ga`, `dm_gb`, `dm_fa`, `dm_fb` join the E2 workspace (`struct dws`, now
  265,840 bytes, 65 pages instead of 63); the PAL8 `dibcheck` commits its own 29,160-byte block (8 pages) after its
  skip checks and releases it on every path. Allocation failure skips the diagnostic with a log line and fails the
  script; `dibmap`, report only, now also fails the script when it could not run (before, a skipped `dibmap` left
  `RESULT: ok`).
- All blocks are outside the program heap and the memory controller's account, as the static storage they replace
  was: the image budget comes from the profile, not from the image size, and no block exists in a session without
  `-t` (the log buffer: without `-l` or `-t`). The `mem` command reports them on a separate line, so the test-mode
  figure and the ordinary-session figure (`all` minus the blocks) are both read from the same process.

Measurements. Host [link map, PE header]; P233 [hw], 1024x768, 16 bpp, the E2 network replay and script, 2 paired
start-up jobs per build (C, N, N, C), deterministic as in E2:

| | pre-E2 baseline (A) | E2 (C, `2158e34`) | 1a (N, `9689b8e`) |
|---|---:|---:|---:|
| file size (bytes) | 561,152 | 561,664 | 563,200 (+1,536) |
| `SizeOfImage` (bytes) | 1,159,168 | 901,120 | **741,376** (-159,744) |
| zero-initialised data `_BSS` (bytes) | 583,625 | 326,861 | 160,533 (-166,328) |
| code (bytes) | 445,140 | 445,460 | 446,644 |
| committed at start, test mode, `VirtualQuery` (KiB) | 2,560 | 2,308 | 2,280, of which 96 KiB script workspace and 32 KiB log buffer |
| committed at start, ordinary session (KiB) | 2,560 | 2,308 | **2,152** (-156): 2,280 minus both blocks |
| same, with `-l` only (KiB) | 2,560 | 2,308 | 2,184 |
| program heap at start | 0 | 0 | 0 |
| diagnostic block while `dibcheck`/`dibmap` run (16 bpp) | none (static) | 252 KiB | 260 KiB |
| PAL8 `dibcheck` block (8 bpp) | none (static) | none (static) | 32 KiB |
| peak commit during `dibcheck`, test mode [model] | 2,560 | 2,560 | 2,540 |
| committed after `dibcheck` and after `dibmap` [hw] | 2,560 | 2,308 | 2,280 (released) |

The ordinary-session figure is the measured process commit less the two blocks, whose committed sizes the same
process reads with `VirtualQuery`; each is a separate region, so the subtraction is exact for the commit charge.
It equals the image reduction (159,744 bytes = 156 KiB), as in E2. In local fixture mode (the command-coverage
jobs) the commit fell by the same 28 KiB in test mode (1,032 → 1,004 KiB at start, 1,296 → 1,268 KiB at the end)
and the program heap was identical (live 273,993, peak 388,681 bytes, 41 allocations). The 188 KB hypothesis
counted the engine's constants and the `tmask.c` tables, which stay; the zero-initialised data that moved is
166,328 bytes, 156 KiB of image after section rounding. Physical residency is not measured (Windows 98 keeps its
free memory in the file cache, as in E2); the blocks hold the same bytes as before in test mode, so a test run's
physical footprint is not expected to change, and an ordinary session no longer has the pages at all.

Validation [hw], P233, 12 jobs: two start-up pairs (above); command coverage in local fixture mode on C and N
(`TA` address-bar script with `type`, `typelen`, `address`; `title`, `notitle`, `hovertext`, `dlwin`, `dl save`,
`fileinfo` with a CRC, `palette rgbdiag`, and the palette commands that skip at 16 bpp): every check line identical,
`RESULT: ok` (one earlier coverage job on C was invalid because of a harness INI written with LF line ends; corrected
and rerun, not a client failure); one long job on N with `dibcheck` and `dibmap`: the `dibcheck` output equals the
measured E2 build line for line (824 cases, 23,072,000 pixels, 680 edge cases, negative control found) and all 91
`dibmap` lines equal a `dibmap` job on C; three fault-injection builds (scratch copies only, one allocation replaced
by a failure each): no script workspace → the error line, `RESULT: FAILED`, exit 1, no live heap or GDI objects; no
diagnostic workspace → both diagnostics logged as skipped and failed, `RESULT: FAILED`; no log buffer → the whole
log written line by line, `RESULT: ok`. Start-up probes unchanged (odd-column workaround detected). Host: `make
check` for `turbo-mmx`, `turbo` and `ijg`, the MEMDIAG build and check, REUSE clean; libsplitweb is unchanged and was
not rerun. The PAL8 `dibcheck` path (its new 8-page block) is not run at 16 bpp; it was run at the 8 bpp session of
E5 (2026-12-13, §7.10): identical to D6.1, block committed and released. Item closed.

Instruction verifier: unchanged. Six new layouts (N in `turbo-mmx`, `turbo` and `ijg`; the three fault-injection
builds) decode the same 54 reviewed ambiguous sites, confirm every relocated jump table (15 of 15; `ijg` 10 of 10) and
stay on the 486/387 allow-list; the imports are unchanged (`VirtualAlloc`, `VirtualFree` and `VirtualQuery` were
already imported). Remaining limits of the linear decoding, not addressed here: data that is neither a relocated
jump table nor a recognised text run is decoded as code (the sweep trusts `objdump`); a table reached only through
a load is found only from the decoding; the module restarts depend on the verbose map; there is no reachability
analysis, so a new layout can still expose a byte pattern that needs investigation before any change to the
verifier.

**E4, unused JPEG objects: first assessment [host].** libjpeg-turbo 3 links precision-specific variants
(12-bit objects 85 KB code, 16-bit 15 KB, the lossless modules). A local link without the `-12`, `-16`,
`jdlossls-8` and `jddiffct-8` objects left 19 undefined initialiser symbols; with placeholder definitions it
gave 450,048 bytes (-111,104) on the pre-1a layout. Validation follows.

### 6.1 E4: an 8-bit-only libjpeg-turbo link (2026-12-13, validated, adopted)

Question: can the 12-bit, 16-bit and lossless parts of the vendored libjpeg-turbo 3.2.1 be left out of the
`turbo` and `turbo-mmx` links without a less capable decoder, without changing vendored sources, and without
changing any supported decode? Retaining the production build was an accepted outcome. The validation below ran
on a scratch copy of the tree with an experimental build switch; the adopted form (end of this section) has no
switch, and its `turbo-mmx` executable is byte-identical to the validated candidate except for the PE time stamp.

**Upstream alternatives, in the order required [code, upstream 3.2.1 archive, hashes as `PROVENANCE`].**

| # | Route | Finding | Result |
|---|---|---|---|
| 1 | Upstream configuration | CMake has no option for 12/16-bit or lossless: since 3.0 the precision wrappers are unconditional sources (`CMakeLists.txt` `JPEG_SOURCES`; ChangeLog 3.0 beta2). `jmorecfg.h` defines `D_LOSSLESS_SUPPORTED` unconditionally, after `jconfig.h`, so no compiler flag can clear it; clearing it by editing the header removes only the lossless branches (which then `ERREXIT(JERR_NOT_COMPILED)`). The 12-bit lossy branches in `jdmaster.c` have no macro at all | not available without editing vendored headers, and incomplete even then |
| 2 | Linker dead-code elimination | `wlink option eliminate` with `-zm` (one function per segment): -4,096 B file, -4,096 B image. The precision code stays because `master_selection` names every initialiser | negligible |
| 3 | Object selection only | Leaving the objects out of the link leaves 19 undefined symbols, all referenced only by `jdmaster.obj`. `option undefsok` would leave calls to address 0; aliasing them to linked upstream functions has no target that fails closed | unsafe alone |
| 4 | Object selection plus a minimal compatibility unit | One project-owned C unit defines the 19 names; each body is `ERREXIT(cinfo, JERR_NOT_COMPILED)`, the upstream error for an omitted feature, which reaches the adapter's `error_exit`, `longjmp` and `jpeg_destroy_decompress` like any decode error | **candidate** (below) |
| 5 | Modifying vendored sources | Not needed by 4 | not pursued |

**Symbol inventory [code, OMF definitions and references of every linked object].** Exactly 19 symbols become
undefined, every one referenced only from `master_selection` in `jdmaster.c`, which `jinit_master_decompress`
calls from `jpeg_start_decompress`. `jutils-12`/`-16` have no outside referrer. Defining objects:

| Symbols | Upstream object | Selected in `master_selection` when |
|---|---|---|
| `j12init_color_deconverter`, `j12init_inverse_dct`, `j12init_upsampler`, `j12init_merged_upsampler`, `j12init_1pass_quantizer`, `j12init_2pass_quantizer`, `j12init_d_coef_controller`, `j12init_d_main_controller`, `j12init_d_post_controller` | `jdcolor-12`, `jddctmgr-12`, `jdsample-12`, `jdmerge-12`, `jquant1-12`, `jquant2-12`, `jdcoefct-12`, `jdmainct-12`, `jdpostct-12` | `data_precision` 9-12, lossy |
| `j12init_d_diff_controller`, `j12init_lossless_decompressor` | `jddiffct-12`, `jdlossls-12` | lossless, precision 9-12 |
| `j16init_color_deconverter`, `j16init_upsampler`, `j16init_d_main_controller`, `j16init_d_post_controller`, `j16init_d_diff_controller`, `j16init_lossless_decompressor` | `jdcolor-16`, `jdsample-16`, `jdmainct-16`, `jdpostct-16`, `jddiffct-16`, `jdlossls-16` | lossless, precision 13-16 |
| `jinit_d_diff_controller`, `jinit_lossless_decompressor` | `jddiffct-8`, `jdlossls-8` | lossless, precision 2-8 |

Reachability, per symbol group:
- **Link time.** All 19 are needed only to resolve `master_selection`; every one must exist for the gain
  (one remaining object drags in no others, but the gain is the sum: 12-bit 90,131 B, 16-bit 17,185 B,
  8-bit lossless 3,247 B of the map).
- **Runtime, baseline input.** None is called: an 8-bit lossy frame selects only the 8-bit initialisers.
- **Runtime, malformed or unsupported input through Splitweb.** None is reachable. Three gates precede it.
  (1) The structure walk (`sw_jpeg_structure`) admits only SOF0 with P=8 and baseline scan parameters and
  stops a strict session before any decode (problem 152). (2) The adapter's `header_ok` rejects
  `data_precision != 8`, progressive, arithmetic and non-baseline scan parameters after `jpeg_read_header`,
  before `jpeg_start_decompress`. (3) The adapter requests RGB from YCbCr or grey, so a lossless frame fails
  in `jinit_color_deconverter` (`JERR_CONVERSION_NOTIMPL`), which `master_selection` calls before any
  lossless initialiser.
- **Runtime, raw libjpeg API (adapter bypassed).** Called first in dispatch order, if a caller skipped every
  gate: `j12init_color_deconverter`, `j12init_inverse_dct`, `j12init_merged_upsampler`, the two 12-bit
  quantizers (only with quantization on), `j16init_color_deconverter`, `jinit_lossless_decompressor`. The
  other 12 run only after a same-precision initialiser has returned, which in the candidate never happens.
- **Behaviour if invoked.** `JERR_NOT_COMPILED` through the caller's error manager; no state is written
  before it, and the decompressor's pools are released by the caller's `jpeg_destroy_decompress`.

In production, `jdapistd-8` (the only API wrapper vendored) already refuses `data_precision > 8` in
`jpeg_read_scanlines` (`JERR_BAD_PRECISION`), so 12-bit output was never possible; the candidate moves that
refusal earlier, to `jpeg_start_decompress`, and makes 8-bit lossless refuse too.

**Candidate [code, scratch tree].** `third_party/codecs.mk` gains `JPEG_PREC ?= all`; `JPEG_PREC=8` filters
`%-12.c`, `%-16.c`, `jdlossls-8.c` and `jddiffct-8.c` out of the `turbo`/`turbo-mmx` source list and adds
`libsplitweb/src/sw_jprec.c` (47 bytes of code: OpenWatcom merges the 19 identical bodies into two;
272 bytes of constant tables that `jmorecfg.h` defines in every unit). It is compiled with the codec flags and
includes only upstream headers. `ijg` is unaffected. Vendored files and `UPSTREAM.sha256` are unchanged; the
70 retained C objects are byte-identical between the two builds, the six MMX objects differ only in the COFF
timestamp.

**Test material [host].** 226 JPEG inputs (1.23 MB), generated locally and checked against the reference
client's structure walk: 95 valid (every unique E3 stream image, the 25 library fixtures, three photographs
at 180/360/512 px in 4:2:0, 4:2:2, 4:4:4 and grey from the server encoder, two synthetic) and 131 unsupported
or malformed (SOF1 at P8 and P12, SOF2, SOF3 at P2/7/8/12/16 grey and colour, SOF3 with baseline-looking
scan parameters, SOF5-7, SOF9-11, SOF13-15, P0/16/255, Pq=1, DC symbol 15, two SOFs, zero, mismatched and
65,535 dimensions, two and four components, odd sampling, missing tables, wrong Ss/Se/Ah/Al, undefined Tq,
bad lengths, DRI, DNL, no SOI/EOI, data after EOI, truncations, restart markers). A C89 harness links the same
library objects as the client and runs: V, every valid input in every output format, both IDCT and both
upsampling settings, SIMD automatic and off, CRC of the output; X, the walk verdict and an adapter decode
of every invalid input; R, 23 direct libjpeg probes, with controls, 12-bit, 16-bit and lossless at matching
and mismatching colour spaces, with canary bytes after each row buffer; A, a workspace-limit sweep and an
allocation failure injected at every k-th allocation; S, 168 alternations of failing and valid decodes on
one workspace.

**Equivalence and rejection [host, gcc ASan/UBSan and OpenWatcom Linux with MMX; hw, P233 OpenWatcom Win32].**

| Check | Production | 8-bit-only |
|---|---|---|
| V: valid decodes (all formats × options × SIMD) | combined CRC `69b74f2d` | identical, per decode and combined; identical on gcc, OpenWatcom Linux and the P233 |
| X: walk | 131 of 131 rejected | identical |
| X: adapter alone (walk bypassed) | 126 rejected; 5 decode (SOF1 P8, Pq=1 at P8, DRI, DNL, data after EOI: 8-bit lossy streams that libjpeg reads; the walk stops them in a strict session) | identical, pre-existing, recorded only |
| R: 12/16-bit raw probes | header and start succeed, `jpeg_read_scanlines` fails `JERR_BAD_PRECISION` | `jpeg_start_decompress` fails `JERR_NOT_COMPILED`, workspace live 0 |
| R: 8-bit and 7-bit lossless, matching colour space | decodes | `JERR_NOT_COMPILED` |
| R: lossless at the adapter's conversion | `JERR_CONVERSION_NOTIMPL` | identical |
| R: row canaries | 0 bytes past any row | identical |
| A: limit sweep, k-th allocation failure | 490 limited decodes, 62 injected failures (61 OpenWatcom), each NOMEM or the stream's own failure, live 0 | identical |
| S: repeated failure then valid decode | 168 rounds, CRCs as V, live 0 | identical |
| Library suite (`libsplitweb` test, sanitizer, OpenWatcom Linux) | 265,120 / 265,120 / 265,013 checks | identical, recorded hashes included |
| `make check` (instruction verifier, imports, notices) | `RESULT: ok` | `RESULT: ok`: 54 of 54 reviewed sites, every relocated jump table confirmed (11 of 11; production 15 of 15), imports unchanged, MMX original-only with `EMMS`; no verifier change |
| Release package (`mkpkg`, `check_package` with its 16 defective-package controls) | ok | ok, same ten files and notices; map components accepted |

One harness defect found on the way: a test-only `setjmp` placed in a function that OpenWatcom `-ox` inlined
corrupted registers after `longjmp` in both builds; the harness was restructured like the adapter (state in a
caller-owned block, the `setjmp` in a function of its own). The adapter already follows that pattern, and its
error paths passed in every build.

**P233 [hw, Windows 98 Lite, 1024×768×16; one job at a time].**
- Harness on hardware, both builds: `RESULT: ok`, V and X identical to each other and to the host OpenWatcom
  run; R in the 8-bit-only build as on the host.
- A session given a 12-bit stream (SOF1 P12) or an 8-bit lossless stream (SOF3 with baseline-looking scan
  parameters), both builds: "stream stopped: reason 1, problem 152", 0 decodes, heap and GDI 0 at exit.
- Client decode campaign (the D6.2/E3 JPEG pages e3ja-e3jd, 7 images each, RGB565): 8 pairs of jobs, each pair
  the same page and mode on both builds, 4 with MMX and 4 forced scalar: 16 jobs `RESULT: ok`, 56 of 56 decoded
  CRCs equal between builds and to the host decoder, MMX in 7 of 7 decodes or 0 of 7 as set, heap and GDI 0.
- Commit (VirtualQuery, test mode, image pages included): at start 2,280 KiB production, 2,172 KiB 8-bit-only,
  in every job (two each); after the campaign's decodes 3,036-3,444 KiB production, -108 KiB in all 8 pairs; after a rejected stream 2,460 / 2,352.
  The difference is exactly the 27 image pages.

**Footprint [host, link map and PE headers].**

| | Production (HEAD) | 8-bit-only | Difference |
|---|---:|---:|---:|
| File | 564,736 | 454,144 | -110,592 (-19.6 %) |
| `SizeOfImage` | 741,376 | 630,784 | -110,592 (27 pages) |
| Code group (`AUTO`) | 447,668 | 344,468 | -103,200 |
| `DGROUP` virtual / raw | 254,852 / 94,208 | 250,756 / 87,552 | -4,096 / -6,656 |
| Zero-initialised data | unchanged | unchanged | 0 |
| `.reloc` raw | 16,896 | 16,384 | -512 |
| Release zip | 616,517 | 505,925 | -110,592 |
| Commit at start, test mode (KiB) [hw] | 2,280 | 2,172 | -108 |
| Program heap, library and decoder-workspace peaks [hw] | | | 0 (one 33-byte metadata allocation varied once in each build, timing) |

Windows 98 reports image pages as committed private memory, so the commit figure includes pages that are
never touched. Whether the omitted pages were ever resident in production is not measured: code that never
runs is not expected to be paged in, so the physical gain may be close to zero [hyp]. The file, image and
address-space reductions are exact.

**Performance [hw].** Codec time per image (`perf-dec`, 28 paired images per mode): MMX +16 ± 1,136 µs
(page sums -2.6 % to +5.2 %, mean +0.5 %), scalar -408 ± 1,632 µs (-3.8 % to +0.6 %, mean -1.2 %): no
difference beyond run-to-run variation, as expected from byte-identical decode objects. The first image's
setup was 0.3-3.1 ms shorter in the 8-bit-only build in 7 of 8 pairs; production always ran first in a pair,
so order is not separated from layout and no gain is claimed. The decoder harness on the P233 gave 3,872 vs
3,938 ms (automatic) and 6,443 vs 6,496 ms (scalar) for the whole V set, one run each (±2 % noise).
Initialisation cost is unchanged: the same `jinit_*` calls run for 8-bit input.

**Maintenance.**
- One 60-line project unit and seven lines of `codecs.mk`; no vendored change.
- The unit names 19 upstream-internal symbols. A libjpeg-turbo update that adds or renames a precision
  initialiser fails the link with an undefined symbol, never silently; a renamed one also leaves an unused
  definition behind, which only a symbol check lists.
- If an update made a supported path call a stubbed name, decodes would fail with `JERR_NOT_COMPILED`, and the
  CRC suites would fail; the failure mode is closed.
- The 12/16-bit and lossless files stay vendored (hashed, unchanged) but unlinked in `turbo`/`turbo-mmx`; the
  `ijg` configuration is untouched.

**Licensing.** No external code is added; the unit is project-owned (MIT) and contains only interface names
and the upstream error call. The IJG and Zlib terms still apply to the linked subset, so `README.ijg`,
`LICENSE.md` and the notices stay in the package unchanged. On adoption, `PROVENANCE` ("the 12-bit and 16-bit
internal wrappers resolve direct references in the shared controllers") and the `THIRD_PARTY.md` row need one
sentence each on which files are linked; `reuse lint` and the release link-map verification apply as now.

**Limitations.** Pentium MMX 233, Windows 98 Lite only; no 486, Windows 95 or low-memory result (D8). The
release-package check ran on a scratch tree, whose package names the repository's revision rather than the
modified sources; the packages were deleted after the check. `turbo` (scalar build) and `ijg` were not rebuilt
in the experiment (the scalar decode path ran in the forced-scalar mode of `turbo-mmx`). Timing is one
campaign of eight paired runs.

**Recommendation.** Adopt, after review, in the narrow form of D-166: the gain is exact (a fifth of the file,
27 image pages, 108 KiB of commit as Windows 98 counts it) and the cost is one small unit whose every failure mode
is a link error or a closed decode error, with no vendored change and identical output. Keeping the production
link remains a sound choice if the reviewer weighs the coupling to 19 upstream-internal names, or the unproven
physical gain, above the footprint: through Splitweb the omitted code is unreachable either way.

**Adoption (2026-12-13, D-166, accepted).** Implemented as reviewed, without extension:
- `third_party/codecs.mk` lists only the 8-bit lossy modules for `turbo` and `turbo-mmx` and adds
  `libsplitweb/src/sw_jprec.c`; no build switch or configuration option; `ijg` unchanged. The unit includes
  `jpegint.h`, so every definition is checked against upstream's prototype; each body is
  `ERREXIT(cinfo, JERR_NOT_COMPILED)` and writes nothing to the decompressor.
- Permanent host tests, `test_jpeg_precision` in `libsplitweb/tests/test_codec.c`, in every configuration and,
  in `turbo-mmx`, in both SIMD modes: 14 synthetic frames (an 8-bit baseline control; 12-bit SOF1 and SOF0 in
  colour, grey, merged, quantized and raw output; 12-bit, 16-bit, 8-bit and 2-bit lossless, and lossless with
  baseline-looking scan parameters) through the structure walk (all 13 unsupported refused), the adapter (all
  refused, workspace 0) and direct libjpeg calls (all refused at `jpeg_start_decompress` with
  `JERR_NOT_COMPILED` in libjpeg-turbo builds, before any output in `ijg`; pools released); each of the 19
  initialisers called directly (fails with `JERR_NOT_COMPILED`, never returns, installs no module, nothing
  left); 39 rounds on one workspace (26 refused frames, 13 decodes of a valid fixture with its recorded
  output hash). The existing recorded hashes (25 fixtures × 4 formats × 3 readings, both SIMD modes) show identical
  supported output. Negative controls: a definition that returns silently and one that raises another error
  each fail the suite; the old production link map fails the release check.
- Release link-map check: `mkpkg.py` requires `sw_jprec.obj` and no 12-bit, 16-bit or lossless module in a
  libjpeg-turbo build (D-166), and rejects the pre-adoption map.
- Upstream maintenance contract: `third_party/libjpeg-turbo/PROVENANCE` lists the revalidation every
  libjpeg-turbo update requires (signatures and calling convention, initialisation contracts, dispatch and
  reachability with the exact undefined-symbol list, supported-input equivalence, rejection and cleanup,
  build and executable checks); `CONTRIBUTING.md` points to it.

Distinction kept: the protocol-level guarantee is the structure walk of PROTOCOL.md §4.6.1, which admits only
SOF0, P=8 and baseline scan parameters and stops a strict session before any decode. The adapter's own checks
are narrower in purpose (geometry, precision 8, Huffman sequential, baseline scan parameters): with the walk
deliberately bypassed it still decodes five 8-bit lossy streams outside the profile (SOF1 at P8, Pq=1, DRI,
DNL, data after EOI). That is pre-existing, unchanged by E4, and not an adapter-level guarantee; no change.

**Final build validation [host].**

| Configuration | Library suite (gcc / sanitizer / OpenWatcom Linux) | `make check` (client) | File B | `SizeOfImage` B |
|---|---|---|---:|---:|
| `turbo-mmx` | 265,448 / 265,448 / 265,341 | ok: 54/54 sites, 11/11 jump tables, imports unchanged, MMX original-only | 454,144 (was 564,736) | 630,784 (was 741,376) |
| `turbo` | 264,806 / 264,806 / 264,690 | ok: 54/54, 11/11 | 500,224 (was 611,840) | 675,840 (was 786,432) |
| `ijg` | 264,704 / 264,704 / 264,594 | ok: 54/54, 10/10 | 415,744 (unchanged sources) | 589,824 |

Also: `make watcom` (Win32 library tests and the 16-bit library compile), `make differential` (12,864 inputs
against the Python reference, 0 mismatches, both modes), `make memdiag` (no JPEG code; unchanged), `reuse lint`
clean, `make -C third_party verify`. No instruction-verifier change or exclusion.

**Final physical checks [hw, P233, 1024×768×16].** The `turbo-mmx` production executable equals the validated
candidate except for the two time-stamp bytes, so the E4 campaign above stands for it. The standalone `turbo`
executable, a different layout, ran five jobs: start-up commit 2,216 KiB (test mode); a 12-bit stream and an
8-bit lossless stream each stopped with problem 152, 0 decodes, heap and GDI 0; two client decode jobs (e3jb,
e3jc) with 14 of 14 CRCs equal to production and to the host decoder, `RESULT: ok`. One of these was first
flagged by the campaign script, which expects MMX in `auto` mode; the job itself was clean, and the second page
ran with `JpegMmx=0`.

**Footprint of the adopted build.** File and mapped image -110,592 B (`turbo-mmx`; `turbo` -111,616 B file,
-110,592 B image). Commit as Windows 98's `VirtualQuery` reports it, test mode, at start: `turbo-mmx` 2,172 KiB
(was 2,280); after decoding a page -108 KiB. Estimated ordinary-session commit at start, `turbo-mmx`:
2,044 KiB (2,152 before; the test-mode blocks of 128 KiB subtracted, as for 1a; derived, not measured
separately). Physical-memory residency: not measured; no equivalent physical saving is claimed. Start-up
time: no claim (the earlier first-image setup difference was confounded by job order).

## 7. Software stretching (E5 feasibility investigation, 16 and 24 bpp, 2026-12-13)

**Question.** Does stretching in software into small transient strips, then drawing them 1:1, give an end-to-end
rendering gain over the display driver's stretch where that stretch is expensive? Feasibility only; keeping the current
renderer is an acceptable outcome. No production code was changed; the experiment is a local patch (see Reproduction).

### 7.1 Prior evidence (D6.1, D6.2; not repeated)

| Path | Stretch cost | Source |
|---|---|---|
| PAL8 source, 8 bpp display | efficient | D6.1 s7.4, D6.2 s10 |
| RGB565 source, 16 bpp display (native, verified) | 0.033-0.040 us per destination pixel | D6.1 s8 |
| RGB555 source, 16 bpp display (fallback) | 0.43-0.55 | D6.1, D6.2 s11.1 |
| PAL8 source, 16 bpp display (`-m 2` profile) | about 2-3x its 1:1 draw | D6.2 s11.2 |
| RGB555 source, 24 bpp display | 0.29-0.43 | D6.1 s10.1 |
| Transient strips, 24 bpp (micro) | 0.17-0.23 (1.7-1.9x), 92,160 B workspace | D6.1 s10.1 |

### 7.2 Library-first survey

In the tree: libjpeg 9f / libjpeg-turbo have no general raster scaler (`jdsample` upsamples chroma planes by fixed
ratios; the scaled IDCT is a decode-time scaler for DCT blocks), `jquant*` maps colours, zlib is unrelated; nothing
converts 5-5-5 or palette pixels while stretching, none maps destinations to sources under a clip.

External candidates, checked against upstream sources in a focused pass (2026-12-13; the licence texts of stb and
pixman were not read, and pixman's own site was unreachable):

| Candidate | Verified | Fit |
|---|---|---|
| SDL `SDL_stretch.c` (main branch) | zlib-style licence; nearest neighbour by a 16.16 fixed-point DDA with a pixel-centre start (`posy = incy / 2`), the same convention as this candidate; 1-, 2-, 3- and 4-byte copies chosen by bytes per pixel (a 16-bit source is copied raw: no 5-5-5 to 5-6-5 conversion, palette is a byte copy); destination offset by pointer, whole `dstrect` scaled (not a window onto a larger virtual image, inferred); tied to `SDL_Surface`, locking and error functions; 64-bit arithmetic; optional SSE2/NEON | Closest in idea. Confirms the mapping choice. Not reusable as is: surface types, 64-bit divisions, no conversion, no clip-origin independence |
| stb_image_resize (v1) / `stb_image_resize2` (v2) | described as public domain (licence block not read); `<stdint.h>`; v1 float only, no nearest mode; v2 has a point-sample filter but runs through a float generic sampler with SSE2/AVX/NEON paths (`STBIR_NO_SIMD` disables them), documents that 32-bit x86 needs SSE2; mallocs per resize (overridable); 8-, 16-bit, float; no 5-5-5, no palette, no packed 16-bit; v2 has an output sub-rectangle | Poor: float, SSE2 on x86, no packed or palette input, large |
| pixman | nearest fast paths exist for x8r8g8b8 to r5g6b5 and r5g6b5 to r5g6b5; the x1r5g5b5 entries are plain copies, no scaled 555 to 565 path (a generic fetch/convert/store would be needed, inferred); licence, C level, size and clip semantics not confirmed | Disproportionate: a compositing engine for a 60-line loop |

Wine, ReactOS, libswscale and similar are excluded by policy (GPL/LGPL). No candidate combines a clip-independent
mapping, 5-5-5 and palette conversion, integer-only scalar code and strip output; the closest (SDL) would still need its
loops rewritten. The conclusion stands: a small original C89 integer routine (about 60 lines for the mapping and
row builders) is justified; SDL is cited only as independent confirmation of the pixel-centre fixed-point convention.
Nothing external was incorporated, so CONTRIBUTING.md provenance steps do not arise.

### 7.3 Candidate architecture [host-tested, prototyped, measured]

For a stretched image draw whose source is RGB555, or PAL8 on a high-colour display, on a 16 bpp display with the
verified native 5-6-5 band, or on a 24 bpp display: build one `xmap` for the visible
columns, then for each strip of rows convert and replicate into a bottom-up 16-bit 5-6-5 (BI_BITFIELDS) or 24-bit
buffer and draw it with `SetDIBitsToDevice` at 1:1. No GDI stretch, no clip region, no odd-column workaround, no new
import. Mapping, a function of the destination offset inside the image only: `src = floor((2d + 1) * sn / (2 dn))`
(pixel centre), computed per row with one division and per column by a division-free exact step; with `sn, dn` up to
32,767 it fits 32 bits (larger: fall back to GDI). Conversion 5-5-5 to 5-6-5 replicates the green bit
(`g6 = g5 << 1 | g5 >> 4`); palette entries go through a 256-entry table made per draw. Unchanged paths: PAL8 on an
indexed display, native RGB565, every 1:1 draw, RGB888. A failed workspace allocation falls back to the GDI path.

### 7.4 Correctness [host, device]

- **Host test** (deterministic, 848,141 checks, 0 failures): the visible part drawn through random clips and strip
  heights (1-40 rows) equals the whole-image reference bit for bit, and strip height never changes the output.
  Negative controls (mapping restarted at the clip origin in rows, in columns, off by one column, restarted per strip)
  are each detected in 97-98 % of random geometries. Conversions equal independent per-channel formulas for all
  32,768 inputs; identity at 1:1. Against a left-edge model `floor(d * sn / dn)`, enlargement differs by 0 or 1
  source pixel (reduction by up to half a destination pixel in source units).
- **Device, same page, whole viewport read back from the band's bits** (`ssdiff`: each band painted by production, then
  by strips, 16 bpp): integer ratios (2:1, 4:1, grid 2:1, 640x480 2:1): 0 of 614,400 pixels differ by more than 12 in a
  channel (max 4, the green low bit); native RGB565 forced through strips (scale only) is bit-identical to GDI at 2:1.
  Non-integer ratios: 6,007-74,077 pixels differ by more than 12 (1.0-12 % of the viewport; the whole image area),
  which is the half-pixel sampling phase of a different nearest-neighbour convention in photographic content, not a
  geometry error: every integer case and the host proofs fix the geometry exactly. The strip path is clip-independent
  by construction, while GDI's mapping depends on the source rectangle chosen per clip (D6.1 s10.1); a repaint through
  other clips can therefore change GDI's pixels, not the strips'.
- **Device negative controls** (integer cell, tiles of 200x100 giving horizontal and vertical clips, vertical scroll
  137): baseline 0 pixels above 12; row origin lost 502,252, column origin lost 464,896, row +1 100,788: all detected.
  A first control with an unclipped image was vacuous for the column case and was repeated with tiles.
- **24 bpp device checks** (same method): integer ratios 0 pixels above 12 (max 7: the strips expand 5 bits to 8 by
  replication, GDI by shifting) on RGB555 and on PAL8 (`hc12`: 0 differ at all); negative controls on tiles of 200x100
  with a vertical scroll: column origin lost 468,620, row origin lost 509,656, row +1 126,208 pixels above 12, all
  detected, baseline 0.
- The accepted structural verifier (`check_exe.py`) passes on the experimental executable with no exception (imports
  unchanged: `SetDIBitsToDevice` is already used). Production `dibcheck` on the experimental build with strips off:
  680 edge cases failed 0, 824 cases with 0 unexpected, 480/480 integer-ratio cases exact: the production path is
  unchanged. (`dibcheck` with strips on is meaningless: it assumes the two paths are identical, and the
  non-integer cases differ by design; it also exceeded the job timeout writing a line per case.)

### 7.5 End-to-end measurements [hw P233, 1024x768, 16 bpp, RGB555 session]

Same session, same decoded image, 12 cached full repaints each of production and strips (median of 4 paired jobs,
first-paint order alternated, all CRCs equal, heap and GDI 0), 8 KiB strips. Viewport 960x640.

| Cell: source to destination | Ratio | Cached repaint prod to strips (ms) | Speed-up | Scroll 40 rows (ms) | Pixels > 12 |
|---|---|---:|---:|---:|---:|
| 640x427 to 960x640 | 1.5 | 384.2 to 191.1 | 2.01x | 28.1 to 17.4 | 74,077 |
| 480x320 to 960x640 | 2 | 345.6 to 174.0 | 1.99x | 25.6 to 17.3 | 0 |
| 320x213 to 960x640 | 3 (vertical 3.004) | 309.7 to 177.6 | 1.74x | 23.7 to 17.3 | 7,359 |
| 240x160 to 960x640 | 4 | 292.6 to 153.4 | 1.91x | 22.4 to 17.4 | 0 |
| 427x320 to 640x480 | 1.5 | 297.9 to 160.7 | 1.85x | 21.8 to 17.3 | 6,874 |
| 320x240 to 640x480 | 2 | 267.7 to 147.6 | 1.81x | 19.7 to 17.4 | 0 |
| 213x160 to 320x240 | 1.5 | 209.1 to 128.8 | 1.62x | 17.4 to 17.2 | 6,007 |
| grid, 12 images 2:1 | 2 | 373.4 to 175.4 | 2.13x | 11.2 to 6.8 | 0 |

The scroll step (a copy plus the exposed 40 rows, the partial repaint) improves up to 1.6x on large stretched images
and is unchanged when the image part is small (the remaining 17 ms are the copy and compose). First-paint wall time
(decode dominated, 4 samples a cell, 15-20 % spread) shows no difference outside the noise; no claim is made.

| Other paths (same method) | Cached repaint prod to strips | Note |
|---|---|---|
| PAL8 on 16 bpp (`-m 2` streams, 12 and 14) | 246.8 to 166.4 (1.48x), 252.8 to 165.7 (1.53x) | scroll 26.2 to 26.1, 11.3 to 9.7 |
| RGB565 native, strips forced (scale only) | 124 to 158 (0.78x), 125 to 168 (0.75x) | the native path must stay |
| D6.2 RGB555 `off` (1:1, no stretch) | 134.7 to 134.7 | control: strips change nothing |
| D6.2 RGB555 `balanced` | 287.1 to 170.6 (1.68x) | availability 134.7: the stretch penalty falls from 2.13x to 1.27x |
| D6.2 RGB555 `speed` | 308.9 to 170.3 (1.81x) | |

**Cost split** (us per destination pixel, accumulators inside the draw, repaint phase): map 0.0003-0.0007 (PAL8
0.0025); build (scale and convert) 0.036-0.094; transfer 0.048-0.054, the same as the 1:1 `SetDIBitsToDevice` cost
(0.051). Scale-only build (5-6-5 to 5-6-5) is 0.041 (2:1) and 0.056 (1.5:1); the 5-5-5 conversion adds about 0.02-0.03;
palette lookup is as cheap as the conversion. The production GDI part of a repaint is about 0.47 us per pixel (the
draw 287 ms of 614,400 px), against 0.115-0.146 for strips (about 3-4x at the draw, 1.5-2.1x at the whole repaint,
because the screen blit of about 78 ms and the fill are unchanged). Build is 45-65 % of the strips' time; an MMX
version could at best shorten that part and is not justified (it would not help a 486, and the transfer remains).

### 7.5.1 End-to-end measurements [hw P233, 1024x768, 24 bpp, band 24-bit BGR]

Same method and jobs as 7.5 (RGB555 session, the production default at 24 bpp; 8 KiB strips; CRCs equal, heap and GDI
0). Strip height sweep on the 1.5 cell: 4 KiB 1.29x, 8 KiB 1.40x, 16 KiB 1.37x, 32 KiB 1.35x, 64 KiB 1.35x (single
pairs; flat within noise): 8 KiB again. First matrix with the first builder, then a second build with a packed
scalar 5-5-5 to 24-bit row builder (four pixels into three DWORD stores through a 32-entry table; same output,
rechecked on the host with all 32,768 inputs): build 0.147 to 0.113 us per pixel.

| Cell: source to destination | Ratio | Cached repaint prod to strips, ms (first builder) | Speed-up | After the packed builder | Scroll 40 rows, ms | Pixels > 12 |
|---|---|---:|---:|---:|---:|---:|
| 640x427 to 960x640 | 1.5 | 434.1 to 307.7 | 1.41x | 435.4 to 282.8 (1.54x) | 36.3 to 30.1 | 115,643 |
| 480x320 to 960x640 | 2 | 390.4 to 292.3 | 1.34x | 391.2 to 271.6 (1.44x) | 33.4 to 30.2 | 0 (max 7) |
| 320x213 to 960x640 | 3 (vertical 3.004) | 360.0 to 281.7 | 1.28x | not rerun | 32.0 to 30.2 | 20,496 |
| 240x160 to 960x640 | 4 | 345.1 to 275.0 | 1.25x | not rerun | 30.7 to 30.0 | 0 (max 7) |
| 427x320 to 640x480 | 1.5 | 348.9 to 244.7 | 1.43x | not rerun | 30.2 to 30.1 | 48,417 |
| 320x240 to 640x480 | 2 | 318.9 to 230.2 | 1.39x | not rerun | 30.2 to 30.1 | 0 (max 7) |
| 213x160 to 320x240 | 1.5 | 260.4 to 194.6 | 1.34x | 258.3 to 187.5 (1.38x) | 29.8 to 29.9 | 19,692 |
| grid, 12 images 2:1 | 2 | 434.9 to 267.0 | 1.63x | 433.4 to 249.6 (1.74x) | 14.0 to 11.7 | 0 (max 7) |

| Other 24 bpp paths | Cached repaint prod to strips, ms | Note |
|---|---|---|
| PAL8 (`-m 2` profile) pages 12 / 14 | 343.7 to 254.3 (1.35x) / 341.3 to 256.6 (1.33x) | scroll 40.1 to 39.7, 19.5 to 17.7; page 12 exactly equal to GDI |
| RGB555 policy `off` (1:1 control) | 242.2 to 241.9 | strips change nothing; 1:1 stays on `SetDIBitsToDevice` |
| RGB555 policy `balanced` / `speed` | 346.4 to 259.0 (1.34x) / 365.1 to 262.2 (1.39x) | `balanced` penalty over availability (242.2): 1.43x to 1.07x |

**Draw time against repaint time.** From the client's own per-paint counters (1.5 cell, 24 bpp, packed builder): the
image draw 283.5 to 136.2 ms (2.08x), the scroll-step draw 21.6 to 8.6 ms (2.5x), but the screen blit of the band
(117 ms per full repaint at 24 bpp, unchanged) and the fill bound the page: repaint 1.54x, scroll step 31.0 to 25.3 ms.
At 16 bpp the blit is 78 ms and the draw gain 3.1x (7.5). **Cost split at 24 bpp** (us per pixel): map 0.0003-0.0008
(PAL8 0.0036), build 0.083-0.168 (0.083-0.131 after packing), transfer 0.075-0.082 (a 24-bit 1:1 draw, D6.1: 0.078),
against GDI's 0.29-0.43. Scalar build is now 50-60 % of the strips' time; the PAL8 builder is not yet packed (a
production implementation should pack it the same way). MMX is still not justified. First paint at 24 bpp is lower
with strips in most cells (for instance 815 to 580 ms on the grid, 4 samples a cell), the size of the saved draw;
the spread of the samples is 15-20 %, so no first-paint improvement is claimed.

### 7.6 Workspace and memory

Strip height: 2 KiB (one row at 960) 1.62x; 4 KiB 1.89x; **8 KiB 2.00x**; 16 KiB 2.03x; 32 KiB 2.02x; 64 KiB 2.04x
(RGB555, 640x427 to 960x640). Eight KiB gives 98 % of the gain. A production routine would need one 8 KiB strip, an
`xmap` of 2 bytes per visible column (2 KiB for the 1,024 px band) and a 512-768 B table: about 11 KiB, held once
(allocated at drawing initialisation or first use, never per draw), against 92,160 B measured before and the
drawing band's own 1 MiB cap. It is program heap, not image memory: outside `A`, `U`, `D`, `L`, the D7.1 controller and
the decoder workspace, no accounting semantics change, and nothing is counted twice; low-memory behaviour is the
fallback to the existing GDI path when the block cannot be had (to be tested by forced failure). At 24 bpp the strip is 2-4 rows at the same 8 KiB
and the palette table is 768 B (about 11 KiB again). **Lifetime and accounting (design, not yet exercised: the
prototype used static arrays):** one block allocated lazily at the first qualifying draw (or at drawing initialisation),
through the program heap that the existing `mem` accounting already reports, freed with the drawing resources and
rebuilt when the display mode changes; never per draw; counted as fixed client overhead like the band (not in `A`, `U`,
`D`, `L` or the D7.1 account, so no accounting semantics change and no new permanent semantics are proposed). The
D7.1 controller samples memory it already measures; 11 KiB is below its resolution. If the block cannot be had the
path is marked unavailable for that configuration and every draw uses GDI (tested in production by a forced
failure); a later display change may retry. Arithmetic is
checked by the dimension bound; strip rows are DWORD aligned. A 2 MiB-profile client has 11 KiB (0.5 % of 2 MiB) less
for the rest; whether that matters is a D8 low-memory item.

### 7.7 Assessment

- **16 bpp, RGB555 or PAL8-on-high-colour sessions: meaningful.** 1.5-2.1x per cached repaint, up to 1.6x per scroll
  step, on the P233, with exact geometry at integer ratios and a different but consistent sampling at non-integer
  ones. These are fallback and small-memory configurations on this display (the default session here is native
  RGB565), so the population is narrower than the 24 bpp one the earlier estimate assumed.
- **Native RGB565 and 8 bpp PAL8: no gain, keep the current path** (strips are slower than GDI there).
- **24 bpp RGB555 and PAL8: a smaller but real gain.** Whole-page cached repaint 1.25-1.74x (RGB555), 1.33-1.35x
  (PAL8); draw time about 2x; scroll up to 1.2x. The fixed 117 ms band blit limits it. The D6.1 estimate of about
  124 ms per large stretched repaint is met on the 1.5 cell (435 to 283 ms is 153 ms) and the 2:1 cell (119 ms).
- **Not shown:** a first-paint gain, 486/386, Windows 95, 16/32 MiB, other drivers, other depths (15, 32 bpp).
- **Policy (separate recommendation, no default changed).** Strips reduce the RGB555 `balanced` repaint cost from 2.13x
  to 1.27x of availability at 16 bpp and from 1.43x to 1.07x at 24 bpp, and remove most of the PAL8-on-16-bpp penalty
  (2-3x of 1:1). This is evidence for a later policy review, not a reason to change any default now. If strips are adopted,
  D6.2's choice of availability for RGB555 and PAL8 could be re-examined with matched decode and memory evidence;
  that is outside E5 and no threshold or default is proposed now.
- **Maintenance:** one new C89 module (about 130 lines, host-testable without Windows) and a gated branch of about 40
  lines in `blit_dib`; a permanent host test with negative controls; a device comparison command (`ssdiff`) in the
  existing diagnostic family. No protocol, store, controller or build-system change.

### 7.8 Recommendation and acceptance criteria

**Format-specific recommendation (subject to review; nothing adopted):**

| Source / display | Rendering | Basis |
|---|---|---|
| RGB555, 16 bpp verified-native band | strips | 1.6-2.1x repaint, draw 3x [hw] |
| RGB555, 24 bpp | strips | 1.25-1.74x repaint, draw 2x [hw] |
| PAL8 on a 16 or 24 bpp display (small-memory profile) | strips | 1.5x and 1.35x [hw] |
| RGB565 native, 16 bpp | GDI | strips 0.75-0.78x |
| PAL8 on an indexed (8 bpp) display | GDI | efficient; strips do not apply |
| Every 1:1 draw, masks, RGB888 | GDI / unchanged | control identical; not measured with strips |
| 15 and 32 bpp, unverified bands | GDI | not measured |

**Narrow implementation proposal (for review):** one project-owned C89 module (`sstretch`, mapping and row builders
including the packed 24-bit and palette builders, host-testable) plus a gated branch in `blit_dib` for the two source
formats and two depths above; the 11 KiB workspace as designed in 7.6; the diagnostic comparison command and a host test
with negative controls kept permanent. No protocol, store, controller, policy-default, threshold or build-system change.
The odd-column compensation and `StretchDIBits` clip code stay for RGB565. Phase 1 could be restricted to 16 bpp if the
reviewer finds the 24 bpp gain (smaller) not worth the code; the criteria below apply per depth.

Acceptance criteria for a production change:

1. Applicable only to stretched draws of RGB555 and PAL8 sources on a 16 bpp verified-native-5-6-5 or 24 bpp display;
   never RGB565 native, PAL8 on an indexed display, 1:1, RGB888 or masks.
2. Integrated cached repaint at least 1.25x faster than production on the stretched cells at each adopted depth
   (the 16 bpp results are 1.6-2.1x, the 24 bpp ones 1.25-1.74x), image-draw time at least 1.8x, scroll step and 1:1
   draws no slower, first paint not slower beyond noise; CRCs, heap and GDI at exit unchanged.
3. Integer ratios within 8 per channel of GDI (0 pixels above 12) on the device; non-integer ratios documented as a
   sampling-convention difference; strip, clip and tile independence by a permanent host test with negative controls
   and a permanent device comparison with negative controls. Diagnostics that assume GDI's sampling (`dibcheck` on
   the strip path) are not run; the strip path gets its own controls.
4. A fixed workspace of at most 12 KiB, allocated once through the existing program-heap accounting, outside the image
   budget, overflow-safe, with the dimension bound falling back to GDI and a tested fallback when the allocation
   fails; no change to D7.1 or memory-accounting semantics.
5. `check_exe.py` unchanged and passing without exceptions; no new import; one executable; no SSE; no division per
   pixel; scalar only.
6. Physical: the 8 bpp `dibcheck` regression at the next 8 bpp session (closed in §7.10), and a D8 item for Windows 95,
   486 and low-memory behaviour (no extrapolation from the P233).

### 7.9 Reproduction

Local, untracked records (`d7e5`): the portable core and its host test (`ss_core.c`, `test_ss.c`, built with the
host C compiler), the prototype as a patch against the committed `draw.c`, `sw_win.h` and `test.c`
(`e5_prototype.patch`, with the packed 24-bit builder in `ss_core.c`; adds the experimental commands `sstrip BYTES`, `ssdiff BYTES [COLW ROWH]`, `ssmut N`) and the
campaign wrapper around the D6.1 runner (`e5_camp.py`, summaries `e5_sum.py`, `e5_break.py`). Parameters: strip bytes,
session format, extra client option (`-m 2`), viewport, cells. Each job runs the production and strip paths in one
session.

### 7.10 Production implementation (2026-12-13, D-167)

The operator accepted the feasibility results and authorized production for 16 and 24 bpp (RGB555 and PAL8
sources). Implemented in `a114345` and `224f87a` (packed PAL8 builder); nothing in the protocol, the image store, the codec thresholds, the server's
resizing defaults or the D7.1 controller changed.

**Independent review of the prototype** (before reuse). The mapping, the strip loop and the conversions were sound;
four points were changed:
- The packed 5-5-5 to 24-bit builder stored through `unsigned long *`, 64 bits wide on the notebook, and the host test
  only converted one-pixel rows (the byte tail): the packed loop had been verified on the device only. Production
  stores `sw_u32` words (4 bytes on every compiler the project uses, checked by `splitweb.h`), and the host test
  compares packed rows of 1 to 8 pixels against a scalar builder for every 16-bit value at every position, and random
  rows of 0 to 67 pixels for every kind.
- The prototype's integer arithmetic used `unsigned long`, which hides 32-bit overflow on the 64-bit host; production
  uses `sw_u32`, so host and target compute alike, and the bound (every intermediate below 2^31 for sizes up to
  32,767) is stated and tested at the extremes.
- Its strip-size floor of one row could exceed a caller's small buffer; production sizes the strip from the band
  (at least one 24-bit band row) and plans every draw (`ss_plan_make`) before drawing.
- Its workspace was a 256 KiB static array and its gate depended on the clip's GDI rectangle; production allocates one
  block lazily, and chooses the path from the image and display only.

**Architecture.** One module, `client-win32/src/sstretch.c` (C89, integer only, no Windows; 2,409 bytes of code):
`ss_map`/`ss_xmap` (mapping), `ss_row` (four row builders; both 24-bit builders store four pixels as three DWORDs, the PAL8 one through a
256-entry table of 32-bit B, G, R words; little-endian, rows 4-byte aligned), `ss_plan_make` (validation: sizes 1-32,767, the visible part inside the
destination, columns within the workspace, a strip row within the strip), `ss_ws_*` (the workspace and its states) and
`ss_run` (the strip loop, rows reading the same source row copied). `draw.c` adds the eligibility (`ss_kind`), the
device emit (`SetDIBitsToDevice` per strip, a 5-6-5 `BI_BITFIELDS` or 24-bit `BI_RGB` header), the per-band check
`ss_check` at drawing setup, and one branch in `blit_dib`. No clipping, image ownership or memory management is
duplicated: the visible part comes from the existing clip and band, the pixels stay the store's.

**Eligibility** (decided from the band's actual representation, not the reported depth):

| Band / source | Path |
|---|---|
| 16-bit 5-6-5 DIB section, native path verified (D6.1), `ss_check` passed: RGB555 / PAL8 stretched | software |
| 24-bit BGR DIB section, `ss_check` passed: RGB555 / PAL8 stretched | software |
| RGB565 on its band, PAL8 on a palette display, 1:1 draws, RGB888, masks | GDI (unchanged) |
| 15- or 32-bit band, a compatible bitmap, a 5-6-5 band without the verified path, a failed or unrun check | GDI |
| Workspace unavailable, a size above 32,767 | GDI for that draw (chosen before drawing) |

**Workspace and accounting.** One block from the program heap (`G.heap`), through the same counters as every other
program allocation (`heap_live`, `heap_peak`, `heap_count`, `heap_fail`), reported by `mem` ("software stretch
workspace N bytes"). Layout: palette table 1,024 B, column map 2 B per band column, strip max(8 KiB, one 24-bit band row):
11,264 B for a 1,024-pixel band. Lifetime: allocated at the session's first eligible draw; released at the session's
end (`doc_release`), on a display change and at exit (`draw_free`). It is not image memory: outside `A`, `U`, `D`,
`L`, the decoder workspace and the D7.1 controller, whose sampling measures available memory and so sees it like any
other program memory (11 KiB is below its resolution). The image budget's fixed term `O` (IMAGES.md 4.5) already
reserves 256 KiB of program overhead beyond the library, the band and two frames; the workspace is 4.3 % of it, so the
negotiated budget and the hard image-memory invariants are unchanged and no accounting semantics change.

**Fallback.** If the block cannot be allocated, the session's state becomes failed: every eligible draw of that session
uses GDI and no further allocation is attempted; the next session (or a display change) tries once. The path is chosen
before an image is drawn and, within a session, depends only on the image, its destination size and the display, so a
partial repaint never mixes the two samplings inside one image, and the transition (a new session or a display change)
always comes with a full repaint. `dibcheck` and `dibmap` force GDI (they check the GDI path, which remains the
fallback).

**Host verification [host].** `test_sstretch` (built with AddressSanitizer and UndefinedBehaviorSanitizer in `make check`):
1,141,512 checks, 0 failures:
- the mapping at the extremes (32,767 x 32,767, every offset) against a double-precision reference, and exhaustively
  to 40 x 40 for the incremental column map at every start;
- every 16-bit value at every position of packed rows of 1 to 8 pixels for both RGB555 builders, every palette index for
  both PAL8 builders, random rows of 0 to 67 pixels, the row padding untouched;
- plan rejections and boundaries; the workspace with a counting allocator (lazy acquire, fault injection, layout,
  alignment, release, re-acquire, no leak, a canary);
- whole-image geometry: random clips, band heights and phases (scroll), column tiles, strip sizes from 1 to 8,192 bytes and
  three dirty repaints, all against a reference frame.

Negative controls (R/B swap, missing tail pixel, widening by shift, origin and +1 mutants of each axis) are detected in
at least 95 % (rows) and 80 % (geometry) of applicable cases. Separately, all source sizes 1-32,767 against destination
sizes 32,766 and 32,767 and all pairs up to 1,024 (2,684,715,011 offsets) agree with 64-bit arithmetic. The instruction
verifier passes on `turbo-mmx`, `turbo` and `ijg` without exceptions. The import sets are identical to `8c1d921`
(GDI32 37, KERNEL32 58, USER32 79). REUSE is clean. File +9,216 B (454,144 to 463,360), image +8,192 B.

**Physical validation [hw P233, Windows 98 Lite, 1024x768; operator set 24, then 16, then 8 bpp].** Final executable `224f87a`
throughout; every job: RESULT ok (except as noted), decoded CRCs equal, heap and GDI objects 0 at exit.

| Display | Rendering, masks, diagnostics | Fallback and lifecycle | Path selection |
|---|---|---|---|
| 24 bpp (24-bit BGR band) | scene compares identical; mask verify 0 errors; `dibcheck` not applicable | lazy workspace 11,264 B; injected failure: GDI for the whole session, one attempt, ssdiff soft 0 / GDI 13 / 0 px differ; next session recovers; display-change cycles reallocate; heap 0 after 3 failed sessions | RGB555, PAL8 software; 1:1 unchanged (policy `off` 1.00x) |
| 16 bpp (5-6-5, odd-column workaround engaged) | as 24 bpp; strip check passes with the workaround active; `dibcheck` (forced GDI) and all 91 `dibmap` lines identical to the E2 reference | as 24 bpp | RGB555, PAL8 software; native RGB565 GDI, workspace 0, no attempt (4 sessions) |
| 8 bpp (palette, compatible bitmap) | scene compares identical (raw indices); TP palette checks identical to the D6.1 run; PAL8 `dibcheck` identical to D6.1 (1,672 cases, 0 wrong) | none needed | software stretch "not used (a palette display)"; workspace 0, 0 soft draws in every session |

Sampling independence on the device: at integer ratios the software result differs from GDI's by at most 7 (24 bpp) or 4
(16 bpp) per channel and by the same pixel counts at 1, 2, 35 and 130 tiles; at non-integer ratios only GDI's own count
moves with the tiling (96,394 to 115,643 px of 614,400 at 1.5x, 24 bpp). All six scroll-walk compares and every partial-repaint
compare are identical in software mode, and the origin and +1 mutants are detected (99,880-515,485 px). With GDI forced, the
offscreen `compare` of a 1.5x page reports up to 3,103 px; the unchanged `8c1d921` reports the same 3,103 px. This is GDI's
clip-dependent source rectangle (`compare` renders 16-row pieces, the window 341- or 512-row bands; D6.1 §10.1), not a
regression, and it is the property the clip-independent mapping removes.

**The E2 8 bpp item is closed.** The PAL8 `dibcheck` commits its 29,160-byte block on use and releases it. Committed memory
is 904 KiB before and after; the 143,360-byte heap peak is the D6.1 readback buffer. Its result is identical to D6.1.

**Performance [hw, paired; GDI and software in one session, order alternated, 2-4 pairs per cell].** Cached full repaint,
GDI to software:

| Display | Source | Cells | Repaint | Image draw | Scroll (40 rows) |
|---|---|---|---|---|---|
| 16 bpp | RGB555 | 1.5x, 2x, grid 2x, small 1.5x | 2.05x, 2.09x, 2.23x, 1.60x | 3.2-4.2x | up to 1.64x |
| 16 bpp | PAL8 | two pages (D6.2 streams, balanced) | 1.58x, 1.65x | 2.8-3.0x | 1.00-1.17x |
| 24 bpp | RGB555 | 1.5x, grid 2x | 1.63x, 1.81x (first build: 1.44-1.83x over 4 cells) | 2.4-3.1x | 1.20x |
| 24 bpp | PAL8 | two pages | 1.51x, 1.52x | 2.7x | 1.00-1.13x |
| 16 bpp | RGB565 (native) | 1.5x, 2x | 1.01x, 1.03x (GDI both) | 1.00x | 1.00x |
| 8 bpp | PAL8 | two pages | 1.04x, 1.10x (GDI both; the band blit, untouched by images, moves alike) | - | 1.00x |

The band blit (78 ms per full repaint at 16 bpp, 117-128 ms at 24 bpp) is unchanged and bounds the whole-page gain. First
paint is not claimed: it is within noise. The packed PAL8 24-bit builder (`224f87a`) cut the PAL8 image draw from 82-84 to
64-67 ms (repaint 1.38/1.43x to 1.51/1.52x); it costs about 15 lines and 256 table bytes.

**Explicitly selected resizing modes [hw].** These are server modes chosen in the test streams, not production defaults.
With D6.2's automatic policy, native RGB565 stays on GDI (balanced) and RGB555/PAL8/RGB888 sessions request availability.

| Display | `balanced` repaint vs `availability` (GDI to software) | `speed` |
|---|---|---|
| 16 bpp | 2.13x to 1.23x | 2.29x to 1.25x |
| 24 bpp | 1.44x to 1.02x | 1.50x to 1.03x |

This is a D8 policy-reassessment input (§10); D6.2's defaults are unchanged.

**Memory [hw, host].** The workspace is 11,264 B (1,024-pixel band) in sessions that stretch an eligible image and 0 otherwise.
The strip check at drawing setup holds a transient 72-byte workspace. Code +2,409 B (`sstretch.obj`). The negotiated image
budget, the hard invariants and the D7.1 controller are unchanged.

**Visual reference for checkpoint F [host, hw; local records only, third-party photographs not committed].** For one
D6 corpus photograph through the D6 stream chain, measured against its presentation (PSNR):
- resolution reduction 26.4-27.0 dB;
- adding JPEG at the server's quality 24.5-24.8 dB (the largest single step);
- adding 5-bit quantization 24.3-24.6 dB (max 7 per channel);
- 16 bpp versus 24 bpp output 50 dB apart.

The pixel-centre and GDI (left-edge) conventions are equal in PSNR at every ratio; their 17-18 % of pixels differing by more than 12 at
1.5x is a half-pixel phase shift. On a palette display the halftone palette dominates (22.3 dB). The 8 bpp `wshot` is not a
faithful capture: the readback converts the band through the screen DC's default palette. That is a capture-tool limit,
and it is listed for checkpoint F. No quality or resizing policy follows from these figures.

**Harness notes.** The TR scene script asserted `palette expect off`, a direct-colour precondition that fails on a palette
display; since `6ee7c29` it checks `palette expect display` and passes at 8 bpp (D-169; TP/TB8 remain the 8 bpp palette scripts). The recorded PAL8 deflate streams are quantized for the high-colour session palette,
so replayed at 8 bpp they time correctly but show wrong colours (validity analysis: `docs/d/D7-CLOSURE.md` §4.2). RGB888 cannot be exercised physically, because
the client never offers it; its exclusion is host-tested.

**Assessment.** Every acceptance criterion of §7.8 holds: correctness on both depths and both sources, deterministic
fallback, no regression of the GDI paths (RGB565, 1:1, 8 bpp, masks, diagnostics), and a practical gain on every enabled
path (repaint 1.5-2.2x, image draw 2.4-4.2x). E5 is adopted (D-167).

## 8. Controller and long sessions

No new evidence of a defect; D7.1 stays as accepted. Long-session cache and recovery behaviour
is a D8 case (many large images, repeated pressure and recovery); the receive counters of section 2
can be reused there.

## 9. Prioritised plan (updated 2026-12-13)

| # | Item | Status | Expected gain | Needs |
|---|---|---|---|---|
| 1 | E2 on-demand diagnostic workspace | **accepted** (`2158e34`); verifier corrected (`c759ddd`, `42f9286`) | -252 KiB commit, -258 KB image; physical not shown | done |
| 1a | E2 follow-up: test-mode, log and remaining D6.1 statics on use | **accepted** (`9689b8e`) | -159,744 B image; ordinary-session commit 2,308 → 2,152 KiB [hw, exact subtraction] | done; 8 bpp `dibcheck` regression passed (§7.10) |
| 2 | E1 skip confirmatory `recv` (B) / with a recovery probe (C) | **accepted: existing loop retained** (D-165, `c9c399b`, `e6416f2`) | measured 11.6 ms per 259 KB (≈3 % of load handler time), no end-to-end gain | review; repeat with `netrx short` on 486/Win95 in D8 if wanted |
| 3 | E4 drop 12/16-bit and lossless objects | **accepted, adopted** in `turbo`/`turbo-mmx` (D-166, §6.1) | -110,592 B file and image; -108 KiB `VirtualQuery` commit; physical not shown | revalidate `sw_jprec.c` on any libjpeg-turbo update (`PROVENANCE`) |
| 4 | Separate production and diagnostic builds | feasibility measured (F1, F2); single executable kept (accepted) | after 1a mainly file size (F2 -72 KB file) and about 50 KB of code that never runs | revisit at release packaging (E) only if distribution size or measured cost justifies it |
| 5 | Software stretch (E5) | **implemented and adopted** (D-167, `a114345`, `224f87a`; §7.10); consolidated review passed (D-169) | cached repaint 1.60-2.23x (16 bpp), 1.51-1.81x (24 bpp) on RGB555 and PAL8-on-high-colour stretches; image draw 2.4-4.2x [hw] | D8: 486, Windows 95, other drivers |
| 6 | E3 codec thresholds | **closed: keep `k=2`/PAL8 `k=4`** | none | none |
| 7 | Cache-aware fit | deferred to D8 | none shown (522 simulated visits, host only, 7 pages) | D8 re-check |
| 8 | E6 RAW mixes | **closed: no change** (section 5; host planner and client-store evidence) | none | none |

Recommended sequence: the build split only at
release packaging, if distribution size calls for it. Rejected for now: larger receive buffers, concurrency, replacing codec heuristics,
cache-aware fit, any memory-controller change.

## 10. Preserved D8 requirements

Consolidated, prioritised and given acceptance criteria in `docs/d/D7-CLOSURE.md` §8 (the list below is the record).

Real 16/32 MiB, Windows 95, scalar processors, other drivers, 15/32 bpp, long sessions, many large
images, server concurrency, the rejected-candidate gallery, SSIM full-size copies. Nothing here
claims them. Also carried to D8 as explicit correctness and regression items: the possible stale `FD_CLOSE`
attributed to a new connection after socket-handle reuse (§2; the connection architecture is unchanged in
D7), and E1's `netrx short` measurement on a 486 and Windows 95. The 1a PAL8 `dibcheck` physical regression passed
(§7.10). From E5 (§7.10):
- Reassess the resizing policy now that the explicitly selected `balanced` mode costs 1.23x (16 bpp) and 1.02x (24 bpp)
  of `availability` on cached repaint, instead of 2.13x and 1.44x. This is a policy question, not a renderer defect; D6.2's
  automatic defaults are unchanged.
- Software stretching on a 486, Windows 95 and other drivers.
- 15 and 32 bpp bands, which use GDI until validated.
- The display requirements and the minimum resolution (README, `docs/RELEASING.md`; ROADMAP D8).
- Checkpoint F prerequisite: the 8 bpp `shot`/`wshot` readback converts through the screen DC's default palette and
  is not a faithful capture of what the screen shows.
