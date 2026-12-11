#!/usr/bin/env python3
"""Inputs of the controlled decoder benchmark (sw_bench; checkpoint D preparation).

    gen_bench.py SW_JPEGDEC CORPUSDIR OUTDIR

Uses the g6 corpus originals already fetched into CORPUSDIR (verified against MANIFEST.tsv;
nothing is downloaded) and the g6 preparation (reduce(4), centred crops). Writes:
- OUTDIR/BENCH.DAT   the benchmark input (palette, cases, encoded streams, expected hashes);
- OUTDIR/cases.tsv   one row per case: what it is, its sizes and its expected SHA-256.

Cases, for each image and size: DEFLATE then RAW in RGB555, the same in PAL8 (the server's
exact bytes: imgenc.pack, zlib level L_LEVEL); then JPEG streams from the server's encoder,
each decoded to RGB555 and to PAL8 from the identical stream. Colour images: 4:4:4, 4:2:2 and
4:2:0 at the equal quality q(S) of the RGB555 decoded size ("q"), and 4:4:4 and 4:2:2 at the
quality whose size is nearest the 4:2:0 stream ("s", similar encoded size). Achromatic images:
greyscale and 4:2:0 at q(S). Expected hashes: SHA-256 of the unpadded decoded rows, from the
server's packing (RAW, DEFLATE) and from the host build of the same decoder (JPEG, sw_jpegdec).
The selection is explicit; it is a benchmark, not the production codec policy.
"""
import hashlib
import io
import os
import struct
import subprocess
import sys
import tempfile
import zlib

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "jpeg_corpus"))
import study  # noqa: E402  (g6 preparation, palette, server encoder)

imgenc = study.imgenc
IMAGES = [("02", "photo-face"), ("07", "fine-texture"), ("16", "colour-edges"),
          ("27", "sign"), ("23", "greyscale")]
SIZES = [(180, 180), (360, 360), (640, 480)]
PAL = [tuple(c) for c in study.PAL.tolist()]
NAMELEN = 24


def unpadded_sha(rows, w, h, bpp):
    stride = imgenc.stride(w, bpp_fmt[bpp])
    a = np.frombuffer(rows, dtype=np.uint8).reshape(h, stride)[:, :w * bpp]
    return hashlib.sha256(a.tobytes()).hexdigest()


bpp_fmt = {2: imgenc.RGB555, 1: imgenc.PAL8}


def sw_hash(tool, jpg, fmt, w, h, tmp, palfile):
    o = os.path.join(tmp, "o.bin")
    name = "rgb555" if fmt == imgenc.RGB555 else "pal8"
    args = [tool, "-f", name, "-o", o] + (["-p", palfile] if name == "pal8" else []) + [jpg]
    r = subprocess.run(args, capture_output=True, text=True)
    if r.returncode != 0:
        raise SystemExit("sw_jpegdec failed: " + r.stdout + r.stderr)
    with open(o, "rb") as f:
        data = f.read()
    os.remove(o)
    assert len(data) == w * h * (2 if name == "rgb555" else 1)
    return hashlib.sha256(data).hexdigest()


def encode(img, q, sub):
    if sub == "grey":
        return imgenc.encode_jpeg(img.convert("L").convert("RGB"), q, grey=True)
    return imgenc.encode_jpeg(img, q, sub)


def nearest_q(img, sub, target):
    best = None
    for q in range(5, 96):
        n = len(encode(img, q, sub))
        key = (abs(n - target), -q)
        if best is None or key < best[0]:
            best = (key, q)
    return best[1]


