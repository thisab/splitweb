"""Lines of the Python reference's description that libsplitweb does not produce, by
design, and the filter that removes them before a comparison (D-131).

- Whole-stream server checks (PROTOCOL.md §9.4.5, §10.5, D-130, D-131): the U <= A - max(R, D)
  rule evaluated at END_DOCUMENT (a server obligation that a client does not evaluate), and
  references to freed masks: a bounded client cannot tell a freed id from a forgotten refusal
  or a legally skipped id, so a freed mask is, for it, a mask it does not hold (a note).
  Frees of images that a document refers to are not filtered: the client detects them.
- Decoding results (§9.4.2 step 4): libsplitweb does not decode images yet (C2d). Those
  vectors are compared with the reference's description without decoding
  (refclient/decode.py --no-decode), not filtered here.

Usage as a module: filter_reference(text) -> (filtered text, number of problems removed).
"""
import re

_DROP = [
    re.compile(r"  !! image budget exceeded after frame \d+: "),
]
_MASK_FREED = re.compile(r"  !! mask (\d+) was freed: the server must not refer to it "
                         r"\(the client draws nothing\)$")
_SUMMARY = re.compile(r"-- (\d+) frames, (\d+) problems$")


def filter_reference(text):
    out, frame, removed = [], [], 0
    rewritten = [False]

    def flush():
        # in a frame with a rewritten line, the note comes before the problems, as the
        # client reports it; every other frame keeps the reference's order
        if not rewritten[0]:
            out.extend(frame)
            frame.clear()
            return
        rewritten[0] = False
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
            rewritten[0] = True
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
