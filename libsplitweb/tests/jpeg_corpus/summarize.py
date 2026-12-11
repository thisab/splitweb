#!/usr/bin/env python3
"""Compact tables from a study.py run (C2g g6).

    summarize.py STUDYDIR OUTDIR

Reads STUDYDIR/{crops,results,timing,skipped}.tsv and writes to OUTDIR (committed results):
- policy.tsv          one row per crop at the accepted policy setting (RGB555 and PAL8 q(S),
                      4:2:0, or greyscale for achromatic crops): every stage measure;
- settings.tsv        per setting (q, subsampling): corpus distribution (min, p10, median, p90,
                      max) of the main measures;
- classes.tsv         per class, at the policy setting: median and minimum;
- subsampling.tsv     per quality: 4:2:2 and 4:2:0 against 4:4:4 (size, PSNR, SSIM; medians);
- decoders.tsv        per subsampling: adapter minus Pillow (PSNR, SSIM) and E_max/E_p999;
- timing.tsv          host decode cost and charged workspace per crop size (medians);
- counts.tsv          crops per size and skipped crops.
It also prints the same tables as Markdown for the report.
"""
import csv
import os
import sys
from collections import defaultdict

import numpy as np


def load(path):
    with open(path, encoding="utf-8") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def num(v):
    try:
        return float(v)
    except ValueError:
        return v


TEXT = ("id", "class", "size", "sub")


def conv(r):
    return {k: (v if k in TEXT else num(v)) for k, v in r.items()}


def q5(v):
    v = np.asarray(v, dtype=float)
    return [v.min(), np.percentile(v, 10), np.median(v), np.percentile(v, 90), v.max()]


def write(path, head, rows):
    with open(path, "w", encoding="utf-8") as f:
        f.write("\t".join(head) + "\n")
        for r in rows:
            f.write("\t".join(("%.4g" % x) if isinstance(x, float) else str(x) for x in r) + "\n")


def md(title, head, rows):
    print("\n#### " + title + "\n")
    print("| " + " | ".join(head) + " |")
    print("|" + "---|" * len(head))
    for r in rows:
        print("| " + " | ".join(("%.4g" % x) if isinstance(x, float) else str(x) for x in r) + " |")


SIZES = ["180x180", "360x360", "512x512", "724x724", "1024x768"]


def size_key(s):
    a, b = s.split("x")
    return "1024x768" if {a, b} == {"1024", "768"} else s


