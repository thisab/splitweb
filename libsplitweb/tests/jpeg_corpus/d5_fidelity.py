#!/usr/bin/env python3
"""D5: fidelity of the JPEG decoder settings on the photograph corpus (host only).

    d5_fidelity.py IJG_SW_JPEGDEC TURBO_SW_JPEGDEC CORPUSDIR OUTDIR [--jobs N] [--ids A,B]

Reuses study.py (C2g g6): the same prepared references (reduce(4), centred crops), the
server's encoder (imgenc.encode_jpeg) at the server's policy quality for each output format,
and the same measures (PSNR, SSIM on luma) against the lossless reference. For every crop
(180x180, 360x360, 724x724), subsampling (4:2:0, 4:2:2, 4:4:4, greyscale) and output format
(RGB888 decoder output, RGB555 and PAL8 end to end), it decodes the same stream with IJG 9f and
libjpeg-turbo 3.2.1 (scalar; the MMX routines are bit-exact per setting, D5 tests) and each
sw_decode_req.jpeg_opts setting that applies (0..3; 4:4:4 and greyscale 0..1).

OUTDIR receives rows.tsv (one row per crop, subsampling, format, library and setting: PSNR,
SSIM, a SHA-256 prefix of the decoded buffer) and summary.tsv (per library, setting,
subsampling and format: mean PSNR and SSIM, mean and worst change against the same library's
setting 0 and against libjpeg-turbo setting 0, and how often two configurations decode
identically). Nothing here is a threshold: the numbers are engineering evidence (D-145).

Host resources: images are processed one at a time by default (--jobs 1). The largest corpus
photograph is about 83 Mpx, some 240 MiB as decoded RGB in each worker before the reduction,
so each extra job adds that much at its peak. Each image's rows are written to
OUTDIR/parts/ID.tsv when the image is done, and an image whose part exists is not processed
again: an interrupted run resumes where it stopped, and the summary is built from all parts.
Each decoder run has a time limit and a bounded address space."""
import argparse
import hashlib
import os
import resource
import subprocess
import sys
import tempfile
from multiprocessing import Pool

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import study  # noqa: E402
from study import PAL, errs, imgenc, rgb_of555, ssim_y  # noqa: E402

CROPS = [(180, 180), (360, 360), (724, 724)]
SUBS = ["4:2:0", "4:2:2", "4:4:4", "grey"]
FMTS = ["rgb888", "rgb555", "pal8"]
DEC_AS_CAP = 512 << 20      # bytes of address space for one sw_jpegdec run (crops <= 724x724)
DEC_TIMEOUT = 60            # seconds


def dec_limits():
    resource.setrlimit(resource.RLIMIT_AS, (DEC_AS_CAP, DEC_AS_CAP))


def decode(tool, jpg, fmt, w, h, opts, tmp, palfile):
    o = os.path.join(tmp, "o." + fmt)
    args = [tool, "-f", fmt, "-j", str(opts), "-o", o]
    if fmt == "pal8":
        args += ["-p", palfile]
    r = subprocess.run(args + [jpg], capture_output=True, text=True, timeout=DEC_TIMEOUT,
                       preexec_fn=dec_limits)
    f = r.stdout.split()
    if r.returncode != 0 or not f or f[0] != "0":
        raise RuntimeError("sw_jpegdec failed: %s %s" % (r.stdout, r.stderr))
    raw = open(o, "rb").read()
    os.remove(o)
    if fmt == "rgb888":
        a = np.frombuffer(raw, dtype=np.uint8).reshape(h, w, 3)
        rgb = a
    elif fmt == "rgb555":
        a = np.frombuffer(raw, dtype="<u2").reshape(h, w)
        rgb = rgb_of555(a)
    else:
        a = np.frombuffer(raw, dtype=np.uint8).reshape(h, w)
        rgb = PAL[a].astype(np.uint8)
    return rgb, hashlib.sha256(raw).hexdigest()[:16], int(f[6])


def run_image(job):
    tools, r, parts = job
    part = os.path.join(parts, r["id"] + ".tsv")
    if os.path.exists(part):
        return part
    red, _ = study.prepare(r["path"])
    tmp = tempfile.mkdtemp(prefix="d5-")
    palfile = os.path.join(tmp, "pal.bin")
    with open(palfile, "wb") as f:
        f.write(PAL.astype(np.uint8).tobytes())
    jpg = os.path.join(tmp, "s.jpg")
    rows = []
    W, H = red.size
    for w, h in CROPS:
        if w > W or h > H:
            continue
        x, y = (W - w) // 2, (H - h) // 2
        img = red.crop((x, y, x + w, y + h))
        ref = np.asarray(img)
        grey_img = img.convert("L").convert("RGB")
        grey = np.asarray(grey_img)
        q555 = imgenc.quality(imgenc.decoded_size(w, h, imgenc.RGB555))
        qpal = imgenc.quality(imgenc.decoded_size(w, h, imgenc.PAL8))
        for sub in SUBS:
            g = sub == "grey"
            base = grey if g else ref
            nset = 2 if sub in ("4:4:4", "grey") else 4
            for fmt in FMTS:
                q = qpal if fmt == "pal8" else q555
                data = imgenc.encode_jpeg(grey_img if g else img, q, "4:2:0" if g else sub, grey=g)
                with open(jpg, "wb") as fh:
                    fh.write(data)
                for lib, tool in tools:
                    for s in range(nset):
                        rgb, hsh, wpk = decode(tool, jpg, fmt, w, h, s, tmp, palfile)
                        m = errs(rgb, base)
                        rows.append({"id": r["id"], "size": "%dx%d" % (w, h), "sub": sub, "fmt": fmt,
                                     "q": q, "lib": lib, "set": s, "psnr": m["psnr"],
                                     "ssim": ssim_y(rgb, base), "e_max": m["e_max"], "hash": hsh,
                                     "ws": wpk})
    for fn in os.listdir(tmp):
        os.remove(os.path.join(tmp, fn))
    os.rmdir(tmp)
    write_tsv(part + ".tmp", rows, "%r")
    os.replace(part + ".tmp", part)
    return part


