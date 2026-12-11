# Client architecture

This document describes how Splitweb clients are structured. The wire protocol is defined
in `PROTOCOL.md`, transport security in `SECURITY.md`, and the decisions behind both in
`DECISIONS.md` (D-038 onward), all of which take precedence over this document. libsplitweb
is implemented (milestones 2.5a and 2.5b); the Win32 backend is implemented (2.5c and the later
client checkpoints, `ROADMAP.md`).

## 1. Components

A native client is built from three components with one-way dependencies:

```
┌──────────────────────────────────────────────────────────────┐
│ Platform backend         client-win32/ (later: client-dos/…) │
│  window, scrolling, input, fonts, drawing, sockets, timers,  │
│  configuration, key storage                                  │
└──────┬─────────────────────────────────┬─────────────────────┘
       │ display tree, events, encoders  │ ciphertext bytes ⇄ socket
┌──────┴──────────────────┐   ┌──────────┴────────────────────────┐
│ libsplitweb/            │   │ Secure transport                  │
│  application protocol:  │◀──│  authenticated channel; delivers  │
│  decoding, validation,  │   │  only authenticated plaintext     │
│  display tree, resource │──▶│  (SECURITY.md)                    │
│  lifecycle, accounting  │   │                                   │
└─────────────────────────┘   └───────────────────────────────────┘
          plaintext bytes in and out
```

| Component | Responsible for | Must not know about |
|---|---|---|
| **libsplitweb** | preamble and frames, incremental decoding, validation (everything the reference checker checks), display tree, fonts and images as protocol resources, image cache and document budget accounting, encoding client messages, the protocol state machine | sockets, cryptography, windows, pixels on screen, the OS |
| **Secure transport** | the authenticated, encrypted channel; key use; turning socket bytes into authenticated plaintext and back | the application protocol (it carries an opaque byte stream), graphics |
| **Platform backend** | the socket (Winsock 1.1 on Win32), the event loop, windows and controls, creating platform fonts and bitmaps from protocol resources, drawing, hit testing input against the display tree, configuration and key files | wire formats, cryptographic details |

The backend owns the event loop. On each readable socket event it passes ciphertext to the
transport. The transport returns authenticated plaintext, if any, which the backend
feeds to libsplitweb. Bytes produced by libsplitweb's encoders go the other way through
the transport. libsplitweb and the transport never call each other directly, so each can be
tested and replaced alone, and the same library serves every platform.

The reference server keeps the same separation on its side. Milestone 2 decides whether it
uses the Python codec, or a binding to libsplitweb.

## 2. libsplitweb

### 2.1 Language and portability rules

- **C89** (ISO C90): declarations at the top of blocks, no `//` comments, no VLAs, no C99
  headers (`stdint.h`, `stdbool.h`) and no C99 library functions.
- **No OS-specific calls**, and no I/O: no `stdio`, no sockets, no time, no globals with
  state. Pure functions over caller-provided memory. The only standard headers used are
  `stddef.h` and `limits.h`. `string.h` may be used for `memcpy`, `memset` and `memcmp`
  only.
- **Fixed-width types** from the library's own header (`sw_u8`, `sw_u16`, `sw_u32`,
  `sw_i32`), chosen with `limits.h` and verified at compile time with the negative-array
  idiom (`typedef char sw_check_u32[(sizeof(sw_u32) == 4) ? 1 : -1];`). The library must
  build where `int` is 16 bits (16-bit DOS, Windows 3.1), so `int` is never assumed to hold
  more than 16 bits.
- **Explicit wire decoding**: every field is read and written byte by byte with shifts
  (`b[0] | b[1] << 8 …`). No structure is ever cast onto wire bytes, and nothing depends on
  host byte order, structure padding or alignment. The library is therefore correct on
  little-endian and big-endian hosts with no configuration. A compile-time endianness
  switch does not exist.
- **Checked arithmetic**: every computation on wire values that can overflow (lengths,
  offsets, `stride × height`, cost sums, `fx` accumulation) goes through helpers that
  report overflow instead of wrapping (`sw_add_u32`, `sw_mul_u32`, `sw_add_i32`). Signed
  overflow is never relied on.
- **No undefined behavior** under any input: no shifts by ≥ the type width, no shifts of
  negative values, no reads past a buffer. Arithmetic shift for `fx` rounding is written
  portably (floor division done in unsigned arithmetic, then converted).

### 2.2 Memory

- **Caller-provided allocator only.** The library receives a structure with `alloc`, `free`
  and a user pointer, and never calls `malloc`. A backend can therefore enforce budgets,
  use a platform heap, or inject failures in tests.
- **Graceful allocation failure.** Every allocation can fail. Failure never crashes and
  never corrupts state. The library reports it as an event (`OUT_OF_MEMORY` for the
  document or image concerned, §9.8 and §10.5 of PROTOCOL.md), keeps what it already
  stored, and gives the backend the `CLIENT_ERROR` to send.
