"""Lines of the Python reference's description that libsplitweb does not produce, by
design, and the filter that removes them before a comparison (D-131).

- Whole-stream server checks (PROTOCOL.md §9.4.5, §10.5, D-130): the U <= A - max(R, D)
  rule evaluated at END_DOCUMENT, frees of images a document refers to, and references to
  freed masks. They need the history of every image of the session; a client keeps none,
  and a freed mask is, for the client, a mask it does not hold (a note).
- Decoding results (§9.4.2 step 4): libsplitweb does not decode images yet (C2d). Those
  vectors are compared with the reference's description without decoding
  (refclient/decode.py --no-decode), not filtered here.

Usage as a module: filter_reference(text) -> (filtered text, number of problems removed).
"""
import re

_DROP = [
    re.compile(r"  !! image budget exceeded after frame \d+: "),
    re.compile(r"  !! image \d+ freed although the document being sent refers to it$"),
    re.compile(r"  !! image \d+ freed outside a document although the last document refers to it$"),
]
_MASK_FREED = re.compile(r"  !! mask (\d+) was freed: the server must not refer to it "
                         r"\(the client draws nothing\)$")
_SUMMARY = re.compile(r"-- (\d+) frames, (\d+) problems$")


def filter_reference(text):
    out, frame, removed = [], [], 0

    def flush():
        # notes come before the problems of a frame
        first = next((i for i, l in enumerate(frame) if l.startswith("  !! ")), len(frame))
        moved = [l for l in frame[first:] if l.startswith("  note: ")]
        rest = [l for l in frame[first:] if not l.startswith("  note: ")]
        out.extend(frame[:first] + moved + rest)
        frame.clear()

    for line in text.split("\n"):
        if any(r.match(line) for r in _DROP):
            removed += 1
            continue
        m = _MASK_FREED.match(line)
        if m:
            removed += 1
            frame.append(f"  note: mask {m.group(1)} not held: nothing drawn")
            continue
        if line.startswith("#") or line.startswith("-- ") or not line.startswith("  "):
            flush()
            s = _SUMMARY.match(line)
            if s:
                line = f"-- {s.group(1)} frames, {int(s.group(2)) - removed} problems"
            out.append(line)
        else:
            frame.append(line)
    flush()
    return "\n".join(out), removed
