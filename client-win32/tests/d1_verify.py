"""Host check of the decoded copies the Win32 client reported (D1, docs/d/D1-BASELINE.md).

Usage: python3 d1_verify.py RECDIR SPLITWEB.LOG SW_JPEGDEC [--jpeg-opts N]
       python3 d1_verify.py RECDIR --list SW_JPEGDEC [--jpeg-opts N]   (the expected lines, in the log's form)

RECDIR holds the recordings of tests/d1_proxy.py (connN.c2s, connN.s2c). The log holds
the client's "crc:" lines (script command "perf crc on"): for each decoded copy, the
CRC-32 of its rows top to bottom without padding. Session k of the log is the k-th
recorded connection that carries a client HELLO.

For each session the HELLO gives the palette; the server's stream gives each image's
REGISTER_IMAGE and data. The expected rows are computed independently of the client:
DEFLATE with zlib (refclient's bounded inflate), JPEG with SW_JPEGDEC
(libsplitweb/tests/sw_jpegdec, the same libsplitweb decoder built for the host, given the
session palette with -p). A line passes when the CRCs are equal.

What this shows: the client's decoded buffer equals the host decode of the same bytes
with the same palette (decoded-buffer correctness). It says nothing about what the
display shows: palette realization, GDI stretching and the display driver come after.
Exit status 1 if any line differs or cannot be checked.
"""
import subprocess
import sys
import tempfile
import zlib
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "refclient"))
from splitweb import protocol as P  # noqa: E402
from splitweb import images as IMG  # noqa: E402

FMT_NAME = {P.PAL8: "pal8", 2: "rgb555", 3: "rgb565", 4: "rgb888"}
CRC = re.compile(r"crc: session (\d+) image (\d+) (\d+)x(\d+) format (\d+) codec (\d+) crc ([0-9a-f]{8})")


def frames(data, direction):
    s = P.Session(direction, preamble=True, max_message=1 << 24, decode=False)
    _, fr, _ = P.decode_stream(data, s)
    return fr


def session_of(c2s, s2c):
    """(palette bytes or None, {image_id: (w, h, fmt, codec, dsize, data)})"""
    palette = None
    for f in frames(c2s, "c2s"):
        if f.op == P.HELLO and f.msg is not None:
            for e in f.msg["tlvs"]:
                if e["type"] == P.T_PALETTE:
                    v, _ = P.parse_tlv(P.T_PALETTE, e["raw"])
                    palette = b"".join(bytes(c) for c in v["colors"])
    if palette is None and not any(f.op == P.HELLO for f in frames(c2s, "c2s")):
        return None
    reg, data = {}, {}
    for f in frames(s2c, "s2c"):
        m = f.msg
        if m is None:
            continue
        if f.op == P.REGISTER_IMAGE:
            reg[m["image_id"]] = m
            data[m["image_id"]] = bytearray()
        elif f.op == P.IMAGE_DATA and m["image_id"] in data:
            data[m["image_id"]] += m["data"]
    return palette, {i: (reg[i], bytes(data[i])) for i in reg}


def rows_crc(decoded, w, h, fmt):
    bpp = P.PIXEL_FORMATS[fmt][1] // 8
    stride = P.image_stride(w, fmt)
    c = 0
    for y in range(h):
        c = zlib.crc32(decoded[y * stride:y * stride + w * bpp], c)
    return c


def expected(m, data, palette, jpegdec, tmp, jpeg_opts=0):
    w, h, fmt, codec = m["width"], m["height"], m["format"], m["codec"]
    if codec == IMG.DEFLATE:
        out, why = IMG.inflate_bounded(data, m["decoded_size"])
        if out is None:
            return None, f"inflate: {why}"
        return rows_crc(out, w, h, fmt), None
    if codec == IMG.JPEG:
        src, dst, pal = tmp / "in.jpg", tmp / "out.bin", tmp / "pal.bin"
        src.write_bytes(data)
        cmd = [jpegdec, "-f", FMT_NAME[fmt], "-o", str(dst)]
        if jpeg_opts:
            cmd += ["-j", str(jpeg_opts)]
        if fmt == P.PAL8:
            if palette is None or len(palette) != 768:
                return None, "the session palette does not have 256 entries (sw_jpegdec -p needs 256)"
            pal.write_bytes((palette or b"").ljust(768, b"\0")[:768])
            cmd += ["-p", str(pal)]
        r = subprocess.run(cmd + [str(src)], capture_output=True, text=True, timeout=60)
        if r.returncode != 0 or not dst.exists():
            return None, f"sw_jpegdec: {r.stdout.strip()} {r.stderr.strip()}"
        return zlib.crc32(dst.read_bytes()), None
    return None, f"codec {codec}"


def main():
    args = sys.argv[1:]
    jpeg_opts = 0
    if "--jpeg-opts" in args:
        idx = args.index("--jpeg-opts")
        jpeg_opts = int(args[idx + 1])
        del args[idx:idx + 2]
    rec, log, jpegdec = Path(args[0]), Path(args[1]), args[2]
    conns = sorted(rec.glob("conn*.c2s"), key=lambda p: int(p.stem[4:]))
    sessions = []
    for c in conns:
        s = session_of(c.read_bytes(), c.with_suffix(".s2c").read_bytes())
        if s is not None:
            sessions.append((c.stem, s))
    if str(log) == "--list":
        with tempfile.TemporaryDirectory() as td:
            for k, (name, (palette, imgs)) in enumerate(sessions, 1):
                for i, (m, data) in sorted(imgs.items()):
                    if m["codec"] in (IMG.DEFLATE, IMG.JPEG):
                        want, why = expected(m, data, palette, jpegdec, Path(td), jpeg_opts)
                        print(f"crc: session {k} image {i} {m['width']}x{m['height']} format {m['format']} "
                              f"codec {m['codec']} crc " + (f"{want:08x}" if want is not None else f"? ({why})"))
        return 0
    lines = [CRC.search(l) for l in log.read_text(errors="replace").splitlines()]
    lines = [m for m in lines if m]
    ok = bad = 0
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        cache = {}
        for m in lines:
            k, i, w, h, fmt, codec = (int(m.group(n)) for n in range(1, 7))
            got = int(m.group(7), 16)
            where = f"session {k} image {i} {w}x{h} codec {codec}"
            if not 1 <= k <= len(sessions):
                print(f"{where}: no recorded session {k}")
                bad += 1
                continue
            name, (palette, imgs) = sessions[k - 1]
            im = imgs.get(i)
            if im is None or (im[0]["width"], im[0]["height"], im[0]["format"], im[0]["codec"]) != (w, h, fmt, codec):
                print(f"{where}: not registered so in {name}")
                bad += 1
                continue
            key = (k, i)
            if key not in cache:
                cache[key] = expected(im[0], im[1], palette, jpegdec, tmp, jpeg_opts)
            want, why = cache[key]
            if want is None:
                print(f"{where}: cannot compute ({why})")
                bad += 1
            elif want != got:
                print(f"{where}: client {got:08x}, host {want:08x}: DIFFERENT")
                bad += 1
            else:
                ok += 1
    print(f"d1_verify: {len(sessions)} sessions recorded, {len(lines)} crc lines: {ok} equal, {bad} not")
    return 1 if bad or not lines else 0


if __name__ == "__main__":
    sys.exit(main())
