# Roadmap

Work proceeds one milestone at a time. Each milestone ends with a review before the next
one starts. `PROTOCOL.md` and `DECISIONS.md` take precedence over this plan, and decisions
taken along the way are recorded there. `PROTOCOL.md` 1.0 is frozen against speculative
changes; corrections need demonstrated evidence (D-052).

| Milestone | Subject | Status |
|---|---|---|
| 0 | Extraction spike: choice of the data source | done (D-006) |
| 1 | Protocol specification, vectors, reference decoder | done; revised to platform-neutral 1.0 (D-026) |
| 2 | Server | in progress: positioning accuracy and fingerprint done (D-046 to D-049) |
| 2.5a | libsplitweb: framing, decoding and structural validation | completed (physical Windows 98 SE run and big-endian run passed; `docs/BENCHMARKS.md`) |
| 2.5b | libsplitweb: display tree, resources and memory accounting | completed (physical Windows 98 SE memory runs at 2, 4 and 8 MiB; `docs/BENCHMARKS.md`) |
| 2.5c | Win32 browser client: local rendering, network, navigation controls and downloads | completed (phases A, B and C accepted after manual testing on the physical Windows 98 SE machine, 2026-12-07) |
| 2.5d | Windows 95/98 compatibility, client font metrics, performance and resources | planned |
| 2.5e | Win32 client: 8-bit identity palette (no protocol change) | implemented (D-108, D-110); automated validation passed at 16 bits and 256 colours on the Pentium 233; manual acceptance in progress: G1 improved at 256 colours; the defects seen at 24 bits are not from 2.5e (`docs/m2/PHASE3_PLAN.md` §5) |
| 0.x | Protocol 0.x: one experimental version, exact version match (D-114) | 0.1 migration and 0.x-S (protocol 0.2, scroll position, D-115) accepted 2026-12-08. Coverage masks: 0.x-M1 (protocol 0.3: spec, vectors, Python reference, libsplitweb; D-116) accepted 2026-12-08; 0.x-M2 (Win32 rendering, D-117) accepted and closed 2026-12-09 after host validation and physical validation at 24 and 16 bits and at 256 colours on the Pentium 233 (16-bit regression of ordinary rendering accepted as a temporary limitation); 0.x-M3 (server, hardware) not authorized. Pre-release checkpoints A to E approved 2026-12-09 (below, D-118); protocol 0.4 (compressed images) planned |
| 2.6 | Security evaluation | planned |
| 3 | Reference client (Python) | planned |
| 4 | Full Win32 client | planned |
| 5 | Measurements | planned |

## Milestone 2: server

**Status (2026-12-07): phases 1 and 2 accepted (phase 2: links, Back, Forward, Reload,
Stop, redirects, one history; D-094).** Phase 3 (`docs/m2/PHASE3_PLAN.md`):
checkpoints 3.1 to 3.3 are accepted and the mask feasibility study is closed (D-105).
The protocol is one experimental version, now 0.3 (D-114 to D-116). The scroll position
is implemented (0.x-S). Coverage masks are split into checkpoints 0.x-M1 to 0.x-M3, and
3.4 follows them; 0.x-M1 and 0.x-M2 are accepted, 0.x-M3 and 3.4 remain, all described
below under "Protocol 0.x". Each checkpoint is authorized separately. Phase 1, `server/browse.py` (`docs/m2/MVP_PLAN.md` phase 1; D-091 to D-093):
typed addresses and resizing, real pages converted from DOMSnapshot, one sandboxed
Chromium per session behind a network guard, startup checks. Measured on the Pentium III
in `docs/BENCHMARKS.md`, "Browsing server, milestone 2 phase 1". Installation and the
one-time Chromium sandbox prerequisite: `docs/RUNNING.md` section 5.

Phase 1 manual acceptance (2026-12-07, the user, on the Pentium III 933 MHz with
Windows 98 SE and the 2.5c client; subjective observations, not measurements): Google,
g1.globo.com and the Wikipedia Intel 80486 article loaded, recognizable and legible;
text positions, images, multi-column layouts, accented characters and effective URLs
after redirects were right; scrolling the Wikipedia article was very fast and fluid.
Seen and accepted as limits of phase 1, for later phases: missing background images and
icons, `?` for unsupported characters, incomplete rendering of some form controls.
Phase 1 is not reopened for them.

Phase 2 manual acceptance (2026-12-07, the user, same machine; subjective observations,
not measurements): links work on real websites, their address shows in the status strip
on hover, clicks navigate, Back, Forward, Reload and Stop behave as expected, scrolling
is exceptionally fast and fluid. Noted for later work: a new layout after resizing takes
about 3 to 4 seconds to appear; G1 and Hacker News have visible fidelity problems;
mathematical expressions and unsupported characters appear as `?`. Follow-up: the client
now shows a hand cursor over links (D-095).

In `server/`:
- an extractor interface (DOMSnapshot first, the injected JS walker as a second
  implementation);
- the font mapping CSS, with kerning and ligatures disabled;
- extraction into a 1.0 display tree;
- charset conversion;
- bitmap fallback;
- image transcoding to the session pixel format and palette;
- interactive regions and remote clicks;
- per-request logging;
- the development plaintext channel only (PROTOCOL.md §6.1).

Text validation is split into two questions, answered in different milestones:

1. **Server positioning accuracy** (this milestone, **done**, `docs/m2/README.md`, D-046):
   can the server derive each character's position from DOMSnapshot text boxes and the
   Liberation font files, without the per-character walker? Yes: with Chromium's font
   size quantization modeled and positions quantized to 26.6, every clean line on the
   five reference sites is within 1/32 px of Chromium (p95 1/64 px). The hybrid
   DOMSnapshot/walker approach is not needed; the walker stays as a validation tool
   (D-047).
2. **Client font compatibility** (milestone 2.5d): whether a client's fonts reproduce those
   positions (PROTOCOL.md §8.3). It needs advance tables measured with real Win32 fonts.

Requirements for the extractor found by the validation (D-048): drop text boxes with
`visibility: hidden`; apply the font mapping inside shadow roots and to content inserted
later; send as images, or measure separately, the runs the model excludes (shaping,
fallback fonts, scaling transforms, small caps, `capitalize`, justified text).

The walker and the `spikes/m2/` scripts are kept as a validation tool. The font size
quantization rule is an observation about one Chromium version, not a contract: the
validation is re-run **whenever the Chromium version changes** (D-053). Extraction work
also reports **native text coverage** and **bitmap fallback rates** on the reference sites,
not only positioning accuracy (D-053).

**Execution mode.** D-054 plans both Chromium modes as configuration: the headless shell,
and headed Chromium under Xvfb. The headless shell is the default; headed Chromium is an
opt-in backend (`browse.py --browser headed`, D-206): the full build on a private `Xvfb` per
session inside bubblewrap, for sites that refuse the headless identity (D-204). It is not a
general compatibility fix, and deployment under SSH or a service manager is not verified
(RUNNING.md 5.9). The fingerprint checks are done
(D-049, D-054): with the headless shell, client hints report `HeadlessChrome` even with the
configured User-Agent; headed under Xvfb they do not; the full build running headless
sends `HeadlessChrome` in the User-Agent but only Chromium brands in client hints (D-204);
`navigator.webdriver` is `true` in all. No masking, and no default is chosen from the fingerprint alone.

**Document complexity.** The server adapts documents to the client's advertised limits
(`max_message`, `image_cache`, `document_budget`), falling back to fewer and simpler objects
or bitmaps rather than exceeding them (`ARCHITECTURE.md` §2.5).

**Acceptance:** for every reference site, the server produces a stream the reference
checker accepts with 0 problems.

## Milestone 2.5: libsplitweb, development transport and a minimal Win32 client

Three separate components (`ARCHITECTURE.md`, D-038): the portable C89 protocol library
`libsplitweb/`; a transport layer interface with the **development plaintext**
implementation only, no cryptography (D-042); and the Win32 backend `client-win32/`.
Library rules for every stage: no OS calls, caller-provided allocator, graceful allocation
failure, fixed-width types with compile-time checks, explicit wire decoding, correct on
little-endian and big-endian hosts, checked arithmetic (D-039), integer arithmetic only
(D-064).

The milestone is split into four stages, each reviewed before the next (D-056).

**Test platform.** A physical Pentium III running Windows 98 SE, on the development LAN,
replaces the planned VM as the first test machine. It is a test platform, not the minimum:
x86 binaries target the 486 instruction set, and the minimum CPU is a 486DX-class
processor with an x87 FPU (D-064). The plaintext
development channel is used only while that LAN segment is an isolated test network
(`SECURITY.md` §5). Executables run on it from a local directory, by hand or through a
remote test runner (the separate W9xRunner project).

### 2.5a: protocol framing, decoding and validation

The `libsplitweb` decoder for the client's direction (server to client):
- preamble and frames, incremental decoding down to one byte at a time;
- field-by-field decoding of every 1.0 message and TLV, with checked arithmetic and
  bounded allocations;
- structural validation, plus the session rules that need only constant state (handshake
  order, document begin and end, revisions, paint order, cost totals, features);
- graceful rejection of malformed, truncated and unknown critical messages, and skipping
  of unknown optional ones.

Checks that need resource or document tables (font ids, the image cache, object ids,
layers) are deferred to 2.5b and listed.

Tests: conformance against `protocol/vectors` (the applicable ones); byte-at-a-time and
randomized fragmentation; malformed input, overflow and boundary values; allocation
failure injection at every allocation point; leak checks; GCC and Clang
`-std=c89 -pedantic -Wall -Wextra -Werror`; ASan and UBSan; a big-endian run under
`qemu-user`; an OpenWatcom v2 build for Windows 95 and the 486, run on the test machine;
a libFuzzer target and differential testing against the Python codec. Resource
measurements: code size, decoder state, peak heap per message, stack, allocation counts.

### 2.5b: display tree, resource management and memory accounting

The display tree for one document (records in blocks, D-066); the font table;
the image table with `data_size` blocks filled directly from `IMAGE_DATA`, and the row
callback (`ARCHITECTURE.md` §2.4); image cache and document budget accounting with
`CACHE_OVERFLOW`, `DOCUMENT_OVERFLOW` and `OUT_OF_MEMORY`; the checks deferred by 2.5a;
the rounding, layer and hit-testing helpers (`PROTOCOL.md` §2 and §9.6); encoders for
client messages (D-070). Tests extend those of 2.5a with memory-limit runs (`ARCHITECTURE.md` §5).
The design decisions are D-065 to D-073: a session layer over the unchanged decoder, a
document store in blocks, an image table with bounded memory of refused images and image
sinks with row spans, memory accounting before allocation, and workloads derived from the
reference extractions. Memory tests run with a shared capped allocator at 2, 4 and 8 MiB
on the development host and on the physical test machine.

**Status (2026-12-06): completed and accepted.** All six steps are implemented:
the session and document storage (D-065 to D-069, D-073), the reference correction D-074,
the rendering helpers (D-075), exact frame-buffer growth kept (D-076) and the client
message encoders (D-070). Tests pass on the host (GCC, Clang, sanitizers), on s390x
under qemu-user and on the Pentium III (Windows 98 SE). The 2, 4 and 8 MiB memory
measurements are in `docs/BENCHMARKS.md`: every peak stays within its allotment. Open
limitations: the Windows 98 heap overhead is modelled, not measured; the workloads are
synthetic; no 486DX-class, Windows 95, 16-bit or low-memory run. Deferred to future
work: minor encoder checks, such as the uniqueness of strike sizes within a FONT entry.

### 2.5c: Win32 browser client

`client-win32/`, a native Windows 95/98 browser window over libsplitweb, carrying the
OpenWatcom notice (D-025). Three phases, each reviewed before the next, with one
acceptance for the stage (D-078):

- **Phase A, local rendering.** The browser window: toolbar (Back, Forward, Reload,
  Stop, address bar, Go), viewport child window, status strip. Navigation among local
  stream fixtures, always labelled as such. GDI drawing of the display tree in bands
  (D-079), vertical scrolling and local horizontal panning, FIXED and STICKY layers,
  hit testing and link clicks (logged). A test mode that renders synthetic scenes and the
  2.5b workloads, writes screenshots collected through W9xRunner, and records timings,
  memory and GDI object counts. Full repainting first; `ScrollWindowEx` after.
  *Status:* accepted (D-082 to D-085, `docs/BENCHMARKS.md`), including a manual visual
  check on the physical Windows 98 SE machine.
- **Phase B, network.** The transport interface and its explicitly selected plaintext
  development implementation (no cryptography, no fallback); Winsock 1.1; `HELLO`,
  `NAVIGATE`, `BACK`, `CLICK`, `RESIZE`, `PING` and `PONG`; `tools/synthetic/`, a
  synthetic workload server that produces documents of chosen size and composition
  without Chromium.
  *Status:* accepted (D-086, `docs/BENCHMARKS.md`), validated on the physical
  Windows 98 SE machine, with the synthetic server's documented limitations.
- **Phase C, protocol 1.1.** Once its specification is reviewed (D-080): the
  NAVIGATION_CONTROLS feature (Forward, Reload, Stop) and DOWNLOADS (D-081), with the
  save dialog, progress and cancellation, tested against the synthetic server, including
  one transfer much larger than the client's memory budget.
  *Status:* accepted 2026-12-07 (D-087 to D-090): specification, vectors, Python
  reference, libsplitweb, synthetic server and Win32 client; validated on the physical
  Windows 98 SE machine, including one 100 MB download with the client's memory unchanged
  (`docs/BENCHMARKS.md`). After the first manual check: the Connection settings dialog
  and clearer connection errors (D-089); a download progress window (D-090). Accepted
  after manual testing against the synthetic server (`docs/RUNNING.md`).

