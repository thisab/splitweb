# Checkpoint D: planning notes

Status: working notes, opened 2026-12-11. They collect physical evidence gathered before
checkpoint D, what it does and does not establish, and measurements prepared for D. Decisions
stay in `docs/DECISIONS.md`; the checkpoint itself is described in `docs/ROADMAP.md`
("D: integration, host validation and preparation of physical tests").

## 1. First physical runs of the 0.4 client: RAW-only and compressed

Two bounded runs of the same 31-line script (a subset of NI: two photograph pages, Back, the
codecs scene, `compare`) on the Pentium MMX 233, Windows 98, 1024 × 768 at 24 bpp, RGB555
sessions, against the 0.4 synthetic server. Details: `docs/c2/C2G-SERVER-MIGRATION.md` §15
(RAW only: no codec was offered, D-138) and §16 (after D-138: DEFLATE and JPEG).

| | RAW only (§15) | DEFLATE and JPEG (§16) |
|---|---|---|
| Executable | `0ecf2ddf…341ff3` | `619206df…9aaa23` |
| Tier, codecs offered | 3, none | 1, DEFLATE + JPEG |
| Images registered | 14 RAW | 11 JPEG, 3 DEFLATE |
| Encoded image residency U (end) | 1 373 952 bytes | 145 394 bytes (about 9.45 × smaller) |
| Decoded-copy residency L (peak) | 0 (RAW is drawn from its block) | 1 003 424 bytes, 12 copies |
| Decoder workspace W (peak) | 0 | 39 904 bytes (W_max 393 216) |
| Library memory charge (peak) | 1 489 736 bytes | 1 287 072 bytes |
| Decodes | 0 | 12 (9 JPEG, 3 DEFLATE), 705 ms in total |
| Images not decoded | (none needed) | 2 photographs outside the view, registered and never drawn |
| Bytes received by the client (measured) | 1 375 945 | 146 873 |
| Runner execution time | 10.6 s | 7.0 s |

What this shows, and what it does not:
- The library's total peak fell by about 202 KB although the compressed run also held 12
  decoded copies and a decoder workspace: the encoded forms are much smaller than RAW, and the
  decoded copies exist only for images that were drawn (deferred decoding of images outside
  the viewport).
- Encoded residency U is the memory the client holds for encoded images; it is not network
  traffic. The bytes received are reported separately, as the client counted them.
- These are two single runs, not a controlled benchmark: the executables differ (the `Codecs`
  reading), V and therefore A differed slightly (23 527 424 against 23 371 776 bytes available),
  and execution time includes connection set-up and the script's waits. No statistical claim
  is made.
- The message-loop gap probe reported 126 ms at most over 13 probes in the compressed run,
  while one paint spent 405 ms decoding five photographs: the sampled probe did not capture
  that paint. Better responsiveness instrumentation (gaps during decoding paints, input latency
  while decoding) is deferred to checkpoint D.
- The workspace peak (39 904 bytes for photographs up to 400 × 300) does not establish the
  worst case; W_max and the workspace caps (48 and 384 KiB, accepted with C2d) stay as approved.

## 2. PAL8 smoke run (prepared, not run)

The same script and INI file, with the executable after the feature-name log correction
(`618d2429cf7339b89ea7504939040427a1f0811583e23fc341db904cc8a5b6df`, 331 776 bytes), for a
physical run when the test machine's operator has set an 8-bpp (256-colour) display. The
display is never changed by the tests. The run counts as PAL8 evidence only if the client's
`info` reports 8 bits per pixel and a palette device.

Expected negotiation (host derivation, not measured):
- pixel format PAL8 with the client's realized identity palette (or its stand-in, D-108),
  logged by the client's `palette:` lines;
- features: STICKY_LAYERS, IMAGE_STRETCH, DOWNLOADS, SCROLL_POSITION, the mask features the
  renderer supports at 8 bpp (`mask_caps()`), IMAGE_DEFLATE and IMAGE_JPEG if the tier allows;
- codec selection by the server: with the measured budget of §1 and a PAL8 HELLO, the
  synthetic server chose DEFLATE for all 14 images of the script (host replay; in PAL8 sessions
  lossless is preferred unless L > 4 J, IMAGES.md §11). JPEG decoding to the palette is
  therefore **not expected** from this script. Comparing JPEG and palette-conversion costs with
  the RGB555 run needs content on which DEFLATE does poorly (photographic or noisy images, for
  example from the g6 corpus); no codec is forced to obtain it.
- Host observation: the synthetic server spent 0.26–1.05 s per photograph preparing the PAL8
  candidates on the development host (server side; not a client cost).

Measurements to record: negotiated features and pixel format; palette configuration (identity
or stand-in, entries); the codecs the server actually selected per image; per-image decode
durations and dimensions; encoded (U) and decoded (L) occupancy; decoder workspace peak; paint
durations; `compare` results (with the same limitation as §16: the window against the library's
own rendering, in palette indices at 8 bpp); heap and GDI objects at exit.

## 3. Adaptive image resolution

Deferred investigation: `docs/IMAGES.md` §13 (measured basis, current capture behaviour,
candidate server-side policies, outstanding measurements).
