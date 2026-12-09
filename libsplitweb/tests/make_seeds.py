"""Writes the server-to-client vectors as fuzz-format inputs (tests/fuzz_decoder.c):
byte 0 and byte 1 encode the vector's session parameters as closely as that format
allows, the rest is the vector's stream. Seeds for the fuzzer and for differential.py.

Usage: python3 libsplitweb/tests/make_seeds.py OUTDIR
"""
import pathlib
import sys

VEC = pathlib.Path(__file__).resolve().parents[2] / "protocol" / "vectors"


def header(meta):
    kv = dict(x.split("=", 1) for x in meta[2:].split() if "=" in x)
    b0 = 1 if kv.get("preamble") == "yes" else 0
    b0 |= ((int(kv.get("charset", "1"), 0) - 1) % 6) << 1
    b0 |= ((int(kv.get("pixel_format", "1"), 0) - 1) & 3) << 4
    if kv.get("features"):
        b0 |= 2 << 6                       # all features
    b1 = 0x80 if "document_budget" in kv else 0
    if "image_budget" in kv:
        b1 |= 0x40                         # image budget 4096 (sw_fuzz_session)
    if "palette" in kv:
        b1 |= 0x20
    return bytes([b0, b1])


def main():
    out = pathlib.Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    for vec in sorted(VEC.glob("*.vec")):
        meta = next(l for l in vec.read_text(encoding="utf-8").splitlines() if l.startswith("#!"))
        if "direction=s2c" not in meta:
            continue
        (out / (vec.stem + ".in")).write_bytes(header(meta) + vec.with_suffix(".bin").read_bytes())


if __name__ == "__main__":
    main()