Real Chromium navigation and downloads are part of the server (milestone 2).

**Protocol evolution.** Protocol 1.1 added the navigation controls and downloads as
negotiated features (D-080, D-087). Since D-114 the protocol is one experimental
version (0.1; 0.2 adds the scroll position, 0.3 coverage masks): the navigation controls are part of
every session and DOWNLOADS stays a feature.

### 2.5d: Windows 95/98 compatibility, client font metrics, rendering performance and resources

**Compatibility.** The client on Windows 95 and 98 (the Pentium III test machine; a 486DX-class machine
when available): Win32 APIs used and their availability on the original Windows 95, and
the fallbacks.

**Client font compatibility** (the second half of the text validation, D-046). On the test
machine, measure the advance tables of the Windows fonts the client would declare (Arial,
Times New Roman and Courier New TrueType at the strikes in use, and the bitmap faces),
with GDI on the client, and compare them with the server's positions on the reference
sites. The output:
- the drift per run (maximum and 95th percentile per line), with the worst cases;
- the share of runs that would be compatible (§8.3), and so eligible for IMPLICIT;
- the server's default policy, which is bitmap fallback for incompatible runs, and the
  thresholds behind it.

Chromium remains authoritative for layout. Font family and size are never taken as
evidence of compatibility.

**Rendering performance and resources.** Drawing times and memory on synthetic workloads
and recorded reference-site streams, against the budgets of `ARCHITECTURE.md` §2.5.

**Memory validation.** The document cost model is provisional (D-044). This stage
measures the client's real heap use per cost unit, per object type, on synthetic workloads
and recorded reference-site streams. It records the results in `BENCHMARKS.md`, and
proposes revised constants if the model is far from reality.

**MMX (strategic performance target since D-139; the list below is the original 2.5d plan).**
The Pentium MMX is the primary performance target of the Windows 9x client (D-139); the current
investigation list is `docs/d/D-PLANNING-NOTES.md` §6.5 and the reuse study
`docs/d/D-UPSTREAM-REUSE.md`. The rule "exactly the same pixels" below is under review (D-141:
bit-exactness between different decoder algorithms is desirable, not universally required). The
first instruction-set extension to evaluate,
on the Pentium MMX, Pentium II and III, AMD K6, K6-2 and K6-III, and Cyrix 6x86MX and MII:
- compiler options first, before any hand-written code;
- candidates: mask composition, pixel-format conversion, mask expansion;
- intrinsics where the compiler offers them; assembly only where measured to be needed;
- one executable: the generic 486 path, and an MMX path selected at run time. CPU
  detection works on processors without `CPUID` (the EFLAGS ID bit is tested first);
- `EMMS` and the x87 state handled at every switch between MMX and floating point;
- the MMX paths give exactly the same pixels as the generic ones;
- kept out of the protocol and of libsplitweb;
- measured end to end on the Pentium 233 and the Pentium III.

3DNow!, SSE and builds per CPU are deferred. The current renderer uses no MMX, and the
minimum CPU stays the 486DX class (D-064).

**Buffer selection for masks (recorded, not started).** The 16-bit cost of the DIB band
(D-117, amendment) is to be addressed here, guided by the mask workload characterization
described under 0.x-M3. Additional data point: the 8-bit TP scrolling time was 24 %
higher in the 0.x-M2 run than in the 2.5e final run (47.2 against 37.9 ms, single
sample, cause not investigated).

**Display driver acceleration (deferred investigation, recorded, not started; needs
authorization).** Compare rendering through a compatible bitmap (DDB) and through the DIB
band with the display driver's hardware acceleration enabled and disabled. The test
machine uses a SiS 6326 with its native Windows 98 driver. Driver acceleration may
explain part of the 16-bit difference (31.7 ms per viewport for the DIB band transfer,
against a compatible-bitmap copy too short to measure, while the two cost the same at 24
bits); this is a hypothesis, not established. No driver or acceleration setting is
changed without explicit authorization. The graphics hardware, driver and acceleration
setting, with the display depth, are recorded variables of the rendering performance
studies (see "Mask workload characterization" under 0.x-M3). The 8-bit scrolling
observation (+24 %, single sample) belongs to the same investigation.

**Acceptance of milestone 2.5:** the library passes all of its tests on every portability
target, and the minimal client shows the synthetic documents and the reference sites
(captured streams) on the test machine, with measurements recorded.

### 2.5e: 8-bit palette management in the Win32 client (implemented; automated validation passed; manual acceptance pending)

A production-client correction, separate from the mask work, that needs no protocol
change (D-104, D-105; measured in `docs/m2/MASK_STUDY.md` §13). Before it, the client
declared the stand-in palette (D-079) and realized none. At 8 bits its images and solid
colours therefore showed only the 20 static colours.

**Status (2026-12-07): implemented (D-108; `client-win32/src/pal.c`, `palcore.c`).**
- **Host:** `make check` passes, with the palette tests against a palette display mock.
- **Hardware, 16 bits:** the direct-colour regression `TR.TXT` passed on the Pentium
  233 (`docs/BENCHMARKS.md`).
- **Hardware, 256 colours:** `TP.TXT` ran twice, once before and once after the D-109
  corrections (`docs/BENCHMARKS.md`).
  - Passed in both runs: correspondence, foreground accuracy, the generation rule,
    activation and restoration of the exact colours, timings, cache reuse, notification
    counts (no redundant cycles) and GDI balance. The test helper fix (D-109) works.
  - A report-only diagnostic run (`TD.TXT`) established both causes, and D-110
    corrected them:
    - the system-colour palette in the background;
    - `UnrealizeObject` removed;
    - raw 8-bit compares.
  - **D-110 validation run** (`TP.TXT`, `docs/BENCHMARKS.md`): passed for
    - foreground exactness;
    - nearest colours in the background for PAL8, RGB images and fills;
    - exact restoration;
    - 8 raw compares, including after scrolling in the background;
    - timings, notification counts, cache invalidation and GDI balance.

    4 failures, all of the new `palette solid` test: it drew text above its bitmap
    (baseline alignment), so the text colour was not sampled.
  - **Final validation** (`TP.TXT`, test fixed, production code unchanged): `RESULT: ok`,
    0 errors. Text colours verified on glyph pixels in the foreground and the background.
    The manual package held that executable until 2026-12-08; it now holds the 0.3-M2
    client (0.x-M2). Manual browsing acceptance:
    `docs/RUNNING.md` §6.

**Known limitation: display changes during a session.**
- The band, the bit depth and the palette are chosen once at start-up. A change of
  display depth or format while the client runs (`WM_DISPLAYCHANGE`) is not handled.
- This is to be addressed before mask capability negotiation is implemented (0.x-M2).
  That checkpoint depends on it: features listed for one display must stay honoured, or
  the client must reconnect (`PROTOCOL.md` §6.5, D-107).
- Handled in 0.x-M2 (D-117): on `WM_DISPLAYCHANGE` the band, palette and mask state are
  made again, and a session whose mask features can no longer be drawn is reconnected.
  Not yet tested on a real mode change.

Scope:
- **Identity palette realization:**
  - the procedure of `docs/clients/win32.md`: halftone palette realized, system palette
    read, identity palette created and realized;
  - its entries declared as PALETTE;
  - a fallback where `CreateHalftonePalette` is missing (to verify on Windows 95).
- **PAL8 rendering:**
  - an index table (`DIB_PAL_COLORS`) only while the client's identity palette is the
    realized foreground palette and still matches what was declared;
  - otherwise a colour table of the declared colours (`DIB_RGB_COLORS`), matched by
    colour, whenever that correspondence cannot be guaranteed.
- **Window activation and palette changes:**
  - `WM_QUERYNEWPALETTE` realizes again and repaints;
  - `WM_PALETTECHANGED` from another window realizes in the background, switches PAL8
    to the colour-table path, and repaints;
  - the index table is restored when the system palette again matches the declared
    one.
- **Cached palette-colour lookups:** solid colours (fills, text, future 1-bpp masks)
  through `PALETTERGB` or a `PALETTEINDEX` cached per colour. Never a per-draw
  `GetNearestPaletteIndex` (68 µs on the Pentium 233).
- **Tests:**
  - the identity check (index `i` on system entry `i`);
  - colour accuracy against the declared palette;
  - timings against RGB555;
  - a simulated palette change, on the Pentium 233 at 256 colours.

  One short job, under the storage restrictions.

Acceptance (focused):
- At 256 colours, with the client window in the foreground: every PAL8 index `i` lands
  on system entry `i`, and PAL8 images show the declared colours with error 0 (the
  `pal8-index-id` result of `MASK_STUDY.md` §13).
- After another palette is realized (simulated in test mode): no wrong colours. PAL8
  switches to the colour-table path, which is exact against the identity palette, and
  returns to the index table on reactivation.
- No `GetNearestPaletteIndex` call per draw (a test-mode counter).
- The fallback where `CreateHalftonePalette` is missing is exercised by forcing it, as
  the cursor fallback was (D-095). On Windows 95 it stays a static assessment until it
  is run there.
- At 16 bits and above nothing changes: T1 with its probes and N1 give the same results
  as before.
- No protocol, vector, libsplitweb or server change. The 256-colour job runs only after
  the operator sets that display mode and confirms.

It is independent of the protocol changes and comes first in the order below. Authorized and
implemented 2026-12-07. Its acceptance waits for the hardware run.

## Protocol 0.x: scroll position and coverage masks (0.x-S, 0.x-M1 and 0.x-M2 accepted)

The specification is in `PROTOCOL.md` (§9.9, §10.9; D-106, D-107, D-114).
The scroll position (0.2) and the masks (0.3: the decoders and the Win32 client) are
implemented; the servers do not enable masks yet. Until a checkpoint implements a
feature, no client or server lists or enables it. Each implementation increments the
protocol minor (0.2, 0.3, ...): the version is matched exactly, so no mixed-version cases exist. Work happens
in this order, one checkpoint at a time, each authorized separately and stopped for
review:

1. **2.5e**, the client palette correction (above). It needs no protocol change and
   comes first. Masks at 8 bits depend on its cached palette brushes. Status:
   implemented, manual acceptance pending.
2. **0.x-S**, the scroll-position feature (8). Status: accepted (2026-12-08, as 0.2).
3. **0.x-M1, 0.x-M2, 0.x-M3**, the compact mask features (9 and 10): protocol and
   library, then the Win32 client, then the server and hardware. Status: 0.x-M1
   and 0.x-M2 accepted (2026-12-08 and 2026-12-09), 0.x-M3 not authorized.
4. **3.4**, mathematical rendering improvements (`docs/m2/PHASE3_PLAN.md`). Status: not
   started.

