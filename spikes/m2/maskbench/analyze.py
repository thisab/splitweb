"""Reads MASKBENCH.EXE's results (3.4a): MASKB.LOG and the fidelity sheets SH_*.BMP.

For each method, every cell of a single-coloured item (a mask fits) is compared with:
- the Python simulation of the same method (check_host.sheet): does the GDI
  implementation do what was intended (differences up to the display's quantization,
  8 per channel at 16 bits per pixel, are expected);
- the exact composition of Chromium's genuine pixels over that background: fidelity.

Usage: analyze.py OUTDIR RESULTDIR   (OUTDIR: extract.py output; RESULTDIR: the run's
MASKB.LOG and SH_*.BMP)
"""
import os
import re
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import check_host  # noqa: E402
import extract  # noqa: E402

METHODS = {"rgb": "rgb", "m1": "m1", "m1c": "m1", "m2d": "m2d", "m2": "m2", "m2b": "m2", "m4": "m4"}


def err(a, b):
    e = np.abs(a.astype(int) - b.astype(int)).max(axis=-1)
    return float(e.mean()), float((e > 48).mean()), int(e.max())


def main():
    out, res = sys.argv[1], sys.argv[2]
    items = check_host.load(out)
    log = open(os.path.join(res, "MASKB.LOG"), encoding="latin-1").read()
    m = re.search(r"display (\d+) bits", log)
    bpp = int(m.group(1)) if m else 0
    tol = 8 if bpp == 16 else 1 if bpp >= 24 else 64
    print(log.split("\n[isolated]")[0])
    cw, sw, sh = check_host.layout(items)
    exact = check_host.sheet(items, None, exact=True)
    print(f"\nfidelity of single-coloured items (mean / share > 48 of the largest channel error"
          f" against the exact composition); implementation: hardware against simulation,"
          f" tolerance {tol} at {bpp} bits per pixel")
    print(f"{'method':6} " + " ".join(f"{b:>14}" for b in extract.BACKGROUNDS) + "   implementation")
    for name, sim_m in METHODS.items():
        path = os.path.join(res, f"SH_{name}.BMP")
        if not os.path.exists(path):
            print(f"{name:6} (no sheet)")
            continue
        hw = np.asarray(Image.open(path).convert("RGB"))
        sim = check_host.sheet(items, sim_m)
        per_bg, impl = [], []
        y = 0
        cells = {k: [] for k in range(len(extract.BACKGROUNDS))}
        for it in items:
            h, w = it[1].shape[:2]
            for k in range(len(extract.BACKGROUNDS)):
                box = (slice(y, y + h), slice(k * cw, k * cw + w))
                d = np.abs(hw[box].astype(int) - sim[box].astype(int)).max()
                impl.append(int(d))
                if it[4]["single"]:
                    cells[k].append(err(hw[box], exact[box])[:2] + (w * h,))
            y += h + 4
        for k in range(len(extract.BACKGROUNDS)):
            px = sum(c[2] for c in cells[k]) or 1
            mean = sum(c[0] * c[2] for c in cells[k]) / px
            bad = sum(c[1] * c[2] for c in cells[k]) / px
            per_bg.append(f"{mean:6.1f}/{100 * bad:5.1f}%")
        within = sum(1 for d in impl if d <= tol)
        print(f"{name:6} " + " ".join(f"{s:>14}" for s in per_bg)
              + f"   {within}/{len(impl)} cells within tolerance, largest {max(impl)}")
    print("\n" + "\n".join(log.split("\n")[log.split("\n").index("") + 1:]) if "\n[isolated]" in log else "")


if __name__ == "__main__":
    main()
