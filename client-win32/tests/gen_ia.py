"""The server stream of tests/test_ia.c (protocol 0.5, features 8 and 13).

Usage: python3 gen_ia.py OUT.BIN

Six documents of one session, built with the reference encoder and checked with the
reference decoder (it must report no problem):
  1  a page load: a link (target 1), a text field "abc" (target 5, two line boxes),
     a password field (6), a check box (7), a submit button (8), a multi-line field (9)
  2  SAME_PAGE, RESTORE: the same fields
  3  SAME_PAGE, RESTORE: field 5 now "abcd"
  4  SAME_PAGE, RESTORE: field 5 is a password field
  5  SAME_PAGE, RESTORE: field 5 is gone; field 9 changed its flags only (TRUNCATED)
  6  a new page load: field 5 again, with the same target value as before
"""
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "refclient"))
from splitweb import protocol as P  # noqa: E402

LINK, BUTTON, TEXT_INPUT, CHECKBOX = 1, 2, 3, 4
SAME_PAGE = 4


def px(v):
    return int(round(v * 64))


def region(oid, x, y, w, h, kind, action, flags, target, text):
    return {"op": P.INTERACTIVE_REGION, "object_id": oid, "parent_id": 0, "paint_order": oid - 1,
            "header_flags": 0, "clip": None, "bounds": (px(x), px(y), px(w), px(h)), "kind": kind,
            "action": action, "flags": flags, "target_node": target, "text": text}


def fields(f5=(0, b"abc"), f9_flags=1, with5=True):
    rs = [(LINK, 1, 0, 1, b"http://ia.invalid/next"),
          (CHECKBOX, 1, 1, 7, b""),
          (BUTTON, 1, 1, 8, b""),
          (TEXT_INPUT, 2, 2, 6, b""),
          (TEXT_INPUT, 2, f9_flags, 9, b"line one\r\nline two")]
    if with5:
        # one element on two line boxes: the same target and value
        rs[1:1] = [(TEXT_INPUT, 2, f5[0], 5, f5[1]), (TEXT_INPUT, 2, f5[0], 5, f5[1])]
    return [region(i + 1, 10, 10 + 30 * i, 200, 20, k, a, f, t, v) for i, (k, a, f, t, v) in enumerate(rs)]


def main():
    out = bytearray(P.server_preamble())
    tl = [P.encode_tlv(P.T_FEATURES, {"features": [8, 13]})]
    out += P.encode_frame({"op": P.HELLO_ACK, "session_id": 1, "max_message": 65536, "ping_interval": 30,
                           "charset": 1, "pixel_format": 2, "tlvs": tl})
    docs = [(0, fields()),
            (SAME_PAGE, fields()),
            (SAME_PAGE, fields(f5=(0, b"abcd"))),
            (SAME_PAGE, fields(f5=(2, b""))),
            (SAME_PAGE, fields(with5=False, f9_flags=1 | 4)),
            (0, fields())]
    for rev, (flags, objs) in enumerate(docs, 1):
        cost = sum(P.document_cost(o) for o in objs)
        out += P.encode_frame({"op": P.BEGIN_DOCUMENT, "revision": rev, "width": px(640), "height": px(2000),
                               "background": (255, 255, 255), "flags": flags, "cost": cost,
                               "url": b"http://ia.invalid/form", "title": b"form"})
        if flags & SAME_PAGE:
            out += P.encode_frame({"op": P.SCROLL_TO, "revision": rev, "x": 0, "y": 0, "reason": 2,
                                   "flags": 0, "url": b""})
        for o in objs:
            out += P.encode_frame(o)
        out += P.encode_frame({"op": P.END_DOCUMENT, "revision": rev, "object_count": len(objs), "build_ms": 0})
    path = Path(sys.argv[1])
    path.write_bytes(bytes(out))
    r = subprocess.run([sys.executable, str(ROOT / "refclient" / "decode.py"), str(path), "--direction", "s2c",
                        "--preamble", "--max-message", "65536", "--charset", "1", "--pixel-format", "2",
                        "--palette", "256", "--features", "8,13"], capture_output=True, text=True)
    problems = [ln for ln in r.stdout.splitlines() if ln.lstrip().startswith("!!")]
    if r.returncode or problems:
        print(r.stdout[-2000:], r.stderr[-2000:])
        raise SystemExit(f"{path.name}: the reference decoder reports problems")


if __name__ == "__main__":
    main()