- **Bounded allocations.** Fixed at session start: the font table (64 entries, inside the
  session structure) and the image table (`max_images` entries plus 16 for refused images,
  D-067). One frame buffer, at most `max_message − 6` bytes: allocated on demand
  for fragmented payloads and grown without copying, or reserved at session start
  (D-059). Payloads that arrive whole are decoded in place. Per document: records in
  blocks of a configurable size (16 KiB by default), allocated as the document grows,
  within `doc_bytes_max` (D-066), and, while it is received, an id set and a layer map
  (D-069). Per image: storage of `data_size` through the image sink. `IMAGE_DATA` bytes
  go straight from the input to the sink, never through the frame buffer. Nothing else
  grows with page size.
- **Accounting before allocation.** Every allocation of the library goes through one
  accounting layer that charges its size and a modelled heap overhead, and checks the
  session's limits before calling the caller's allocator (D-068).
- **No hidden ownership.** Each allocation has one owner and one release point: images on
  `FREE_IMAGE` or session end, a document on its replacement (at `BEGIN_DOCUMENT` or at
  the next `END_DOCUMENT`, depending on `keep_previous`, D-073), the build-time id
  structures at `END_DOCUMENT`, all of it on session end.

### 2.3 Incremental decoding

- The decoder is a state machine fed with byte chunks of any size, including one byte at a
  time, as the transport delivers them. It never needs a whole message in one call, and
  never blocks.
- Output is a sequence of events (handshake completed, document begun or ended, object
  added, resource defined, error), delivered by return value or callback, never by
  re-entering the caller in the middle of a state change.
- On a protocol violation the decoder enters a terminal state. It reports the
  `CLIENT_ERROR` the backend must send, and accepts no more input. Partial documents
  remain readable, so the backend can keep displaying what arrived.
- The display tree is exposed read-only: objects in paint order, with the layer and
  rounding helpers of PROTOCOL.md §2 and §9.6 (device positions of a text run, screen
  mapping of a layer, hit testing of regions).

### 2.4 Platform-specific images

Pixels are written through an image sink (D-067): `create` allocates storage for a
registered image, `write` receives spans of one row with their row number and byte offset
in the row, and `destroy` releases it. Spans never cross a row, so a backend can place
them in any row order without a staging buffer. The default sink stores pixels exactly as
received (top-down rows, session format). The Win32 backend supplies a sink that writes
rows bottom-up (`docs/clients/win32.md`), with no second copy of the image.
From protocol 0.4 (libsplitweb since C2b to C2e, the Win32 client since C2f, accepted 2026-12-10; the servers follow in C2g), the store holds the encoded form of
DEFLATE and JPEG images (L2). Their decoded copies are written through the same sink on
demand, into a bounded least-recently-used cache (L1). RAW images keep the path above. The
design, the memory budget and the codecs are in `docs/IMAGES.md`. Sinks
allocate through the session's accounting allocator.

### 2.5 Hardware targets and memory budget

Resource efficiency is an architectural requirement, not an optimization (D-050).

| Target | System |
|---|---|
| Primary | Windows 95/98 with 32–128 MiB of RAM |
| Secondary | 16 MiB of RAM |
| Experimental | 8 MiB of RAM or less |

The x86 CPU **compatibility baseline** is a **486DX-class** processor: a hardware x87 FPU may
be assumed; MMX, SSE and later instruction sets, and hardware cryptography, are not (D-064).
The 486SX and other FPU-less machines are no longer mandatory targets. The baseline is
unchanged for checkpoint C2; requiring MMX would be a separate decision.

The **primary performance target** of the Windows 9x client is the Pentium MMX and later
compatible processors (D-139). MMX is a strategic optimization target: accelerated paths are
selected at run time, and the portable scalar paths stay as correctness references and as the
486 path.

**Priorities** (D-139, D-141): functional correctness, stability, responsiveness and practical
usability come before additional visual fidelity and bandwidth savings; memory and resource
limits are hard constraints. Expensive transformations move to the server whenever practical,
and client computation is eliminated before it is accelerated. Text legibility, geometry,
interactive controls and meaningful visual information come first; lower photographic and
decorative fidelity is acceptable where it materially improves usability, CPU time or memory.

**Arithmetic.** The portable library's own code is integer-only (its arithmetic is fixed point
by protocol; for one build configuration, including the JPEG decoder configuration, its
results are identical on every platform; lossless decoding and the §4.7 conversion are
identical in every configuration). Computationally intensive
paths prefer integer and fixed-point arithmetic, which also suits MMX. The vendored libjpeg is
configured for its integer paths (islow IDCT, fixed-point colour conversion); its unused float
IDCT is still linked, through OpenWatcom's `-fpc` helper calls, and the OpenWatcom run-time
library contains x87 code (FPU probe, helpers). The program is therefore not shown to run
without an FPU (`docs/d/D-UPSTREAM-REUSE.md` §5). Backends may use floating point where it is
natural; fixed point is not introduced only to avoid it.

The whole client, Splitweb included, must fit a memory budget chosen by the system's RAM.
These are configurable engineering targets, not protocol limits:

| System RAM | Splitweb budget |
|---|---|
| 8 MiB | 1–2 MiB |
| 16 MiB | 2–4 MiB |
| 32 MiB | 4–8 MiB |
| 64 MiB | 8–16 MiB |
| 128 MiB | 16–32 MiB |

