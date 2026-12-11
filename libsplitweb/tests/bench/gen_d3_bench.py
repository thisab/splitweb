#!/usr/bin/env python3
"""Generate D3BENCH.DAT for sw_d3_bench (D3 paired IJG 9f vs libjpeg-turbo 3.2.1 benchmark).

Usage:
    gen_d3_bench.py SW_JPEGDEC_IJG SW_JPEGDEC_TURBO CORPUSDIR OUT_DAT [OUT_TSV]

Selects 12 JPEG streams from the accepted g6 corpus (#02 photo-face, #23 greyscale):
  - Small (180x180, q85): 4:2:0, 4:2:2, 4:4:4, grey
  - Medium (360x360, q70): 4:2:0, 4:2:2, 4:4:4, grey
  - Large (640x480, q50): 4:2:0, 4:2:2, 4:4:4, grey
Plus 1 lossless DEFLATE control (02_360_def_pal8, 360x360 PAL8).

Computes exact expected SHA-256 hashes for BOTH IJG 9f and libjpeg-turbo 3.2.1 on:
  - RGB555 (all 12 JPEG streams)
  - PAL8 stand-in palette (all 12 JPEG streams)
  - PAL8 dynamic synthetic halftone palette (all 12 JPEG streams)
  - PAL8 DEFLATE lossless control (shared identical hash)
"""
import hashlib
import os
import struct
import sys
import tempfile
import zlib

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "jpeg_corpus"))
import study  # noqa: E402

imgenc = study.imgenc

STANDIN_PAL = [tuple(c) for c in study.PAL.tolist()]


def make_dyn_palette():
    """256-entry synthetic halftone palette distinct from stand-in (same as D2)."""
    ref_lo = [
        (0, 0, 0), (128, 0, 0), (0, 128, 0), (128, 128, 0), (0, 0, 128),
        (128, 0, 128), (0, 128, 128), (192, 192, 192), (192, 220, 192), (166, 202, 240),
    ]
    ref_hi = [
        (255, 251, 240), (160, 160, 164), (128, 128, 128), (255, 0, 0), (0, 255, 0),
        (255, 255, 0), (0, 0, 255), (255, 0, 255), (0, 255, 255), (255, 255, 255),
    ]
    pal = list(ref_lo)
    steps = (0, 48, 96, 152, 204, 255)
    for b in steps:
        for g in steps:
            for r in steps:
                pal.append((r, g, b))
    for i in range(1, 21):
        v = (i * 255) // 21
        pal.append((v, v, v))
    pal.extend(ref_hi)
    assert len(pal) == 256
    return pal


DYN_PAL = make_dyn_palette()

# (name, corpus_id, w, h, q, sub)
JPEG_SPECS = [
    ("s_180_420",  "02", 180, 180, 85, "4:2:0"),
    ("s_180_422",  "02", 180, 180, 85, "4:2:2"),
    ("s_180_444",  "02", 180, 180, 85, "4:4:4"),
    ("s_180_grey", "23", 180, 180, 85, "grey"),
    ("m_360_420",  "02", 360, 360, 70, "4:2:0"),
    ("m_360_422",  "02", 360, 360, 70, "4:2:2"),
    ("m_360_444",  "02", 360, 360, 70, "4:4:4"),
    ("m_360_grey", "23", 360, 360, 70, "grey"),
    ("l_640_420",  "02", 640, 480, 50, "4:2:0"),
    ("l_640_422",  "02", 640, 480, 50, "4:2:2"),
    ("l_640_444",  "02", 640, 480, 50, "4:4:4"),
    ("l_640_grey", "23", 640, 480, 50, "grey"),
]


_PREPARED = {}


def crop_of(corpus, man, cid, w, h):
    if cid not in _PREPARED:
        r = man[cid]
        with open(r["path"], "rb") as f:
            if hashlib.sha256(f.read()).hexdigest() != r["sha256"]:
                raise SystemExit("SHA-256 mismatch: " + cid)
        red, _mode = study.prepare(r["path"])
        _PREPARED[cid] = red
    im = _PREPARED[cid]
    iw, ih = im.size
    x0 = (iw - w) // 2
    y0 = (ih - h) // 2
    assert x0 >= 0 and y0 >= 0
    return im.crop((x0, y0, x0 + w, y0 + h))


def encode_jpg(im, q, sub):
    if sub == "grey":
        return imgenc.encode_jpeg(im.convert("L").convert("RGB"), q, grey=True)
    return imgenc.encode_jpeg(im, q, sub)


def sw_hash_bytes(tool, jpg_path, fmt_name, w, h, tmp, palfile=None):
    import subprocess
    outp = os.path.join(tmp, "out.bin")
    cmd = [tool, "-f", fmt_name, "-o", outp]
    if palfile:
        cmd += ["-p", palfile]
    cmd.append(jpg_path)
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise SystemExit(f"sw_jpegdec failed ({tool}): {r.stdout} {r.stderr}")
    with open(outp, "rb") as f:
        data = f.read()
    os.remove(outp)
    bpp = 2 if fmt_name == "rgb555" else 1
    assert len(data) == w * h * bpp
    return hashlib.sha256(data).digest()


