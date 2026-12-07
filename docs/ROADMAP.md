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
| 2.5e | Win32 client: 8-bit identity palette (no protocol change) | implemented (D-108, D-109); 16-bit regression passed; 256-colour diagnosis done (compare methodology; GDI keeps the identity mapping in the background); corrections proposed, under review |
| 1.2 | Protocol 1.2: scroll position and coverage masks (checkpoints below) | specification candidate accepted in principle, not frozen (`docs/m2/PROTOCOL_1_2.md`, D-106, D-107); only 2.5e authorized |
| 2.6 | Security evaluation | planned |
| 3 | Reference client (Python) | planned |
| 4 | Full Win32 client | planned |
| 5 | Measurements | planned |

## Milestone 2: server

**Status (2026-12-07): phases 1 and 2 accepted (phase 2: links, Back, Forward, Reload,
Stop, redirects, one history; D-094).** Phase 3 (`docs/m2/PHASE3_PLAN.md`):
checkpoints 3.1 to 3.3 are accepted and the mask feasibility study is closed (D-105).
The protocol 1.2 specification candidate (`docs/m2/PROTOCOL_1_2.md`, D-106) awaits
review; its implementation checkpoints, and 3.4 after them, are planned below under
"Protocol 1.2". Each checkpoint is authorized separately. Phase 1, `server/browse.py` (`docs/m2/MVP_PLAN.md` phase 1; D-091 to D-093):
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

**Execution mode.** The server supports both Chromium modes, as configuration: the
headless shell, and headed Chromium under Xvfb (D-054). The fingerprint checks are done
(D-049, D-054): with the headless shell, client hints report `HeadlessChrome` even with the
configured User-Agent; headed under Xvfb they do not; `navigator.webdriver` is `true` in
both. No masking, and no default is chosen from the fingerprint alone.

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

**Planned protocol evolution.** Protocol 1.1 adds NAVIGATION_CONTROLS and DOWNLOADS as
negotiated features (D-080). `PROTOCOL.md`, the vectors and the Python reference change
first; peers that negotiate 1.0 are unaffected.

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

**Acceptance of milestone 2.5:** the library passes all of its tests on every portability
target, and the minimal client shows the synthetic documents and the reference sites
(captured streams) on the test machine, with measurements recorded.

### 2.5e: 8-bit palette management in the Win32 client (implemented; 256-colour validation failed, under review)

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
  - A third, report-only diagnostic run (`TD.TXT`) established both causes
    (`docs/BENCHMARKS.md`). Proposed corrections, for review; not implemented:
    - **RGB images at 256 colours: comparison methodology.** The window copy and a
      fresh rendering hold identical 8-bit device indices. The 24-bit read-back through
      `GetDIBits` with the screen DC converts the same indices differently between
      reads.

      Correction: at 8 bits, `compare` compares raw device indices (`GetBitmapBits`).
      This is stricter than equal colours, because equal indices imply equal colours.
      Other depths are unchanged. Window shots at 8 bits would convert indices with the
      system palette entries rather than through `GetDIBits`.
    - **Background remap: GDI keeps the identity mapping on Windows 98.** No variant
      of realizing the identity palette remaps it: `UnrealizeObject`, reselection, a
      fresh DC or a fresh palette object. Two approaches gave the nearest available
      colour for every index (stale 0), and exact colours when the other palette holds
      the same colours:
      - an explicit index map to the nearest system entries (6.7–13 ms per change).
        It covers PAL8 and solid colours only, and relies on the identity mapping;
      - **recommended:** while the client is not in the foreground, a palette of the
        current system colours (flags 0) in the band's DC. PAL8 uses the colour table;
        solid colours are cached against that palette's entries; RGB images are
        matched by GDI. About 21 ms per change and one extra GDI object while in the
        background. It works whether or not GDI remaps, because its entries equal the
        system entries.

        On `WM_QUERYNEWPALETTE` the identity palette is selected again, realized and
        verified, so foreground restoration stays exact and the generation rule is
        unchanged.
      - `UnrealizeObject` (D-109) is removed: it has no effect and costs 21–40 ms.

      Notification behaviour is unchanged: the system-colour palette is realized only
      in the background, so it causes no `WM_PALETTECHANGED`.

      This changes how the client realizes its palette (a D-109 successor), so it
      awaits approval before implementation and one short 256-colour validation job.
  - The manual-net package keeps the executable of the first run (`897928c1…`); it is
    not updated while the validation fails.

**Known limitation: display changes during a session.**
- The band, the bit depth and the palette are chosen once at start-up. A change of
  display depth or format while the client runs (`WM_DISPLAYCHANGE`) is not handled.
- This is to be addressed before mask capability negotiation is implemented (1.2-M).
  That checkpoint depends on it: features listed for one display must stay honoured, or
  the client must reconnect (`PROTOCOL_1_2.md` §7, D-107).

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

It is independent of protocol 1.2 and comes first in the order below. Authorized and
implemented 2026-12-07. Its acceptance waits for the hardware run.

## Protocol 1.2: scroll position and coverage masks (planned, not authorized)

The specification candidate is `docs/m2/PROTOCOL_1_2.md` (D-106). It supersedes the
scroll and mask proposals. Work happens in this order, one checkpoint at a time, each
authorized separately and stopped for review:

1. **2.5e**, the client palette correction (above). It needs no protocol change and
   comes first. Masks at 8 bits depend on its cached palette brushes.
2. **1.2-F**, the specification freeze.
3. **1.2-S**, the scroll-position extension (feature 8).
4. **1.2-M**, the compact mask extension (features 9 and 10).
5. **3.4**, mathematical rendering improvements (`docs/m2/PHASE3_PLAN.md`).

