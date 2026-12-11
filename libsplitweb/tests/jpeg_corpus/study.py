#!/usr/bin/env python3
"""C2g g6: JPEG fidelity study on the photograph corpus (host only; C2g plan §8, U10, U11).

    study.py SW_JPEGDEC CORPUSDIR OUTDIR [--jobs N] [--ids 01,02,...]
    study.py --selftest

CORPUSDIR is the fetch directory of fetch.py (originals in CORPUSDIR/orig, verified against
MANIFEST.tsv first). OUTDIR receives the prepared references (PNG), results.tsv (one row per
crop and setting) and crops.tsv (one row per crop). Nothing here changes a codec policy: the
encoder is the server's `encode_jpeg`, the decoders are the libsplitweb adapter (libjpeg 9f,
through the sw_jpegdec test tool) and Pillow (libjpeg-turbo, reference).

Preparation (deterministic, no upscaling):
- the original's stored pixels, without EXIF orientation or ICC conversion; 8-bit RGB is used
  as is, 8-bit greyscale (L) is reduced as L and then replicated to R = G = B (lossless);
- Image.reduce(4) (box average of 4 x 4 blocks), against JPEG block artifacts of the sources;
- centred crops of 180x180, 360x360, 512x512, 724x724 and 1024x768 (768x1024 for portrait
  images); a crop larger than the reduced image is skipped and counted.
The prepared crop is the lossless reference of every measure at the same dimensions: the study
measures the degradation added by recoding, not fidelity to an unavailable camera original.

Stages kept apart (per crop and setting):
- jpeg:    Pillow's decoding against the reference (encoding loss as the reference decoder shows it);
- sw:      the adapter's RGB888 decoding against the reference;
- dec:     adapter against Pillow (PROTOCOL.md 4.6.4 measures: E_max, E_p999, E_mean);
- f555:    the RGB555 floor: the exact RGB555 of the reference against the reference (format only);
- j555:    the adapter's RGB555 output (4.7) against the exact RGB555 of the reference;
- e555:    end to end: the adapter's RGB555 output, expanded, against the reference;
- fpal:    the PAL8 floor: the server's nearest-palette mapping of the reference (the RAW and
           DEFLATE path) against the reference;
- jpal:    the adapter's PAL8 output (4.7) against that mapping: index differences, colour distance;
- epal:    end to end: the palette colours of the adapter's PAL8 output against the reference.
Chroma subsampling effects come from comparing settings (4:4:4 against 4:2:2 and 4:2:0 at the
same quality). Greyscale settings are measured against the greyscale (L) of the reference.
"""
import argparse
import hashlib
import io
import os
import subprocess
import sys
import tempfile
import time
import zlib
from multiprocessing import Pool

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "server"))
sys.path.insert(0, os.path.join(ROOT, "refclient"))
from swcore import imgenc  # noqa: E402  the server's encoder and q(S)
from splitweb.palette import standin_palette  # noqa: E402

Image.MAX_IMAGE_PIXELS = 120_000_000          # the corpus's largest original is 83 Mpx
QUALITIES = [85, 70, 50, 30, 20, 18, 15]
SUBS = ["4:4:4", "4:2:2", "4:2:0", "grey"]
CROPS = [(180, 180), (360, 360), (512, 512), (724, 724), (1024, 768)]
REDUCE = 4
PAL = np.asarray(standin_palette(), dtype=np.int32)
TIMING_REPS = 5


# ---------------------------------------------------------------- measures

def gauss_window(n=11, sigma=1.5):
    x = np.arange(n, dtype=np.float64) - (n - 1) / 2
    g = np.exp(-x * x / (2 * sigma * sigma))
    return g / g.sum()


G = gauss_window()


def _filt(a):
    """Separable 11 x 11 Gaussian, valid region only."""
    n = len(G)
    h, w = a.shape
    t = sum(G[k] * a[:, k:w - n + 1 + k] for k in range(n))
    return sum(G[k] * t[k:h - n + 1 + k, :] for k in range(n))


def luma(rgb):
    a = rgb.astype(np.float64)
    return 0.299 * a[..., 0] + 0.587 * a[..., 1] + 0.114 * a[..., 2]


