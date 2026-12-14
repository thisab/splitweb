"""Generated-image gallery for the server concurrency and resource stage (D8.5).

Every image is computed here from (kind, width, height, seed) with integer arithmetic only
(hashed lattice noise, integer interpolation, integer geometry), so the same arguments give
the same PNG bytes on every host and library version. No third-party image is used. These
are generated images with chosen visual characteristics, not photographs: a result on them
is not a result on real photographic content.

Kinds:
  photo     smooth multi-octave noise in three correlated channels (photograph-like fields)
  texture   the photo base plus fine high-frequency detail (cells of 1 to 3 px)
  gradient  smooth linear gradients
  edges     high-contrast flat shapes: rectangles, discs, diagonal stripes, a checkerboard
  dots      the photo base with small features: 2 px dots and 1 px lines

Pages (served by tests/pagesrv.py): /gallery?set=N, and each image at
/gimg?kind=K&w=W&h=H&seed=S. Images are shown at their natural size, so the pixels the
browsing server captures are the generated ones.

  python3 server/tests/gallery.py --manifest [--set N]
prints, per image of a set, its SHA-256 and what the D6.2 policy functions say about it
(classification, SSIM_y at each ladder factor against the 0.80 floor), host-only.
"""
import argparse
import hashlib
import struct
import sys
import zlib

import numpy as np

MASK = np.uint64(0xFFFFFFFF)

# (kind, width, height, seed): two sets with different content and sizes (set 2 reuses no
# image of set 1). The sizes span 48 to 960 px a side, below and above the 64 px minimum
# side of the resizing policy and the 250 000 px image budget of its balanced mode.
SETS = {
    1: [("photo", 800, 600, 11), ("texture", 800, 600, 12), ("dots", 640, 480, 13),
        ("gradient", 640, 480, 14), ("edges", 640, 480, 15), ("photo", 400, 300, 16),
        ("texture", 320, 240, 17), ("edges", 200, 150, 18), ("dots", 120, 90, 19),
        ("photo", 48, 48, 20), ("gradient", 1000, 200, 21), ("photo", 300, 900, 22)],
    2: [("texture", 960, 640, 31), ("photo", 960, 640, 32), ("edges", 800, 600, 33),
        ("dots", 400, 300, 34), ("gradient", 300, 300, 35), ("texture", 64, 64, 36),
        ("photo", 640, 360, 37), ("edges", 96, 96, 38)],
}


def _h32(x, y, seed):
    """A 32-bit hash of integer lattice coordinates (uint64 arrays, results < 2**32)."""
    v = (x * np.uint64(0x8DA6B343)) ^ (y * np.uint64(0xD8163841)) ^ np.uint64((seed * 0xCB1AB31F) & 0xFFFFFFFF)
    v &= MASK
    v ^= v >> np.uint64(16)
    v = (v * np.uint64(0x7FEB352D)) & MASK
    v ^= v >> np.uint64(15)
    v = (v * np.uint64(0x846CA68B)) & MASK
    v ^= v >> np.uint64(16)
    return v


def _smooth(t, cell):
    """Integer smoothstep weight of t in [0, cell), scaled to 0..256."""
    u = (t * 256) // cell
    return (u * u * (768 - 2 * u)) >> 16


