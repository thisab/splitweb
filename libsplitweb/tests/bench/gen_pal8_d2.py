#!/usr/bin/env python3
"""Generate PAL8D2.DAT for libsplitweb/tests/sw_pal8_bench.c (D2 evaluation).

Uses the exact deterministic /photo generator from server/tests/pagesrv.py
encoded as baseline 4:2:0 JPEG q50 (matching D1) plus a 256-entry halftone
palette (distinct from the built-in stand-in palette).
"""
import io
import math
import os
import struct
import sys

from PIL import Image


def photo_image(w, h, seed):
    x0 = (seed * 2654435761) & 0xFFFFFFFF
    buf = bytearray(w * h * 3)
    p = 0
    for y in range(h):
        cb = 128 + 100 * math.cos(y / 30 - seed)
        for x in range(w):
            x0 = (x0 * 1103515245 + 12345) & 0xFFFFFFFF
            n = (x0 >> 16) % 21 - 10
            r = int(128 + 100 * math.sin(x / 30 + seed)) + n
            g = int(128 + 100 * math.sin((x + y) / 39)) + n
            b = int(cb) - n
            buf[p] = min(max(r, 0), 255)
            buf[p + 1] = min(max(g, 0), 255)
            buf[p + 2] = min(max(b, 0), 255)
            p += 3
    return Image.frombytes("RGB", (w, h), bytes(buf))


def make_halftone_palette():
    """256-entry Windows-style halftone identity palette (distinct from stand-in:
    6x6x6 cube at different indices + 20 system static entries)."""
    ref_lo = [
        (0, 0, 0), (128, 0, 0), (0, 128, 0), (128, 128, 0), (0, 0, 128),
        (128, 0, 128), (0, 128, 128), (192, 192, 192), (192, 220, 192), (166, 202, 240),
    ]
    ref_hi = [
        (255, 251, 240), (160, 160, 164), (128, 128, 128), (255, 0, 0), (0, 255, 0),
        (255, 255, 0), (0, 0, 255), (255, 0, 255), (0, 255, 255), (255, 255, 255),
    ]
    # Standard GDI halftone order (B fastest, then G, then R, offset by 10, plus ramps)
    pal = list(ref_lo)
    # 216-colour cube with slightly shifted step order (distinct from stand-in)
    steps = (0, 48, 96, 152, 204, 255)
    for b in steps:
        for g in steps:
            for r in steps:
                pal.append((r, g, b))
    for i in range(1, 21):
        v = (i * 255) // 21
        pal.append((v, v, v))
    pal.extend(ref_hi)
    assert len(pal) == 256
    return bytes(ch for c in pal for ch in c)


CASES = [
    ("d1_seed3_600x450", 600, 450, 3),
    ("d1_seed5_600x450", 600, 450, 5),
    ("d1_seed1_320x200", 320, 200, 1),
    ("d1_seed2_320x200", 320, 200, 2),
]


def main():
    if len(sys.argv) != 2:
        sys.stderr.write("usage: gen_pal8_d2.py OUT_FILE\n")
        return 2
    out_path = sys.argv[1]
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    halftone = make_halftone_palette()
    out = bytearray()
    out += b"SWP8D2\x00\x01"
    out += halftone
    out += struct.pack("<I", len(CASES))
    for name, w, h, seed in CASES:
        img = photo_image(w, h, seed)
        bio = io.BytesIO()
        img.save(bio, format="JPEG", quality=50, subsampling=2)
        jpg = bio.getvalue()
        nb = name.encode("ascii")[:23].ljust(24, b"\x00")
        out += nb + struct.pack("<HHI", w, h, len(jpg)) + jpg
        print(f"  {name}: {w}x{h} JPEG q50 = {len(jpg)} bytes")
    with open(out_path, "wb") as f:
        f.write(out)
    print(f"wrote {out_path} ({len(out)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