def read_tsv(path):
    num = {"q", "set", "e_max", "ws"}
    out = []
    with open(path, encoding="utf-8") as f:
        head = f.readline().rstrip("\n").split("\t")
        for line in f:
            r = dict(zip(head, line.rstrip("\n").split("\t")))
            for k in ("psnr", "ssim"):
                r[k] = float(r[k])
            for k in num:
                r[k] = int(r[k])
            out.append(r)
    return out


def summarize(rows):
    key = {}
    for r in rows:
        key[(r["id"], r["size"], r["sub"], r["fmt"], r["lib"], r["set"])] = r
    out = []
    groups = sorted({(r["lib"], r["set"], r["sub"], r["fmt"]) for r in rows})
    for lib, s, sub, fmt in groups:
        rs = [r for r in rows if (r["lib"], r["set"], r["sub"], r["fmt"]) == (lib, s, sub, fmt)]
        d_own, d_tur, s_own, s_tur, same_tur, same_other = [], [], [], [], 0, 0
        for r in rs:
            k = (r["id"], r["size"], r["sub"], r["fmt"])
            own = key[k + (lib, 0)]
            tur = key[k + ("turbo", 0)]
            other = key.get(k + ("turbo" if lib == "ijg" else "ijg", s))
            d_own.append(r["psnr"] - own["psnr"])
            d_tur.append(r["psnr"] - tur["psnr"])
            s_own.append(r["ssim"] - own["ssim"])
            s_tur.append(r["ssim"] - tur["ssim"])
            same_tur += r["hash"] == tur["hash"]
            same_other += other is not None and r["hash"] == other["hash"]
        out.append({"lib": lib, "set": s, "sub": sub, "fmt": fmt, "n": len(rs),
                    "psnr": np.mean([r["psnr"] for r in rs]), "ssim": np.mean([r["ssim"] for r in rs]),
                    "dpsnr_own_mean": np.mean(d_own), "dpsnr_own_worst": min(d_own),
                    "dssim_own_mean": np.mean(s_own), "dssim_own_worst": min(s_own),
                    "dpsnr_turbo0_mean": np.mean(d_tur), "dpsnr_turbo0_worst": min(d_tur),
                    "dssim_turbo0_mean": np.mean(s_tur),
                    "identical_to_turbo0": same_tur, "identical_to_other_lib_same_set": same_other,
                    "ws_mean": np.mean([r["ws"] for r in rs])})
    return out


def write_tsv(path, rows, fmt="%.4f"):
    """fmt: floats in the reports; the parts keep full precision (repr) for the summary."""
    head = list(rows[0].keys()) if rows else []
    with open(path, "w", encoding="utf-8") as f:
        f.write("\t".join(head) + "\n")
        for r in rows:
            f.write("\t".join((fmt % v) if isinstance(v, float) else str(v) for v in
                              (r[h] for h in head)) + "\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ijg")
    ap.add_argument("turbo")
    ap.add_argument("corpus")
    ap.add_argument("out")
    ap.add_argument("--jobs", type=int, default=1)
    ap.add_argument("--ids", help="comma-separated corpus ids to process (default: all)")
    a = ap.parse_args()
    parts = os.path.join(a.out, "parts")
    os.makedirs(parts, exist_ok=True)
    tools = [("ijg", os.path.abspath(a.ijg)), ("turbo", os.path.abspath(a.turbo))]
    want = set(a.ids.split(",")) if a.ids else None
    jobs = [(tools, r, parts) for r in study.manifest(a.corpus) if want is None or r["id"] in want]
    if a.jobs <= 1:
        done = []
        for j in jobs:
            done.append(run_image(j))
            print("done %s (%d/%d)" % (j[1]["id"], len(done), len(jobs)), flush=True)
    else:
        with Pool(a.jobs, maxtasksperchild=1) as p:
            done = p.map(run_image, jobs, chunksize=1)
    rows = [row for part in done for row in read_tsv(part)]
    write_tsv(os.path.join(a.out, "rows.tsv"), rows)
    summ = summarize(rows)
    write_tsv(os.path.join(a.out, "summary.tsv"), summ)
    print("rows %d, groups %d" % (len(rows), len(summ)))


if __name__ == "__main__":
    main()