def main():
    if len(sys.argv) not in (5, 6):
        sys.stderr.write(
            "usage: gen_d3_bench.py SW_JPEGDEC_IJG SW_JPEGDEC_TURBO CORPUSDIR OUT_DAT [OUT_TSV]\n"
        )
        return 2
    ijg_tool, turbo_tool, corpus, out_dat = sys.argv[1:5]
    out_tsv = sys.argv[5] if len(sys.argv) == 6 else None
    os.makedirs(os.path.dirname(os.path.abspath(out_dat)), exist_ok=True)

    man = {r["id"]: r for r in study.manifest(corpus)}
    tmp = tempfile.mkdtemp(prefix="d3bench-")
    standin_bytes = bytes(v for c in STANDIN_PAL for v in c)
    dyn_bytes = bytes(v for c in DYN_PAL for v in c)
    pal_standin_f = os.path.join(tmp, "standin.pal")
    pal_dyn_f = os.path.join(tmp, "dyn.pal")
    with open(pal_standin_f, "wb") as f:
        f.write(standin_bytes)
    with open(pal_dyn_f, "wb") as f:
        f.write(dyn_bytes)

    # Lossless DEFLATE control: 360x360 #02 packed to standin PAL8
    im_def = crop_of(corpus, man, "02", 360, 360)
    raw_pal = imgenc.pack(im_def, imgenc.PAL8, STANDIN_PAL)
    def_enc = zlib.compress(raw_pal, imgenc.L_LEVEL)
    stride = imgenc.stride(360, imgenc.PAL8)
    unpad = np.frombuffer(raw_pal, dtype=np.uint8).reshape(360, stride)[:, :360].tobytes()
    def_sha = hashlib.sha256(unpad).digest()

    buf = bytearray()
    buf += b"SWD3BN01"
    buf += standin_bytes
    buf += dyn_bytes
    # Lossless DEFLATE control header: w(2), h(2), enc_len(4), sha256(32), data
    buf += struct.pack("<HHI", 360, 360, len(def_enc)) + def_sha + def_enc

    buf += struct.pack("<I", len(JPEG_SPECS))
    tsv_rows = ["name\tw\th\tq\tsub\tenc_bytes\tijg_rgb555\tturbo_rgb555\tdiff_rgb555\tijg_pal8s\tturbo_pal8s\tdiff_pal8s"]

    for name, cid, w, h, q, sub in JPEG_SPECS:
        im = crop_of(corpus, man, cid, w, h)
        jpg = encode_jpg(im, q, sub)
        jp = os.path.join(tmp, name + ".jpg")
        with open(jp, "wb") as f:
            f.write(jpg)
        ijg_555 = sw_hash_bytes(ijg_tool, jp, "rgb555", w, h, tmp)
        tur_555 = sw_hash_bytes(turbo_tool, jp, "rgb555", w, h, tmp)
        ijg_p8s = sw_hash_bytes(ijg_tool, jp, "pal8", w, h, tmp, pal_standin_f)
        tur_p8s = sw_hash_bytes(turbo_tool, jp, "pal8", w, h, tmp, pal_standin_f)
        ijg_p8d = sw_hash_bytes(ijg_tool, jp, "pal8", w, h, tmp, pal_dyn_f)
        tur_p8d = sw_hash_bytes(turbo_tool, jp, "pal8", w, h, tmp, pal_dyn_f)
        os.remove(jp)

        nb = name.encode("ascii")[:15].ljust(16, b"\x00")
        buf += nb + struct.pack("<HHI", w, h, len(jpg))
        buf += ijg_555 + tur_555 + ijg_p8s + tur_p8s + ijg_p8d + tur_p8d + jpg

        d555 = int(ijg_555 != tur_555)
        dp8s = int(ijg_p8s != tur_p8s)
        tsv_rows.append(
            f"{name}\t{w}\t{h}\t{q}\t{sub}\t{len(jpg)}\t"
            f"{ijg_555.hex()[:12]}\t{tur_555.hex()[:12]}\t{d555}\t"
            f"{ijg_p8s.hex()[:12]}\t{tur_p8s.hex()[:12]}\t{dp8s}"
        )
        print(f"  {name:11s} {w}x{h} q={q} {sub:5s} enc={len(jpg):6d} diff(555/p8s)={d555}/{dp8s}")

    os.remove(pal_standin_f)
    os.remove(pal_dyn_f)
    os.rmdir(tmp)

    with open(out_dat, "wb") as f:
        f.write(buf)
    if out_tsv:
        with open(out_tsv, "w", encoding="ascii", newline="\n") as f:
            f.write("\n".join(tsv_rows) + "\n")
    print(f"wrote {out_dat} ({len(buf)} bytes), DEFLATE control {len(def_enc)} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
