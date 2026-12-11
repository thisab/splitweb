#!/usr/bin/env python3
"""C2d accuracy and workspace report for the JPEG and DEFLATE adapters.

    jpeg_tolerance.py SW_JPEGDEC OUTDIR

Generates a corpus with Pillow (libjpeg-turbo), decodes each image with
sw_jpegdec (libsplitweb, libjpeg 9f) and with Pillow, and reports the
measures of PROTOCOL.md 4.6.4 (E_max, E_p999, E_mean) on the 8-bit R, G, B
samples, before 4.7. Also reported: the error of the luma alone
(Y = (77R + 150G + 29B + 128) >> 8), which separates chroma upsampling
from the IDCT; the workspace of each decode (requested and charged,
sw_jpegdec); and host decode times, for reference only.

The corpus is written to OUTDIR and not kept in the repository. The
reference values E_p999 <= 8 and E_mean <= 1.0 are checked and a miss is
reported. They are engineering references for this decoder configuration, not
protocol bounds (PROTOCOL.md 4.6.4, D-145).
"""
import io
import os
import random
import subprocess
import sys
import zlib

from PIL import Image, ImageDraw, ImageFilter, features

QUALITIES = [15, 18, 30, 50, 70, 85]          # IMAGES.md 11: q(S) and its range
SUBS = [("444", 0), ("422", 1), ("420", 2), ("grey", None)]
WIDTHS = [1, 7, 16, 33, 64, 320, 1024, 4096]
HEIGHT = 40


