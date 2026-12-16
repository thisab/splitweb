# Draft vectors for protocol 0.5 (D9, page interaction)

**Draft, for protocol review (D-192; revised by the pre-freeze review, D-193).** They follow `docs/d/D9-PROTOCOL-0.5.md`, not `docs/PROTOCOL.md`, which still
defines 0.4. No checker runs them yet.

- **Files.**
  - `.vec`: the sources, in the language of `../README.md`.
  - `.bin`: assembled with `../tools/vecasm.py`, which knows no message meanings.
  - `EXPECTED.md`: the expected decoding, hand-derived from the draft. It also states what has been checked:
    `vecasm --check` shows only that each `.bin` is the assembly of its `.vec` (assembly validity). Whether a
    decoder reports exactly the expected problems (decoder conformance) cannot be checked until a 0.5 decoder
    exists.
- **After approval.**
  - The vectors move to `../vectors/` with the next free numbers.
  - The reference decoder implements 0.5, and the `.txt` expectations are generated with it and reviewed against
    the specification, as for every vector.
  - The existing 0.4 vectors whose meaning changes are revised in the same step:
    - preambles and versions: 01 to 05;
    - CLICK: 07 and 14 (18 to 34 bytes);
    - SCROLL_TO RESTORE: 42, where reason 2 is no longer reserved;
    - FEATURES: 23, 24, 26 and 37, where 13 is no longer reserved and requires 8.
  - No 0.4 vector sets `BEGIN_DOCUMENT` flag bit 2 (now SAME_PAGE). The check without the feature is new (vector 12).
