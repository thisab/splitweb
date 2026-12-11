"""Placeholder diagnostics: a machine-readable companion to the canonical description.

`decode.py --diag` writes these events as JSON Lines instead of the canonical text
(docs/c2/C2H-PLAN.md §7.4, schema in refclient/README.md). The canonical description, the
expected `.txt` files of the vectors and the C describer are not affected.

Events, in stream order, one JSON object per line with sorted keys:
- "stream": the first line: schema version, direction, byte count.
- "placeholder": one per IMAGE_PLACEHOLDER frame; "valid" is true only if the reason is
  defined (PROTOCOL.md §9.10.1), the destination is not empty and the frame has no problem.
- "problem": one per problem the checker reports, in frame order, then the problems of the
  stream itself ("frame" null).
- "summary": the last line: counts of frames and problems, of valid placeholders by reason
  name, and of invalid placeholders (an undefined reason is never counted as a reason).

Nothing depends on the environment: no timestamps, paths or host names.
"""
import json

from . import protocol as P

SCHEMA = 1


def diagnose(data: bytes, session) -> list:
    """The diagnostic events of a byte stream as received by one side (see the module text)."""
    _, frames, stream_problems = P.decode_stream(data, session)
    events = [{"event": "stream", "schema": SCHEMA, "direction": session.direction,
               "bytes": len(data)}]
    counts = {name: 0 for name, _ in P.PLACEHOLDER_REASONS.values()}
    invalid = 0
    nprob = len(stream_problems)
    revision = None
    for i, f in enumerate(frames, 1):
        m = f.msg
        name = P.NAMES.get(f.op, "UNKNOWN")
        if f.op == P.BEGIN_DOCUMENT and m is not None:
            revision = m["revision"]
        if f.op == P.IMAGE_PLACEHOLDER and m is not None:
            r = P.PLACEHOLDER_REASONS.get(m["reason"])
            empty = m["dest"][2] <= 0 or m["dest"][3] <= 0
            valid = r is not None and not empty and not f.problems
            if valid:
                counts[r[0]] += 1
            else:
                invalid += 1
            events.append({
                "event": "placeholder", "frame": i, "offset": f.offset,
                "object_id": m["object_id"], "parent_id": m["parent_id"],
                "revision": revision, "dest_fx": list(m["dest"]),
                "reason": m["reason"], "reason_name": r[0] if r else None,
                "text": r[1] if r else None, "valid": valid})
        for pr in f.problems:
            events.append({"event": "problem", "frame": i, "offset": f.offset, "op": name,
                           "text": pr})
        nprob += len(f.problems)
        if f.op == P.END_DOCUMENT:
            revision = None
    for pr in stream_problems:
        events.append({"event": "problem", "frame": None, "offset": None, "op": None,
                       "text": pr})
    events.append({"event": "summary", "frames": len(frames), "problems": nprob,
                   "placeholders": counts, "invalid_placeholders": invalid})
    return events


def to_jsonl(events) -> str:
    return "".join(json.dumps(e, sort_keys=True, separators=(",", ":")) + "\n" for e in events)
