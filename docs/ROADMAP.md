# Roadmap

Work proceeds one milestone at a time. Each milestone ends with a review before the next
one starts. `PROTOCOL.md` and `DECISIONS.md` take precedence over this plan, and decisions
taken along the way are recorded there.

| Milestone | Subject | Status |
|---|---|---|
| 0 | Extraction spike: choice of the data source | done (D-006) |
| 1 | Protocol specification, vectors, reference decoder | done; revised to platform-neutral 1.0 (D-026) |
| 2 | Server | in progress: positioning accuracy and fingerprint done (D-046 to D-049) |
| 2.5 | libsplitweb, development transport and a minimal Win32 client | planned |
| 2.6 | Security evaluation | planned |
| 3 | Reference client (Python) | planned |
| 4 | Full Win32 client | planned |
| 5 | Measurements | planned |

## Milestone 2: server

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
2. **Client font compatibility** (milestone 2.5): whether a client's fonts reproduce those
   positions (PROTOCOL.md §8.3). It needs advance tables measured with real Win32 fonts.

Requirements for the extractor found by the validation (D-048): drop text boxes with
`visibility: hidden`; apply the font mapping inside shadow roots and to content inserted
later; send as images, or measure separately, the runs the model excludes (shaping,
fallback fonts, scaling transforms, small caps, `capitalize`, justified text); re-run the
validation against each new Chromium version.

The headless fingerprint check is done (D-049): with the configured User-Agent, client
hints still report `HeadlessChrome` and `navigator.webdriver` is `true`. No masking.

**Document complexity.** The server adapts documents to the client's advertised limits
(`max_message`, `image_cache`, `document_budget`), falling back to fewer and simpler objects
or bitmaps rather than exceeding them (`ARCHITECTURE.md` §2.5).

**Acceptance:** for every reference site, the server produces a stream the reference
checker accepts with 0 problems.

## Milestone 2.5: libsplitweb, development transport and a minimal Win32 client

Three separate components (`ARCHITECTURE.md`, D-038):

1. **`libsplitweb/`**: the portable C89 protocol library.
   - Incremental decoding, validation, display tree, resource lifecycle, cache and budget
     accounting, and encoders for client messages.
   - No OS calls, caller-provided allocator, graceful allocation failure, fixed-width
     types with compile-time checks, explicit wire decoding, correct on little-endian and
     big-endian hosts, checked arithmetic (D-039).
   - Tests (ARCHITECTURE.md §5): conformance against `protocol/vectors`; fragmented
     streams; memory limits; allocation-failure injection; malformed input with
     differential fuzzing against the Python codec; checked arithmetic; portability
     builds (GCC and Clang `-std=c89 -pedantic`, OpenWatcom 32-bit and 16-bit, a
     big-endian target under emulation).
2. **Transport layer interface**, with the **development plaintext** implementation only.
   No cryptography (D-042).
3. **`client-win32/`**: a minimal backend. Winsock 1.1, a window, the address bar, scroll,
   GDI drawing of the display tree, and link clicks, with instrumentation (timestamps at
   send and at end of drawing, peak memory). It carries the OpenWatcom notice (D-025).

Also: `tools/synthetic/`, a synthetic workload server that produces documents of chosen
size and composition without Chromium, for repeatable tests of the client.

The client runs in a Windows 98 SE VM, on the emulator's private network only.

**Client font compatibility** (the second half of the text validation, D-046). In the
VM, measure the advance tables of the Windows fonts the client would declare (Arial,
Times New Roman and Courier New TrueType at the strikes in use, and the bitmap faces),
with GDI on the client, and compare them with the server's positions on the reference
sites. The output:
- the drift per run (maximum and 95th percentile per line), with the worst cases;
- the share of runs that would be compatible (§8.3), and so eligible for IMPLICIT;
- the server's default policy, which is bitmap fallback for incompatible runs, and the
  thresholds behind it.

Chromium remains authoritative for layout. Font family and size are never taken as
evidence of compatibility.

**Memory validation.** The document cost model is provisional (D-044). This milestone
measures the client's real heap use per cost unit, per object type, on synthetic workloads
and recorded reference-site streams. It records the results in `BENCHMARKS.md`, and
proposes revised constants if the model is far from reality.

**Acceptance:** the library passes all of its tests on every portability target, and the
minimal client shows the synthetic documents and the reference sites (captured streams)
in the VM, with measurements recorded.

## Milestone 2.6: security evaluation

Decides the production secure channel (`SECURITY.md` §6, D-043): library portability and
licensing; entropy on Windows 95/98/ME; key format, transfer and storage; memory footprint;
handshake and throughput performance on a 486, a Pentium and a Pentium III; server-side
support; alternatives, only if TLS 1.3 PSK-only fails. No cryptographic dependency is added
before this milestone.

Both TLS 1.3 modes are evaluated, with `TLS_CHACHA20_POLY1305_SHA256` as the primary
cipher suite: `psk_ke` (PSK only) and `psk_dhe_ke` (PSK plus X25519). **Forward secrecy
(`psk_dhe_ke`) is preferred** if its cost fits the targets (D-051). Engineering targets,
not protocol limits:

| Measure | Target |
|---|---|
| Extra RAM in steady state (per connection, crypto state and buffers) | ≤ 128 KiB |
| Peak extra RAM during the handshake | ≤ 256 KiB |
| Handshake latency on a 486 | preferably < 2 s |
| Transport buffers | configurable; no duplicate copies of records; no reliance on swapping |

Connections are persistent, so a slower handshake is acceptable; steady-state memory
weighs more. Measured separately, for each mode and each CPU class: executable size;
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
2.6: hand cursor over regions, Back, image cache within the declared budget, palette
handling, key file.

**Acceptance:** runs on a clean Windows 98 SE install with no extra DLLs, over the secure
channel, and browses the reference sites; then on real hardware.

## Milestone 5: measurements

For each reference site and machine, recorded in `BENCHMARKS.md`:
- time from click to full repaint;
- bytes per navigation (display tree and images);
- peak client memory;
- share of page area sent as bitmaps;
- cost of the secure channel;
- fidelity issues.
