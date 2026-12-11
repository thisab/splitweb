# Checkpoint D: readiness and proposed execution order (planning, 2026-12-11)

Status: **proposal for review. D is not authorized and not started.** No code, policy, decoder,
cache, protocol or CPU-requirement change here. Sources: ROADMAP "D: integration, host
validation and preparation of physical tests"; `docs/d/D-PLANNING-NOTES.md` §5–§8 (measurements,
deployment, optimization principle, investigation candidates, revised priorities);
`docs/d/D-DECODER-BENCHMARK.md`; `docs/d/D-UPSTREAM-REUSE.md`; `docs/d/D-JPEG-FIDELITY-REVIEW.md`;
D-139 to D-144.

## 1. D scope as recorded

- **Integration and validation (ROADMAP D).** Sizes, ratios and traffic; decode, first-render,
  repaint and scroll latency; L1 hits, evictions and repeated decoding; peak memory, memory and
  GDI accounting; placeholder correctness; codec negotiation, exact lossless decoding, JPEG
  against a reference decoder; repeated repaints, cache pressure, large images, malformed input,
  allocation failures, low-memory profiles; existing navigation, scroll, download, mask and
  palette behaviour; 486/387 instructions. Bounded P233 jobs only with separate authorization.
- **Carried-over validation** (HANDOFF, C2f): report queue under backpressure, Win98 Winsock
  `FD_READ`/`FD_WRITE`, reconnect with queued reports, PING during long decodes, heap and GDI
  measurements, `HeapAlloc` of large blocks, O and V values, private-heap retention; the 0.4
  browsing server with the 0.4 client on hardware; PAL8 presentation (decoded-buffer hashes vs
  GDI presentation, D notes §5); a responsiveness probe that captures decoding paints.
- **Investigation candidates** (D notes §6.4–§6.5; none approved): persistent or precomputed
  RGB555→PAL8 mapping; exact achromatic detection with greyscale JPEG; adaptive resizing on the
  server; receive-side CPU and effective throughput; a joint RAW/DEFLATE/JPEG cost model;
  decode-cost-aware eviction; alternative IDCT and upsampling; libjpeg-turbo; MMX with dispatch.

## 2. Dependencies

| Item | Depends on | Changes pixels? | Why the order matters |
|---|---|---|---|
| Measurement instrumentation (receive CPU, throughput, decode-paint probe) | nothing | no | every later item is judged by it |
| Functional validation of the current build (browsing server end to end, reports, reconnect, placeholders, PAL8 presentation) | instrumentation (for latency figures) | no | correctness before performance (D-139); a baseline for comparison |
| Persistent or precomputed PAL8 mapping | ownership and accounting decision (D notes §6.4 item 1) | no (identical indices required) | removes redundant work independent of the decoder; valid for any JPEG library |
| Achromatic detection, greyscale JPEG | codec-policy authorization (server) | no for exactly grey images | server-side; independent of the client decoder |
| Server adaptive resizing (IMAGES §13) | policy authorization | yes (resampling on the server) | fewer pixels decoded by any decoder |
| Fidelity normative decision (D-JPEG-FIDELITY-REVIEW) | — | — | gates every pixel-changing decoder option below |
| libjpeg-turbo, direct, scalar (no SIMD) behind `sw_jpeg.c` | fidelity decision (its upsampling differs); dependency and licence approval; OpenWatcom build | yes (subsampled) | integration before custom code (D-UPSTREAM-REUSE §0) |
| IDCT and upsampling configurations | fidelity decision; the library chosen | yes | measured on the decoder that will ship, not on 9f alone (D notes §6.5) |
| MMX (libjpeg-turbo SIMD, NASM objects) | libjpeg-turbo direct; CPU dispatch; `check_exe` dispatch exception; EMMS and x87 audit | possibly | accelerate only what remains after the steps above |
| Codec selection (cost model) | final decode rates per codec and format; receive-side CPU and throughput | no (choice of form) | the rates change with the decoder and MMX |
| Cache management (decode-cost-aware eviction) | final decode costs; codec selection | no | eviction weights depend on decode cost |
| Physical rendering and responsiveness validation | each stage's build | — | one bounded job per stage, separately authorized |

## 3. Proposed execution order (each stage stops for review; physical jobs separately authorized)

1. **D1 Baseline.** Measurement instrumentation (log-only, buffered, P233 storage rules) and
   functional validation of the current build: browsing server with the 0.4 client, report
   queue and reconnect, placeholders, PAL8 presentation by decoded-buffer hashes. Establishes
   correctness and the reference figures.
2. **D2 Remove redundant work.** Persistent or precomputed PAL8 mapping (exact output); exact
   achromatic detection with greyscale JPEG; adaptive resizing on the server. Policy items with
   their own authorizations.
3. **D3 Fidelity decision applied.** The normative change chosen from
   `D-JPEG-FIDELITY-REVIEW.md` (or none), with the test re-scoping of its §6.
4. **D4 libjpeg-turbo, direct and scalar.** Pinned, hash-verified, statically linked behind
   `sw_jpeg.c`; per-configuration hashes; IDCT and upsampling configurations measured with the
   existing benchmark tool against libjpeg 9f (performance, g6 measures, legibility fixtures).
5. **D5 MMX through libjpeg-turbo.** CPU detection and dispatch (486 generic path kept), EMMS
   and x87 audit, `check_exe` rule for dispatched MMX; scalar path stays the reference.
6. **D6 Codec selection and cache.** Receive-side CPU and throughput measured with the final
   decoder; the cost model; decode-cost-aware eviction if the measurements justify it.

Custom optimized routines (project-owned MMX) come only after D5, where measurements show a
remaining bottleneck that no library covers.

## 4. Open questions for the review

1. Whether D1's functional validation precedes D2 (recommended: correctness first) or runs in
   parallel with the host parts of D2.
2. Owner and accounting of the persistent PAL8 table (session, image store or platform).
3. Whether server adaptive resizing belongs to D2 or to a later image-policy phase.
4. Whether libjpeg-turbo replaces libjpeg 9f or is added as a second configuration during
   evaluation (two vendored decoders temporarily).
5. The `check_exe` policy for dispatched MMX (D-UPSTREAM-REUSE §5).