def main():
    tool, corpus, out = sys.argv[1], sys.argv[2], sys.argv[3]
    os.makedirs(out, exist_ok=True)
    man = {r["id"]: r for r in study.manifest(corpus)}
    tmp = tempfile.mkdtemp(prefix="bench-")
    palfile = os.path.join(tmp, "pal.bin")
    with open(palfile, "wb") as f:
        f.write(bytes(v for c in PAL for v in c))
    jpg = os.path.join(tmp, "s.jpg")
    cases = []          # (name, codec, fmt, w, h, raw, data, sha, meta)
    for iid, label in IMAGES:
        r = man[iid]
        with open(r["path"], "rb") as f:
            if hashlib.sha256(f.read()).hexdigest() != r["sha256"]:
                raise SystemExit("SHA-256 mismatch: " + iid)
        red, mode = study.prepare(r["path"])
        W, H = red.size
        for w, h in SIZES:
            if w > W or h > H:
                raise SystemExit("crop %dx%d does not fit image %s" % (w, h, iid))
            x, y = (W - w) // 2, (H - h) // 2
            img = red.crop((x, y, x + w, y + h))
            base = "%s_%dx%d" % (iid, w, h)
            ref_sha = hashlib.sha256(np.asarray(img).tobytes()).hexdigest()[:16]
            for fmt, fname in ((imgenc.RGB555, "555"), (imgenc.PAL8, "P8")):
                packed = imgenc.pack(img, fmt, PAL)
                bpp = 2 if fmt == imgenc.RGB555 else 1
                sha = unpadded_sha(packed, w, h, bpp)
                dfl = zlib.compress(packed, imgenc.L_LEVEL)
                meta = {"image": iid, "class": label, "size": "%dx%d" % (w, h), "ref": ref_sha,
                        "sub": "", "q": "", "match": ""}
                cases.append((base + "_D" + fname, imgenc.DEFLATE, fmt, w, h, 0, dfl, sha, meta))
                cases.append((base + "_R" + fname, imgenc.DEFLATE, fmt, w, h, 1, b"", sha, meta))
            q = imgenc.quality(imgenc.decoded_size(w, h, imgenc.RGB555))
            if imgenc.achromatic(img):
                streams = [("grey", q, "q"), ("4:2:0", q, "q")]
            else:
                j420 = len(encode(img, q, "4:2:0"))
                streams = [("4:4:4", q, "q"), ("4:2:2", q, "q"), ("4:2:0", q, "q"),
                           ("4:4:4", nearest_q(img, "4:4:4", j420), "s"),
                           ("4:2:2", nearest_q(img, "4:2:2", j420), "s")]
            for sub, qq, kind in streams:
                data = encode(img, qq, sub)
                with open(jpg, "wb") as f:
                    f.write(data)
                tag = {"4:4:4": "444", "4:2:2": "422", "4:2:0": "420", "grey": "G"}[sub]
                for fmt, fname, same in ((imgenc.RGB555, "555", 0), (imgenc.PAL8, "P8", 2)):
                    sha = sw_hash(tool, jpg, fmt, w, h, tmp, palfile)
                    name = "%s_J%s%s%d_%s" % (base, tag, kind, qq, fname)
                    meta = {"image": iid, "class": label, "size": "%dx%d" % (w, h), "ref": ref_sha,
                            "sub": sub, "q": qq, "match": kind, "len": len(data)}
                    # PAL8 decodes the identical stream of the RGB555 case before it (kind 2)
                    cases.append((name, imgenc.JPEG, fmt, w, h, same, b"" if same else data,
                                  sha, meta))
    for fn in os.listdir(tmp):
        os.remove(os.path.join(tmp, fn))
    os.rmdir(tmp)

    blob = io.BytesIO()
    blob.write(b"SWBENCH1" + struct.pack("<I", len(cases)))
    blob.write(bytes(v for c in PAL for v in c))
    for name, codec, fmt, w, h, raw, data, sha, _ in cases:
        assert len(name) <= NAMELEN, name
        blob.write(name.encode().ljust(NAMELEN, b" "))
        blob.write(struct.pack("<BBHHBBI", codec, fmt, w, h, raw, 0, len(data)))  # raw: kind
        blob.write(bytes.fromhex(sha))
        blob.write(data)
    dat = blob.getvalue()
    with open(os.path.join(out, "BENCH.DAT"), "wb") as f:
        f.write(dat)
    with open(os.path.join(out, "cases.tsv"), "w") as f:
        f.write("name\timage\tclass\tsize\tfmt\tcodec\tsub\tq\tmatch\tenc_bytes\tdec_bytes\t"
                "ref_sha16\tsha256\n")
        for name, codec, fmt, w, h, raw, data, sha, m in cases:
            dec = imgenc.decoded_size(w, h, fmt)
            cname = "raw" if raw == 1 else {imgenc.DEFLATE: "deflate", imgenc.JPEG: "jpeg"}[codec]
            enc = dec if raw == 1 else m.get("len", len(data))
            f.write("\t".join(str(v) for v in (
                name, m["image"], m["class"], m["size"],
                "rgb555" if fmt == imgenc.RGB555 else "pal8", cname, m["sub"], m["q"], m["match"],
                enc, dec, m["ref"], sha)) + "\n")
    print("cases %d; BENCH.DAT %d bytes sha256 %s" % (len(cases), len(dat),
                                                       hashlib.sha256(dat).hexdigest()))


if __name__ == "__main__":
    main()
