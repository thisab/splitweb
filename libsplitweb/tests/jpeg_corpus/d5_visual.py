#!/usr/bin/env python3
"""D5: visual comparison of the JPEG decoder settings on chosen content (host only).

    d5_visual.py IJG_SW_JPEGDEC TURBO_SW_JPEGDEC OUTDIR [--corpus DIR --crop ID:SIZE ...]

The photograph corpus (d5_fidelity.py) has no text, flat-colour edges or small images, which
are common on web pages. This tool makes such cases synthetically, plus optional crops of
corpus photographs (ID:SIZE, SIZE 180, 360 or 724, the centred crop d5_fidelity.py uses), and
for each one:
- encodes it as the server does (imgenc.encode_jpeg, 4:2:0, or greyscale for an achromatic
  image, at the server's quality for the output format);
- decodes it with IJG at setting 0 and libjpeg-turbo at settings 0..3 (sw_decode_req.jpeg_opts;
  greyscale only 0..1), in RGB555 and PAL8;
- reports PSNR, luma SSIM, mean and maximum error, and the mean error within 2 pixels of a
  strong colour edge (where the chroma settings act) against the source as delivered in that
  format;
- writes OUTDIR/<case>.png: the region of interest enlarged 4x (nearest), one column per
  decoder configuration, one row per output format, with the source first.
metrics.tsv collects the numbers. Nothing here is a threshold (D-145)."""
import argparse
import os
import shutil
import sys
import tempfile

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import study  # noqa: E402
from d5_fidelity import CROPS, decode, write_tsv  # noqa: E402
from study import PAL, errs, imgenc, rgb555_of, rgb_of555, ssim_y  # noqa: E402

ZOOM = 4
CONFIGS = [("ijg", 0), ("turbo", 0), ("turbo", 1), ("turbo", 2), ("turbo", 3)]
NAMES = {0: "s0 accurate+fancy", 1: "s1 fast IDCT", 2: "s2 no fancy", 3: "s3 both"}


def font(size):
    return ImageFont.load_default(size=size)


def case_chroma():
    """Saturated colour edges and coloured text on coloured ground."""
    im = Image.new("RGB", (240, 120), (255, 255, 255))
    d = ImageDraw.Draw(im)
    cols = [(220, 0, 0), (0, 160, 0), (0, 0, 220), (255, 200, 0), (200, 0, 200), (0, 180, 200)]
    for i, c in enumerate(cols):
        d.rectangle([i * 40, 0, i * 40 + 39, 39], fill=c)
    d.rectangle([0, 40, 239, 79], fill=(0, 0, 200))
    d.text((6, 46), "Red on blue 14px", fill=(255, 0, 0), font=font(14))
    d.rectangle([0, 80, 239, 119], fill=(255, 0, 0))
    d.text((6, 88), "Green on red 13px", fill=(0, 200, 0), font=font(13))
    return im, (0, 24, 120, 88)


def case_text():
    """Page-like text in an image: dark on light, light on a coloured banner, small sizes."""
    im = Image.new("RGB", (300, 120), (250, 250, 245))
    d = ImageDraw.Draw(im)
    d.rectangle([0, 0, 299, 26], fill=(30, 80, 160))
    d.text((6, 5), "Breaking news: headline", fill=(255, 255, 255), font=font(15))
    d.text((6, 34), "Body text at 12 px in an image", fill=(20, 20, 20), font=font(12))
    d.text((6, 52), "Small print 10 px: 0123456789", fill=(60, 60, 60), font=font(10))
    d.text((6, 70), "Link-blue text 12 px", fill=(0, 0, 238), font=font(12))
    d.text((6, 90), "Grey on white 11 px (caption)", fill=(120, 120, 120), font=font(11))
    return im, (0, 0, 150, 70)


def case_gradient():
    """A hue sweep over a luminance ramp, and a smooth sky-like ramp."""
    w, h = 256, 128
    x = np.linspace(0, 1, w)[None, :]
    y = np.linspace(0, 1, h)[:, None]
    hue = np.asarray(Image.fromarray((np.stack([x.repeat(h, 0) * 255,
                                                np.full((h, w), 200.0),
                                                (1 - y.repeat(w, 1)) * 155 + 100], -1)).astype(np.uint8),
                                     "HSV").convert("RGB"))
    a = hue.copy()
    sky = np.stack([60 + 80 * y, 120 + 70 * y, 200 + 40 * y], -1).repeat(w, 1)
    a[96:] = sky[96:].astype(np.uint8)
    return Image.fromarray(a), (64, 40, 160, 128)


def case_small():
    """Icon-sized images: a 48x48 badge with a letter, next to a 32x32 two-colour logo."""
    im = Image.new("RGB", (96, 48), (255, 255, 255))
    d = ImageDraw.Draw(im)
    d.ellipse([2, 2, 45, 45], fill=(200, 30, 40))
    d.text((14, 8), "G", fill=(255, 255, 255), font=font(28))
    d.rectangle([56, 8, 87, 39], fill=(255, 160, 0))
    d.polygon([(56, 39), (87, 8), (87, 39)], fill=(0, 90, 170))
    return im, (0, 0, 96, 48)


def case_small_photo(corpus):
    """A 96x64 thumbnail of a corpus photograph (small image, natural content)."""
    rows = study.manifest(corpus)
    red, _ = study.prepare(rows[0]["path"])
    th = red.copy()
    th.thumbnail((96, 64))
    return th, (0, 0) + th.size


