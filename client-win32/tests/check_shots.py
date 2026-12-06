"""Checks the client's screenshots against the expected pixels of gen_scenes.py.

Usage: python3 check_shots.py PROBES.JSN DIR

For every shot in PROBES.JSN, DIR/NAME.BMP (24-bit, written by the client's test mode)
must exist and satisfy its probes:
- px:  one pixel has the expected color;
- all: every pixel of a box has the expected color (nothing drawn there);
- ink: at least `min` pixels of a box differ from the expected background (text drawn).
Colors match within a tolerance of 8 per channel: the display's color depth (16-bit
drivers expand 5-bit channels in different ways) changes the low bits only.

Exit status 0 if every shot passes.
"""
import json
import struct
import sys
from pathlib import Path

TOL = 8


def read_bmp(path):
    data = path.read_bytes()
    if data[:2] != b"BM":
        raise ValueError("not a BMP")
    off = struct.unpack_from("<I", data, 10)[0]
    w, h = struct.unpack_from("<ii", data, 18)
    bpp = struct.unpack_from("<H", data, 28)[0]
    if bpp != 24:
        raise ValueError("not 24-bit")
    stride = (w * 3 + 3) & ~3
    top_down = h < 0
    h = abs(h)

    def pixel(x, y):
        row = y if top_down else h - 1 - y
        o = off + row * stride + 3 * x
        b, g, r = data[o:o + 3]
        return (r, g, b)
    return w, h, pixel


def near(a, b):
    return all(abs(x - y) <= TOL for x, y in zip(a, b))


def main():
    probes = json.loads(Path(sys.argv[1]).read_text())
    d = Path(sys.argv[2])
    failed = 0
    for name, plist in probes.items():
        f = d / (name + ".BMP")
        if not f.exists():
            print(f"{name}: MISSING")
            failed += 1
            continue
        w, h, pixel = read_bmp(f)
        bad = []
        for p in plist:
            if p["kind"] == "px":
                got = pixel(p["x"], p["y"])
                if not near(got, p["rgb"]):
                    bad.append(f"px {p['x']},{p['y']}: {got} != {tuple(p['rgb'])}")
            else:
                x0, y0, x1, y1 = p["box"]
                diff = sum(1 for y in range(y0, min(y1, h)) for x in range(x0, min(x1, w))
                           if not near(pixel(x, y), p["rgb"]))
                if p["kind"] == "all" and diff:
                    bad.append(f"all {p['box']}: {diff} pixels differ from {tuple(p['rgb'])}")
                if p["kind"] == "ink" and diff < p["min"]:
                    bad.append(f"ink {p['box']}: {diff} drawn pixels, at least {p['min']} expected")
        print(f"{name}: {'ok' if not bad else 'FAILED'} ({len(plist)} probes, {w}x{h})")
        for b in bad:
            print("   ", b)
        failed += bool(bad)
    print("RESULT:", "ok" if not failed else f"{failed} shots failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
