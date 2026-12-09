"""Print the canonical description of a Splitweb byte stream (a vector or a capture).

Usage: python3 refclient/decode.py FILE --direction s2c|c2s [--preamble]
           [--max-message N] [--charset ID] [--pixel-format ID] [--palette N]
           [--features 1,2,...] [--image-cache N] [--document-budget N]
       python3 refclient/decode.py VECTOR.vec   (parameters from its '#!' line)
Exit status 1 if the stream has problems.
"""
import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "refclient" / "v03"))
sys.path.insert(0, str(ROOT / "protocol" / "tools"))
from splitweb.protocol import Session, describe_stream  # noqa: E402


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
    ap.add_argument("--image-cache", type=int)
    ap.add_argument("--document-budget", type=int, default=0)
    a = ap.parse_args()
    path = Path(a.file)
    if path.suffix == ".vec":
        import vecasm
        src = path.read_text(encoding="ascii")
        session, data = Session.from_meta(vecasm.read_meta(src)), vecasm.assemble(src)
    else:
        if not a.direction:
            ap.error("--direction is required for a raw stream")
        session = Session(a.direction, a.preamble, a.max_message, a.charset, a.pixel_format,
                          a.palette, [int(x, 0) for x in a.features.split(",") if x],
                          a.image_cache, a.document_budget)
        data = path.read_bytes()
    text = describe_stream(data, session)
    sys.stdout.write(text)
    return 0 if text.rstrip().endswith(" 0 problems") else 1


if __name__ == "__main__":
    sys.exit(main())