**Migration to 0.1 (D-114), validated on the host 2026-12-08:** Python reference tests;
libsplitweb `sw_test` with GCC, Clang and ASan/UBSan, the differential test against the
reference, the OpenWatcom builds and the memory workloads; the server tests, including
`server/tests/test_version.py` (refusal of 1.0, 1.1, 0.0, 0.2 and 2.1 clients with a
reason naming both versions; implemented features only; the strict `HELLO` rules); a
synthetic `check.py` session and a browsing-server session with 0 problems; the Win32
client's build with its instruction check (486 and 387 only); fixtures and workloads
decoded by the reference. Builds of the previous version (1.1, from Git) and of 0.1
refuse each other in both directions. Physical validation 2026-12-08, one job on the
Pentium 233 (Windows 98 Lite, 24 bits per pixel; `docs/BENCHMARKS.md`, "Protocol 0.1
on hardware"): handshake and documents, two refusals by a 0.2 server with both versions
in the status strip, reconnection, Back, Forward, Reload and Stop, image-cache reuse and
resource accounting all passed. A protocol 1.x server closes without draining, so the
client loses its reason there (recorded, not a 0.1 defect).

0.x-S and the mask checkpoints are independent of each other. The order only keeps one change in
review at a time. For every checkpoint, the current vectors, the synthetic server
checks and the existing scripts keep their results.

Vector 38 `image_size_overflow` (§11.1) was added on 2026-12-08: the largest RGB888
products that fit in 32 bits (65535 × 21845 and 21845 × 65535), accepted, and two
products above 2³² − 1 with `data_size` equal to the product modulo 2³², violations.

**Planned vectors** (numbered after the existing ones, each `.vec` with its `.bin` and
expected `.txt`, decoded identically by the Python reference and libsplitweb):
- Scroll (0.x-S): added 2026-12-08 with protocol 0.2 (D-115):
  - 39 `scroll_handshake`, 40 `scroll_initial`, 41 `scroll_fragment`, 42
    `scroll_invalid`, 43 `scroll_clamp`, 44 `scroll_without_feature`.
- Masks (0.x-M1): added 2026-12-08 with protocol 0.3 (D-116):
  - 45 `mask_handshake`: a session enabling 8, 9 and 10, drawing one MASK1 and one MASK2
    (9 alone and 9 with 10 are the sessions of 46–57);
  - 46 `mask1_basic`: MASK1 of width 13 (padding bits zero), in two `IMAGE_DATA`
    chunks, drawn with `DRAW_MASK`, then `FREE_IMAGE`;
  - 47 `mask1_padding_ignored`: the same mask with nonzero padding bits, decoded the
    same;
  - 48 `mask2_values`: MASK2 with all four values in one row, drawn in two colours;
  - 49 `mask_clip_layer`: `DRAW_MASK` with HAS_CLIP inside a STICKY `LAYER`, and a
    fractional `dest.x` (§9.9 rounding);
  - 50 `mask_feature_gates`: MASK2 with 9 but without 10; a violation;
  - 51 `mask_kinds`: `DRAW_MASK` of a pixel image, `DRAW_IMAGE` of a mask; violations;
  - 52 `mask_missing`: `DRAW_MASK` of an unknown and of a freed id; nothing drawn, a
    note, no problem;
  - 53 `mask_dest_invalid`: a `dest` size other than the mask's; `dest.x + dest.w` and
    `dest.y + dest.h` past the `fx` range; violations;
  - 54 `mask_incomplete`: `DRAW_MASK` before the last `IMAGE_DATA`; a violation;
  - 55 `mask_sizes`: the largest MASK1 and MASK2 `data_size` (declared, not sent) and
    mismatching `data_size` values, computed without overflow;
  - 56 `mask_cache`: masks and pixel images filling `image_cache` exactly, then one
    more refused with `CACHE_OVERFLOW` and its `DRAW_MASK` drawing nothing;
  - 57 `mask_document_cost`: a document whose `cost` includes `DRAW_MASK` objects, and
    the overflow case;
  - 58 `mask_without_feature`: MASK1 and `DRAW_MASK` without MASKS; violations.
- Rendering references (Python reference client, not wire vectors): vectors 45–49 over
  a known background; MASK1 exact; MASK2 equal to the reference formula (§9.9); drawing
  in 16-row bands identical to drawing whole.

### 0.x-S: scroll position (feature 8)

**Status: accepted 2026-12-08 (protocol 0.2, D-115).** Known limitation: the server
always sends x = 0, and documents are clamped to the viewport width, so a fragment
target beyond the right edge is not reached (D-115). Results:
- Vectors 39–44 (handshake, INITIAL, FRAGMENT, invalid frames, clamping, a client
  without feature 8) decode identically in the Python reference and libsplitweb; every
  preamble vector moved to 0.2.
- `sw_test` 101 906 checks, 0 failures, with GCC, Clang, ASan/UBSan and a big-endian
  (s390x) build; differential test 5 829 streams equal; OpenWatcom builds and the memory
  workloads pass.
- Server tests (40), among them `test_scroll`: on the synthetic server and on Chromium
  with the fixture `anchors.html` (id, `a[name]`, an element without a box, a
  percent-encoded id, clamping at the end), and a client without feature 8, which gets a
  new document as before.
- Pentium 233, one job of the script NF: INITIAL, FRAGMENT, Back and Forward between
  fragments, a missing target (address only), clamping, a typed fragment, and Reload,
  which loads the document again. `docs/BENCHMARKS.md`, "Scroll position on hardware".

Scope:
- `PROTOCOL.md`: the minor incremented, feature 8 no longer marked "not implemented".
- libsplitweb: decoding and validation of `SCROLL_TO`.
- Python reference client: INITIAL, FRAGMENT, URL_ONLY and clamping.
- Browsing server:
  - INITIAL when a loaded URL has a fragment whose target exists;
  - FRAGMENT for same-document fragment navigation instead of a new document (D-094);
  - only when feature 8 is enabled.
- Win32 client: lists feature 8 and applies the position through its existing scroll
  path.

Acceptance:
- Vectors 39–44 decode identically in the Python reference and libsplitweb.
- `sw_test` passes, including the malformed `SCROLL_TO` cases, under ASan/UBSan on the
  host.
- A client without feature 8 receives no `SCROLL_TO`.
- On the fixture pages, a `#fragment` URL opens at its target, clamped at the end of the
  document. A link to another fragment of the document shown scrolls without a new
  document.
- One short Pentium 233 job with a fragment script, under the storage restrictions.

### 0.x-M: compact masks (features 9 and 10)

Split into three checkpoints, each authorized and reviewed separately. Since 0.x-M2 the
Win32 client lists features 9 and 10 where its display can draw them (D-117); until
0.x-M3 the servers do not enable them (`PROTOCOL.md` §5.9: a peer lists a feature only
if it implements it).

#### 0.x-M1: protocol, vectors, Python reference and libsplitweb

**Status: implemented 2026-12-08 as protocol 0.3 (D-116), host only; accepted 2026-12-08.**
Results:
- Vectors 45–58 decode identically in the Python reference and libsplitweb (decoder
  and session modes); the earlier vectors changed only in their version text.
- Python reference: 68 tests, among them the rendering references (vectors 45–49 over a
  known background; MASK1 exact, MASK2 equal to `R`, clip with a fractional `dest.x`,
  bands of 1, 3 and 16 rows and tiles equal to drawing whole).
- `sw_test` 143 698 checks, 0 failures, with GCC, Clang, ASan/UBSan and the big-endian
  (s390x) build; new mask tests: formats and sizes, coverage values, `R` for every
  input, compact storage and accounting (vector 56 and an image cache filled exactly),
  `SW_REC_MASK` records, hit testing, and strict-mode stops for each violation.
- Differential test: 8 643 streams equal, decoder and session modes (the fuzz header's
  all-features setting now includes 8–10, so mask seeds are decoded with masks
  enabled); libFuzzer 366 822 runs over the seeds without a finding.
- OpenWatcom builds (32- and 16-bit), the memory workloads, the Win32 client's build,
  `make check` and fixtures; 40 server tests; a synthetic `check.py` session with 0
  problems; a 0.4 emulation refuses the 0.3 checker with both versions named.
- No production component lists or enables features 9 and 10.

Scope:
- `PROTOCOL.md`: the minor incremented (0.3), features 9 and 10 no longer marked "not
  implemented"; `DRAW_MASK` without MASKS is an ordinary feature violation.
- Vectors 45–58; every preamble vector moves to 0.3.
- Python reference: decoding and checking of MASK1/MASK2 resources and `DRAW_MASK`
  (kinds, feature gates, dependencies, sizes, completeness, missing masks, cache and
  document cost), and the reference renderer of §9.9 with exact `R`.
- libsplitweb: the same checks; mask resources in the image table at their compact
  size, sharing the image-cost budget; `DRAW_MASK` records in the display tree;
  portable helpers for reading coverage and computing `R`.

Acceptance:
- Vectors 45–58 decode identically in both decoders; the existing vectors keep their
  results apart from the version.
- Rendering references (Python): MASK1 exact; MASK2 equal to the reference formula;
  drawing in 16-row bands identical to drawing whole; zero coverage leaves the
  destination unchanged.
- `sw_test` under GCC, Clang and ASan/UBSan, the big-endian build and the differential
  test pass; mask payloads are among the fuzz seeds.
- Storage: masks are charged their compact `image_cost`; vector 56 fills `image_cache`
  exactly.
- Host only; no hardware run.

#### 0.x-M2: Win32 rendering and display-dependent negotiation

**Status: accepted and closed 2026-12-09 (D-117).** Host validation and physical
validation on the Pentium 233 at 24 and 16 bits and at 256 colours (TM, TR and TP,
`docs/BENCHMARKS.md`) are sufficient, subject to the limitations below. Protocol
unchanged (0.3).

Closure summary:
- Validation scope: host tests against reference pixels (GDI mock, ASan/UBSan) and
  physical runs at 24, 16 and 8 bits per pixel. The compares of the physical runs were
  against the real screen at 24 bits (read-back available) and against the test-mode
  shadow buffer at 16 bits and at 256 colours (at 256 colours on raw 8-bit indices).
- The renderer is accepted and kept unchanged: DIB band at 16, 24 and 32 bits,
  compatible-bitmap band with the palette ROP path at 256 colours.
- The 16-bit regression of ordinary rendering stays accepted as a known, temporary
  limitation (D-117, amendment).
- The 8-bit scrolling observation of TP (+24 %, 47.2 against 37.9 ms, single sample,
  cause not investigated) is a data point for the deferred 2.5d performance
  investigation.
- Remaining limitations: no mask negotiation over the network (no server enables masks
  before 0.x-M3; the `HELLO` feature list was exercised on hardware only through local
  fixtures, with no `HELLO` exchanged offering masks); end-to-end session reconnection
  after a display change (needs 0.x-M3); a real display-mode change during a session
  (`WM_DISPLAYCHANGE` only simulated by `mask display`); Windows 95 and the physical
  486; the 16-bit colour difference between the DIB engine and the driver (not
  observable without screen read-back).
- Manual package: it holds the physically validated executable (client 0.3-M2,
  SHA-256 prefix `d4fcd3af`, until checkpoint B; since then client 0.3-B, SHA-256 prefix
  `e2203550`, validated on hardware 2026-12-09), copied from the hardware job record. It needs a protocol
  0.3 server (the current browsing and synthetic servers); servers of protocol 0.2 or
  older refuse it, and it refuses them. Host check 2026-12-09: the synthetic server
  given a `HELLO` offering features 2, 3, 7, 8, 9 and 10 enabled 2, 3, 7 and 8 only, and
  the session decoded with 0 problems in the reference checker.
- This closure is separate from the 2.5e manual palette acceptance, which stays pending.

Implemented (`docs/clients/win32.md`, "Coverage masks"):
- a DIB-section band in the display's own format (5-5-5, 5-6-5, 24-bit BGR, 32-bit
  BGRX, detected from probe pixels), MASK1 and MASK2 composed into it in software:
  coverage 0 untouched, full coverage the pixel of the client's own fill, partial
  coverage `q_ref` exactly;
- at 256 colours with the identity palette, MASK1 by `StretchDIBits` with ROP
  `0xE20746` and a `PALETTEINDEX` brush; MASK2 not listed;
- features 9 and 10 in `HELLO` by display; `WM_DISPLAYCHANGE` remakes the drawing state
  and reconnects a session whose mask features can no longer be drawn;
- test mode: `mask`, `mask verify`, `mask selftest`, `mask on|off`, `mask mark`,
  `mask expect`, `mask force`, `mask display` (in-memory checks only).

Host validation, 2026-12-09:
- `test_maskpx`, 3 306 checks: the portable composition against independent
  references (level definitions, libsplitweb's `sw_mask_mix` and `sw_mask_value`),
  every colour value against every destination level of the four formats, rows at
  every start column and length with exact-size buffers under ASan/UBSan.
- `test_mask`, 1 395 checks: `mask.c` against a GDI mock and reference pixels drawn by
  `refclient/splitweb/masks.py` in each format's levels. Fourteen masks, overlapping,
  clipped and past every edge, drawn in eleven band and tile sizes: identical to the
  reference, with nothing outside the painted area changed. Also: detection for seven
  display kinds and with DIB sections refused, the features listed, inks equal to the
  fill under truncating and rounding fills, rules 1–3 pixel by pixel with a rounding
  display driver and without `GdiFlush`, the palette band (MASK1 indices, MASK2 not
  drawn, brushes made again after a palette change), masks not held, display changes,
  balanced GDI objects and DCs.
- Both run in `make hosttest` (GCC and Clang, ASan/UBSan). Mutations of the code under
  test (row and column addressing, the palette slice, rounding, the 5-5-5 bit 15, the
  band stride, a leaked bitmap, brush caching, an ink not read back, caps without the
  identity palette, MASK2 on a 1-bit renderer) are each caught.
- `make check`: the executable imports and its instructions (486 and 387 only).
- S10 (`scene.invalid/masks`) decodes with no problem in the Python reference with
  features 2, 3, 9 and 10, and in a libsplitweb session (`sw_mem`) with nothing live
  after release.

Physical validation, 2026-12-09 (each job approved separately, one short Pentium 233 job
at a time, log only, about 0.4 MB copied). TM is done at 24, 16 and 8 bits (256 colours), TR at
24 and 16 bits, TP at 256 colours (2026-12-09):
- **TM** (`TM.TXT`, S01 and S10): `mask selftest`, `mask verify` at several scroll and
  pan positions, paint time with and without masks, a document without masks, the
  `WM_DISPLAYCHANGE` path, open/release cycles. Done at 24 bits, 16 bits and 256 colours
  (at 256 colours MASK1 only; MASK2 is not offered there).
- **TR** (`TR.TXT`, S01–S06, S08, S09): the ordinary-rendering regression with the DIB
  band, at 16 bits in particular, compared with the 2.5e record. Done at 24 and 16 bits.
  At 16 bits an ordinary full repaint costs 46 % more than in 2.5e (82.1 against
  56.1 ms), of the order of the DIB band's transfer to the screen (31.7 ms per
  viewport); see `docs/BENCHMARKS.md`. Accepted on 2026-12-09 as a known, temporary
  limitation of D-117 (amendment): no adaptive buffer selection and no renderer change
  for now; the optimization is deferred to the mask workload characterization (0.x-M3).
- **TP** (`TP.TXT`, the 2.5e palette regression script): done at 256 colours; every
  check has the same outcome as in the 2.5e final run.
- Not tested (remaining limitations at closure): reconnection end to end (no server
  enables masks before 0.x-M3); a real mode change during a session; Windows 95 and the
  486.

