"""Reference of the mask composition (3.4a) and check of the host build.

sheet(items, method) builds, in Python, the sheet MASKBENCH.EXE and hosttest draw:
every item over the five backgrounds of extract.py, composed with the same integer
formula as maskcore.c. check: the host build's HOST_*.RAW sheets must be identical.

Usage: check_host.py OUTDIR   (after extract.py OUTDIR and make hosttest)
"""
import json
import os
import struct
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import extract  # noqa: E402

W2 = {0: 0, 1: 85, 2: 171, 3: 256}


def load(out):
    """[(name, flat RGB float, alpha 0..1, colour)] in pack order."""
    rows = json.load(open(os.path.join(out, "REF.JSN")))
    items = []
    for r in rows:
        rgba = np.asarray(Image.open(os.path.join(out, f"alone_{r['item']}.png")).convert("RGBA"), dtype=float)
        flat = np.asarray(Image.open(os.path.join(out, f"flat_{r['item']}.png")).convert("RGB"), dtype=float)
        items.append((r["item"], flat, rgba, r["colour"], r))
    return items


def coverage(alpha, method):
    """(levels as integers, max) of a representation."""
    if method == "m1":
        return extract.quant(alpha, 1)
    if method == "m2d":
        q, _ = extract.quant(alpha, 2)
        return extract.dither(q).astype(np.uint8), 1
    return extract.quant(alpha, 2 if method in ("m2", "m2b") else 4)


def compose_int(bg, q, mx, col):
    """maskcore.c mc_compose on integer RGB."""
    q = q.astype(np.int64)
    if mx == 3:
        wt = np.vectorize(W2.get)(q)
    else:
        wt = np.where(q == mx, 256, q * 256 // mx)
    out = bg.astype(np.int64).copy()
    c = np.array(col, dtype=np.int64)
    blend = (out * (256 - wt[..., None]) + c * wt[..., None]) >> 8
    full = (q == mx)[..., None]
    some = (q > 0)[..., None]
    return np.where(full, c, np.where(some, blend, out))


def layout(items):
    maxw = max(it[1].shape[1] for it in items)
    cw = maxw + 4
    h = sum(it[1].shape[0] + 4 for it in items)
    return cw, cw * len(extract.BACKGROUNDS), h


def sheet(items, method, exact=False):
    """RGB uint8 sheet (h, w, 3). method: rgb, m1, m2, m2b, m2d, m4; exact: the genuine
    pixels composed with their true alpha (the target of fidelity)."""
    cw, sw, sh = layout(items)
    out = np.full((sh, sw, 3), 255, dtype=np.int64)
    y = 0
    for name, flat, rgba, col, _ in items:
        h, w = flat.shape[:2]
        a = rgba[..., 3] / 255
        for k, kind in enumerate(extract.BACKGROUNDS):
            bg = extract.background(kind, w, h).astype(np.int64)
            if exact:
                cell = np.round(extract.compose(bg.astype(float), a, rgba[..., :3]))
            elif method == "rgb":
                cell = extract.to555(flat)[1]
            else:
                q, mx = coverage(a, method)
                cell = compose_int(bg, q, mx, col)
            out[y:y + h, k * cw:k * cw + w] = cell
        y += h + 4
    return np.clip(out, 0, 255).astype(np.uint8)


def read_raw(path):
    with open(path, "rb") as f:
        w, h = struct.unpack("<II", f.read(8))
        px = np.frombuffer(f.read(), dtype=np.uint8).reshape(h, w, 4)
    return px[..., 2::-1][..., :3]          # BGRX -> RGB


def main():
    out = sys.argv[1]
    items = load(out)
    ok = True
    for m in ("m1", "m2", "m4", "m2d"):
        host = read_raw(os.path.join(out, f"HOST_{m}.RAW"))
        ref = sheet(items, m)
        same = host.shape == ref.shape and np.array_equal(host, ref)
        diff = int(np.abs(host.astype(int) - ref.astype(int)).max()) if host.shape == ref.shape else -1
        print(f"{m}: host build {'identical to' if same else 'DIFFERS from'} the Python reference"
              f" (largest difference {diff})")
        ok &= same
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
