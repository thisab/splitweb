# JPEG fidelity: normative review (proposal, 2026-12-11)

Status: **proposal for review. Nothing here changes `PROTOCOL.md`, a test, a decoder setting or a
policy.** It is the checkpoint recorded by D-144 (C2h U2), after C2h and before any release
decision. Guidance: D-139 (priorities), D-141 (fidelity philosophy). Inputs: a read-only
inventory of 2026-12-11 (requirements, tests and decoder configuration, §1–§3), the C2d codec
measurements, the g6 study (`docs/c2/C2G-JPEG-STUDY.md`) and the P233 decoder benchmark
(`docs/d/D-DECODER-BENCHMARK.md`).

## 1. Existing requirements

| # | Requirement (short quote) | Location | Status |
|---|---|---|---|
| R1 | "JPEG decoding is not bit-exact across decoders." | PROTOCOL §4.6.4 | normative statement |
| R2 | "A receiver's IDCT MUST be at least as accurate as the IJG integer method ("islow")." | §4.6.4 | **normative MUST** |
| R3 | "Chroma upsampling may differ between decoders." | §4.6.4 | normative permission |
| R4 | Conformance judged on 8-bit R, G, B before §4.7 "against the reference decoder of the codec test corpus" (E_max, E_p999, E_mean); the reference decoder is not named (the corpus uses Pillow's libjpeg-turbo) | §4.6.4; IMAGES; C2D §6.3 | normative definition |
| R5 | Bounds "provisional", "fixed by the measurements of checkpoint C2"; initial targets E_p999 ≤ 8, E_mean ≤ 1.0, E_max measured | §4.6.4 | provisional |
| R6 | "No relaxing to fit an implementation"; relaxing only by a recorded decision citing measurements | §4.6.4 | normative process rule |
| R7 | APP/COM and other metadata MUST have no effect on colour or geometry | §4.6.1 | normative |
| R8 | Nf = 3 is full-range BT.601 YCbCr; Nf = 1 grey, R = G = B = Y | §4.6.3 | normative |
| R9 | Decoder errors and warnings make decoding fail | §4.6.2 | normative |
| R10 | Baseline profile (SOF0, 8-bit, sampling (1,1), (2,1), (2,2)); other markers are violations | §4.6.1 | normative |
| R11 | §4.7 conversion of the 8-bit output: fixed truncation; PAL8 nearest entry, lowest index on a tie, no dithering | §4.7; D-124 | normative, exact |
| R12 | "JPEG pixels are tested by a codec test corpus, against the tolerance of §4.6.4"; vectors test JPEG structure only | PROTOCOL, conformance list | normative test obligation |
| R13 | IJG libjpeg 9f, integer IDCT, warnings are failures, no fake EOI | D-129 | accepted decision |
| R14 | Subsampled tolerance mismatch "outstanding"; bounds unchanged | D-133 review, D-137 U9, IMAGES §8.3 item 4 | status |
| R15 | Bit-exactness between algorithms "desirable but not universally required"; deterministic regression per implementation and functional correctness "remain required" | D-141 | accepted direction |
| R16 | §4.6.4 and current regression tests unchanged until this review | D-144 | decision |
| R17 | "results must be identical on every platform" (libsplitweb; scope does not say whether a decoder configuration is included) | ARCHITECTURE | ambiguous scope |
| R18 | g6: candidate fidelity envelope (δ_P = 0.5 dB, δ_S = 0.002), not adopted | g6 study §7; C2G plan §18 | provisional, not normative |

Current decoder (`libsplitweb/src/sw_jpeg.c`): `JDCT_ISLOW`; `do_fancy_upsampling` not set (library
default TRUE: for 4:2:0 and 4:2:2, libjpeg 9f produces chroma through its scaled 16-point IDCT);
`scale_num`/`scale_denom` not set (default 1:1; `docs/c2/C2D-CODEC-INTEGRATION.md` §2.4 item 6
describes them as set: an editorial discrepancy to correct); no quantization, dithering or raw
output; output size must equal `width × height` (else `GEOMETRY`).

## 2. Tests that enforce fidelity or identity

| # | Test | Kind | Runs in |
|---|---|---|---|
| T1 | `test_codec.c`: SHA-256 of the RGB output of 18 JPEG fixtures, "JPEG output hash (libjpeg 9f, C2d)" | **exact hash** | `make test` |
| T2 | `test_codec.c`: E_p999 ≤ 8, E_mean ≤ 1.0 against Pillow, **non-subsampled fixtures only** (skipped without Pillow) | tolerance | `make test` |
| T3 | Subsampled fixtures: E-measures printed, not checked | report | `make test` |
| T4, T5 | §4.7 conversion of the RGB output; markers, ids, JFIF and Adobe variants give identical output | self-consistency (decoder-agnostic) | `make test` |
| T6 | Negative fixtures (progressive, restart markers, …): status and reason | structure | `make test` |
| T7, T8 | `jpeg_tolerance.py` (768 images), g6 study scripts | report only | `make tolerance`, `make jpeg-study` |
| T9 | `sw_bench`: decoded hashes equal the host's libjpeg 9f output | exact hash | `make bench` |
| T10 | Server: Pillow decode vs original, mean error < 6.0 | sanity (server) | server tests |
| T11 | `check_exe.py`: nothing beyond 486/387 instructions | build gate | `make check` |
| T12 | Vendored sources match their recorded hashes | provenance | `make -C third_party verify` |
| T13 | Vectors 65–69: JPEG structure only; decoded hashes only for DEFLATE | structure | refclient, libsplitweb |

## 3. What constrains the candidates of D-139/D-141

| Candidate | Blocked by a requirement | Fails a test outright |
|---|---|---|
| libjpeg-turbo instead of libjpeg 9f | none normatively (R3 allows its h2v2 upsampling); R13 is a decision to revisit | T1, T9 (subsampled fixtures at least; turbo's islow vs 9f's islow not measured); T12 (new provenance) |
| fast integer IDCT (`JDCT_IFAST`) or a reduced-precision SIMD IDCT | **R2** (islow floor), R6 | T1, T9 (if the output differs; not measured) |
| other chroma upsampling (plain, or separate fancy instead of 9f's scaled chroma IDCT) | none (R3) | T1, T9 for subsampled fixtures; T2 does not cover them |
| MMX colour conversion or IDCT | R2 if less accurate; R17 if read as identity across paths | T11 (separate dispatch decision), T1/T9 if the output differs |
| reduced-size decoding (DCT scaling) | output geometry (§4.6.1 X = width, Y = height; §11.1); decoder `GEOMETRY` check | T1; decoder path |

Conclusion: only **R2** (with R6) and the **wording of R4/R12** make a pixel-changing decoder
non-conforming; the exact hashes **T1/T9** fail on any pixel change but are implementation
regression tests, not protocol requirements. Reduced-size decoding is not a fidelity matter:
the server already controls the size it sends (adaptive resizing, `docs/IMAGES.md` §13), so it
stays out of scope.

## 4. Requirement classes (proposed)

| Class | Proposal | Normative? |
|---|---|---|
| A. Structure and protocol conformance (R7, R9, R10, §4.6.2) | unchanged | **normative** |
| B. Output geometry and negotiated formats: exactly `width × height`, 8-bit R, G, B per sample, then §4.7 (R11) | unchanged; state explicitly that a receiver never changes the decoded size | **normative** |
| C. Resource limits (§10.5, IMAGES budgets) | unchanged | **normative** |
| D. Exactness of lossless forms (RAW, DEFLATE; vectors give SHA-256) and of the §4.7 conversion as a function of the 8-bit samples | unchanged | **normative** |
| E. Deterministic regression of one implementation: fixed inputs, recorded outputs **per decoder configuration** | moved from the protocol to implementation test policy (IMPLEMENTING_A_CLIENT, libsplitweb tests); a configuration change re-records outputs by review | implementation requirement, not protocol |
| F. Numerical differences between valid JPEG decoders (IDCT, upsampling, rounding, SIMD) | permitted; the islow floor becomes a recommendation; a faster or simpler method is allowed under conditions (§5) | **normative permission** |
| G. Practical visual fidelity (photographs vs text, diagrams, informational graphics) | engineering evaluation (E-measures against a reference decoder; PSNR/SSIM against the source, g6) recorded per configuration; preserving text and line art is first the **server's** job (text as text; lossless forms for line art) | guidance; not a protocol bound |

## 5. Proposed wording (draft for `PROTOCOL.md`; not applied)

Replace §4.6.4 with:

> #### 4.6.4 Accuracy
>
> - JPEG decoding is not bit-exact across decoders. Decoders may differ in the IDCT, chroma
>   upsampling, intermediate rounding and colour-conversion arithmetic. A receiver is not
>   required to reproduce the output of any particular decoder.
> - What is required of every receiver: the structure (§4.6.1), failure (§4.6.2) and colour
>   (§4.6.3) rules; output of exactly `width × height` pixels of 8-bit R, G and B samples; the
>   conversion of §4.7 applied to those samples.
> - A receiver SHOULD use an IDCT at least as accurate as the IJG integer method ("islow") and
>   SHOULD upsample chroma by interpolation. It MAY use a faster or simpler method (for example
>   a fast integer IDCT, a reduced-precision SIMD IDCT, or replicated chroma) when this
>   materially reduces processor time or memory use on its platform, and it documents the
>   methods it uses.
> - Fidelity is evaluated, not bounded, by this specification: the measures `E_max`, `E_p999`
>   and `E_mean` against a reference decoder, defined below, are engineering measurements for
>   comparing implementations and configurations. They are not conformance bounds.
> - Servers keep informational content legible independently of the receiver's decoder: text is
>   sent as text, and images whose information is in edges or small detail (text in images,
>   diagrams, line art) are preferably sent in a lossless form when one fits (`docs/IMAGES.md`
>   §11).

(The E-measure definition table stays, labelled informative.)

In the conformance list, replace "JPEG pixels are tested by a codec test corpus, against the
tolerance of §4.6.4" with:

> JPEG decoding is tested for structure, failure behaviour and geometry; its pixels are tested
> by deterministic regression of each decoder configuration (fixed inputs, recorded outputs) and
> evaluated against a reference decoder as an engineering measure (§4.6.4).

**Justification.** Classes A–D carry interoperability and safety; none depends on a decoder's
arithmetic. A fixed bound against one reference decoder makes a valid, cheaper decoder
non-conforming, which contradicts D-139 and D-141 (lower photographic fidelity acceptable when it
materially improves CPU or memory use), while it does not protect what matters most (text and
diagrams), which the server controls. R6 ("no relaxing to fit an implementation") protected the
bounds as conformance bounds; as engineering measurements it is no longer needed, and the
recorded-decision discipline moves to class E (a configuration change is reviewed and recorded).
The g6 criteria are not adopted as protocol requirements; they remain the measurement method.

**Wire and compatibility.** No wire change. Every existing implementation conforms to the
proposed text (it is a relaxation plus documentation duties). Other proposed edits, all
editorial: ARCHITECTURE "results must be identical on every platform" scoped to "for the same
decoder configuration"; D-129 recorded as the current configuration, not a requirement;
C2D §2.4 item 6 corrected (scaling is the library default, not set).

## 6. Implications for tests (when adopted; nothing changed now)

| Test | Change |
|---|---|
| T1 | kept; its label and table keyed by decoder configuration ("libjpeg 9f, islow, fancy"); a new configuration gets its own recorded hashes, regenerated by an explicit script and reviewed |
| T2 | kept for the current configuration as a regression guard (no longer "the §4.6.4 bound"); for another configuration, its own recorded envelope (measured values plus a stated margin) |
| T3, T7, T8 | unchanged: reports; the g6 measures become the documented evaluation for any configuration change |
| T9 | hashes per configuration, as T1 |
| T4–T6, T10, T12, T13 | unchanged |
| T11 | unchanged; MMX needs its own decision on dispatch (D-UPSTREAM-REUSE §5), independent of fidelity |
| new | a small legibility check for informational graphics (text and line-art fixtures, measured per configuration) — proposed for the first configuration change, not now |

Vectors, expected `.txt` files, refclient and the differential tests are not affected.

## 7. Decisions requested

1. Adopt classes A–G (§4) as the structure of the requirements.
2. Adopt the §4.6.4 replacement and the conformance-list wording (§5), or keep the islow floor
   as a MUST (then a fast IDCT stays excluded and only upsampling and library choice are open).
3. Whether numerical bounds remain anywhere normative (for example a coarse gross-error guard
   such as a maximum mean error against the reference), or none.
4. The server-side guidance on lossless forms for text and line art: normative SHOULD in
   §4.6.4 as drafted, or only in `docs/IMAGES.md` §11 (codec policy is not changed by this review).
5. The test policy of class E (where it is written: `docs/IMPLEMENTING_A_CLIENT.md` and
   `libsplitweb/README.md`).