def corpus_crop(corpus, ident, size):
    r = next(r for r in study.manifest(corpus) if r["id"] == ident)
    red, _ = study.prepare(r["path"])
    W, H = red.size
    x, y = (W - size) // 2, (H - size) // 2
    img = red.crop((x, y, x + size, y + size))
    m = min(size, 160)
    cx = (size - m) // 2
    return img, (cx, cx, cx + m, cx + m)


def delivered(src, fmt):
    """The source as the format can show it: RGB555 quantisation, or the PAL8 stand-in
    palette's nearest colour (the reference the end-to-end decode is compared with)."""
    a = np.asarray(src)
    if fmt == "rgb555":
        return rgb_of555(rgb555_of(a))
    return a


def edge_mask(a, k=2):
    """Pixels within k of a strong colour step (max channel step above 64)."""
    a = a.astype(np.int32)
    e = np.zeros(a.shape[:2], bool)
    e[:, 1:] |= np.abs(np.diff(a, axis=1)).max(-1) > 64
    e[1:, :] |= np.abs(np.diff(a, axis=0)).max(-1) > 64
    m = e.copy()
    for _ in range(k):
        g = m.copy()
        g[1:] |= m[:-1]
        g[:-1] |= m[1:]
        g[:, 1:] |= m[:, :-1]
        g[:, :-1] |= m[:, 1:]
        m = g
    return m


def label(img, text):
    d = ImageDraw.Draw(img)
    d.rectangle([0, 0, img.width, 14], fill=(0, 0, 0))
    d.text((3, 1), text, fill=(255, 255, 255), font=font(11))
    return img


def run_case(name, src, roi, tools, out, tmp, palfile):
    w, h = src.size
    grey = bool(imgenc.achromatic(src))
    rows, tiles = [], []
    for fmt in ("rgb555", "pal8"):
        q = imgenc.quality(imgenc.decoded_size(w, h, imgenc.PAL8 if fmt == "pal8" else imgenc.RGB555))
        data = imgenc.encode_jpeg(src, q, grey=grey)
        jpg = os.path.join(tmp, "c.jpg")
        with open(jpg, "wb") as f:
            f.write(data)
        base = delivered(src, fmt)
        mask = edge_mask(np.asarray(src))
        row = [label(Image.fromarray(base.astype(np.uint8)).crop(roi).resize(
            ((roi[2] - roi[0]) * ZOOM, (roi[3] - roi[1]) * ZOOM), Image.NEAREST),
            "%s source (%s)" % (fmt, "grey" if grey else "4:2:0 q%d" % q))]
        for lib, s in CONFIGS:
            if grey and s > 1:
                continue
            rgb, hsh, ws = decode(dict(tools)[lib], jpg, fmt, w, h, s, tmp, palfile)
            m = errs(rgb, base)
            diff = np.abs(rgb.astype(np.int32) - base.astype(np.int32)).max(-1)
            rows.append({"case": name, "fmt": fmt, "q": q, "bytes": len(data), "lib": lib, "set": s,
                         "psnr": m["psnr"], "ssim": ssim_y(rgb, base), "e_mean": m["e_mean"],
                         "e_max": m["e_max"],
                         "edge_e_mean": float(diff[mask].mean()) if mask.any() else 0.0,
                         "ws": ws, "hash": hsh})
            t = Image.fromarray(rgb).crop(roi).resize(((roi[2] - roi[0]) * ZOOM, (roi[3] - roi[1]) * ZOOM),
                                                       Image.NEAREST)
            row.append(label(t, "%s %s  %.2f dB" % (lib, NAMES[s], m["psnr"])))
        tiles.append(row)
    tw, th = tiles[0][0].size
    sheet = Image.new("RGB", (tw * max(len(r) for r in tiles), th * len(tiles)), (128, 128, 128))
    for j, r in enumerate(tiles):
        for i, t in enumerate(r):
            sheet.paste(t, (i * tw, j * th))
    sheet.save(os.path.join(out, name + ".png"))
    return rows


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ijg")
    ap.add_argument("turbo")
    ap.add_argument("out")
    ap.add_argument("--corpus")
    ap.add_argument("--crop", action="append", default=[], help="ID:SIZE of a corpus crop")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    tools = [("ijg", os.path.abspath(a.ijg)), ("turbo", os.path.abspath(a.turbo))]
    cases = [("chroma", case_chroma), ("text", case_text), ("gradient", case_gradient),
             ("small", case_small)]
    tmp = tempfile.mkdtemp(prefix="d5v-")
    palfile = os.path.join(tmp, "pal.bin")
    with open(palfile, "wb") as f:
        f.write(PAL.astype(np.uint8).tobytes())
    rows = []
    try:
        for name, fn in cases:
            src, roi = fn()
            rows += run_case(name, src, roi, tools, a.out, tmp, palfile)
        if a.corpus:
            src, roi = case_small_photo(a.corpus)
            rows += run_case("small_photo", src, roi, tools, a.out, tmp, palfile)
            for c in a.crop:
                ident, size = c.split(":")
                assert (int(size), int(size)) in CROPS
                src, roi = corpus_crop(a.corpus, ident, int(size))
                rows += run_case("photo_%s_%s" % (ident, size), src, roi, tools, a.out, tmp, palfile)
    finally:
        shutil.rmtree(tmp)
    write_tsv(os.path.join(a.out, "metrics.tsv"), rows)
    print("cases %d, rows %d" % (len({r["case"] for r in rows}), len(rows)))


if __name__ == "__main__":
    main()