def ssim_y(x, y):
    """U11: SSIM on BT.601 luma, 11 x 11 Gaussian (sigma 1.5), K1 0.01, K2 0.03, L 255,
    valid region, mean of the map."""
    x, y = luma(x), luma(y)
    c1, c2 = (0.01 * 255) ** 2, (0.03 * 255) ** 2
    mx, my = _filt(x), _filt(y)
    sxx = _filt(x * x) - mx * mx
    syy = _filt(y * y) - my * my
    sxy = _filt(x * y) - mx * my
    m = ((2 * mx * my + c1) * (2 * sxy + c2)) / ((mx * mx + my * my + c1) * (sxx + syy + c2))
    return float(m.mean())


def ssim_direct(x, y):
    """Per-window SSIM, for the self-test only."""
    x, y = luma(x), luma(y)
    c1, c2 = (0.01 * 255) ** 2, (0.03 * 255) ** 2
    w2 = np.outer(G, G)
    n = len(G)
    vals = []
    for i in range(x.shape[0] - n + 1):
        for j in range(x.shape[1] - n + 1):
            a, b = x[i:i + n, j:j + n], y[i:i + n, j:j + n]
            mx, my = (w2 * a).sum(), (w2 * b).sum()
            sxx = (w2 * a * a).sum() - mx * mx
            syy = (w2 * b * b).sum() - my * my
            sxy = (w2 * a * b).sum() - mx * my
            vals.append(((2 * mx * my + c1) * (2 * sxy + c2)) /
                        ((mx * mx + my * my + c1) * (sxx + syy + c2)))
    return float(np.mean(vals))


def psnr(mse):
    return 99.0 if mse == 0 else float(10 * np.log10(255.0 ** 2 / mse))