def main():
    src, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    crops = load(os.path.join(src, "crops.tsv"))
    res = [conv(r) for r in load(os.path.join(src, "results.tsv"))]
    tim = [conv(r) for r in load(os.path.join(src, "timing.tsv"))]
    skipped = load(os.path.join(src, "skipped.tsv"))
    cmap = {(c["id"], c["size"]): c for c in crops}

    # counts
    per = defaultdict(int)
    for c in crops:
        per[size_key(c["size"])] += 1
    sk = defaultdict(int)
    for s in skipped:
        sk[size_key(s["crop"])] += 1
    rows = [[s, per[s], sk[s]] for s in SIZES]
    write(os.path.join(out, "counts.tsv"), ["size", "crops", "skipped"], rows)
    md("Crops per size (32 images)", ["size", "crops", "skipped"], rows)

    # policy rows
    head = ["id", "class", "size", "fmt", "q", "sub", "bytes", "bpp", "ratio_raw", "ratio_L",
            "jpeg_psnr", "jpeg_ssim", "jpeg_ep999", "sw_psnr", "sw_ssim", "dec_emax", "dec_ep999",
            "floor_psnr", "floor_ssim", "e2e_psnr", "e2e_ssim", "fmt_diff", "c47"]
    prow = []
    for r in res:
        c = cmap[(r["id"], r["size"])]
        for fmt, flag in (("RGB555", "policy555"), ("PAL8", "policypal")):
            if not r[flag]:
                continue
            if fmt == "RGB555":
                fl = (float(c["f555_psnr"]), float(c["f555_ssim"]))
                e2e = (r["e555_psnr"], r["e555_ssim"])
                diff, ratio_l, c47 = r["j555_diff"], r["ratio_l555"], r["c47_555"]
                ratio_raw = r["ratio_raw555"]
            else:
                fl = (float(c["fpal_psnr"]), float(c["fpal_ssim"]))
                e2e = (r["epal_psnr"], r["epal_ssim"])
                diff, ratio_l, c47 = r["jpal_diff"], r["ratio_lpal"], r["c47_pal"]
                ratio_raw = r["bytes"] / float(c["rawpal"])
            prow.append([r["id"], r["class"], size_key(r["size"]), fmt, int(r["q"]), r["sub"],
                         int(r["bytes"]), r["bpp"], ratio_raw, ratio_l, r["jpeg_psnr"],
                         r["jpeg_ssim"], int(r["jpeg_e_p999"]), r["sw_psnr"], r["sw_ssim"],
                         int(r["dec_emax"]), int(r["dec_ep999"]), fl[0], fl[1], e2e[0], e2e[1],
                         diff, int(c47)])
    write(os.path.join(out, "policy.tsv"), head, prow)
    print("\nconsistency (4.7 output against 4.7 of the adapter's RGB888): %d differing pixels "
          "over all rows" % int(sum(r["c47_555"] + r["c47_pal"] for r in res)))

    # per setting distributions
    keys = [("jpeg_psnr", "PSNR jpeg"), ("jpeg_ssim", "SSIM jpeg"), ("sw_psnr", "PSNR adapter"),
            ("e555_psnr", "PSNR RGB555 e2e"), ("epal_psnr", "PSNR PAL8 e2e"), ("bpp", "bpp")]
    srows = []
    for q in sorted({int(r["q"]) for r in res}, reverse=True):
        for sub in ["4:4:4", "4:2:2", "4:2:0", "grey"]:
            sel = [r for r in res if int(r["q"]) == q and r["sub"] == sub]
            for k, name in keys:
                srows.append([q, sub, name] + q5([r[k] for r in sel]))
    write(os.path.join(out, "settings.tsv"), ["q", "sub", "measure", "min", "p10", "median",
                                              "p90", "max"], srows)
    md("Corpus distribution per setting (all crop sizes; selected measures)",
       ["q", "sub", "measure", "min", "p10", "median", "p90", "max"],
       [r for r in srows if r[2] in ("PSNR jpeg", "SSIM jpeg") and r[1] in ("4:4:4", "4:2:0")])

    # per class at policy
    crow = []
    for fmt in ("RGB555", "PAL8"):
        for cl in sorted({r[1] for r in prow}):
            sel = [r for r in prow if r[3] == fmt and r[1] == cl]
            col = lambda i: np.asarray([r[i] for r in sel], dtype=float)  # noqa: E731
            crow.append([fmt, cl, len(sel), np.median(col(10)), col(10).min(), np.median(col(11)),
                         col(11).min(), np.median(col(17)), np.median(col(19)), col(19).min(),
                         np.median(col(20)), np.median(col(8)), np.median(col(9))])
    chead = ["fmt", "class", "n", "jpeg_psnr_med", "jpeg_psnr_min", "jpeg_ssim_med",
             "jpeg_ssim_min", "floor_psnr_med", "e2e_psnr_med", "e2e_psnr_min", "e2e_ssim_med",
             "ratio_raw_med", "ratio_L_med"]
    write(os.path.join(out, "classes.tsv"), chead, crow)
    md("Per class at the policy setting", chead, crow)

    # subsampling
    idx = {(r["id"], r["size"], int(r["q"]), r["sub"]): r for r in res}
    subrows = []
    for q in sorted({int(r["q"]) for r in res}, reverse=True):
        for sub in ("4:2:2", "4:2:0"):
            d_size, d_p, d_s, d_c = [], [], [], []
            for (i, s, qq, ss), r in idx.items():
                if qq != q or ss != sub or cmap[(i, s)]["achromatic"] == "1":
                    continue
                b = idx[(i, s, q, "4:4:4")]
                d_size.append(r["bytes"] / b["bytes"])
                d_p.append(r["jpeg_psnr"] - b["jpeg_psnr"])
                d_s.append(r["jpeg_ssim"] - b["jpeg_ssim"])
                d_c.append(min(r["jpeg_psnr_r"] - b["jpeg_psnr_r"], r["jpeg_psnr_b"] - b["jpeg_psnr_b"]))
            subrows.append([q, sub + " vs 4:4:4", float(np.median(d_size)), float(np.median(d_p)),
                            float(np.min(d_p)), float(np.median(d_c)), float(np.min(d_c)),
                            float(np.median(d_s)), float(np.min(d_s))])
    shead = ["q", "pair", "size_ratio_med", "dPSNR_med", "dPSNR_min", "dPSNR_RB_med",
             "dPSNR_RB_min", "dSSIM_med", "dSSIM_min"]
    write(os.path.join(out, "subsampling.tsv"), shead, subrows)
    md("Chroma subsampling against 4:4:4 at the same quality (colour crops)", shead, subrows)

    # decoders
    drows = []
    for sub in ["4:4:4", "4:2:2", "4:2:0", "grey"]:
        sel = [r for r in res if r["sub"] == sub]
        dp = [r["sw_psnr"] - r["jpeg_psnr"] for r in sel]
        ds = [r["sw_ssim"] - r["jpeg_ssim"] for r in sel]
        drows.append([sub, len(sel), float(np.median(dp)), float(np.min(dp)), float(np.max(dp)),
                      float(np.median(ds)), float(np.min(ds)), int(max(r["dec_emax"] for r in sel)),
                      int(max(r["dec_ep999"] for r in sel)),
                      float(np.median([r["dec_emean"] for r in sel]))])
    dhead = ["sub", "rows", "dPSNR_med", "dPSNR_min", "dPSNR_max", "dSSIM_med", "dSSIM_min",
             "Emax_max", "Ep999_max", "Emean_med"]
    write(os.path.join(out, "decoders.tsv"), dhead, drows)
    md("Adapter (libjpeg 9f) minus Pillow (libjpeg-turbo), both against the reference", dhead, drows)

    # stage attribution at policy (medians over crops)
    arows = []
    for fmt in ("RGB555", "PAL8"):
        sel = [r for r in prow if r[3] == fmt]
        col = lambda i: np.asarray([r[i] for r in sel], dtype=float)  # noqa: E731
        arows.append([fmt, len(sel), np.median(col(10)), np.median(col(13)), np.median(col(17)),
                      np.median(col(19)), np.median(col(11)), np.median(col(18)), np.median(col(20)),
                      np.median(col(21))])
    ahead = ["fmt", "n", "PSNR jpeg (Pillow)", "PSNR adapter", "PSNR format floor",
             "PSNR end to end", "SSIM jpeg", "SSIM floor", "SSIM end to end",
             "share of pixels differing from the RAW path"]
    write(os.path.join(out, "stages.tsv"), ahead, arows)
    md("Loss by stage at the policy setting (medians over crops)", ahead, arows)

    # outliers
    pol = sorted([r for r in prow if r[3] == "RGB555"], key=lambda r: r[11])[:10]
    md("Ten lowest SSIM (jpeg) at the RGB555 policy setting",
       ["id", "class", "size", "q", "sub", "jpeg_psnr", "jpeg_ssim", "e2e_psnr"],
       [[r[0], r[1], r[2], r[4], r[5], r[10], r[11], r[19]] for r in pol])

    # timing
    trows = []
    for s in SIZES:
        for sub in ("4:2:0", "4:4:4", "grey"):
            sel = [t for t in tim if size_key(t["size"]) == s and t["sub"] == sub]
            if not sel:
                continue
            m = lambda k: float(np.median([t[k] for t in sel]))  # noqa: E731
            trows.append([s, sub, len(sel), int(sel[0]["q"]), m("us_mpx_sw_rgb888"),
                          m("us_mpx_sw_rgb555"), m("us_mpx_sw_pal8"), m("us_mpx_pil_rgb888"),
                          int(m("w_rgb555")), int(m("w_pal8"))])
    thead = ["size", "sub", "n", "q", "host us/Mpx 9f RGB888", "9f RGB555", "9f PAL8",
             "Pillow RGB888", "W charged RGB555", "W charged PAL8"]
    write(os.path.join(out, "timing.tsv"), thead, trows)
    md("Host decode cost (reference only) and charged workspace (medians)", thead, trows)


if __name__ == "__main__":
    main()