def photo(w, h, seed=1):
    """Smooth colour fields, soft edges and sensor-like noise."""
    rnd = random.Random(seed * 7919 + w)
    sw, sh = max(2, w // 12 + 2), max(2, h // 12 + 2)
    small = Image.new("RGB", (sw, sh))
    small.putdata([(rnd.randrange(256), rnd.randrange(256), rnd.randrange(256))
                   for _ in range(sw * sh)])
    im = small.resize((w, h), Image.BICUBIC)
    noise = Image.effect_noise((w, h), 10).convert("RGB")
    return Image.blend(im, noise, 0.08).filter(ImageFilter.GaussianBlur(0.6))


def flat(w, h, seed=2):
    """A user interface: solid panels and thin rules."""
    rnd = random.Random(seed * 104729 + w)
    im = Image.new("RGB", (w, h), (240, 240, 236))
    d = ImageDraw.Draw(im)
    for _ in range(max(2, w // 40)):
        x0, y0 = rnd.randrange(w), rnd.randrange(h)
        x1, y1 = x0 + rnd.randrange(4, 120), y0 + rnd.randrange(3, 30)
        d.rectangle([x0, y0, x1, y1], fill=(rnd.randrange(256), rnd.randrange(256),
                                            rnd.randrange(256)))
    for y in range(0, h, 13):
        d.line([0, y, w, y], fill=(30, 60, 160))
    return im


def text(w, h, seed=3):
    """Dark and coloured text on white."""
    rnd = random.Random(seed + w)
    im = Image.new("RGB", (w, h), (255, 255, 255))
    d = ImageDraw.Draw(im)
    words = "the quick brown fox jumps over lazy dogs 0123456789 Splitweb codec"
    y = 1
    while y < h:
        col = rnd.choice([(0, 0, 0), (0, 0, 238), (200, 0, 0), (0, 110, 0)])
        d.text((1 - rnd.randrange(30), y), words * (w // 300 + 1), fill=col)
        y += 12
    return im


def checker(w, h):
    """The unit-test picture: 8-pixel blocks of inverted, channel-swapped
    colour, the hardest case for chroma upsampling."""
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            r = x * 255 // max(w - 1, 1)
            g = y * 255 // max(h - 1, 1)
            b = ((x * y) ^ ((x + y) * 7)) & 0xFF
            if (x // 8 + y // 8) % 5 == 0:
                r, g, b = 255 - r, b, g
            px[x, y] = (r, g, b)
    return im


CONTENTS = [("photo", photo), ("flat", flat), ("text", text), ("checker", checker)]


def encode(im, q, sub):
    out = io.BytesIO()
    if sub is None:
        im.convert("L").save(out, "JPEG", quality=q, optimize=False)
    else:
        im.save(out, "JPEG", quality=q, subsampling=sub, optimize=False)
    return out.getvalue()


def run(tool, path, fmt="rgb888", out=None, reps=1, z=None):
    cmd = [tool, "-f", fmt, "-n", str(reps)]
    if z:
        cmd += ["-z", str(z[0]), str(z[1])]
    if out:
        cmd += ["-o", out]
    r = subprocess.run(cmd + [path], capture_output=True, text=True, check=False)
    f = r.stdout.split()
    if len(f) != 9:
        raise SystemExit("sw_jpegdec failed on %s: %r %r" % (path, r.stdout, r.stderr))
    return {"status": int(f[0]), "reason": int(f[1]), "req": int(f[5]),
            "charged": int(f[6]), "allocs": int(f[7]), "us": float(f[8])}


class Hist:
    def __init__(self):
        self.h = [0] * 256

    def add_pairs(self, a, b):
        h = self.h
        for x, y in zip(a, b):
            h[abs(x - y)] += 1

    def merge(self, o):
        for k in range(256):
            self.h[k] += o.h[k]

    def stats(self):
        n = sum(self.h)
        if n == 0:
            return 0, 0, 0.0
        emax = max(k for k in range(256) if self.h[k])
        rank, acc = (n * 999 + 999) // 1000, 0
        p999 = 0
        for k in range(256):
            acc += self.h[k]
            if acc >= rank:
                p999 = k
                break
        return emax, p999, sum(k * c for k, c in enumerate(self.h)) / n


def luma(b):
    return [(77 * b[i] + 150 * b[i + 1] + 29 * b[i + 2] + 128) >> 8 for i in range(0, len(b), 3)]


def met(st):
    return st[1] <= 8 and st[2] <= 1.0


def fmt_stats(st):
    return "E_max %3d  E_p999 %3d  E_mean %6.3f" % st


def main():
    tool, outdir = sys.argv[1], sys.argv[2]
    os.makedirs(outdir, exist_ok=True)
    print("reference: Pillow %s, libjpeg-turbo %s; under test: libsplitweb, libjpeg 9f"
          % (Image.__version__ if hasattr(Image, "__version__") else "?",
             features.version("jpg")))
    print("corpus: %d qualities x %d subsamplings x %d widths x %d contents, height %d"
          % (len(QUALITIES), len(SUBS), len(WIDTHS), len(CONTENTS), HEIGHT))
    by_sub, by_content, by_q = {}, {}, {}
    luma_sub = {}
    total, failures, worst = Hist(), [], []
    nimg = 0
    for cname, gen in CONTENTS:
        for w in WIDTHS:
            pic = gen(w, HEIGHT)
            for q in QUALITIES:
                for sname, sub in SUBS:
                    data = encode(pic, q, sub)
                    path = os.path.join(outdir, "%s_%d_q%d_%s.jpg" % (cname, w, q, sname))
                    with open(path, "wb") as f:
                        f.write(data)
                    rgb = path[:-4] + ".rgb"
                    r = run(tool, path, out=rgb)
                    nimg += 1
                    if r["status"] != 0:
                        failures.append((path, r))
                        continue
                    with open(rgb, "rb") as f:
                        mine = f.read()
                    os.remove(rgb)
                    ref = Image.open(io.BytesIO(data)).convert("RGB").tobytes()
                    h = Hist()
                    h.add_pairs(mine, ref)
                    hy = Hist()
                    hy.add_pairs(luma(mine), luma(ref))
                    for key, table in ((sname, by_sub), (cname, by_content), (q, by_q)):
                        table.setdefault(key, Hist()).merge(h)
                    luma_sub.setdefault(sname, Hist()).merge(hy)
                    total.merge(h)
                    st = h.stats()
                    worst.append((st[2], st, os.path.basename(path)))
                    os.remove(path)
    print("images decoded: %d, failures: %d" % (nimg - len(failures), len(failures)))
    for p, r in failures:
        print("  FAILED %s: status %d reason %d" % (p, r["status"], r["reason"]))

    def table(title, t, keys):
        print("\n%s" % title)
        for k in keys:
            st = t[k].stats()
            print("  %-8s %s%s" % (k, fmt_stats(st), "" if met(st) else "   targets missed"))

    table("RGB samples by subsampling (PROTOCOL.md 4.6.4)", by_sub, [s for s, _ in SUBS])
    table("luma only, by subsampling", luma_sub, [s for s, _ in SUBS])
    table("RGB samples by content", by_content, [c for c, _ in CONTENTS])
    table("RGB samples by quality", by_q, QUALITIES)
    st = total.stats()
    print("\ntotal: %s%s" % (fmt_stats(st), "" if met(st) else "   targets missed"))
    print("subsampled photo only:")
    sub_photo = Hist()
    # recomputed on a narrower corpus: photographic content at 4:2:0
    for w in WIDTHS:
        pic = photo(w, HEIGHT)
        for q in QUALITIES:
            data = encode(pic, q, 2)
            path = os.path.join(outdir, "p420.jpg")
            with open(path, "wb") as f:
                f.write(data)
            run(tool, path, out=path + ".rgb")
            with open(path + ".rgb", "rb") as f:
                mine = f.read()
            os.remove(path + ".rgb")
            os.remove(path)
            sub_photo.add_pairs(mine, Image.open(io.BytesIO(data)).convert("RGB").tobytes())
    st = sub_photo.stats()
    print("  photo 420 %s%s" % (fmt_stats(st), "" if met(st) else "   targets missed"))
    worst.sort(reverse=True)
    print("\nworst images by E_mean:")
    for _, s, n in worst[:8]:
        print("  %-28s %s" % (n, fmt_stats(s)))

    # Workspace (W) by width, subsampling and session format.
    print("\nworkspace W (bytes): requested peak / charged peak (granule 8, overhead 8)"
          " / allocation calls")
    print("  %-6s %-5s %-7s %10s %10s %6s" % ("width", "sub", "format", "requested", "charged",
                                            "allocs"))
    path = os.path.join(outdir, "w.jpg")
    for w in [1, 16, 64, 320, 640, 1024, 2048, 4096]:
        pic = photo(w, 48)
        for sname, sub in SUBS:
            with open(path, "wb") as f:
                f.write(encode(pic, 50, sub))
            for fm in ["rgb888", "rgb565", "pal8"]:
                r = run(tool, path, fm)
                print("  %-6d %-5s %-7s %10d %10d %6d" % (w, sname, fm, r["req"], r["charged"],
                                                         r["allocs"]))
    os.remove(path)
    zp = os.path.join(outdir, "w.zlib")
    for w, h in [(1, 1), (640, 480), (4096, 8)]:
        raw = bytes((x * 7 + y) & 0xFF for y in range(h) for x in range(((w * 16 + 31) // 32) * 4))
        with open(zp, "wb") as f:
            f.write(zlib.compress(raw, 6))
        r = run(tool, zp, "rgb555", z=(w, h))
        print("  %-6d %-5s %-7s %10d %10d %6d   (DEFLATE %dx%d)" % (w, "-", "rgb555", r["req"],
                                                                  r["charged"], r["allocs"], w, h))
    os.remove(zp)

    # Host times, for reference only (no hardware).
    print("\nhost decode times (this machine, reference only; mean of 5)")
    for w, h in [(640, 480), (1024, 768)]:
        pic = photo(w, h)
        path = os.path.join(outdir, "t.jpg")
        with open(path, "wb") as f:
            f.write(encode(pic, 50, 2))
        for fm in ["rgb888", "rgb565", "pal8"]:
            r = run(tool, path, fm, reps=5)
            print("  JPEG 4:2:0 q50 %4dx%-4d %-7s %8.0f us" % (w, h, fm, r["us"]))
        os.remove(path)
        raw = pic.convert("RGB").tobytes()
        stride = ((w * 16 + 31) // 32) * 4
        b555 = bytearray()
        for y in range(h):
            row = bytearray(stride)
            for x in range(w):
                rr, gg, bb = raw[3 * (y * w + x):3 * (y * w + x) + 3]
                v = (rr >> 3) << 10 | (gg >> 3) << 5 | bb >> 3
                row[2 * x], row[2 * x + 1] = v & 0xFF, v >> 8
            b555 += row
        with open(zp, "wb") as f:
            f.write(zlib.compress(bytes(b555), 6))
        r = run(tool, zp, "rgb555", reps=5, z=(w, h))
        print("  DEFLATE level 6 %4dx%-4d rgb555 %8.0f us (%d decoded bytes; the window update"
              " copies each once more)" % (w, h, r["us"], len(b555)))
        os.remove(zp)


if __name__ == "__main__":
    main()