def errs(a, b):
    """PSNR per channel and over RGB; |c - c_ref| mean, p99, p999, max over all samples."""
    d = a.astype(np.int16) - b.astype(np.int16)
    e = np.abs(d).ravel()
    s = np.sort(e)
    p = lambda k: int(s[(s.size * k + 999) // 1000 - 1])  # noqa: E731
    sq = d.astype(np.float64) ** 2
    return {"psnr_r": psnr(sq[..., 0].mean()), "psnr_g": psnr(sq[..., 1].mean()),
            "psnr_b": psnr(sq[..., 2].mean()), "psnr": psnr(sq.mean()),
            "e_mean": float(e.mean()), "e_p99": p(990), "e_p999": p(999), "e_max": int(e.max())}


def expand5(v):
    return (v << 3) | (v >> 2)


def rgb555_of(a):
    """The exact RGB555 of 8-bit RGB (PROTOCOL.md 4.7), as an (h, w) uint16 array."""
    a = a.astype(np.uint16)
    return (a[..., 0] >> 3) << 10 | (a[..., 1] >> 3) << 5 | (a[..., 2] >> 3)


def rgb_of555(v):
    v = v.astype(np.int32)
    return np.stack([expand5(v >> 10 & 31), expand5(v >> 5 & 31), expand5(v & 31)],
                    axis=-1).astype(np.uint8)


def nearest(colours):
    """Nearest palette index by squared distance, lowest index on ties (n x 3 int32)."""
    uniq, inv = np.unique(colours, axis=0, return_inverse=True)
    best = np.empty(len(uniq), dtype=np.uint8)
    for i in range(0, len(uniq), 4096):
        d = ((uniq[i:i + 4096, None, :] - PAL[None, :, :]) ** 2).sum(axis=2)
        best[i:i + 4096] = d.argmin(axis=1)
    return best[inv.reshape(-1)]


def pal8_server(a):
    """The server's PAL8 of 8-bit RGB (imgenc.pack): nearest entry of the 8-bit colour."""
    h, w, _ = a.shape
    return nearest(a.reshape(-1, 3).astype(np.int32)).reshape(h, w)


LUT47 = None


def pal8_47(a):
    """PROTOCOL.md 4.7 PAL8: reduce to 15 bits, expand, nearest entry."""
    global LUT47
    if LUT47 is None:
        v = np.arange(32768, dtype=np.int32)
        LUT47 = nearest(rgb_of555(v).astype(np.int32))
    return LUT47[rgb555_of(a)]


def dist(a, b):
    """Mean Euclidean distance of two RGB arrays."""
    d = a.astype(np.float64) - b.astype(np.float64)
    return float(np.sqrt((d * d).sum(axis=-1)).mean())


# ---------------------------------------------------------------- preparation

def manifest(corpus_dir):
    rows = []
    with open(os.path.join(HERE, "MANIFEST.tsv"), encoding="utf-8") as f:
        head = f.readline().rstrip("\n").split("\t")
        for line in f:
            rows.append(dict(zip(head, line.rstrip("\n").split("\t"))))
    for r in rows:
        r["path"] = os.path.join(corpus_dir, "orig",
                                 r["id"] + (".tif" if r["mime"] == "image/tiff" else ".jpg"))
    return rows


def prepare(path):
    """The reduced image as 8-bit RGB, its source mode, and whether it is achromatic."""
    im = Image.open(path)
    mode = im.mode
    if mode == "L":
        red = im.reduce(REDUCE).convert("RGB")       # replication: R = G = B = L
    elif mode == "RGB":
        red = im.reduce(REDUCE)
    else:
        raise SystemExit("unsupported source mode %s: %s" % (mode, path))
    return red, mode


def crops(red):
    W, H = red.size
    out, skipped = [], []
    for w, h in CROPS:
        if w != h and H > W:
            w, h = h, w
        if w > W or h > H:
            skipped.append("%dx%d" % (w, h))
            continue
        x, y = (W - w) // 2, (H - h) // 2
        out.append(((w, h), (x, y, x + w, y + h), red.crop((x, y, x + w, y + h))))
    return out, skipped


# ---------------------------------------------------------------- decoding

def sw(tool, jpg, fmt, w, h, tmp, palfile, reps=1):
    o = os.path.join(tmp, "o." + fmt)
    args = [tool, "-f", fmt, "-n", str(reps), "-o", o]
    if fmt == "pal8":
        args += ["-p", palfile]
    r = subprocess.run(args + [jpg], capture_output=True, text=True)
    f = r.stdout.split()
    if r.returncode != 0 or not f or f[0] != "0":
        raise RuntimeError("sw_jpegdec failed: %s %s" % (r.stdout, r.stderr))
    if fmt == "rgb888":
        a = np.fromfile(o, dtype=np.uint8).reshape(h, w, 3)
    elif fmt == "rgb555":
        a = np.fromfile(o, dtype="<u2").reshape(h, w)
    else:
        a = np.fromfile(o, dtype=np.uint8).reshape(h, w)
    os.remove(o)
    return a, int(f[6]), float(f[8])          # charged peak workspace, mean host us


def pil_decode(data, reps=1):
    t0 = time.perf_counter()
    for _ in range(reps):
        a = np.asarray(Image.open(io.BytesIO(data)).convert("RGB"))
    return a, (time.perf_counter() - t0) * 1e6 / reps


# ---------------------------------------------------------------- one image

def run_image(job):
    tool, r, prep_dir = job
    red, mode = prepare(r["path"])
    cs, skipped = crops(red)
    crow, rows = [], []
    tmp = tempfile.mkdtemp(prefix="g6-")
    palfile = os.path.join(tmp, "pal.bin")
    with open(palfile, "wb") as f:
        f.write(PAL.astype(np.uint8).tobytes())
    jpg = os.path.join(tmp, "s.jpg")
    for (w, h), box, img in cs:
        size = "%dx%d" % (w, h)
        ref = np.asarray(img)
        img.save(os.path.join(prep_dir, "%s_%s.png" % (r["id"], size)))
        grey_img = img.convert("L").convert("RGB")
        grey = np.asarray(grey_img)
        achrom = bool(imgenc.achromatic(img))
        s555 = imgenc.decoded_size(w, h, imgenc.RGB555)
        spal = imgenc.decoded_size(w, h, imgenc.PAL8)
        q555, qpal = imgenc.quality(s555), imgenc.quality(spal)
        p555 = imgenc.pack(img, imgenc.RGB555)
        ppal = imgenc.pack(img, imgenc.PAL8, [tuple(c) for c in PAL.tolist()])
        floor = {}
        for base_name, base in (("rgb", ref), ("grey", grey)):
            f555 = rgb_of555(rgb555_of(base))
            srv = pal8_server(base)
            fpal = PAL[srv].astype(np.uint8)
            floor[base_name] = (f555, srv, fpal,
                                errs(f555, base), ssim_y(f555, base),
                                errs(fpal, base), ssim_y(fpal, base))
        f = floor["rgb"]
        crow.append({"id": r["id"], "class": r["class"], "size": size, "w": w, "h": h,
                     "box": "%d,%d,%d,%d" % box, "mode": mode, "achromatic": int(achrom),
                     "ref_sha256": hashlib.sha256(ref.tobytes()).hexdigest()[:16],
                     "raw555": s555, "rawpal": spal, "q555": q555, "qpal": qpal,
                     "l555": len(zlib.compress(p555, 6)), "lpal": len(zlib.compress(ppal, 6)),
                     "f555_psnr": f[3]["psnr"], "f555_ssim": f[4],
                     "fpal_psnr": f[5]["psnr"], "fpal_ssim": f[6], "fpal_dist": dist(f[2], ref)})
        for q in QUALITIES:
            for sub in SUBS:
                g = sub == "grey"
                base = grey if g else ref
                f555, srv, fpal = floor["grey" if g else "rgb"][:3]
                data = imgenc.encode_jpeg(grey_img if g else img, q,
                                          "4:2:0" if g else sub, grey=g)
                with open(jpg, "wb") as fh:
                    fh.write(data)
                pil, _ = pil_decode(data)
                s8, w888, _ = sw(tool, jpg, "rgb888", w, h, tmp, palfile)
                s5, w555, _ = sw(tool, jpg, "rgb555", w, h, tmp, palfile)
                sp, wpal, _ = sw(tool, jpg, "pal8", w, h, tmp, palfile)
                e5 = rgb_of555(s5)
                ep = PAL[sp].astype(np.uint8)
                mj, ms, md = errs(pil, base), errs(s8, base), errs(s8, pil)
                me5, mep = errs(e5, base), errs(ep, base)
                row = {"id": r["id"], "class": r["class"], "size": size, "q": q, "sub": sub,
                       "policy555": int(q == q555 and sub == ("grey" if achrom else "4:2:0")),
                       "policypal": int(q == qpal and sub == ("grey" if achrom else "4:2:0")),
                       "bytes": len(data), "bpp": 8.0 * len(data) / (w * h),
                       "ratio_raw555": len(data) / s555, "ratio_l555": len(data) / crow[-1]["l555"],
                       "ratio_lpal": len(data) / crow[-1]["lpal"]}
                for k, m in (("jpeg", mj), ("sw", ms), ("e555", me5), ("epal", mep)):
                    row.update({"%s_%s" % (k, n): v for n, v in m.items()})
                row["jpeg_ssim"] = ssim_y(pil, base)
                row["sw_ssim"] = ssim_y(s8, base)
                row["e555_ssim"] = ssim_y(e5, base)
                row["epal_ssim"] = ssim_y(ep, base)
                row.update({"dec_emax": md["e_max"], "dec_ep999": md["e_p999"],
                            "dec_emean": md["e_mean"]})
                exact = rgb555_of(base)
                row["j555_diff"] = float((s5 != exact).mean())
                row["j555_mean5"] = float(np.abs(
                    rgb_of555(s5).astype(np.int16) - f555.astype(np.int16)).mean() / 8)
                row["jpal_diff"] = float((sp != srv).mean())
                row["jpal_dist"] = dist(ep, fpal)
                # consistency: the adapter's 4.7 output equals 4.7 applied to its RGB888 output
                row["c47_555"] = int((s5 != rgb555_of(s8)).sum())
                row["c47_pal"] = int((sp != pal8_47(s8)).sum())
                row["w888"], row["w555"], row["wpal"] = w888, w555, wpal
                rows.append(row)
    for fn in os.listdir(tmp):
        os.remove(os.path.join(tmp, fn))
    os.rmdir(tmp)
    return r["id"], crow, rows, skipped


def timing(tool, crops_rows, prep_dir):
    """Host decode cost (reference only), sequential: per crop at its RGB555 quality step, 4:2:0
    (grey for achromatic crops) and 4:4:4; both decoders, TIMING_REPS decodes each."""
    out = []
    tmp = tempfile.mkdtemp(prefix="g6t-")
    palfile = os.path.join(tmp, "pal.bin")
    with open(palfile, "wb") as f:
        f.write(PAL.astype(np.uint8).tobytes())
    jpg = os.path.join(tmp, "s.jpg")
    for c in crops_rows:
        img = Image.open(os.path.join(prep_dir, "%s_%s.png" % (c["id"], c["size"]))).convert("RGB")
        w, h = img.size
        subs = ["grey" if c["achromatic"] else "4:2:0", "4:4:4"]
        for sub in subs:
            g = sub == "grey"
            src = img.convert("L").convert("RGB") if g else img
            data = imgenc.encode_jpeg(src, c["q555"], "4:2:0" if g else sub, grey=g)
            with open(jpg, "wb") as fh:
                fh.write(data)
            _, us_pil = pil_decode(data, TIMING_REPS)
            row = {"id": c["id"], "class": c["class"], "size": c["size"], "q": c["q555"],
                   "sub": sub, "bytes": len(data)}
            for fmt_ in ("rgb888", "rgb555", "pal8"):
                _, wch, us = sw(tool, jpg, fmt_, w, h, tmp, palfile, TIMING_REPS)
                row["us_mpx_sw_" + fmt_] = us * 1e6 / (w * h)
                row["w_" + fmt_] = wch
            row["us_mpx_pil_rgb888"] = us_pil * 1e6 / (w * h)
            out.append(row)
    for fn in os.listdir(tmp):
        os.remove(os.path.join(tmp, fn))
    os.rmdir(tmp)
    return out


def write_tsv(path, rows):
    keys = []
    for r in rows:
        for k in r:
            if k not in keys:
                keys.append(k)
    with open(path, "w", encoding="utf-8") as f:
        f.write("\t".join(keys) + "\n")
        for r in rows:
            f.write("\t".join(fmt(r.get(k, "")) for k in keys) + "\n")


def fmt(v):
    return "%.6g" % v if isinstance(v, float) else str(v)


def selftest():
    rnd = np.random.default_rng(3)
    x = rnd.integers(0, 256, (24, 27, 3), dtype=np.uint8)
    y = np.clip(x.astype(int) + rnd.integers(-20, 21, x.shape), 0, 255).astype(np.uint8)
    assert abs(ssim_y(x, x) - 1.0) < 1e-12
    assert abs(ssim_y(x, y) - ssim_y(y, x)) < 1e-12
    assert abs(ssim_y(x, y) - ssim_direct(x, y)) < 1e-9, (ssim_y(x, y), ssim_direct(x, y))
    v = np.arange(32768, dtype=np.uint16)
    assert (rgb555_of(rgb_of555(v)) == v).all()
    assert errs(x, x)["psnr"] == 99.0 and errs(x, x)["e_max"] == 0
    print("selftest ok")


def main():
    if "--selftest" in sys.argv:
        selftest()
        return
    ap = argparse.ArgumentParser()
    ap.add_argument("tool")
    ap.add_argument("corpus")
    ap.add_argument("out")
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--ids", default="")
    a = ap.parse_args()
    selftest()
    rows = manifest(a.corpus)
    if a.ids:
        want = set(a.ids.split(","))
        rows = [r for r in rows if r["id"] in want]
    for r in rows:
        h = hashlib.sha256()
        with open(r["path"], "rb") as f:
            for b in iter(lambda: f.read(1 << 20), b""):
                h.update(b)
        if h.hexdigest() != r["sha256"]:
            raise SystemExit("SHA-256 mismatch: " + r["id"])
    prep = os.path.join(a.out, "prep")
    os.makedirs(prep, exist_ok=True)
    allc, allr, skips = [], [], []
    with Pool(a.jobs) as pool:
        for i, c, rr, sk in pool.imap(run_image, [(a.tool, r, prep) for r in rows]):
            allc += c
            allr += rr
            skips += [(i, s) for s in sk]
            print("done", i, len(c), "crops", flush=True)
    write_tsv(os.path.join(a.out, "crops.tsv"), allc)
    write_tsv(os.path.join(a.out, "timing.tsv"), timing(a.tool, allc, prep))
    write_tsv(os.path.join(a.out, "results.tsv"), allr)
    with open(os.path.join(a.out, "skipped.tsv"), "w") as f:
        f.write("id\tcrop\n" + "".join("%s\t%s\n" % s for s in skips))
    print("crops", len(allc), "rows", len(allr), "skipped", len(skips))


if __name__ == "__main__":
    main()