Prerequisite and **mandatory consideration**: display-format changes during an active
session (2.5e, "Known limitation"). The features a client lists depend on its display
(§5.9, `docs/clients/win32.md`), and `PROTOCOL.md` §6.5 binds it to them for the whole
session. 0.x-M2 therefore does the following (implemented and accepted 2026-12-09):
- detect a change of depth, format or palette (`WM_DISPLAYCHANGE`, palette messages);
- recreate its band, palette and colour caches;
- keep honouring every enabled feature with another drawing path, or end the session
  and reconnect so that `HELLO` lists what the new display supports;
- never reduce MASK2 to two levels or draw outside §9.9.5 in the meantime.

Scope: drawing as in `docs/clients/win32.md`, "Coverage masks"; the features it lists,
by display.

Acceptance, validated in memory in test mode as in the study:
- 0 changed pixels at zero coverage;
- solid-fill equality at full coverage;
- MASK2 within one level of the display's quantization per component;
- a display change during a session handled as above.

Checked at 16 bits (5-6-5) and at 24 or 32 bits, and at 8 bits with the 2.5e palette.
Drawing cost per band in the class the study measured.

#### 0.x-M3: server integration and physical validation

**Status: not authorized.**

Scope:
- extraction of single-colour content as masks (`MASK_STUDY.md`), coverage measured
  from the browser's rendering;
- its threshold and choice of resource as server policy (§9.9.7);
- fallback to pixel images when the features are not enabled.

Acceptance:
- With masks enabled, on the 3.3 fixture and the reference math pages, against the 3.3
  baseline: wire size, `image_cache` use, formulas left blank by the budget, visual
  comparison (`server/tests/compare.py`). Without masks, output is unchanged.
- **Hardware.** One short Pentium 233 job per display depth used, each only after the
  operator sets the mode and confirms, plus T1, N1 and ND regressions.

**Mask workload characterization (recorded, not started; needs authorization).** Decided
on 2026-12-09 with the acceptance of the 16-bit regression of D-117 (amendment): there is
not yet evidence on how masks are distributed in real documents, so no adaptive
compatible-bitmap/DIB buffer selection is implemented. The study needs mask extraction on
the server, so it follows or is part of 0.x-M3. It also feeds the rendering optimization
of 2.5d.
- *Sample:* diverse common public websites: news, search engines, encyclopedias,
  development platforms, e-commerce, forums, institutional websites, blogs, scientific
  content. Existing reference sites and the corpus in `docs/BENCHMARKS.md` and
  `docs/m2/PHASE3_PLAN.md` are reused where appropriate, avoiding a bias towards
  mask-heavy mathematical content.
- *Collected:*
  - share of documents containing masks;
  - share of viewports and drawing bands intersecting masks, at representative scroll
    positions;
  - number, dimensions, types (MASK1, MASK2; glyph, effect, math) and spatial
    distribution of masks;
  - mask coverage relative to the viewport area;
  - mask resource reuse;
  - wire traffic and decoded resource memory, against the equivalent bitmap
    representations;
  - estimated benefit of document-level and band-level buffer selection.
- *Method:* several viewport and band sizes are evaluated by server-side display-list
  analysis first, before any physical benchmark. Recorded for reproducibility: URLs,
  capture conditions (date, server version, Chromium version, colour scheme), viewport
  dimensions, extraction settings and unsuccessful captures.
- *Recorded variables of the physical benchmarks:* graphics hardware, display driver and
  its acceleration setting, and display depth (the investigation is described under 2.5d,
  "Display driver acceleration").
- *Use:* the findings select representative physical benchmark workloads to evaluate
  (1) the current DIB renderer, (2) document-level compatible-bitmap/DIB selection,
  (3) band-level selection, (4) alternative approaches only if the measurements justify
  them. The evaluation accounts for implementation complexity, additional memory, GDI
  operations, colour consistency (DIB engine against driver levels at 16 bits, D-117),
  scrolling behaviour and end-to-end rendering latency.

### 3.4: mathematical rendering (after 0.x-M3)

The hybrid representation of `docs/m2/PHASE3_PLAN.md` §4.3:
- native `TEXT` where the client has the characters;
- `RECT` for rules;
- reusable masks for glyphs;
- a whole-expression mask or bitmap where decomposition does not pay.

It is defined in detail when it is authorized. Input recorded from the 2.5e manual tests
(`docs/m2/PHASE3_PLAN.md` §5.7):
- the KaTeX image-budget exhaustion;
- resources granted per expression (no partial expressions);
- the remaining special-character positioning defects;
- whether the budget explains the defects near the top of the KaTeX page.

Acceptance:
- On the 3.3 fixture, the Wikipedia MathML pages and the vitalik article: no `?` in
  formulas, and no formula left blank by the budget.
- Wire size and cache use against 0.x-M3.
- A visual comparison with Chromium.
- One short hardware job.

## Pre-release corrections and protocol 0.4 (checkpoints A to E)