1.2-S and 1.2-M are independent of each other. The order only keeps one change in
review at a time. For every checkpoint, the 1.0 and 1.1 vectors (1–36), the synthetic
server checks and the existing hardware scripts keep their results.

### 1.2-F: specification freeze

- After the review, the candidate is merged into `PROTOCOL.md` at the sections it names.
- Vectors 37–58 are added (`.vec`, `.bin`, expected `.txt`), with the Python reference
  decoding them, as for 1.1.
- `refclient/tests/test_vectors.py` stops using `0x0306` as its unknown critical opcode
  (candidate §2).
- Then 1.2 is frozen.
- **Acceptance:** every vector of §10 decodes to its expected text. The registry has no
  collisions. The existing decoders pass vector 58 (overflow on legacy formats) without
  refusing any existing vector.

### 1.2-S: scroll position (feature 8)

Scope:
- libsplitweb: decoding and validation of `SCROLL_TO`.
- Python reference client: INITIAL, FRAGMENT, URL_ONLY and clamping.
- Browsing server:
  - INITIAL when a loaded URL has a fragment whose target exists;
  - FRAGMENT for same-document fragment navigation instead of a new document (D-094);
  - only when feature 8 is enabled.
- Win32 client:
  - lists feature 8 after a minor-2 server preamble;
  - applies the position through its existing scroll path.

Acceptance:
- Vectors 37–45 decode identically in the Python reference and libsplitweb.
- `sw_test` passes, including the malformed `SCROLL_TO` cases, under ASan/UBSan on the
  host.
- Mixed versions, each combination of §8 checked against the synthetic and browsing
  servers: a 1.2 client with a 1.1 server and a 1.1 client with a 1.2 server behave
  exactly as 1.1, with no `SCROLL_TO` sent.
- On the fixture pages, a `#fragment` URL opens at its target, clamped at the end of the
  document. A link to another fragment of the document shown scrolls without a new
  document.
- One short Pentium 233 job with a fragment script, under the storage restrictions.

### 1.2-M: compact masks (features 9 and 10)

Prerequisite: the Win32 client handles display changes during a session (2.5e, "Known
limitation"):
- it detects the new format;
- it recreates its band, palette and colour caches;
- it reconnects when it can no longer meet the features it listed.

Scope:
- libsplitweb: MASK1 and MASK2 resources, `DRAW_MASK`, kinds, compact accounting.
- Python reference client: the reference renderer of §5.5, with exact `R`.
- Browsing server:
  - extraction of single-colour content as masks (`MASK_STUDY.md`);
  - its threshold and choice of resource as server policy (§5.7);
  - fallback to pixel images when the features are not enabled.
- Win32 client:
  - drawing as in `docs/clients/win32.md`, "Protocol 1.2";
  - which features it lists, by display.

Acceptance:
- **Vectors.** 37–41 and 46–57 decode identically in both decoders.
- **Rendering references:**
  - MASK1 exact;
  - MASK2 equal to the reference formula;
  - drawing in 16-row bands identical to drawing whole.
- **Robustness:** `sw_test` and fuzzing of mask payloads, under ASan/UBSan.
- **Storage.** Cache and document accounting match §5.6, and vector 56 fills
  `image_cache` exactly.
- **Server.** With masks enabled, on the 3.3 fixture and the reference math pages,
  report against the 3.3 baseline:
  - wire size;
  - `image_cache` use;
  - formulas left blank by the budget;
  - visual comparison (`server/tests/compare.py`).

  Without masks, output is unchanged.
- **Win32**, validated in memory in test mode as in the study:
  - 0 changed pixels at zero coverage;
  - solid-fill equality at full coverage;
  - MASK2 within one level of the display's quantization per component.

  Checked at 16 bits (5-6-5) and at 24 or 32 bits, and at 8 bits after 2.5e. Drawing
  cost per band is in the class the study measured.
- **Hardware.** One short Pentium 233 job per display depth used, each only after the
  operator sets the mode and confirms, plus T1, N1 and ND regressions.

### 3.4: mathematical rendering (after 1.2-M)

The hybrid representation of `docs/m2/PHASE3_PLAN.md` §4.3:
- native `TEXT` where the client has the characters;
- `RECT` for rules;
- reusable masks for glyphs;
- a whole-expression mask or bitmap where decomposition does not pay.

It is defined in detail when it is authorized.

Acceptance:
- On the 3.3 fixture, the Wikipedia MathML pages and the vitalik article: no `?` in
  formulas, and no formula left blank by the budget.
- Wire size and cache use against 1.2-M.
- A visual comparison with Chromium.
- One short hardware job.

## Milestone 2.6: security evaluation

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

**Acceptance:** a written evaluation and a recommendation recorded in `DECISIONS.md`;
`PROTOCOL.md` §6.1 names the channel profile; the dependencies chosen are listed in
`THIRD_PARTY.md` in the commit that adds them.

No client may be used outside an isolated test network until this milestone is complete
and the chosen channel is implemented.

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
- **Graphical error pages** for websites that fail to load, with the browsing server.
- **Menu organization** as the client gains settings and commands.
- **Download throughput** evaluation, in milestone 2.5d.

## Milestone 5: measurements

For each reference site and machine, recorded in `BENCHMARKS.md`:
- time from click to full repaint;
- bytes per navigation (display tree and images);
- peak client memory;
- share of page area sent as bitmaps;
- cost of the secure channel;
- fidelity issues.
