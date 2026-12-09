#!/usr/bin/env python3
"""C2d JPEG subsampling study (host only; for review, not a conformance test).

    jpeg_study.py SW_JPEGDEC OUTDIR

For each content class, subsampling and quality it reports:
- the encoded size (Pillow encoder, libjpeg-turbo, baseline, optimize off);
- the fidelity of each decoder (libsplitweb with libjpeg 9f; Pillow with
  libjpeg-turbo) against the ORIGINAL uncompressed image: E_mean, E_p999 and
  PSNR over the 8-bit R, G, B samples;
- the difference between the two decoders (PROTOCOL.md 4.6.4 measures);
- host decode times (reference only) and the peak charged workspace of
  sw_jpegdec under the Win32 client's rule (granule 8, overhead 8).

Content classes:
- photo: synthetic (multi-octave colour noise, soft edges, sensor noise);
- text: a screenshot of a page in the Win32 client (docs/clients/img);
- ui: a screenshot of a dialog (docs/clients/img);
- flat: a screenshot of flat rectangles (docs/clients/img).
Greyscale rows are measured against the greyscale of the original.
The DEFLATE level-6 size of the RGB555 bytes is listed per class for context
(IMAGES.md 11 prefers L when L <= 2 J).
"""
import io
import os
import subprocess
import sys
import time
import zlib

import numpy as np
from PIL import Image, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
IMG = os.path.join(HERE, "..", "..", "docs", "clients", "img")
QUALITIES = [18, 30, 50, 70, 85]
SUBS = [("444", 0), ("422", 1), ("420", 2), ("grey", None)]


def photo(w=640, h=400, seed=11):
    rnd = np.random.default_rng(seed)
    acc = np.zeros((h, w, 3))
    for scale, amp in [(64, 1.0), (16, 0.5), (4, 0.25)]:
        sw, sh = w // scale + 2, h // scale + 2
        small = Image.fromarray(rnd.integers(0, 256, (sh, sw, 3), dtype=np.uint8))
        acc += amp * np.asarray(small.resize((w, h), Image.BICUBIC), dtype=float)
    acc = acc / 1.75 + rnd.normal(0, 3, (h, w, 3))
    im = Image.fromarray(np.clip(acc, 0, 255).astype(np.uint8))
    return im.filter(ImageFilter.GaussianBlur(0.5))


def contents():
    return [
        ("photo", photo()),
        ("text", Image.open(os.path.join(IMG, "win32-network-page.png")).convert("RGB")),
        ("ui", Image.open(os.path.join(IMG, "win32-download-complete.png")).convert("RGB")),
        ("flat", Image.open(os.path.join(IMG, "win32-rects.png")).convert("RGB")),
    ]


def encode(im, q, sub):
    out = io.BytesIO()
    if sub is None:
        im.convert("L").save(out, "JPEG", quality=q, optimize=False)
    else:
        im.save(out, "JPEG", quality=q, subsampling=sub, optimize=False)
    return out.getvalue()


def measures(a, b):
    e = np.abs(a.astype(np.int16) - b.astype(np.int16)).ravel()
    mse = float(np.mean(e.astype(float) ** 2))
    p999 = int(np.sort(e)[(e.size * 999 + 999) // 1000 - 1])
    psnr = 99.0 if mse == 0 else 10 * np.log10(255.0 ** 2 / mse)
    return int(e.max()), p999, float(e.mean()), psnr


def sw_decode(tool, path, w, h, outdir):
    rgb = os.path.join(outdir, "o.rgb")
    r = subprocess.run([tool, "-f", "rgb888", "-n", "10", "-o", rgb, path],
                       capture_output=True, text=True, check=True)
    f = r.stdout.split()
    a = np.fromfile(rgb, dtype=np.uint8).reshape(h, w, 3)
    os.remove(rgb)
    r2 = subprocess.run([tool, "-f", "rgb565", path], capture_output=True, text=True,
                        check=True).stdout.split()
    r3 = subprocess.run([tool, "-f", "pal8", path], capture_output=True, text=True,
                        check=True).stdout.split()
    return a, float(f[8]), int(r2[6]), int(r3[6])


def pil_decode(data):
    t0 = time.perf_counter()
    for _ in range(10):
        a = np.asarray(Image.open(io.BytesIO(data)).convert("RGB"))
    return a, (time.perf_counter() - t0) * 1e6 / 10


def rgb555(im):
    a = np.asarray(im, dtype=np.uint16)
    v = (a[..., 0] >> 3) << 10 | (a[..., 1] >> 3) << 5 | (a[..., 2] >> 3)
    w = im.size[0]
    stride = (w * 16 + 31) // 32 * 4
    rows = np.zeros((im.size[1], stride), dtype=np.uint8)
    rows[:, 0:2 * w:2] = v & 0xFF
    rows[:, 1:2 * w:2] = v >> 8
    return rows.tobytes()


def main():
    tool, outdir = sys.argv[1], sys.argv[2]
    os.makedirs(outdir, exist_ok=True)
    path = os.path.join(outdir, "s.jpg")
    print("columns: class sub q | bytes | 9f vs original: E_mean E_p999 PSNR | Pillow vs "
          "original: E_mean E_p999 PSNR | 9f vs Pillow: E_max E_p999 E_mean | us 9f Pillow | "
          "W charged rgb565 pal8")
    summary = {}
    for cname, im in contents():
        w, h = im.size
        orig = np.asarray(im)
        grey = np.repeat(np.asarray(im.convert("L"))[..., None], 3, axis=2)
        print("\n%s %dx%d, DEFLATE level 6 of RGB555: %d bytes" % (cname, w, h,
                                                                 len(zlib.compress(rgb555(im), 6))))
        for q in QUALITIES:
            for sname, sub in SUBS:
                data = encode(im, q, sub)
                with open(path, "wb") as f:
                    f.write(data)
                mine, us9, w565, wpal = sw_decode(tool, path, w, h, outdir)
                ref, usp = pil_decode(data)
                base = grey if sub is None else orig
                m9, mp, md = measures(mine, base), measures(ref, base), measures(mine, ref)
                summary[(cname, sname, q)] = (len(data), m9, mp, md)
                print("%-5s %-4s %2d | %7d | %5.2f %3d %5.2f | %5.2f %3d %5.2f | %3d %3d %5.3f |"
                      " %6.0f %6.0f | %6d %6d" % (cname, sname, q, len(data), m9[2], m9[1], m9[3],
                                                 mp[2], mp[1], mp[3], md[0], md[1], md[2], us9,
                                                 usp, w565, wpal))
    os.remove(path)
    print("\nsize of 4:4:4 relative to 4:2:0 and 4:2:2 (bandwidth penalty)")
    for cname, _ in contents():
        cells = []
        for q in QUALITIES:
            s444 = summary[(cname, "444", q)][0]
            cells.append("q%d %.2fx/%.2fx" % (q, s444 / summary[(cname, "420", q)][0],
                                              s444 / summary[(cname, "422", q)][0]))
        print("  %-5s %s" % (cname, "  ".join(cells)))
    print("\nPSNR against the original, 9f minus Pillow (dB; positive: 9f closer)")
    for cname, _ in contents():
        cells = []
        for sname, _ in SUBS:
            d = [summary[(cname, sname, q)][1][3] - summary[(cname, sname, q)][2][3]
                 for q in QUALITIES]
            cells.append("%s %+.2f..%+.2f" % (sname, min(d), max(d)))
        print("  %-5s %s" % (cname, "  ".join(cells)))


if __name__ == "__main__":
    main()
