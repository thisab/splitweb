"""Generates the codec test fixtures (C2d, D-133) as a C source file, so the
test program stays self-contained.

DEFLATE fixtures: zlib streams (Python's zlib) of a deterministic pattern
that tests/test_codec.c recomputes, so no decoded data is embedded:
    byte x of row y = (7x + 13y + (x >> 3)) mod 256, then mod m if m != 0,
for the data bytes of each row (ceil(width * bpp / 8)), zero padding up to
the stride. Failure fixtures are built from valid streams by the edits named
in each case.

JPEG fixtures: the encoded files are committed in tests/jpeg/ (made once
with Pillow 13.0.0, libjpeg-turbo 6.2, by --write-jpeg DIR), so the fixed
inputs and their output hashes in test_codec.c do not depend on the Pillow
installed. Marker, id and entropy variants are byte edits of those files.
Pillow, when present, only adds its decoding of each file as the accuracy
reference; without it the references are left out (noted on stderr).

Usage: python3 libsplitweb/tests/gen_codec_data.py OUT.c
       python3 libsplitweb/tests/gen_codec_data.py --write-jpeg DIR
"""
import hashlib
import io
import os
import sys
import zlib

try:
    from PIL import Image
except ImportError:                     # the references are optional
    Image = None

JPEG_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "jpeg")

BPP = {"PAL8": 8, "RGB555": 16, "RGB565": 16, "RGB888": 24, "MASK1": 1, "MASK2": 2}
FMT = {"PAL8": 1, "RGB555": 2, "RGB565": 3, "RGB888": 4, "MASK1": 8, "MASK2": 9}


def stride(w, fmt):
    return (w * BPP[fmt] + 31) // 32 * 4


def pattern(w, h, fmt, m=0):
    st = stride(w, fmt)
    data_bytes = (w * BPP[fmt] + 7) // 8
    out = bytearray()
    for y in range(h):
        row = bytearray(st)
        for x in range(data_bytes):
            v = (7 * x + 13 * y + (x >> 3)) & 0xFF
            row[x] = v % m if m else v
        out += row
    return bytes(out)


def z(data, level=6):
    return zlib.compress(data, level)


# (name, width, height, format, modulus, stream, status, reason)
# status/reason: the SW_DEC_* and SW_DR_* names expected.
def cases():
    out = []
    for name, w, h, fmt, m, lvl in [
        ("rgb555_1x1", 1, 1, "RGB555", 0, 6),
        ("rgb888_7x3", 7, 3, "RGB888", 0, 6),
        ("pal8_13x5", 13, 5, "PAL8", 16, 9),
        ("rgb565_100x50", 100, 50, "RGB565", 0, 1),
        ("mask1_33x4", 33, 4, "MASK1", 0, 9),
        ("mask2_5x2", 5, 2, "MASK2", 0, 6),
        ("rgb888_wide_22000x2", 22000, 2, "RGB888", 0, 9),   # rows over 64 KiB
        ("pal8_stored_40x40", 40, 40, "PAL8", 16, 0),        # stored blocks
        ("rgb555_400x300", 400, 300, "RGB555", 0, 6),        # several windows
    ]:
        out.append((name, w, h, fmt, m, z(pattern(w, h, fmt, m), lvl), "OK", "NONE"))
    base = pattern(4, 4, "RGB888")          # 48 bytes
    good = z(base)
    bad_adler = good[:-1] + bytes([good[-1] ^ 1])
    out.append(("adler", 4, 4, "RGB888", 0, bad_adler, "FAILED", "ADLER"))
    out.append(("overrun_1", 4, 4, "RGB888", 0, z(base + b"\0"), "FAILED", "OVERRUN"))
    out.append(("overrun_big", 4, 4, "RGB888", 0, z(bytes(1 << 20)), "FAILED", "OVERRUN"))
    out.append(("short", 4, 4, "RGB888", 0, z(base[:-4]), "FAILED", "SHORT"))
    out.append(("trailing", 4, 4, "RGB888", 0, good + b"\0", "FAILED", "TRAILING"))
    out.append(("truncated", 4, 4, "RGB888", 0, good[:-6], "FAILED", "TRUNCATED"))
    out.append(("truncated_hdr", 4, 4, "RGB888", 0, good[:2], "FAILED", "TRUNCATED"))
    # a block of type 3 (reserved) right after the header
    out.append(("invalid_btype", 4, 4, "RGB888", 0, good[:2] + b"\x07\x00\x00\x00\x00",
                "FAILED", "INVALID"))
    # FDICT set (walker-refused; the adapter must still fail, not crash)
    cmf = 0x78
    flg = 0x20
    flg += (31 - (cmf * 256 + flg) % 31) % 31
    out.append(("fdict", 4, 4, "RGB888", 0, bytes([cmf, flg]) + b"\0\0\0\0" + good[2:],
                "FAILED", "INVALID"))
    # found by the differential: the probe call finishes a pending match (one
    # byte past decoded_size) and then meets an invalid distance code; the
    # error wins, as in the reference
    out.append(("error_after_probe_byte", 3, 2, "RGB555", 0,
                bytes.fromhex("78dafbcbfc42feb23503c33518003d100652140000000204"),
                "FAILED", "INVALID"))
    # PAL8 index check (D-133, I1): index 16 with a 16-entry palette
    p = bytearray(pattern(13, 5, "PAL8", 16))
    p[2 * 16 + 5] = 16
    out.append(("pal8_bad_index", 13, 5, "PAL8", 16, z(bytes(p)), "OK", "NONE"))
    return out


