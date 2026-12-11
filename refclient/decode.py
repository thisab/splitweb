"""Print the canonical description of a Splitweb byte stream (a vector or a capture).

Usage: python3 refclient/decode.py FILE --direction s2c|c2s [--preamble]
           [--max-message N] [--charset ID] [--pixel-format ID] [--palette N]
           [--features 1,2,...] [--image-budget N] [--decode-reserve N]
           [--max-encoded N] [--max-decoded N] [--max-images N] [--document-budget N]
       python3 refclient/decode.py VECTOR.vec   (parameters from its '#!' line)
       --no-decode: completion checks only; DEFLATE data is not decoded (PROTOCOL.md §9.4.2)
       --diag: write placeholder diagnostics as JSON Lines instead of the description
               (refclient/splitweb/diag.py; schema in refclient/README.md)
Exit status 1 if the stream has problems.
"""
import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "refclient"))
sys.path.insert(0, str(ROOT / "protocol" / "tools"))
from splitweb.protocol import Session, describe_stream  # noqa: E402
from splitweb import diag  # noqa: E402


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("file")
    ap.add_argument("--direction", choices=("s2c", "c2s"))
    ap.add_argument("--preamble", action="store_true")
    ap.add_argument("--max-message", type=int, default=1 << 20)
    ap.add_argument("--charset", type=int, default=1)
    ap.add_argument("--pixel-format", type=int, default=1)
    ap.add_argument("--palette", type=int, default=256)
    ap.add_argument("--features", default="")
    for k in ("image-budget", "decode-reserve", "max-encoded", "max-decoded", "max-images"):
        ap.add_argument("--" + k, type=int)
    ap.add_argument("--document-budget", type=int, default=0)
    ap.add_argument("--no-decode", action="store_true")
    ap.add_argument("--diag", action="store_true")
    a = ap.parse_args()
    path = Path(a.file)
    if path.suffix == ".vec":
        import vecasm
        src = path.read_text(encoding="ascii")
        session, data = Session.from_meta(vecasm.read_meta(src)), vecasm.assemble(src)
        session.decode = not a.no_decode
    else:
        if not a.direction:
            ap.error("--direction is required for a raw stream")
        session = Session(a.direction, a.preamble, a.max_message, a.charset, a.pixel_format,
                          a.palette, [int(x, 0) for x in a.features.split(",") if x],
                          image_budget=a.image_budget,
                          decode_reserve=a.decode_reserve or 0, max_encoded=a.max_encoded,
                          max_decoded=a.max_decoded, max_images=a.max_images,
                          document_budget=a.document_budget, decode=not a.no_decode)
        data = path.read_bytes()
    if a.diag:
        events = diag.diagnose(data, session)
        sys.stdout.write(diag.to_jsonl(events))
        return 0 if events[-1]["problems"] == 0 else 1
    text = describe_stream(data, session)
    sys.stdout.write(text)
    return 0 if text.rstrip().endswith(" 0 problems") else 1


if __name__ == "__main__":
    sys.exit(main())