**Status: approved 2026-12-09 (D-118 to D-120); checkpoint contents revised by D-121.** A and B are
accepted (D-122, D-123). C1 (the 0.4 specification) is accepted; C2 is next. B to E are authorized in that order, each stopped for
review. The public binary release is postponed until A to D are complete
and physically validated. 0.x-M2 stays accepted; 0.x-M3 (server mask extraction) is not
started. The findings are in `BENCHMARKS.md` ("Manual browsing triage, client 0.3-M2,
2026-12-09"); the item numbers P1 to P9 are those of the backlog entry of that name.

### A: server correctness and responsiveness (P1 to P4)

- **P1, font mapping.** Computed-style reads are separated from font-mapping writes; the
  mapping semantics are unchanged, including inherited styles. Regression tests; validated
  on the NVIDIA page and the existing workloads. Committed (09c1646).
- **P2, deadlines, cancellation, observability.** Bounded waits for in-page operations and
  an overall navigation deadline. STOP and a later navigation abandon stalled processing,
  not only network connections. Cancelled work never publishes a document. The start and
  completion of expensive stages are logged. Session isolation, the Chromium sandbox and
  the network guard are preserved. Committed (ecf9aee).
- **P3, capture consistency.** Relevant layout changes between the layout snapshot and the
  bitmap captures are detected; at most one bounded recapture; no unbounded retries and no
  inconsistent document published silently.
- **P4, HTTP diagnostics.** The main document's status and redirect chain are logged.
  Upstream HTTP responses are distinguished from network failures and internal server
  errors. An HTTP 200 is not by itself evidence of page content.

P3 (6e1d1cb) and P4 (f58cc26) are committed. Acceptance: host validation; each correction
committed separately. Results: `BENCHMARKS.md`, "Checkpoint A".

### B: client corrections only

- **P5.** The window title is set after the effective-URL update.
- **Transport indicator.** The "DEVELOPMENT PLAINTEXT" title prefix is replaced by a
  persistent, clear unencrypted-transport indicator in the status area, independent of
  transient loading messages. Upstream HTTPS must not be mistaken for an encrypted Splitweb
  transport.
- **P9.** The mask-capability log line is written at startup.

The adaptive memory budget is no longer part of B; it moved to C (D-121).

Acceptance: host validation of the client; the existing client checks unchanged.

Status: accepted 2026-12-09. Implemented in 64c3674 (client 0.3-B, D-123), host validation passed; the hardware
script `NT.TXT` passed on the Pentium MMX 233 (24-bit display). Results: `BENCHMARKS.md`, "Checkpoint B".

### C: protocol 0.4, compression, two-level cache and memory budget

Status: C1 (specification) accepted 2026-12-09. Protocol 0.4 is frozen in `PROTOCOL.md`
(D-124 to D-129, accepted with refinements). Policy and the C2 plan are in `docs/IMAGES.md`;
`docs/c1/PROTOCOL-0.4-CANDIDATE.md` is historical. C2 (implementation, phases C2a to C2k,
`IMAGES.md` §10) is in progress. C2a (the 0.4 vectors and the Python reference) and C2b
(libsplitweb wire decoding and session checks, without image decoding) are implemented and
passed host validation (C2b accepted, with the D-131 corrections implemented). C2c (vendored
zlib and libjpeg subsets in `third_party/`, not yet linked) is accepted. The C2d plan (codec
integration, `docs/c2/C2D-CODEC-INTEGRATION.md`, D-133) is implemented and formally accepted
(2026-12-09). The JPEG tolerance for subsampled images is outstanding until the C2g
real-photograph study. C2e's plan (`docs/c2/C2E-IMAGE-STORE.md`) and D-134 were
accepted (2026-12-09, with E3 and E7 refined). C2e is implemented in libsplitweb (e1-e5: the
L1 cache of decoded copies, the paint API, the retry rule and reports, the host paint
harness) and formally accepted (2026-12-09, final correction `936f0d8`). C2f, the Win32
client integration of protocol 0.4 (image store, decoded copies, DEFLATE and JPEG decoding,
memory profiles and image budget, paint pre-pass, report queue, placeholders, codec notices,
client version 0.4-A; plan `docs/c2/C2F-WIN32-INTEGRATION.md`, D-135, D-136), is complete and
formally accepted 2026-12-10 (f1 `0d80889` with fix `1fe1e88`, f2 `6edcea9`, f3 `28d5523`,
f4 `26c2b9f`, f5 `39647b0`, f6 `c6b7296`; review corrections `d152607`, `e8f6b95`, `8f5b26d`,
`75066fc`). Its validation is host-only (2026-12-10): `make check` and `make fixturecheck`
pass, including the combined memory-pressure test; none of it is a Windows 98 measurement.
Physical validation of the 0.4 client continues in checkpoint D (physical-jobs policy,
`docs/d/D-READINESS.md` §1.1; D1 ran the browsing server with the 0.4 client on the P233 with
local test pages, `docs/d/D1-BASELINE.md`); still pending: runs
on the Pentium MMX 233 (TI, T1, TR scripts), About box notices, decode timings against
`ping_interval`, `HeapAlloc` of large blocks on Windows 98, the O and V values, 8-bpp palette
coverage, and the pending measurements of private-heap retention across reconnects, real
`HeapAlloc` per-block overhead and fragmentation, `dwAvailPhys` reporting on Windows 98 and
GDI resource use. Windows 95 and 486 remain untested.

Version state: since C2g g3/g4 the production server, the synthetic server and the network
scripts speak protocol 0.4; the frozen 0.3 copies (`refclient/v03`, `protocol/vectors-0.3`,
`libsplitweb/v03`, `client-win32/tests_v03`) were removed in C2g g5. The repository
implements 0.4 only. The manual package remains the physically validated 0.3-B
package (client 0.3-B, protocol 0.3); there is no public 0.4 binary release, which follows
checkpoint E (D-118 gate). Next: C2g (server 0.4 migration, network integration, real-photograph
JPEG study, `IMAGES.md` §11): plan accepted 2026-12-10 (`docs/c2/C2G-SERVER-MIGRATION.md`);
g1–g5 accepted; g6 (JPEG fidelity study on photographs, `docs/c2/C2G-JPEG-STUDY.md`) run on the
host 2026-12-11, accepted (criteria provisional); g7 (documentation and status, including the
editorial id-reuse correction U4) done 2026-12-11; C2g is complete and accepted. C2h (placeholder
diagnostics and tests, D-143, D-144) complete and accepted 2026-12-11. A separate "JPEG fidelity
normative review" checkpoint follows C2h, before any release decision (closed by D-145,
2026-12-11: `PROTOCOL.md` §4.6.4 sets no numerical bounds; the g6 criteria are an experimental reference). The production client target is Win32 (Windows 95/98, 32-bit flat, 486/387); 16-bit builds are
historical portability evidence, not a supported target, and a DOS client would be a separate
line of work with no commitments made now. All components implement 0.4 (`PROTOCOL.md`, "0.4
implementation status").

Principles in D-120 and D-121; the wire format is specified at this checkpoint, in
`PROTOCOL.md` and `protocol/vectors/` before code.
- **Transport codecs.** JPEG baseline for suitable colour images, DEFLATE for lossless
  resources (masks, diagrams, icons, fidelity-sensitive images), RAW when compression gives
  no meaningful benefit. The protocol separates transport codec, encoded size, decoded size,
  pixel format and dimensions. Exact single-version policy, no 0.3 compatibility.
- **Libraries.** Mature existing C implementations with compatible licences, chosen and
  recorded in `THIRD_PARTY.md` at C, with OpenWatcom, portability, memory and 486/387 use
  verified. No codec is written from scratch and no extensive codec study comes first.
- **JPEG policy.** Practical browsing on constrained machines over maximum fidelity. Initial
  quality from the decoded size: up to 64 KiB, 85; 64 to 256 KiB, 70; 256 to 512 KiB, 50;
  512 KiB to 1 MiB, 30; above 1 MiB, 15 to 20. These are initial defaults, not established
  optima. Lossless is preferred where it fits the budget; masks are always lossless.
  Encoded sizes and ratios are recorded.
- **Two-level cache.** L2, the primary cache, holds encoded image resources; L1, a smaller
  bounded cache, holds decoded images for drawing. Decoding on demand for presentation,
  reuse while held, simple LRU eviction of L1 with the encoded form kept in L2, no repeated
  decoding in ordinary repaints and scrolling when L1 allows reuse. Renderer architecture,
  GDI, clipping, layering and palette behaviour preserved.
- **Memory budget.** Up to 30 % of the physical RAM recognized by the OS as the aggregate
  ceiling for both caches, subject to available memory and the client's other needs;
  initial configurable split up to 25 % encoded and up to 5 % decoded, starting values and
  not reservations; nothing allocated in full at start. Explicit accounting for encoded and
  decoded resources, decoder workspace, temporary allocations, documents, network buffers,
  rendering buffers and GDI resources; bounded peaks; manual limits and graceful allocation
  failure kept. The limits are advertised in `LIMITS`, with the encoded-cache capacity
  distinct from the maximum decoded image size. The existing memory profiles and the
  protocol's resource accounting are reconciled with the policy.
- **Placeholders.** An image that cannot be stored or decoded safely within the limits is
  never silently omitted: a visible placeholder carries "Image too large", "Image cache
  full", "Image unavailable" or "Image decoding failed"; client and server diagnostics
  distinguish these. Dimensions, layout, scrolling coordinates and links are kept; for very
  tall images the message is visible wherever the region is shown. An image may fit L2 and
  exceed the decoded limit; this is handled explicitly. No limit bypass, no temporary
  full-size bitmap outside the budget, no partial decoding. The motivating case is the G1
  infographic (964x6 472, 12 478 016 bytes as RGB555): displayed within safe limits or
  visibly explained.
- **Correctness and security.** Strict validation of dimensions, sizes, codec parameters,
  integer arithmetic and the resource lifecycle. Encoded resources are validated (structure
  and limits) before they become usable; deferred decoding does not defer validation.
  Decoder allocations and execution are bounded. Malformed, truncated and inconsistent
  resources are rejected safely, and malformed protocol data is distinguished from valid
  images that cannot be rendered because of local limits. Lossless decoding is exact; JPEG
  tolerances are documented.

### D: integration, host validation and preparation of physical tests

Plan stages (names only): D0 normative JPEG review (closed by D-145); D1 baseline, browsing-server
functional validation and minimal instrumentation; D2 elimination of redundant PAL8 mapping; D3 libjpeg-turbo
scalar as a build-time alternative to IJG 9f; D4 libjpeg-turbo MMX with CPU detection and ISA verification;
D5 decoder configuration comparison; D6 server greyscale selection and adaptive resizing; D7 network
measurements, codec selection and decode-cost-aware cache; D8 final integrated physical validation.
D0 is closed (D-145), D1 (`docs/d/D1-BASELINE.md`, editorial corrections done) and D-146 (placeholder
rendering physically verified on Pentium MMX 233 / Windows 98 Lite during D3 smoke validation) are
accepted; D2 (`docs/d/D2-PAL8-MAPPING.md`) was accepted on 2026-12-11 after P233 measurements.
D3 scalar integration (`docs/d/D3-LIBJPEG-TURBO.md`, D-148) is accepted, including its P233 physical
validation of 2026-12-11 (`docs/BENCHMARKS.md`).
D4 (`docs/d/D4-MMX.md`, D-149) is accepted (2026-12-12). `JPEG=turbo-mmx` selects
libjpeg-turbo's original-MMX decoder routines at run time (CPUID-gated, scalar fallback). On the
Pentium MMX 233 it decodes 2.16x faster than its forced-scalar mode over the 12 benchmark streams
(RGB555); MMX decoding inside the production client on hardware is not shown (both authorised smoke
jobs found too little available memory for any image budget; no further retry is authorised). No non-MMX processor has run it. D5 decoder evaluation and recommendation (`docs/d/D5-DECODER.md`, D-151 keep `-4r`, D-152) are **accepted (2026-12-12)**: `JPEG=turbo-mmx` single executable with runtime MMX / scalar fallback, accurate integer IDCT and non-fancy/merged upsampling (`s2`) by default, fast IDCT opt-in. In **D5.1** (2026-12-12, stopped for architectural review):
- Client decoder settings integration (`sw_session_params.jpeg_opts`, `[images]` `JpegIdct` /
  `JpegUpsampling` / `JpegMmx`, default `s2`) and the `JPEG=turbo-mmx` production build candidate
  passed bounded host validation (`fa03dba`); `JPEG=ijg` stays the default build until physical
  production-client verification completes under a separate authorisation.
- The single separately authorised P233 VCache reclamation experiment (`job 20261212-070956-083cd965`,
  `docs/d/D5-WIN9X-MEMORY.md` §11–§12) confirmed that Win98 VCache shrinks promptly under touched
  allocation pressure (7.73 MiB reclaimed at ~50 ms/MiB with 0 synchronous page-outs during grow),
  while also showing that holding `cpgFree = 0` triggers delayed background swap-backing
  (`cpgSwapfileInUse` up to 1,856 KiB) that `VMM\cPageOuts` does not report. D5.1 accepted (2026-12-12).
- In **D5.2** (2026-12-12, implemented and physically validated on P233; stopped for architectural
  review and final decoder-default authorization):
  - Strategy E RAM-dependent `κ(P)` memory budgeting (`κ=1.0` ≤ 32 MiB, linear to `κ=0.5` ≥ 63 MiB)
    and adaptive L1 pressure control (`L <= min(L_soft, A - U)`, immutable `LIMITS`, dynamic
    `ADVAPI32.DLL` advisor) implemented in `libsplitweb` (`128552a`) and `client-win32` (`dd38b7e`,
    `55f8eac`; D-153, `docs/d/D5-WIN9X-MEMORY.md` §13–§14), verified by synthetic traces
    (`test_memctrl` 231/0) and full host suites.
  - Six physical P233 production-client jobs (`JPEG=turbo-mmx`, `529,920 B`, `s2` default) passed
    with `RESULT: ok`, 0 heap/GDI live, and 30/30 decoded-buffer CRCs equal (`d1_verify.py`):
    confirmed actual production MMX execution (`6,704` MMX calls/JPEG, warm 600×450 PAL8 `129–134 ms`),
    forced scalar bit-for-bit equivalence (`JpegMmx=0`), optional fast IDCT (`s3`), advisor overhead
    `~0.20 ms`/sample, Strategy E `A = 19.05 MiB` vs Policy A `4.99–5.70 MiB`, and live bounded
    16 MiB pressure transitions `NORMAL → PRESSURED` (2 L1 soft evictions) `→ RECOVERING` across
    stabilized elevated swap (`docs/d/D5-DECODER.md` §8, `docs/BENCHMARKS.md`).
- **D5 closed (2026-12-12, D-154):** an independent review of D5.2 (`docs/d/D5-WIN9X-MEMORY.md` §15)
  corrected soft classification of workspace/PAL8-map memory failures under pressure (`4fa621e`),
  PerfStats start/stop pairing (`520e02b`) and a pre-existing instruction-check failure of the
  `JPEG=turbo` build (`42f7087`). `JPEG=turbo-mmx` became the default build (`f07d253`) without a
  new physical job; `JPEG=turbo` and `JPEG=ijg` remain alternatives. All production timings are
  from the P233 at 8 bpp (PAL8); direct-colour modes, non-MMX processors, Windows 95 and 16/32 MiB
  machines are physically untested.
Proposed next (not yet authorised): **D5.3 closed (2026-12-12, D-155):** phase-level attribution
and controlled 8 vs 16 bpp P233 comparison (`docs/d/D5.3-TIMING-ATTRIBUTION.md`, 24/24 runs ok,
~920 ms anomaly not reproduced; cold PAL8 search `~985 ms`, warm PAL8 conv `71–72 ms`, RGB555 conv
`51–52 ms`, MMX scan `50–56 ms`). **D5.4 implemented & P233-validated (2026-12-12, D-156; awaiting
review & independent licensing audit):** `libsplitweb/src/sw_pal8_inverse.c` (IJG License, selectively
reused from `libjpeg-turbo 3.2.1` `jquant2.c`) builds the exact `32 KiB` LUT eagerly in
`103.8–104.6 ms` once per session (`-4,096 B` heap vs lazy), cutting cold `img5` decode
`1,120.5 → 207.7 ms` (MMX) / `1,283.2 → 316.8 ms` (scalar) and warm `sw_conv_row` `71.7 → 42.7–44.6 ms`
across 24 paired P233 runs (`docs/d/D5.4-PAL8-INVESTIGATION.md` §7). Server-side LUT offloading and
approximate mapping stay deferred. Next: **D6** (greyscale selection, adaptive resizing), **D7**
(network, codec/quality policy, warm `PAL8`/`RGB555` conversion acceleration, L2/RAW pressure,
executable residency, Strategy E refinements), and **D8** (integrated physical validation). Client
INI reference: `docs/CLIENT-CONFIGURATION.md`. See `docs/d/D-READINESS.md`.
JPEG fidelity review: `docs/d/D-JPEG-FIDELITY-REVIEW.md`.

**Revised order after the D6 review (2026-12-12):** D7.1 → D6.1 (native display-format rendering) →
D6.2 (adaptive resizing and codec selection) → the rest of D7 → D8 → checkpoint E. D6 closed with D6.2
(2026-12-12).
**D7.1 implemented and P233-validated (2026-12-12, D-158; accepted):** the memory-pressure
controller no longer treats low free memory as pressure. A capacity target and qualified paging
evidence now drive `L_soft`, and sampling continues while nothing paints
(`docs/d/D7.1-MEMORY-CONTROLLER.md`). The 94 logged D6 escalations replay with 0 reductions. On the
P233, 17 jobs at 16 bpp showed no false step and unattended recovery after genuine swap growth.
**D6.1 implemented and P233-validated at 16, 24 and 8 bpp (2026-12-12, D-159, D-160; accepted and
closed):** on a verified native 5-6-5 display the client negotiates `RGB565`, removing GDI's
per-pixel 5-5-5 → 5-6-5 conversion. Cached repaint of stretched images 195–386 → 113–131 ms, memory
and cache accounting unchanged. An odd-column stretch behaviour of the display driver is
compensated only where a start-up test finds it (cause not established). RGB565 is in the
generated scene suite. At 24 bpp the RGB555 session stays: a native 24-bit source stretches only 1–4 %
faster and an RGB888 session costs 25–50 % more image memory; software stretching into transient
strips (about 1.7–1.9× faster than GDI there) is recorded as a D7 candidate, not implemented. The
refactored `blit_dib` is regression-tested at 8 bpp. 15 bpp is not offered by the P233 driver;
32 bpp is deferred to D8; Windows 95 and other drivers are not validated
(`docs/d/D6.1-NATIVE-RENDERING.md`). The D6.2 resizing policy stays conservative and
availability-oriented at 24 bpp.
**D6.2 implemented, host- and P233-validated at 8 and 16 bpp, independently reviewed (2026-12-12, D-161,
D-162; accepted and closed):**
the server reduces photographs (classified conservatively, SSIM_y ≥ 0.80) by 1.5–4× and draws them into
their original boxes, so that images the client could not hold are shown (availability) and decode,
decoded memory and server encoding cost less (performance). `--image-resize
{auto,off,availability,balanced,speed}`; `auto` is `balanced` for `RGB565` and availability-only
for `PAL8`/`RGB555`/`RGB888`, where a reduced image doubled the repaint on the P233 (PAL8 on a high-colour
display, the RGB555 fallback); an explicit `balanced` remains for PAL8 clients known to render indexed
colour efficiently. No protocol or client change (`docs/d/D6.2-ADAPTIVE-RESIZING.md`). Follow-up: a
cache-aware availability fit (the rest of D7); the image-heavy rejected-candidate workload as a D8
server-performance and concurrency case. Next: the rest of D7, then D8.
**E6 (RAW and mixed-codec workloads) closed (2026-12-13, `docs/d/D7-INVESTIGATION.md` §5):** 90 host runs of
RAW/DEFLATE/JPEG mixes over the 16/32/64 MiB profiles and RGB555/RGB565/PAL8 found no accounting or ownership
defect; the only refusals were `max_images` exhaustion. No RAW policy change; one permanent client-store test added.
**E5 (software stretch into transient strips) implemented and P233-validated at 24, 16 and 8 bpp (2026-12-13, D-167,
`docs/d/D7-INVESTIGATION.md` §7.10; consolidated review passed, D-169):** stretched RGB555 images, and PAL8 images
on 16 and 24 bpp bands, are built in software a few rows at a time with a clip-independent pixel-centre mapping and
drawn 1:1. Cached repaint is 1.60-2.23x faster at 16 bpp and 1.51-1.81x at 24 bpp; the image draw itself is 2.4-4.2x
faster. Native RGB565, 8 bpp PAL8, 1:1 draws, RGB888 and masks keep the GDI path, with no regression measured. The
workspace is 11,264 bytes, allocated at first use and released per session; on allocation failure GDI draws the whole
session. The E2 8 bpp `dibcheck` regression passed in the same session. No protocol, store, codec-threshold or
server-default change.
**D7 consolidated review (2026-12-13, `docs/d/D7-CLOSURE.md`, D-169; D7 accepted and closed by the operator (2026-12-13)):** no defect in production code; production defaults unchanged. The TR scene script's palette check now
follows the display class and passes at 8 bpp (`6ee7c29`). The 8 bpp replays built for another palette keep valid
timings and path selection but not colours; no measurement is withdrawn. The 11,264-byte stretch workspace lies
within the budget's fixed overhead term, so the negotiated limits are unchanged. All three client configurations, the
library suites, the vectors, the release-package checks, REUSE and a scoped ScanCode pass. **The prioritised D8 plan,
with gates M1-M7, coverage items C1-C6, acceptance criteria and the hardware the operator must provide, is
`docs/d/D7-CLOSURE.md` §8; it awaits approval and has not begun.**
**D7 accepted and closed (2026-12-13). D8 begun: plan, gates and criteria in `docs/d/D8-VALIDATION.md` (reconciled with
`docs/d/D7-CLOSURE.md` §8.2; Windows 95, 486DX, physical 16/32 MiB, other drivers and 15/32 bpp are conditional support
requirements, documented as limitations when not validated).** D8.1 initial stage (host and P233 at 8 bpp): long
byte-limited sessions through the real planner (18,000 documents, invariants held, pressure rule on 2,366), a
104-document P233 session against the live synthetic server and the five reference sites through the browsing server,
with the client's encoded total equal to the server's after all 206 documents and heap/GDI 0 at exit. Long-session
stability, integrated accounting, the pressure rule and the reference sites meet their criteria (accepted by the
operator). Repeated genuine pressure and recovery (G2) is inconclusive: the authorized bounded P233 campaign (≤ 32 MiB,
4 attempted cycles) gave 2 genuine swap-triggered cycles, both recovered unattended in 3–6 s with images restored;
the other two were absorbed by VCache without qualified evidence and correctly left the controller in `NORMAL`. With the
earlier cycle that makes 3 across two sessions; the decision is the operator's. Further physical validation is deferred
to real low-memory hardware (D8.4). Stopped for review before D8.2.
G2 accepted by the operator on the combined evidence (3 qualifying swap-triggered cycles across two sessions, all
recovered unattended; pageout-triggered pressure and allocator failure not exercised; low-memory validation stays
with D8.4). **D8.2 connection lifecycle (D-171):** a queued `FD_CLOSE` of a closed socket, delivered after
Windows 98 gave the next socket the same handle, terminated the new healthy connection (5 s later, or at once for a
reset): reproduced in the host model and on the P233 (6 of 6 new connections under the old rule). Each connection
attempt now registers its own message number, and a message counts only if number and handle are the current
attempt's; 50 of 50 P233 reuse cycles kept their connection, genuine closes, resets and pending data unchanged, E1
receive loop unchanged. Review: the first version's 64 numbers in strict rotation could collide after wraparound
(not reachable in production sequences, but not excluded by any documented guarantee); a slot's numbers are now reused
only after a retirement marker posted after cancellation comes back through the queue, which rests on documented
Winsock and message-queue order alone (host model: wraparound at 63–200 attempts and churn, 0 collisions; the strict
rotation collides from 64). Final checks: markers only for sources whose cancellation succeeded (an uncancelled
lookup keeps its slot until its own result, and blocks new lookups meanwhile); the host transport model fails on any
event loss and follows documented retrieval order (D-173), which supersedes one E1 model statement but no production
policy. D8.2 accepted and closed.
**D8.3 display compatibility: automated portion accepted and closed (2026-12-13).** Start-up detection of a display
with fewer than 256 colours or smaller than 640x480 (D-174): a warning and a persistent "Unsupported display" indicator,
never a refusal; the mode stays unsupported. The initial window is fitted to the desktop work area (D-175). Physical
rendering and geometry passed on the P233 at 800x600 and 640x480, 8 and 16 bpp (TC, TL, TR, TM, the reference pages;
`docs/d/D8-VALIDATION.md` §7). **Not passed:** the physical 16-colour check, the start-up warning box outside test mode,
and every manual visual and usability check. They are deferred to one consolidated operator campaign in D8.7 (D-176).
C2 (other drivers, 15/32 bpp) moves to D8.4.
**D8.4 legacy hardware and operating systems: re-planned (D-177), not begun** (`docs/d/D8-VALIDATION.md` §8). Order by
available hardware: (1) the Pentium III 933 with Windows 98, a small compatibility and regression matrix (second
platform, other graphics driver, native destination-band detection, indexed and direct colour, 15 and 32 bpp where
offered, software-stretch eligibility and fallback, lifecycle, reference pages; no repeat of the P233 performance
campaign, no P3 optimisation), prepared and waiting for the operator's go-ahead and the runner arrangement; (2) the P233
with 32 and 16 MiB, physical modules preferred, an OS-limited configuration only by operator decision and labelled as
such; (3) Windows 95, 486DX and non-MMX recorded as unvalidated: static import and instruction checks and forced-scalar
evidence only, a combined 486 / Windows 95 / 16 MiB campaign deferred and not a prerequisite for the initial release.
The release documentation distinguishes physically validated, OS-limited physical, forced-scalar, static-check,
intended-target and untested configurations and claims no verified support for Windows 95 or the 486. The instruction-set
baseline is not raised.
**D8.4 P3 933, first display mode (2026-12-14): 1280x1024 at 32 bpp, Windows 98 SE, met** (`docs/d/D8-VALIDATION.md`
§8.2.2): nine jobs, all RESULT ok with heap and GDI 0 at exit; 32-bit BGRX band detected, rendering and masks correct,
software stretch correctly not used (GDI), 5 of 5 reference pages with the client's and planner's accounting equal,
10 of 10 lifecycle cycles. Other display modes of the P3 (15 and 8 bpp, others) wait for the operator; the reduced-RAM
P233 stage follows the P3 review.
**D8.4 P3 933, second display mode (2026-12-14): 1280x1024 at 16 bpp, measured 5-6-5, met** (`docs/d/D8-VALIDATION.md`
§8.2.3): native 5-6-5 path verified (driver needs the odd-column workaround), software stretch eligible and exercised,
strips equal to GDI on the compared pixels with a negative control, 5 of 5 reference pages, accounting equal. The
driver offers no 15 bpp mode.
**D8.4 P3 933, third display mode (2026-12-14): 1280x1024 at 8 bpp, indexed palette device, met** (`docs/d/D8-VALIDATION.md`
§8.2.4): PAL8 with the verified identity palette (256 of 256 exact), `TP` palette checks with 0 stale indices, PAL8 pixel
check `TB8` 1,672 cases with 0 wrong and a negative control (equal to the P233 record), GDI path (software stretch
correctly absent), 5 of 5 reference pages with accounting equal, 10 of 10 lifecycle cycles.
**D8.4 P3 933 stage closed (2026-12-14, D-178, `docs/d/D8-VALIDATION.md` §8.2.5):** the driver offers 8, 16 and 32 bpp
only, all met; 15 and 24 bpp are recorded as unavailable on this driver (not failed); the strip-workspace accounting
question is resolved (column map of the wider band). **Next: reduced-RAM P233 (§8.3), proposed:** physical 32 MiB first, in one
operator intervention; 16 MiB is exploratory only, separately approved, and not a release criterion. Waits for the
operator to install the module and confirm that Windows has booted.
**D8.4 P233 with 32 MiB physical RAM (2026-12-14, `docs/d/D8-VALIDATION.md` §8.3.1): full browsing functionality with a
reduced image budget, at the operator's 800x600 8 bpp mode.** Ten jobs, all RESULT ok with heap and GDI 0: negotiated
budget 6.2 to 7.0 MiB (Strategy E, cache-aware; the raw-availability rule would give 0), DEFLATE and JPEG offered, G3
holding (5 of 5 reference pages, 24 of 24 synthetic documents twice), no memory failure, designed placeholders only,
median paint equal to 64 MiB, cleanup confirmed by `MEMDIAG` (12 page-outs in the stage). The optional pressure test
(R7) was not run (it needs separate approval); one paint of 818 ms is unexplained; the 16 MiB decision is deferred.
**D8.4 accepted and closed (2026-12-14, D-181, `docs/d/D8-VALIDATION.md` §8.3.12, §8.5).** The P233 at 32 MiB physical,
800x600, at 8, 16 and 24 bpp: functional browsing with images, Strategy E budgets of 6.2 to 9.7 MB where the raw rule
gives 0, G3 on every document, correct rendering paths (5-6-5 and 24-bit BGR bands, software stretch with workspace
accounted outside the image budget), cache eviction and clean exits. Bounded pressure (R7) showed one NORMAL to PRESSURED
to NORMAL cycle at 8 bpp; severe-pressure states remain unshown. Compares are screen compares only at 24 bpp (P233) and
32 bpp (P3); at 8 and 16 bpp they are shadow compares. 16 MiB is deferred and physically unvalidated, not failed;
Windows 95, the 486 and non-MMX CPUs are static-check or intended targets only, not release blockers. No production
policy changed. **D8.5 accepted and closed (2026-12-14, D-182):** on the host, four concurrent sessions with different
limits are isolated (exact equivalence with isolated runs), the fifth is refused, every session's Chromium ends, and the
contained aggregate peak stays within the 2 GiB test ceiling (1401 MiB one burst, 1731 MiB over three bursts). Chromium
leaves a memory-limited systemd scope on its own; tests contain it, and deployments are cautioned (`docs/RUNNING.md`
§5.8). The server keeps freed memory after sessions end. A diagnostic run found no session state left reachable;
long-term boundedness and the session reference cycles go to D8.7, with five resource criteria (`docs/d/D8-VALIDATION.md`
§9.12). **D8.6 accepted and closed (2026-12-14, D-184): keep.** C6 found no placeholder at the supported profiles
(D-183). C3 (72 P233 jobs at 1024x768, 24 and 16 bpp) found that the software stretch cut the balanced repaint penalty
to 1.1-1.2x (parity for RGB555 on a 24-bit band) with large memory and decode savings, but the RGB555 and PAL8
representations still fail the repaint criterion in a rendering condition the server cannot distinguish. `auto` stays
balanced for RGB565 and availability for RGB555, PAL8 and RGB888; cache policy and fit prediction unchanged
(`docs/d/D8-VALIDATION.md` §10.8). D8.7 plan approved (§11 there, D-185); stage D (session ownership review) closed with no correction (§11.8, D-186);
stage C harness prepared (§11.9); C1 stopped preventively after 8 of 30 bursts, incomplete (§11.10); C2 (at most 8 bursts, D-187)
stopped after 5: growth mostly allocator-retained memory and delayed cyclic garbage, no surviving session object; closure
with documented limitations accepted, C closed (D-188); B (client long session, P233) accepted with limitations (§11.12,
§11.13, D-189); A (G10 and the manual display checks) prepared (§11.14); A1 run: G10 not accepted, four server defects found, D8.8 and
release on hold (§11.15, D-190); classifications accepted, corrections C1 to C4 and the X3 repair implemented and
checked on the host, G10 still open, page interaction made a first-release milestone (D9, below) (§11.16, D-191);
C1 to C4 accepted provisionally on host results, R1 corrected by per-bitmap owner verification with capture
scripts in an isolated world, A1 addresses rechecked (§11.17, D-192); accepted on host evidence, physical validation
pending until D9 is complete (§11.18, D-193). After D9, G10 browsing accepted with limitations (2026-12-18, §11.19, D-208); the
manual display checks remain; the D8.8 plan is prepared and awaits approval (§11.20).
**D8.7 human exploratory validation (D-172): a mandatory pre-release acceptance gate (G10).** The operator browses
freely with the physical client, the production client and server at release defaults, without a prescribed site list;
evidence is recorded with bounded logging, confirmed defects become regression tests, and findings are classified as
release-blocking, non-blocking, architectural limitations, unsupported website capabilities or post-release
improvements. Human acceptance is required. It follows the technical stages, precedes D8 closure, may include the final
soak, and waits for the operator. The final checks become D8.8.
**D8 validation plan additions (from E5 and the display requirements, D-168, D-169):**
- Display support classes (README, "Display requirements"):
  - intended: a functional driver with at least 256 colours (8, 15, 16, 24 or 32 bpp), 640x480 or more;
  - physically validated: 8, 16 and 24 bpp at 1024x768 on the P233, Windows 98 Lite and its driver;
  - untested: the rest of the intended scope (15 and 32 bpp, other drivers, other resolutions, Windows 95/ME, 486);
  - unsupported: the Windows Standard VGA driver in 16-colour mode, any display below 256 colours, resolutions below
    640x480.
- Determine the minimum supported resolution through usability and rendering validation; lower resolutions are not
  assumed to work.
- Evaluate whether unsupported display modes can be detected reliably and reported by a clear start-up message instead
  of drawn incorrectly. No display compatibility path was added in E5.
- Reassess the resizing policy: explicitly selected `balanced` now costs 1.23x (16 bpp) and 1.02x (24 bpp) of
  `availability` on cached repaint, instead of 2.13x and 1.44x. D6.2's automatic defaults are unchanged. Done in D8.6
  (C3, D-184): defaults kept.
- Software stretching on a 486, Windows 95 and other drivers.
- For checkpoint F, the visual reference material kept locally and one prerequisite: the 8 bpp `shot`/`wshot` readback
  is not a faithful capture.
**Rest of D7, in progress (2026-12-12/13; `docs/d/D7-INVESTIGATION.md`):** E3 closed (codec thresholds
unchanged). E2 accepted (D-163): the D6.1 diagnostic workspace is committed only while
`dibcheck`/`dibmap` run, giving 252 KiB less process commit and a 258 KB smaller image on the P233
(physical residency not measurable on Windows 98). Two latent instruction-verifier defects were
corrected: switch tables placed before their jump, and the sweep entering a module desynchronised.
A production/diagnostic build split was measured for feasibility only; one executable is kept (E2
and the corrections accepted). 1a (D-164): the script engine's storage, the log buffer
and the remaining D6.1 sources are committed on use, so the image falls to 741,376 bytes and an
ordinary session commits 2,152 KiB at start instead of 2,308 on the P233 (1a accepted). E1, accepted
(D-165): ending a receive slice after a short read instead of a confirmatory `recv` was measured
on the P233 (6 paired jobs, CRCs and bytes equal, no stall): it saves 11.6 ms per 259 KB page (about
3 % of the load's handler time) with no measurable end-to-end gain, so the existing loop is kept; the
slice is now a host-tested portable function and the variant stays a test-script experiment. E4,
accepted (D-166): `turbo` and `turbo-mmx` no longer link libjpeg-turbo's 12-bit, 16-bit and lossless
modules; a project-owned unit makes the 19 initialisers the dispatcher still names fail with
`JERR_NOT_COMPILED`, and the vendored sources are unchanged. Output and rejections are unchanged; the
executable and its image are 110,592 bytes smaller (image 741,376 → 630,784) and the process commits
108 KiB less as Windows 98 counts it (physical residency not measured).

Engineering priorities and consolidated processor/MMX/performance/benchmarking strategy:
`docs/d/D-READINESS.md` §6 (summary: responsiveness, speed and low memory first; 486DX/x87
minimum compatibility baseline preserved; primary targets Pentium through Pentium II/Celeron
and AMD K6/K6-2/K6-III including Plus variants; optional original MMX with scalar fallback;
indicative P233 latency references are flexible engineering targets; direct static open-source
library integration preferred before custom code).

Integration across the specification, libsplitweb, the Python reference, the synthetic and
browsing servers, the Win32 client, the vectors, and the differential and diagnostic tools.
Acceptance criteria (items also measured at C where applicable):
- encoded and decoded sizes, compression ratios and network traffic;
- decode, first-render, repaint and scroll latency;
- L1 hit and eviction counts and the frequency of repeated decoding;
- peak memory, memory and GDI accounting;
- placeholder correctness;
- codec negotiation, exact lossless decoding, JPEG against an independent reference decoder
  with documented tolerances, fragmented encoded resources;
- repeated repaints, cache pressure, large images, malformed input, allocation failures,
  low-memory profiles;
- existing navigation, scrolling, downloads, masks and palette behaviour, with the existing
  workloads reused;
- cross-endian runs and 486/387 instructions.

Bounded Pentium MMX 233 jobs are prepared and run under the physical-jobs policy of 2026-12-11
(`docs/d/D-READINESS.md` §1.1): lightweight jobs within its limits need no individual approval, larger
ones need separate authorization.

Planning notes: `docs/d/D-PLANNING-NOTES.md` (the first physical 0.4 runs, RAW only and
compressed, and what they establish; the prepared PAL8 run; responsiveness instrumentation
deferred to D because the sampled message-loop probe missed a 405 ms decoding paint). Deferred
investigation for D and the later image policy: adaptive image resolution, server side and
with the existing protocol (`docs/IMAGES.md` §13).
Benchmark planned for D: identical JPEG input decoded to RGB555 and to PAL8 on the Pentium 233,
to isolate the cost of decoding to the palette (`docs/d/D-PLANNING-NOTES.md` §4).
Physical performance findings, the LAN deployment assumption (minimum nominal 10 Mbit/s) and
the deferred codec-selection investigation: `docs/d/D-PLANNING-NOTES.md` §5–§7 (measurements,
estimates, assumptions and candidate policies kept apart; PAL8 pixel fidelity unverified).
Optimization principle for the legacy client (minimize client CPU use and interactive latency
within memory limits; bandwidth secondary on the LAN) and the codec-role investigation:
§6.3 of the same notes.
Controlled decoder benchmark for the Pentium 233 (RAW, DEFLATE and JPEG by subsampling, RGB555 and
PAL8 from identical streams): §8 of the same notes; run on the P233 on 2026-12-11, results
accepted in `docs/d/D-DECODER-BENCHMARK.md`; investigation candidates in §6.4 of the notes.
Revised priorities (D-139 to D-141) and the consolidated investigation list for D (redundant
work first, then cheaper algorithms, open-source JPEG acceleration, MMX, dispatch, future
platforms): §6.5 of the notes; open-source reuse research: `docs/d/D-UPSTREAM-REUSE.md`.

### D9: page interaction, protocol 0.5 (first-release requirement, D-191; design approved with corrections, D-192; protocol draft revised before freezing, D-193; protocol 0.5 frozen with final corrections, D-194; implementation in progress)
Buttons and checkboxes; native text entry, field editing and form submission; click coordinates with the scroll
context; protection against stale targets; a full-document refresh after interaction that keeps history and the
scroll position where appropriate; at most one bounded late recapture after loading. Not included: incremental
patches, continuous refresh, drop-down lists, password fields over plaintext, CAPTCHA-specific mechanisms, frame
interaction, audio and video. Proposal: `docs/d/D9-INTERACTION.md` (protocol changes, compatibility, client memory,
regression plan). Normative text: `docs/PROTOCOL.md` 0.5 (the draft `docs/d/D9-PROTOCOL-0.5.md` is kept as a
reference). Implementation order (D-194): reference decoder and vectors, libsplitweb and differential checks,
server, Win32 client, integrated host regression. G10 is repeated with
interaction after D9; D8.8 follows.

### E: physical validation, documentation, package and release preparation

After host validation, with physical jobs under the policy of `docs/d/D-READINESS.md` §1.1
(larger jobs separately authorized):
- physical validation on the Pentium 233;
- documentation updated (README, RUNNING, PROTOCOL, ARCHITECTURE, SECURITY, BENCHMARKS,
  ROADMAP, client documents);
- `THIRD_PARTY.md` with the codec licences;
- a public package with the exact physically validated executable, with no
  `scene.invalid/page` home (P8), a sanitized example configuration and instructions;
- SHA-256 of the executable and of the package;
- release notes: 0.4 compatibility, compression, memory policy, supported hardware, known
  limitations.

Nothing is published, tagged or pushed without explicit authorization.

### F: adaptive image quality and hardware calibration (post-release; direction approved, D-170; not begun)

Strictly after release. Direction:
- `classic` (current behaviour) is the initial and default setting; `medium`, `high` and `auto` are future options;
- the quality preference is independent of installed RAM; memory stays automatically managed;
- `auto` uses a short, transparent, persistent local performance calibration;
- quality policy, the measured performance profile and the memory controller remain separate.

Evidence carried from D8.6 (D-184, `docs/d/D8-VALIDATION.md` §10.4 to §10.8): under balanced, heap -49 to -60 %, decode
-49 to -71 % and encoded size -10 to -54 % in every representation; the repaint trade depends on the client's rendering
path (acceptable for RGB555 only on a 24-bit band with the software stretch), which the server cannot see today. This
motivates a future investigation of renderer-aware policy selection; it adds nothing to the scope above.

Prerequisite: a faithful 8 bpp `shot`/`wshot` capture. The D7 visual reference (local only, third-party photographs)
is preliminary material, not a characterization of the dominant source of degradation. No quality profile,
calibration experiment or protocol extension is begun before release.

### G: adaptive browser lifecycle management (post-release; high priority; design direction only, not begun)

Strictly after G10 and the current release. Nothing is implemented before then; this section records a direction
and the questions to investigate, not a design.

Motivation: observed Chromium resource consumption under the headed backend (D-206), one session with one client,
on a news home page (CNN):
- the home page at rest held about 1.0 GiB in the session's memory scope, with about 20 processes;
- in one manual session, a single click on a fixed element was followed within about 15 s by about 2.0 GiB and
  84 processes, which stopped the run at its experimental 2 GiB safeguard. The cause was not determined; the
  growth is not classified as a leak and is not attributed to any particular page content;
- a bounded reproduction with article links (three article and back cycles, 3 GiB scope) stayed at or below
  about 1.35 GiB and 20 processes, with every rise settling after its navigation; the page's resting memory
  rose by about 14 % over the three cycles, a diagnostic indicator only.

A long-lived browser per session therefore has a large, page-dependent and only partly predictable footprint.
Its peaks can be much higher than its resting level. Recycling the browser at chosen points, and ending
idle sessions, may bound this without limiting the pages a client can open.

To investigate:
- opportunistic recycling of Chromium at safe navigation boundaries: between documents, with no interaction,
  load or capture in progress;
- configurable triggers: memory pressure, session age and navigation count. Memory triggers are relative to the
  deployment's own limits (its cgroup limit, host available memory, pressure), never fixed amounts;
- what state can be preserved across a replacement: cookies, the session's history as the server tracks it,
  and other recoverable state such as the current address and scroll position. What cannot be preserved, such as
  in-page script state, form contents, `sessionStorage` or a page's own back-forward cache, is identified and
  documented;
- transparent replacement without disconnecting the SplitWeb client: what the client sees (a new document of
  the same address), how requests that arrive during the replacement are answered, and whether any of this
  needs a protocol change (protocol first, as always);
- expiration of idle sessions.

Requirements:
- the single-page architecture stays: one tab per session, no multi-tab support;
- interactions and form submissions are never replayed: a history entry produced by a submission is not
  reloaded automatically;
- the old browser, including its helpers and its private X server under the headed backend, is completely
  shut down before its replacement starts; the two never run side by side;
- sandboxing, containment (D-205, D-206) and isolation between sessions are preserved; preserved state stays
  within its own session;
- no fixed memory assumptions across deployments.

Any CDP method this uses is confirmed in the official `browser_protocol.json` first.

### Deferred (kept separate)

0.x-M3 server mask generation; mask workload characterization; DDB/DIB adaptive rendering;
driver acceleration comparison; MMX and other accelerated implementations (including codec
acceleration; now a strategic target under D-139, investigated in D, still not scheduled); verification-page handling (P7); oversized-image downscaling (P6); image
tiling and segmentation; partial decoding and random-access regions; on-demand image
retrieval; disk-backed caching; alternative modern codecs; adaptive quality beyond the size
thresholds. Resources that still cannot fit are handled safely and reported with a visible
placeholder (D-121).

**Future platform-specific clients (research directions, D-139; no commitment).** A dedicated
Windows 3.11 client for 386/486-class hardware and independent DOS clients for earlier hardware,
possibly over a serial transport, reusing libsplitweb and the protocol. The Win32 client is not
constrained indefinitely around hardware those environments would serve better.

### H: frames and verification pages (post-release; high priority; implemented, D-212 to D-233; D-232 and D-233 functionally accepted 2026-12-22)

Reported by the operator on 2026-12-18 while browsing with release 0.5-A (backend C, Pentium MMX 233):
- **Google.** Submitting a search works, but Google answers with its human-verification page (`/sorry/`), and the
  check cannot be completed. The client shows a large blank region above "About this page", where the
  verification widget would be. The server captured that page twice, 2 s apart: 21 objects, one interactive region,
  no control and no image.
- **Frames in general.** The server converts only the main document. A frame's box arrives as an empty area, at
  most with its border: no bitmap, no text, no region. The earlier documents that described iframes as bitmap
  fallbacks were corrected. Same-process frame documents are counted in the log as "frames not shown", but
  cross-site frames under the headed backend run in separate processes and are not counted. Chromium's own
  screenshot does contain the frame content. Many sites put content in frames: embeds, sign-in widgets,
  verification widgets, advertising.
- **Trailing CR LF in a submitted query.** The text entered into Google's search box (a `<textarea>`) reached the
  page with a trailing line break, submitted as `%0D%0A`. Investigated separately, as a possible input-handling
  defect.

Direction: a general solution that benefits other sites, with deterministic local fixtures. That means showing
frame content and passing the user's own clicks and text to it. It is not a mechanism for a particular site or
challenge. The boundaries stay:
- identity stays honest (D-007), and nothing solves or automates a challenge;
- the sandbox and the network guard are not weakened;
- protocol changes follow the protocol-first procedure.
Causes, proposed corrections and their boundaries are reported before production code changes.

Frame support respects the existing document, image and capture budgets. It leaves room for the filtering of
section I.

Status:
- Phase 1 (D-212): frame content as bitmaps, `--frames show`, off by default.
- Phase 2 (D-214): clicks on links, buttons and checkboxes inside the frames shown, validated at every level of
  the frame chain, with a visible-state digest per frame. Protocol 0.5 is unchanged on the wire (optional
  §9.5.1); the 0.5-A client needs no change.
- D-215: elements with ARIA selection roles (checkbox, switch, radio, menuitemcheckbox, menuitemradio) become
  CHECKBOX regions, in frames and in the main document; frame-scan clipping corrected; a per-frame diagnostic in
  the log. The checkbox on the operator's verification page had no region; the cause is to be confirmed from
  the diagnostic at the next visit.
- D-225: a `<label>` of a checkbox, radio button or button has a region of its control's kind, in frames and in
  the main document.
- D-228 to D-231: bounded capture recovery for frames that change while their pixels are taken; recovery waits
  for the frames to hold still; frames are exempt from the half-page bitmap rule; a capture that reads a frame
  unchanged makes it recoverable again.
- D-232 and D-233: automatic refresh after an interaction (protocol 0.5, §10.13.2, a server-processing rule
  with no wire change): at most two refresh documents within 15 s while the clicked frames settle, and a
  per-page-load limit that counts only watches that ended with frames still changing. The 0.5-A client needs
  no change. Validated on the Pentium MMX 233 and accepted by the operator.
- Deferred: text entry inside frames, `<object>`/`<embed>`, a protocol 0.6 notice naming the frame's host,
  further ARIA widget roles, and the main document's loss of positioned links inside inline `overflow: hidden`
  boxes.
- The operator reported on the Pentium MMX 233 that phase 1 shows a verification page's checkbox. Whether such
  a widget accepts the user's own click is for the operator's manual testing. The server neither solves nor
  automates it.

Other work on branch `frames`, not specific to frames:
- D-216: the Chromium launch policy (exact versions, a checked switch inventory, the executable verified).
- D-217 to D-220: the HTTP retry limited to the original address request; startup measured on the Chromium
  worker; dispatch immediately after the final target check; viewport coverage verified on both sides of tile
  capture.
- D-221 to D-224: CSS background images of bare boxes as bitmaps (phase 1 of `docs/d/BG-IMAGES.md`), with
  diagnostics, regression fixtures and a legibility fill for gradients under text. This lifts the phase 1 limit
  on missing background images for those boxes; the exclusions are listed in D-223.
- D-226, D-227: the sandbox's own reason when its init exits; a diagnostic for drawn pictures without a region.
- D-234: the third-party record corrected; the headed backend's browser is an open licensing item (B2), not an
  exception. The choice of a production browser is open.

### I: server-side ad blocking (post-release; high priority; follow-up to section H; not begun)

A follow-up to frame support. It is not part of the initial frame correction, but the frame design leaves room
for it. Advertising frames are numerous on some sites (30 to 56 frames on G1 pages, mostly advertising), and once
frame content is shown they compete for the client's document and image budgets.

The design is to evaluate:
- filtering resources before they load, rather than hiding them after rendering;
- established filter lists, and their licensing: a list is third-party material under `CONTRIBUTING.md` and
  `THIRD_PARTY.md`, reviewed before use;
- per-site exceptions and configurable filtering, with the operator able to turn it off;
- keeping legitimate embedded content and verification widgets working;
- the effect on server memory, network traffic and the client's image budget, measured, not assumed.

Boundaries:
- ad blocking stays separate from the security network guard (D-092). The guard protects the server's network and
  is never relaxed or merged with content filtering, and a filter decision never allows what the guard refuses;
- no site-specific workarounds;
- identity stays honest (D-007).

### J: system browser for production (D-235; phases 0 to 2 implemented)

The server is to run a browser that the operating system maintains, first Debian stable's
`chromium-headless-shell` and `chromium`. Playwright's builds stay for regression tests on local pages.
Architecture, deployment requirements, phases and acceptance criteria: `docs/d/SYSTEM-BROWSER.md`. The virtual
machine (plan: `docs/d/SYSTEM-BROWSER-VM.md`), the service, browser replacement in running sessions and the acceptance
(phases 3 to 7) each need their own approval. Replacing a browser at a navigation is a small part of section G.

The first release for ordinary computers does not wait for phases 3 to 7 (D-241). It is a portable directory in personal mode, with
Chromium or, where the user selects it, Google Chrome (D-242), and two version floors (D-243). The
experiments of `docs/d/PORTABLE-TRIALS.md` are done and accepted; new headless becomes its preferred backend (D-245). Stages 0 and
1 of the plan (`docs/d/PORTABLE-PLAN.md`; D-248 to D-255) are done. Next step: the review of stage 1, then stage 2, the browser core. Each stage needs its own
approval.

Left by the security review of phases 1 and 2 (2026-12-23), for phases 3 to 5:
- a system update of Python or of the server's packages stops new sessions until the server is restarted: the
  service needs an automatic restart, and must start after the clock is synchronized;
- measure what a full browser asks for on its own (phase 3; domains are not blocked wholesale, D-239);
- network containment by the operating system, independent of the guard (phase 4, D-239);
- forms not yet submitted when a session reaches the 24-hour limit (phase 5, D-239);
- a server killed during a qualification leaves its empty or partial `splitweb-qualify-*` temporary directory;
- the server does not check who owns its virtual environment.

## Milestone 2.6: security evaluation

**Status (D-140, 2026-12-11): deferred investigation, not a mandatory milestone.** The primary
deployment is a trusted LAN where plaintext transport is acceptable and not by itself a release
blocker. The plan below is kept for a later evaluation. `PROTOCOL.md` §6.1 defines plaintext on a
trusted network as the channel of this version (D-142, 2026-12-11).

Decides the production secure channel (`SECURITY.md` §6, D-043, D-055). No cryptographic
dependency is added before this milestone.

1. **Library and protocol survey first** (`SECURITY.md` §6.1). At least wolfSSL, Mbed TLS,
   BearSSL, the Noise Protocol Framework (noise-c, and a Noise layer over Monocypher or
   TweetNaCl), and the Python server side. Complete transport implementations are
   distinguished from primitive libraries, and existing, tested implementations are
   preferred over writing a handshake or record protocol. Each candidate is assessed for
   licensing under the project's MIT model, OpenWatcom feasibility and language level, a
   486DX-class CPU (D-064), PSK authentication and forward secrecy, AEAD algorithms, code size,
   RAM and stack, configurable buffers, maturity and maintenance, security review and
   conformance vectors, and entropy needs.
2. **Evaluation of the shortlist** (`SECURITY.md` §6.2): builds with OpenWatcom; entropy on
   Windows 95/98/ME; key format, transfer and storage; memory footprint; handshake and
   throughput performance on a 486, a Pentium and a Pentium III; server-side support.

**Noise is evaluated alongside TLS 1.3**, not as a fallback. For TLS 1.3 both modes are
evaluated, with `TLS_CHACHA20_POLY1305_SHA256` as the primary cipher suite: `psk_ke` (PSK
only) and `psk_dhe_ke` (PSK plus X25519). For Noise, a PSK pattern with ephemeral X25519
(for example `NNpsk0`) and ChaChaPoly. **Forward secrecy is preferred** if its cost fits
the targets (D-051). Engineering targets, not protocol limits:

| Measure | Target |
|---|---|
| Extra RAM in steady state (per connection, crypto state and buffers) | ≤ 128 KiB |
| Peak extra RAM during the handshake | ≤ 256 KiB |
| Handshake latency on a 486 | preferably < 2 s |
| Transport buffers | configurable; no duplicate copies of records; no reliance on swapping |

Connections are persistent, so a slower handshake is acceptable; steady-state memory
weighs more. Measured separately, for each shortlisted implementation, each mode and each
CPU class: executable size;
heap and stack use; peak handshake memory; steady-state memory; encryption and decryption
throughput; CPU utilization and cycles per byte; handshake latency.

Server side: Python 3.13 added TLS-PSK callbacks to `ssl.SSLContext`
(`set_psk_client_callback`, `set_psk_server_callback`). Whether they negotiate TLS 1.3
external PSKs with the required mode, cipher suite and no tickets, or only TLS 1.2 PSK
suites, is verified in this milestone, not assumed.

**Instruction-set acceleration** of the chosen cryptography (MMX, SSE) is evaluated
only if the benchmarks above show that it is needed; the generic 486 path stays the
reference (see 2.5d, "MMX").

**Acceptance:** a written evaluation and a recommendation recorded in `DECISIONS.md`;
`PROTOCOL.md` §6.1 names the channel profile; the dependencies chosen are listed in
`THIRD_PARTY.md` in the commit that adds them.

*Superseded by D-140 and D-142 (2026-12-11):* the rule that no client may be used outside an
isolated test network until this milestone is complete no longer applies. Plaintext is used on a
trusted network isolated by its operator, never exposed to untrusted networks.

## Milestone 3: reference client (Python)

In `refclient/`: performs the handshake while emulating a legacy profile (800x600, PAL8,
windows-1252), draws the display tree with local scrolling and layers, sends clicks and
navigation, and has a debug mode that outlines objects and highlights bitmaps.

**Acceptance:** the reference sites can be browsed, with side-by-side comparisons against
Chromium screenshots recorded in `BENCHMARKS.md`.

## Milestone 4: full Win32 client

The complete `client-win32/` on `libsplitweb` and the secure transport chosen in milestone
2.6: hand cursor over regions (done early, D-095), Back, image cache within the
declared budget, palette handling, key file.

**Acceptance:** runs on a clean Windows 98 SE install with no extra DLLs, over the secure
channel, and browses the reference sites; then on real hardware.

## Backlog

Recorded for later; not scheduled in any milestone yet.

- **Simpler server startup and configuration.** Starting a server today means a long
  Python command with repository paths (`docs/RUNNING.md`). A single entry point with
  named profiles or a configuration file (server kind, address, port, transport) would
  spare users from remembering commands and internal paths.
- **Address-bar history and autocomplete**, kept between runs.
- **Loading feedback** (from the 0.1 manual browsing, 2026-12-08: a page took about 20 s
  to open, with too little feedback in the client; the split between server processing,
  transfer and client rendering was not measured):
  - a lightweight animated loading indicator;
  - navigation progress and elapsed time in the status strip;
  - server processing-stage feedback, if it proves justified (needs a protocol change).
- **Address-bar editing:** Ctrl+A, Ctrl+C, Ctrl+X, Ctrl+V and Ctrl+L; convenient
  selection and replacement of the whole address.
- **Checkpoint A follow-ups** (recorded 2026-12-09, server):
  - capture consistency detection does not eliminate the underlying viewport-resize side
    effects of band screenshots;
  - layout fingerprints may not detect purely visual changes;
  - watchdog process isolation must be validated again during future multi-session
    testing.

These usability items stay deferred until the planned protocol and rendering work
(0.x-S, 0.x-M1 and 0.x-M2 are complete; the pre-release checkpoints A to E, 0.x-M3 and
milestone 2 phase 3 remain) is complete.
- **C2f deferred findings** (recorded 2026-12-10, client 0.4-A; to triage before the public
  release):
  - when the allocation of a new document fails and the previous document is kept, the end of
    that document frees the shown one and nothing replaces it (blank page);
  - network robustness with a misbehaving server: session answers sent without an
    output-room check can be dropped (log only); PING is queued every tick while output is
    stuck; a stale loading flag remains after a send closes the connection; RESIZE is not
    retried after a failed send; the final CLIENT_ERROR is lost when the connection closes;
    other client messages are dropped (log only) on a full output buffer.
- **Graphical error pages** for websites that fail to load, with the browsing server.
- **Menu organization** as the client gains settings and commands.
- **Download throughput** evaluation, in milestone 2.5d.
- **Manual browsing triage of 2026-12-09 (P1 to P5, P8 and P9 authorized in checkpoints A, B and E (P5 and P9 in B, which holds client corrections only, D-121); P6 and P7 deferred; see
  "Pre-release corrections and protocol 0.4")**; findings
  in `BENCHMARKS.md` ("Manual browsing triage, client 0.3-M2, 2026-12-09"). Descriptions as proposed:
  - P1 (checkpoint A): font mapping in two phases (read every element's computed font and pseudo-elements
    first, then write all inline styles) with the same mapping results, plus an in-page time
    bound (stop mapping after a fixed time, leave the rest at its own font, count it in the
    log).
  - P2 (A): bounded in-page waits: `document.fonts.ready` raced against a short timeout (about
    2 to 3 s; the mapped Liberation faces are local, so web fonts matter mainly for icon fonts
    and glyph bitmaps); a per-job deadline that ends the job with "showing what arrived" or
    an error page; each stage logged when it starts, with the job's progress, not only
    completed timings; STOP and new navigations checked between stages, and the mapping loop
    made interruptible by its time bound.
  - P3 (A): capture consistency: after the band screenshots, compare a cheap layout fingerprint
    (document size, node count, positions of the captured boxes) with the snapshot; if it
    changed, take the snapshot again once, else log it.
  - P4 (A): main-document HTTP status and redirect chain in the server log; when the main
    document has an error status, keep showing it (it is what the site sent) and log it.
  - P5 (B): window title after the URL update: `after_input()` stores the effective URL before
    `sww_title()` (client change; needs a rebuilt and re-validated client). Done in 64c3674.
  - P6 (deferred, as downscaling only; the visible placeholders for images that do not fit are
    part of checkpoint C, D-121): images over the image cache budget: send a reduced-resolution bitmap that fits (the
    client already stretches images; feature 3, IMAGE_STRETCH, is enabled), largest images
    reduced first, instead of dropping (the visible marker for a dropped image is now the
    checkpoint C placeholder). Needs a design decision (quality
    against budget; interaction with the document budget).
  - P7 (deferred): verification pages: detect a challenge response (for example HTTP 403 or 503 with a
    challenge marker) and say so in the status and log; never bypass verification and never
    change the user agent to evade checks. IPv6: a documentation note that sites with
    IPv6-only subresources need IPv6 connectivity on the server host; the network guard could
    also try further allowed addresses of a host when the first connect fails (robustness
    only).
  - P8 (E): release package: the public package's INI has no `home` (empty start) or a neutral,
    user-chosen home; never `scene.invalid/page`.
  - P9 (B): cosmetic: log the `masks:` line after palette activation (client). Done in
    64c3674 together with P5 (D-123).
- **Maintenance: temporary directories left by the server test suite** (recorded 2026-12-22). Each
  full run of `server/tests` leaves about 31 empty `tmp*` directories in the system temporary
  directory. `tests/test_soak.py` passes `tempfile.mkdtemp()` as the `--out` directory of the
  argument sets it only validates (`args()`, and one direct call in
  `test_negative_controls_rejected`), and nothing removes them. They are empty and harmless, but they
  accumulate. Correction: create them under a per-test temporary directory that is removed at the
  end of the test, then check that a full run leaves nothing in the temporary directory. Removing
  the directories already left is a separate step, for the machine's operator.

## Milestone 5: measurements

For each reference site and machine, recorded in `BENCHMARKS.md`:
- time from click to full repaint;
- bytes per navigation (display tree and images);
- peak client memory;
- share of page area sent as bitmaps;
- cost of the secure channel;
- fidelity issues.
