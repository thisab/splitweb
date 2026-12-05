"""Print the canonical description of a W9XB byte stream (a vector or a capture).

Usage: python3 refclient/decode.py FILE --direction s2c|c2s [--preamble]
                                   [--max-message N] [--codepage N] [--cache-bytes N]
Exit status 1 if the stream has problems.
"""
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from w9xb.protocol import describe_stream  # noqa: E402


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("file")
    ap.add_argument("--direction", choices=("s2c", "c2s"), required=True)
    ap.add_argument("--preamble", action="store_true")
    ap.add_argument("--max-message", type=int, default=1 << 20)
    ap.add_argument("--codepage", type=int, default=1252)
    ap.add_argument("--cache-bytes", type=int)
    a = ap.parse_args()
    text = describe_stream(Path(a.file).read_bytes(), a.direction, a.preamble,
                           a.max_message, a.codepage, a.cache_bytes)
    sys.stdout.write(text)
    return 0 if text.rstrip().endswith(" 0 problems") else 1


if __name__ == "__main__":
    sys.exit(main())