The budget covers everything the client holds: the protocol library and its frame
buffer, the display tree, the image cache, font resources, network buffers, the
cryptographic state of the secure transport, and the platform's rendering resources
(back buffer, DIBs, GDI objects).

Rules:
- **No duplication.** Each piece of data has one copy: images are decoded straight into
  their final buffer (§2.4), payloads are not staged twice, and a decrypted record goes
  straight to the decoder.
- **No reliance on swapping.** The budget is sized so the working set stays in physical
  RAM; a design that only works with the swap file in use fails the target.
- **The server adapts.** The client advertises its limits in the `LIMITS` capability (`max_message`,
  `document_budget` and the image limits; PROTOCOL.md §5.6; `docs/IMAGES.md` §4 for 0.4), derived from this budget. The server reduces document complexity to fit
  them: fewer objects, merged bitmaps, images at lower depth or omitted. It never sends
  a document the client cannot hold.

The budget is split between components by the backend configuration; how much goes to
the image cache versus the display tree is measured in milestone 2.5d. The provisional
splits, and how the library's share is enforced, are in `docs/BENCHMARKS.md` and D-068.

## 3. Secure transport layer

**Deployment model (D-140).** The primary deployment is a trusted LAN isolated by its operator,
where plaintext transport is acceptable and not by itself a release blocker; the secure layer
below is a deferred investigation, not a commitment. Structural validation, bounds checking and
resource accounting of every received byte are unchanged whatever the transport. Since D-142
(2026-12-11), `PROTOCOL.md` §6.1 defines plaintext TCP on such a network as the channel of this
version, without confidentiality, authentication or integrity beyond TCP checksums.

Defined in `SECURITY.md`. From the architecture's point of view it is a byte-stream filter
with this interface:

- `handshake / feed_ciphertext / take_plaintext / give_plaintext / take_ciphertext /
  close`, all non-blocking, caller-provided allocator, same portability rules as
  libsplitweb;
- plaintext is released only after its record has been authenticated, and only after the
  handshake has completed with mutual authentication;
- implementations: the secure profile chosen by the security evaluation milestone, and a
  **plaintext** filter (the channel of this version) that passes bytes through, compiled in only on request
  and enabled only by explicit configuration (`SECURITY.md` §5).

The transport may live in its own directory (`libsplitweb-transport/` or a vendored
library) depending on the outcome of the security evaluation. It is not part of
libsplitweb, so the application library never links cryptographic code.

## 4. Win32 backend (`client-win32/`)

Owns: `WinMain` and the message loop; the main window with its toolbar (Back, Forward,
Reload, Stop, address bar, Go), the viewport child window with its scrollbars, and the
status strip (D-078); Winsock 1.1 with `WSAAsyncSelect`; timers for keepalive; `HFONT`s for font
ids; DIB storage via the image sink; banded GDI drawing (D-079); hit testing via
the library's helpers; the INI file and the key file. Details are in
`docs/clients/win32.md`.

## 5. Test plan for libsplitweb

All tests run on the development host. None needs Windows. Tools are added, each in its
own commit with its `THIRD_PARTY.md` entry, when milestone 2.5 starts.

| Area | Test |
|---|---|
| **Conformance** | a host-only test tool (`libsplitweb/tests/describe.c`, which may use `stdio`) prints the canonical description of a stream through the library. It must equal every `protocol/vectors/*.txt`, as the Python codec does |
| **Fragmented streams** | every vector is fed one byte at a time, and in 1 000 random chunkings per vector (fixed seeds). Events and the final state must equal those of one whole-buffer feed |
| **Memory limits** | a counting allocator with a byte budget. Every vector runs with budgets from 0 up to its peak use, and must report `OUT_OF_MEMORY` or `DOCUMENT_OVERFLOW` cleanly, never crash or leak |
| **Allocation failure** | fault injection: for a vector that makes N allocations, run N times, failing the k-th allocation on run k. Each run must end in a consistent state with every successful allocation freed at teardown |
| **Malformed input** | the negative vectors; a mutation fuzzer over the vectors (bit flips, truncation, length-field edits, chunk splices); all under AddressSanitizer and UndefinedBehaviorSanitizer. The checker's verdict must match the Python codec's on every mutated input (differential testing) |
| **Arithmetic** | unit tests for the checked helpers at the limits (`0xFFFFFFFF`, −2³¹), `fx` rounding of negative values, `stride × height` overflow, cost overflow |
| **Portability** | build with `-std=c89 -pedantic -Wall -Wextra -Werror` on GCC and Clang. Build with OpenWatcom for 32-bit (`wcc386`) and 16-bit large model (`wcc -ml`) to catch `int` size assumptions. Run the conformance and fragmentation tests on a big-endian target under user-mode emulation |
| **Footprint** | object code size per target, and peak allocation per reference site, recorded in `BENCHMARKS.md` |

The fuzzer, sanitizers and big-endian emulator are development tools. Candidates (and
their licenses) are chosen and recorded when milestone 2.5 begins. No code from them enters
the repository.