# ------------------------------------------------------------------ JPEG
# Pillow (libjpeg-turbo) encodes baseline JPEGs of a synthetic image; its own
# decode is the reference of PROTOCOL.md 4.6.4 for the tolerance checks.

def picture(w, h, mode):
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            r = x * 255 // max(w - 1, 1)
            g = y * 255 // max(h - 1, 1)
            b = ((x * y) ^ ((x + y) * 7)) & 0xFF
            if (x // 8 + y // 8) % 5 == 0:      # hard edges
                r, g, b = 255 - r, b, g
            px[x, y] = (r, g, b)
    return im.convert("L") if mode == "L" else im


def jpeg(w, h, mode="RGB", sub=2, q=75, progressive=False):
    out = io.BytesIO()
    picture(w, h, mode).save(out, "JPEG", quality=q, subsampling=sub, optimize=False,
                             progressive=progressive)
    return out.getvalue()


def reference_rgb(data):
    return Image.open(io.BytesIO(data)).convert("RGB").tobytes()


def segments(data):
    """(marker, start, end) of each segment before SOS, and the SOS index."""
    i, out = 2, []
    while True:
        m = data[i + 1]
        ln = data[i + 2] << 8 | data[i + 3]
        out.append((m, i, i + 2 + ln))
        if m == 0xDA:
            return out
        i += 2 + ln


def patch_ids(data, ids):
    b = bytearray(data)
    for m, a, e in segments(data):
        if m == 0xC0:
            for k in range(3):
                b[a + 10 + 3 * k] = ids[k]
        if m == 0xDA:
            for k in range(3):
                b[a + 5 + 2 * k] = ids[k]
    return bytes(b)


def subsampled(data):
    """1 when the chroma of a baseline frame is subsampled (upsampled on decoding)."""
    for m, a, e in segments(data):
        if m in (0xC0, 0xC2) and data[a + 9] == 3:
            return int(data[a + 11] != 0x11)
    return 0


def entropy_span(data):
    m, a, e = segments(data)[-1]
    return e, len(data) - 2              # first entropy byte, the EOI


# (name, width, height, jpeg bytes, reference index or -1, status, reason)
# reason ANY: any JPEG failure reason. Formats: every session format.
# (file name, width, height, mode, subsampling, quality, progressive)
JPEG_FILES = [
        ("j420_q75_33x17", 33, 17, "RGB", 2, 75),
        ("j422_q75_33x17", 33, 17, "RGB", 1, 75),
        ("j444_q75_33x17", 33, 17, "RGB", 0, 75),
        ("jgrey_q75_33x17", 33, 17, "L", 0, 75),
        ("j420_q15_64x48", 64, 48, "RGB", 2, 15),
        ("j420_q50_64x48", 64, 48, "RGB", 2, 50),
        ("j420_q85_64x48", 64, 48, "RGB", 2, 85),
        ("j420_1x9", 1, 9, "RGB", 2, 75),
        ("j420_7x5", 7, 5, "RGB", 2, 75),
        ("j420_8x8", 8, 8, "RGB", 2, 75),
        ("j420_9x3", 9, 3, "RGB", 2, 75),
        ("j422_1x1", 1, 1, "RGB", 1, 75),
]
WIDEST = ("j420_4096x8", 4096, 8, "RGB", 2, 50)     # the widest JPEG (4.4)
PROGRESSIVE = ("progressive_33x17", 33, 17, "RGB", 2, 75)


def write_jpeg(d):
    os.makedirs(d, exist_ok=True)
    for name, w, h, mode, sub, q in JPEG_FILES + [WIDEST]:
        with open(os.path.join(d, name + ".jpg"), "wb") as f:
            f.write(jpeg(w, h, mode, sub, q))
    name, w, h, mode, sub, q = PROGRESSIVE
    with open(os.path.join(d, name + ".jpg"), "wb") as f:
        f.write(jpeg(w, h, mode, sub, q, True))


def jpeg_file(name):
    with open(os.path.join(JPEG_DIR, name + ".jpg"), "rb") as f:
        return f.read()


def jpeg_cases():
    out, refs = [], []

    def ref(data):
        if Image is None:
            return -1
        refs.append(reference_rgb(data))
        return len(refs) - 1

    for name, w, h, mode, sub, q in JPEG_FILES:
        d = jpeg_file(name)
        out.append((name, w, h, d, ref(d), "OK", "NONE"))
    out.append((WIDEST[0], 4096, 8, jpeg_file(WIDEST[0]), -1, "OK", "NONE"))

    base = jpeg_file("j420_q75_33x17")
    r0 = out[0][4]                                 # its reference
    # rule 2 of 4.6.1: no marker or component id changes the colour
    jf = bytearray(base)
    a = segments(base)[0][1]                       # APP0 JFIF
    assert base[a + 4:a + 9] == b"JFIF\0"
    jf[a + 9], jf[a + 10] = 9, 99
    out.append(("jfif_version_9_99", 33, 17, bytes(jf), r0, "OK", "NONE"))
    out.append(("ids_R_G_B", 33, 17, patch_ids(base, b"RGB"), r0, "OK", "NONE"))
    out.append(("ids_1_34_35", 33, 17, patch_ids(base, bytes([1, 0x22, 0x23])), r0, "OK", "NONE"))
    adobe = b"\xff\xee\x00\x0eAdobe\x00\x64\x00\x00\x00\x00\x00"   # transform 0
    out.append(("adobe_transform_0", 33, 17, base[:2] + adobe + base[2:], r0, "OK", "NONE"))
    out.append(("com_and_app15", 33, 17,
                base[:2] + b"\xff\xfe\x00\x05hi!" + b"\xff\xef\x00\x04\x01\x02" + base[2:],
                r0, "OK", "NONE"))
    # data failures (the walker would accept these: entropy data only)
    s0, s1 = entropy_span(base)
    bad = bytearray(base)
    for i in range(s0, s1 - 1, 2):
        bad[i], bad[i + 1] = 0xFF, 0x00
    out.append(("huffman_all_ones", 33, 17, bytes(bad), -1, "FAILED", "ANY"))
    out.append(("entropy_cut", 33, 17, base[:s0 + (s1 - s0) // 3] + base[-2:], -1, "FAILED", "ANY"))
    out.append(("extraneous_before_eoi", 33, 17, base[:-2] + bytes(40) + base[-2:], -1,
                "FAILED", "ANY"))
    # beyond the walker: no EOI, a progressive frame
    out.append(("no_eoi", 33, 17, base[:-40], -1, "FAILED", "ANY"))
    out.append(("progressive", 33, 17, jpeg_file(PROGRESSIVE[0]), -1,
                "FAILED", "GEOMETRY"))
    extended = bytearray(base)
    sof = next(a for marker, a, _ in segments(base) if marker == 0xC0)
    extended[sof + 1], extended[sof + 4] = 0xC1, 12
    out.append(("12bit_extended", 33, 17, bytes(extended), -1, "FAILED", "GEOMETRY"))
    grey = jpeg_file("jgrey_q75_33x17")
    lossless = bytearray(grey)
    sof = next(a for marker, a, _ in segments(grey) if marker == 0xC0)
    _, _, scan = segments(grey)[-1]
    lossless[sof + 1], lossless[scan - 3:scan] = 0xC3, b"\x01\x00\x00"
    out.append(("lossless_sof3", 33, 17, bytes(lossless), -1, "FAILED", "HEADER"))
    return out, refs


SHA_LENGTHS = [0, 1, 3, 55, 56, 57, 63, 64, 65, 111, 112, 119, 120, 127, 128, 129, 1000, 4096]


def arr(name, data):
    rows = [", ".join("0x%02x" % b for b in data[i:i + 16]) for i in range(0, len(data), 16)]
    return "static const unsigned char %s[] = {\n    %s\n};\n" % (name, ",\n    ".join(rows) or "0")


def main():
    if sys.argv[1] == "--write-jpeg":
        write_jpeg(sys.argv[2])
        return
    out = ["/* Generated by gen_codec_data.py. Do not edit. */", '#include "codec_data.h"', ""]
    entries = []
    for i, (name, w, h, fmt, m, stream, st, rs) in enumerate(cases()):
        out.append(arr("cd_%d" % i, stream))
        entries.append('    { "%s", %d, %d, %d, %d, cd_%d, %dUL, SW_DEC_%s, SW_DR_%s }'
                       % (name, w, h, FMT[fmt], m, i, len(stream), st, rs))
    out.append("const codec_case codec_cases[] = {\n%s\n};" % ",\n".join(entries))
    out.append("const unsigned codec_ncases = %d;" % len(entries))
    # SHA-256 (test tools, D-133 I4): block-boundary lengths of the bytes
    # (31i + 7) mod 256, with digests from Python's hashlib.
    sha = []
    for n in SHA_LENGTHS:
        msg = bytes((31 * i + 7) & 0xFF for i in range(n))
        sha.append('    { %dUL, "%s" }' % (n, hashlib.sha256(msg).hexdigest()))
    out.append("const sha_case sha_cases[] = {\n%s\n};" % ",\n".join(sha))
    out.append("const unsigned sha_ncases = %d;" % len(sha))
    jc, refs = jpeg_cases()
    for i, r in enumerate(refs):
        out.append(arr("jr_%d" % i, r))
    if not refs:
        sys.stderr.write("gen_codec_data: Pillow not found; JPEG accuracy references left out\n")
    out.append("const unsigned char *const jpeg_refs[] = { %s };"
               % (", ".join("jr_%d" % i for i in range(len(refs))) or "0"))
    entries = []
    for i, (name, w, h, data, ri, st, rs) in enumerate(jc):
        out.append(arr("jd_%d" % i, data))
        reason = {"ANY": "-1", "HEADER": "-2"}.get(rs, "SW_DR_" + rs)
        entries.append('    { "%s", %d, %d, jd_%d, %dUL, %d, %d, SW_DEC_%s, %s }'
                       % (name, w, h, i, len(data), ri, subsampled(data), st,
                          reason))
    out.append("const jpeg_case jpeg_cases[] = {\n%s\n};" % ",\n".join(entries))
    out.append("const unsigned jpeg_ncases = %d;" % len(entries))
    with open(sys.argv[1], "w", encoding="ascii") as f:
        f.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
