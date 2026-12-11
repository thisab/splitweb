#!/usr/bin/env python3
"""Fit the additional PAL8 time of the identical-stream JPEG pairs (standard library only).

Usage: pal8_model.py BENCH.TXT colours.tsv

For every JPEG stream decoded to both formats, delta_us = median PAL8 time - median RGB555
time (microseconds, full precision from BENCH.TXT). colours.tsv (colours.py) gives the
distinct RGB555 colours of the decoded stream and its pixel count. Prints the PAL8/RGB555
time-ratio range, the correlation of delta_us with the distinct colours, and the ordinary
least-squares fit

    delta_us = b0 + b1 * distinct_rgb555_colours + b2 * pixels

with its residuals. A descriptive model of the measured range only.
"""
import csv
import math
import sys


def solve(m, v):
    """Gaussian elimination with partial pivoting for a small dense system."""
    n = len(v)
    a = [row[:] + [v[i]] for i, row in enumerate(m)]
    for c in range(n):
        p = max(range(c, n), key=lambda r: abs(a[r][c]))
        a[c], a[p] = a[p], a[c]
        for r in range(c + 1, n):
            f = a[r][c] / a[c][c]
            for k in range(c, n + 1):
                a[r][k] -= f * a[c][k]
    x = [0.0] * n
    for r in range(n - 1, -1, -1):
        x[r] = (a[r][n] - sum(a[r][k] * x[k] for k in range(r + 1, n))) / a[r][r]
    return x


def corr(x, y):
    mx, my = sum(x) / len(x), sum(y) / len(y)
    sxy = sum((a - mx) * (b - my) for a, b in zip(x, y))
    sxx = sum((a - mx) ** 2 for a in x)
    syy = sum((b - my) ** 2 for b in y)
    return sxy / math.sqrt(sxx * syy)


def main():
    med = {}
    with open(sys.argv[1]) as f:
        for line in f:
            if not line.startswith("#") and line.strip():
                fld = line.split()
                med[fld[0]] = float(fld[16])
    streams = list(csv.DictReader(open(sys.argv[2]), delimiter="\t"))
    rows, ratios = [], []
    for s in streams:
        p8, c5 = med[s["stream"] + "_P8"], med[s["stream"] + "_555"]
        rows.append((float(s["distinct_rgb555"]), float(s["pixels"]), p8 - c5))
        ratios.append((p8 / c5, s["stream"]))
    col = [r[0] for r in rows]
    px = [r[1] for r in rows]
    y = [r[2] for r in rows]
    x = [(1.0, a, b) for a, b in zip(col, px)]
    xtx = [[sum(r[i] * r[j] for r in x) for j in range(3)] for i in range(3)]
    xty = [sum(r[i] * t for r, t in zip(x, y)) for i in range(3)]
    b = solve(xtx, xty)
    res = [t - (b[0] + b[1] * r[1] + b[2] * r[2]) for r, t in zip(x, y)]
    my = sum(y) / len(y)
    r2 = 1 - sum(e * e for e in res) / sum((t - my) ** 2 for t in y)
    ratios.sort()
    print("streams %d" % len(rows))
    print("PAL8/RGB555 time ratio: min %.4f (%s), max %.4f (%s)"
          % (ratios[0][0], ratios[0][1], ratios[-1][0], ratios[-1][1]))
    print("delta_us range %.0f .. %.0f" % (min(y), max(y)))
    print("distinct colours %d .. %d; pixels %d .. %d"
          % (min(col), max(col), min(px), max(px)))
    print("r(delta, colours) %.5f; r(delta, pixels) %.4f; r(colours, pixels) %.4f"
          % (corr(col, y), corr(px, y), corr(col, px)))
    print("delta_us = %.1f + %.3f * colours + %.5f * pixels" % tuple(b))
    print("R^2 %.5f; rms residual %.0f us; max |residual| %.0f us"
          % (r2, math.sqrt(sum(e * e for e in res) / len(res)), max(abs(e) for e in res)))


if __name__ == "__main__":
    main()