def value_noise(w, h, cell, seed):
    """Lattice noise with cells of `cell` px, values 0..255 (int64 array h x w)."""
    gx = np.arange(w // cell + 2, dtype=np.uint64)
    gy = np.arange(h // cell + 2, dtype=np.uint64)
    lat = (_h32(gx[None, :], gy[:, None], seed) >> np.uint64(24)).astype(np.int64)
    x = np.arange(w, dtype=np.int64)
    y = np.arange(h, dtype=np.int64)
    i, j = x // cell, y // cell
    wx, wy = _smooth(x % cell, cell), _smooth(y % cell, cell)
    a = lat[j[:, None], i[None, :]]
    b = lat[j[:, None], i[None, :] + 1]
    c = lat[j[:, None] + 1, i[None, :]]
    d = lat[j[:, None] + 1, i[None, :] + 1]
    top = a * (256 - wx[None, :]) + b * wx[None, :]
    bot = c * (256 - wx[None, :]) + d * wx[None, :]
    return (top * (256 - wy[:, None]) + bot * wy[:, None]) >> 16


def fbm(w, h, seed, octaves):
    """Weighted sum of value noise octaves [(cell, weight)], 0..255."""
    acc = np.zeros((h, w), dtype=np.int64)
    tot = 0
    for k, (cell, wt) in enumerate(octaves):
        acc += wt * value_noise(w, h, cell, seed * 31 + k)
        tot += wt
    return acc // tot


KINDS = ("photo", "texture", "gradient", "edges", "dots")
SMOOTH = [(96, 8), (48, 4), (24, 2), (12, 1)]
FINE = [(3, 2), (2, 2), (1, 1)]


def _photo(w, h, seed):
    base = fbm(w, h, seed, SMOOTH)
    r = (3 * base + fbm(w, h, seed + 1, SMOOTH)) // 4
    g = (base + fbm(w, h, seed + 2, SMOOTH)) // 2
    b = (base + 3 * fbm(w, h, seed + 3, SMOOTH)) // 4
    return np.stack([r, g, b], axis=-1)


def image(kind, w, h, seed):
    """The image as a uint8 array h x w x 3."""
    if kind == "photo":
        out = _photo(w, h, seed)
    elif kind == "texture":
        out = _photo(w, h, seed)
        fine = fbm(w, h, seed + 7, FINE) - 128            # about -128..127, per-pixel scale
        out = out + (fine * 3 // 4)[..., None]
    elif kind == "gradient":
        x = np.arange(w, dtype=np.int64)[None, :]
        y = np.arange(h, dtype=np.int64)[:, None]
        r = np.broadcast_to(x * 255 // max(1, w - 1), (h, w))
        g = np.broadcast_to(y * 255 // max(1, h - 1), (h, w))
        b = 255 - (x + y) * 255 // max(1, w + h - 2)
        out = np.stack([r, g, b], axis=-1)
    elif kind == "edges":
        x = np.arange(w, dtype=np.int64)[None, :]
        y = np.arange(h, dtype=np.int64)[:, None]
        out = np.full((h, w, 3), 255, dtype=np.int64)
        pal = np.array([(0, 0, 0), (200, 20, 20), (20, 60, 200), (250, 210, 0), (0, 140, 60)], dtype=np.int64)
        stripes = ((x + y) // 6) % 2 == 0
        out[(y < h // 3) & stripes & (x < w // 2)] = pal[0]
        cb = ((x // 8 + y // 8) % 2 == 0) & (y < h // 3) & (x >= w // 2)
        out[cb] = pal[2]
        for k in range(6):
            hk = int(_h32(np.array([k], dtype=np.uint64), np.array([1], dtype=np.uint64), seed)[0])
            cx, cy = hk % w, h // 3 + (hk >> 12) % max(1, h - h // 3)
            rad = 4 + (hk >> 24) % max(5, min(w, h) // 6)
            disc = (x - cx) ** 2 + (y - cy) ** 2 <= rad * rad
            out[disc] = pal[1 + k % 4]
            out[(abs(x - cx) <= rad) & (abs(y - cy - rad // 2) <= 1)] = pal[0]
    elif kind == "dots":
        out = _photo(w, h, seed)
        x = np.arange(w, dtype=np.int64)[None, :]
        y = np.arange(h, dtype=np.int64)[:, None]
        dot = (x % 9 < 2) & (y % 9 < 2)
        line = (x % 23 == 0) | (y % 23 == 0)
        out = np.where(dot[..., None], 255 - out, out)
        out = np.where(line[..., None], np.array([10, 10, 10], dtype=np.int64), out)
    else:
        raise ValueError(f"gallery kind {kind!r}")
    return np.clip(out, 0, 255).astype(np.uint8)


def png(a):
    """PNG bytes of a uint8 h x w x 3 array (fixed zlib level: the same bytes everywhere)."""
    h, w, _ = a.shape
    raw = b"".join(b"\x00" + a[y].tobytes() for y in range(h))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def image_png(kind, w, h, seed):
    return png(image(kind, w, h, seed))


def file_name(kind, w, h, seed):
    return f"{kind}-{w}x{h}-{seed}.png"


def src(kind, w, h, seed):
    return f"/gimg?kind={kind}&w={w}&h={h}&seed={seed}"


def page_html(n):
    """The gallery page of set n: each image at its natural size, one per block."""
    items = SETS[n]
    body = "".join(f'<div class="g"><img src="{src(*it)}" width="{it[1]}" height="{it[2]}" '
                   f'alt="{it[0]} {it[1]}x{it[2]}"><p>{it[0]} {it[1]}x{it[2]} seed {it[3]}</p></div>\n'
                   for it in items)
    return ("<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\">"
            f"<title>Splitweb test: generated gallery {n}</title>\n"
            "<style>body { margin: 8px; font-family: Arial, sans-serif; font-size: 13px; background: #fff; }"
            " .g { margin: 0 0 12px 0; } img { display: block; } p { margin: 2px 0; }</style>"
            f"</head><body>\n<h1>Generated gallery {n} (not photographs)</h1>\n{body}</body></html>\n")


def manifest(n):
    """[(item, sha256, classification, {factor: ssim})] for set n (host-only, D6.2 functions)."""
    sys.path.insert(0, str(__import__("pathlib").Path(__file__).resolve().parents[1]))
    from PIL import Image
    from swcore import imgresize as R
    cfg = R.Config("balanced")
    out = []
    for it in SETS[n]:
        a = image(*it)
        img = Image.fromarray(a, "RGB")
        c = R.classify(img, cfg)
        ss = {}
        if c.photo:
            for f, _ in R.ladder_for(img.width, img.height):
                ss[f] = round(float(R.ssim_y(a, np.asarray(R.reduce_image(img, f)), cfg.ssim_px)), 4)
        out.append((it, hashlib.sha256(image_png(*it)).hexdigest(), c, ss))
    return out


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--manifest", action="store_true")
    ap.add_argument("--set", type=int, choices=sorted(SETS))
    ap.add_argument("--write", metavar="DIR", help="write every set's images as PNG files plus index.json "
                                                     "(file name -> SHA-256 of its bytes)")
    a = ap.parse_args()
    if a.write:
        import json
        from pathlib import Path
        d = Path(a.write)
        d.mkdir(parents=True, exist_ok=True)
        index = {}
        for n in sorted(SETS):
            for it in SETS[n]:
                name = file_name(*it)
                if name not in index:
                    data = image_png(*it)
                    (d / name).write_bytes(data)
                    index[name] = hashlib.sha256(data).hexdigest()
        (d / "index.json").write_text(json.dumps(index, indent=1, sort_keys=True))
        print(f"{len(index)} images written")
        sys.exit(0)
    if not a.manifest:
        ap.error("nothing to do (--manifest or --write)")
    for n in ([a.set] if a.set else sorted(SETS)):
        for it, sha, c, ss in manifest(n):
            print(f"set {n} {it[0]:8s} {it[1]}x{it[2]} seed {it[3]}: sha256 {sha[:16]} "
                  f"{'photo' if c.photo else 'protected'} ({c.why}; ratio {c.ratio:.2f}, top16 {c.top16:.2f}, "
                  f"colours {c.colours}) ssim " + (" ".join(f"x{f:g} {v:.3f}{'' if v >= 0.80 else '<'}"
                                                           for f, v in ss.items()) or "-"))
