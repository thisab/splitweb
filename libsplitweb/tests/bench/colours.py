#!/usr/bin/env python3
"""Count the distinct RGB555 colours of each JPEG case of BENCH.DAT.

Usage: colours.py SW_JPEGDEC BENCH.DAT OUT.tsv

The PAL8 conversion fills its 32768-entry table lazily during each decode: one
nearest-colour search over the palette per distinct RGB555 value met (sw_codec.c,
sw_pal8_nearest). The number of distinct RGB555 values of the decoded image is
therefore the number of searches a PAL8 decode of the same stream performs. It is
computed here on the host with the host build of the same decoder (sw_jpegdec, RGB555
output); analyze.py does not need it, but the report relates it to the PAL8 timings.
"""
import os
import struct
import subprocess
import sys
import tempfile

HDR = 68


def cases(path):
    with open(path, "rb") as f:
        d = f.read()
    if d[:8] != b"SWBENCH1":
        raise SystemExit("not a BENCH.DAT file")
    (n,) = struct.unpack_from("<I", d, 8)
    p = 12 + 768
    prev = None
    for _ in range(n):
        name = d[p:p + 24].decode("ascii").rstrip()
        codec, fmt = d[p + 24], d[p + 25]
        w, h, kind = struct.unpack_from("<HHH", d, p + 26)
        (size,) = struct.unpack_from("<I", d, p + 32)
        p += HDR
        if kind == 0:
            data = d[p:p + size]
            p += size
        else:
            data = prev
        prev = data if kind == 0 else prev
        yield name, codec, fmt, w, h, kind, data


def main():
    tool, dat, out = sys.argv[1], sys.argv[2], sys.argv[3]
    rows = []
    with tempfile.TemporaryDirectory() as tmp:
        src, dst = os.path.join(tmp, "s.jpg"), os.path.join(tmp, "o.bin")
        for name, codec, fmt, w, h, kind, data in cases(dat):
            if "_J" not in name or kind != 0:
                continue
            with open(src, "wb") as f:
                f.write(data)
            r = subprocess.run([tool, "-f", "rgb555", "-o", dst, src],
                               capture_output=True, text=True)
            if r.returncode != 0:
                raise SystemExit("sw_jpegdec failed on %s: %s" % (name, r.stdout + r.stderr))
            with open(dst, "rb") as f:
                px = f.read()
            assert len(px) == 2 * w * h
            distinct = len(set(struct.unpack("<%dH" % (w * h), px)))
            rows.append((name.rsplit("_", 1)[0], w * h, distinct))
    with open(out, "w") as f:
        f.write("stream\tpixels\tdistinct_rgb555\n")
        for r in rows:
            f.write("%s\t%d\t%d\n" % r)
    print("%d JPEG streams" % len(rows))


if __name__ == "__main__":
    main()
