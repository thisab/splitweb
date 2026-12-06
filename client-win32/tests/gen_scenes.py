"""Local fixtures for the Win32 client (milestone 2.5c, phase A).

Usage: python3 gen_scenes.py OUTDIR

Writes into OUTDIR (flat, 8.3 names, for the test runner):
- synthetic scene streams S01.BIN ... (server-to-client, with preamble), built with the
  reference encoder (refclient/splitweb/protocol.py);
- the 2.5b workload streams for the 2, 4 and 8 MiB profiles (gen_workload.py, D-072);
- SPLITWEB.INI, whose [fixtures] section maps URLs to the streams;
- test scripts T*.TXT for the client's test mode (TS.TXT: scrolling by copy);
- PROBES.JSN: the expected pixels of every screenshot the scripts take, for
  check_shots.py.

Scenes are synthetic: they test drawing rules (rounding, borders, clipping, text pieces,
image formats and orientation, layers, scrolling, large coordinates) and are not pages.
Expected colors use only 0 and 255 components or static grays, so that they survive the
display's color depth. Every scene stream except the malformed one is checked with the
reference decoder: it must have no problems.
"""
import json
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "refclient"))
from splitweb import protocol as P  # noqa: E402
from splitweb.palette import standin_palette  # noqa: E402

VW, VH = 640, 400          # the viewport the scripts ask for
WHITE, BLACK = (255, 255, 255), (0, 0, 0)
RED, GREEN, BLUE = (255, 0, 0), (0, 255, 0), (0, 0, 255)
YELLOW, CYAN, MAGENTA = (255, 255, 0), (0, 255, 255), (255, 0, 255)
GRAY = (128, 128, 128)
PLACEHOLDER = (192, 192, 192)
FMT = {"pal8": 1, "rgb555": 2, "rgb888": 4}
PAL = standin_palette()


def px(v):
    return int(round(v * 64))


class Stream:
    def __init__(self, fmt="rgb555", features=(2, 3)):
        self.fmt = FMT[fmt]
        self.out = bytearray(P.server_preamble())
        tl = [P.encode_tlv(P.T_FEATURES, {"features": list(features)})] if features else []
        self.frame({"op": P.HELLO_ACK, "session_id": 1, "max_message": 65536, "ping_interval": 30,
                    "charset": 1, "pixel_format": self.fmt, "tlvs": tl})
        self.rev = 0
        self.fonts = {}
        self.next_image = 1

    def frame(self, m):
        self.out += P.encode_frame(m)

    def document(self, w, h, objects, bg=WHITE, title=b"scene", url=b"http://scene.invalid/"):
        self.rev += 1
        objs = [o for o in objects if o["op"] in (P.RECT, P.TEXT, P.DRAW_IMAGE, P.INTERACTIVE_REGION, P.LAYER)]
        for i, o in enumerate(objs):
            o.setdefault("object_id", i + 1)
            o.setdefault("parent_id", 0)
            o["paint_order"] = i
            o.setdefault("header_flags", 1 if o.get("clip") else 0)
            o.setdefault("clip", None)
        cost = sum(P.document_cost(o) for o in objs)
        self.frame({"op": P.BEGIN_DOCUMENT, "revision": self.rev, "width": px(w), "height": px(h),
                    "background": bg, "flags": 0, "cost": cost, "url": url, "title": title})
        for o in objects:
            self.frame(o)
        self.frame({"op": P.END_DOCUMENT, "revision": self.rev, "object_count": len(objs),
                    "build_ms": 0})

    def font(self, face, size, decoration=0):
        key = (face, size, decoration)
        if key in self.fonts:
            return self.fonts[key], []
        fid = len(self.fonts) + 1
        self.fonts[key] = fid
        return fid, [{"op": P.DEFINE_FONT, "font_id": fid, "face_id": face, "size": px(size),
                      "strike": 0, "decoration": decoration}]

    def image(self, w, h, pixel):
        """REGISTER_IMAGE and IMAGE_DATA frames; pixel(x, y) -> (r, g, b)."""
        iid = self.next_image
        self.next_image += 1
        bpp = {1: 8, 2: 16, 4: 24}[self.fmt]
        stride = (w * bpp + 31) // 32 * 4
        rows = []
        for y in range(h):
            row = bytearray()
            for x in range(w):
                r, g, b = pixel(x, y)
                if self.fmt == 1:
                    row.append(PAL.index((r, g, b)))
                elif self.fmt == 2:
                    row += struct.pack("<H", (r >> 3) << 10 | (g >> 3) << 5 | (b >> 3))
                else:
                    row += bytes((b, g, r))
            row += bytes(stride - len(row))
            rows.append(bytes(row))
        data = b"".join(rows)
        frames = [{"op": P.REGISTER_IMAGE, "image_id": iid, "width": w, "height": h,
                   "format": self.fmt, "data_size": len(data)}]
        for off in range(0, len(data), 32768):
            frames.append({"op": P.IMAGE_DATA, "image_id": iid, "offset": off,
                           "data": data[off:off + 32768]})
        return iid, frames


def rect(x, y, w, h, fill=None, borders=None, clip=None, parent=0):
    return {"op": P.RECT, "bounds": (px(x), px(y), px(w), px(h)), "flags": 1 if fill else 0,
            "fill": fill or BLACK, "borders": borders or [(0, 0, BLACK)] * 4,
            "clip": (px(clip[0]), px(clip[1]), px(clip[2]), px(clip[3])) if clip else None,
            "parent_id": parent}


def text(fid, x, base, s, adv, color=BLACK, clip=None, wide=False, parent=0):
    return {"op": P.TEXT, "font_id": fid, "color": color, "x": px(x), "baseline": px(base),
            "flags": 2 if wide else 0, "char_count": len(s), "text": s,
            "advances": [px(a) for a in adv],
            "clip": (px(clip[0]), px(clip[1]), px(clip[2]), px(clip[3])) if clip else None,
            "parent_id": parent}


def widths(s, size):
    """Plausible proportional advances (not a real font's): server positions."""
    out = []
    for c in s.decode("latin-1"):
        k = 0.28 if c in "iljtf.,;:'! " else 0.85 if c in "mwMW" else 0.65 if c.isupper() else 0.52
        out.append(round(k * size * 4) / 4)
    return out


def draw(iid, x, y, w, h, clip=None, parent=0):
    return {"op": P.DRAW_IMAGE, "image_id": iid, "dest": (px(x), px(y), px(w), px(h)),
            "clip": (px(clip[0]), px(clip[1]), px(clip[2]), px(clip[3])) if clip else None,
            "parent_id": parent}


def region(x, y, w, h, href, parent=0):
    return {"op": P.INTERACTIVE_REGION, "bounds": (px(x), px(y), px(w), px(h)), "kind": 1,
            "action": 1, "flags": 0, "target_node": 0, "href": href, "parent_id": parent}


def layer(oid, x, y, w, h, mode, sticky_top=0, limit_bottom=0):
    return {"op": P.LAYER, "object_id": oid, "bounds": (px(x), px(y), px(w), px(h)), "mode": mode,
            "sticky_top": px(sticky_top), "limit_bottom": px(limit_bottom)}


def quadrants(w, h):
    return lambda x, y: (RED if y < h // 2 else BLUE) if x < w // 2 else (GREEN if y < h // 2 else YELLOW)


# ------------------------------------------------------------------ probes

class Shots:
    """Expected pixels per screenshot, in viewport coordinates."""

    def __init__(self):
        self.shots = {}

    def add(self, name, probes):
        self.shots[name] = [p for p in probes if p is not None]


def P_px(x, y, color):
    if 0 <= x < VW and 0 <= y < VH:
        return {"kind": "px", "x": x, "y": y, "rgb": color}
    return None


def P_all(x0, y0, x1, y1, color):
    x0, y0, x1, y1 = max(0, x0), max(0, y0), min(VW, x1), min(VH, y1)
    if x0 < x1 and y0 < y1:
        return {"kind": "all", "box": [x0, y0, x1, y1], "rgb": color}
    return None


def P_ink(x0, y0, x1, y1, bg, minimum):
    return {"kind": "ink", "box": [x0, y0, x1, y1], "rgb": bg, "min": minimum}


# ------------------------------------------------------------------ scenes

def scene_rects(shots):
    s = Stream()
    bd = lambda t, r, b, l: [(px(t[0]), t[1], t[2]), (px(r[0]), r[1], r[2]), (px(b[0]), b[1], b[2]),
                             (px(l[0]), l[1], l[2])]
    objs = [
        rect(10.5, 10, 20.25, 20, RED),                          # columns 11..30
        rect(40, 10.49, 20, 19.9, GREEN),                        # rows 10..29
        rect(70, 10.5, 20, 20, BLUE),                            # rows 11..30
        rect(100, 10, 100, 60, YELLOW, bd((1, 1, RED), (2, 1, GREEN), (3, 2, BLUE), (4, 3, BLACK))),
        rect(220, 10, 40, 40, WHITE, bd((0.4, 1, MAGENTA), (0.4, 1, MAGENTA), (0.4, 1, MAGENTA),
                                        (0.4, 1, MAGENTA))),     # 0.4 px borders: 1 px
        rect(280, 10, 100, 60, CYAN, clip=(280, 10, 50, 30)),    # only the top-left quarter
        rect(400, 10, 0, 60, BLACK),                             # empty: nothing
        rect(400, 80, 200, 20, MAGENTA, bd((0, 0, BLACK), (0, 0, BLACK), (0, 0, BLACK), (0, 0, BLACK))),
        rect(20, 1150, 600, 30, BLUE),                           # near the bottom
        rect(600, 300, 190, 40, GREEN),                          # right edge: needs panning at 640
    ]
    s.document(800, 1200, objs, title=b"rects")
    sh = []
    for sy, sx, name in ((0, 0, "R0"), (800, 0, "R1"), (0, 160, "R2")):
        def at(x, y, c):
            return P_px(x - sx, y - sy, c)
        sh.append((name, sy, sx, [
            at(10, 15, WHITE), at(11, 15, RED), at(30, 15, RED), at(31, 15, WHITE),
            at(45, 9, WHITE), at(45, 10, GREEN), at(45, 29, GREEN), at(45, 30, WHITE),
            at(75, 10, WHITE), at(75, 11, BLUE), at(75, 30, BLUE), at(75, 31, WHITE),
            at(150, 10, RED), at(150, 11, YELLOW), at(199, 40, GREEN), at(198, 40, GREEN),
            at(197, 40, YELLOW), at(150, 69, BLUE), at(150, 67, BLUE), at(150, 66, YELLOW),
            at(100, 40, BLACK), at(103, 40, BLACK), at(104, 40, YELLOW),
            at(240, 10, MAGENTA), at(240, 11, WHITE), at(220, 30, MAGENTA), at(259, 30, MAGENTA),
            at(290, 20, CYAN), at(340, 20, WHITE), at(290, 50, WHITE), at(329, 39, CYAN),
            at(330, 39, WHITE), at(400, 30, WHITE), at(500, 90, MAGENTA),
            at(300, 1160, BLUE), at(700, 320, GREEN), at(650, 320, GREEN)]))
    for name, sy, sx, probes in sh:
        shots.add(name, probes)
    script = ["go http://scene.invalid/rects", "shot R0.BMP", "compare", "scroll 800", "shot R1.BMP",
              "compare", "scroll 0", "pan 160", "shot R2.BMP", "compare", "pan 0", "paint 5"]
    return s.out, script


def scene_text(shots):
    s = Stream()
    objs = []
    lines = [(1, 13, b"Arial 13: The quick brown fox jumps over the lazy dog 0123456789"),
             (2, 16, b"Arial bold 16: Sphinx of black quartz, judge my vow"),
             (3, 16, b"Arial italic 16: Pack my box with five dozen liquor jugs"),
             (5, 16, b"Times New Roman 16: How vexingly quick daft zebras jump"),
             (9, 16, b"Courier New 16: The five boxing wizards jump quickly"),
             (1, 24, b"Arial 24: Windows-1252 \xe9\xe8\xe7\xe0 \x80 \xa9 \xbd")]
    y = 30
    for face, size, s_ in lines:
        fid, f = s.font(face, size)
        objs += f + [text(fid, 10.25, y, s_, widths(s_, size))]
        y += size + 12
    fid, f = s.font(1, 16, decoration=1)
    objs += f + [text(fid, 10, y, b"Underlined 16", widths(b"Underlined 16", 16))]
    y += 30
    # a long run: three pieces of 256 characters and a remainder
    long_ = (b"abcdefghij" * 70)[:700]
    fid, f = s.font(9, 13)
    objs += f + [text(fid, 5, y, long_, [7.8] * 700)]   # past the viewport: culled pieces
    y += 24
    # clipped text: only the box 10..110 x (y-14)..(y+4) shows ink
    clip_y = y
    objs += [text(fid, 10, y, b"MMMMMMMMMMMMMMMMMMMMMMMMMMMMMM", [10] * 30, clip=(10, y - 14, 100, 18))]
    y += 30
    # WIDE run with a negative advance (overlap) and an origin left of the viewport
    objs += [text(fid, -20, y, b"ab<<overlap", [10, 10, -6, 10, 8, 8, 8, 8, 8, 8, 8], wide=True)]
    y += 30
    # text across a band boundary of the smallest profile and in the second screen
    for k in range(40):
        objs += [text(fid, 10, y + 18 * k, b"line %d of the second part" % k,
                      widths(b"line %d of the second part" % k, 13))]
    s.document(800, y + 18 * 40 + 40, objs, title=b"text")
    shots.add("T0", [P_ink(8, 15, 400, 36, WHITE, 40),
                     P_all(115, clip_y - 14, 400, clip_y + 5, WHITE),
                     P_ink(10, clip_y - 14, 110, clip_y + 4, WHITE, 30),
                     P_all(0, 0, 8, 25, WHITE)])
    script = ["go http://scene.invalid/text", "shot T0.BMP", "compare", "scroll 200", "shot T1.BMP",
              "compare", "scroll 0", "paint 5", "pan 160", "shot T2.BMP", "compare", "pan 0"]
    return s.out, script


def scene_images(shots, fmt, tag):
    s = Stream(fmt)
    q = quadrants(64, 48)
    iid, frames = s.image(64, 48, q)
    objs = frames + [
        draw(iid, 20, 20, 64, 48),                                   # 1:1
        draw(iid, 120, 20, 128, 96),                                 # stretched 2x
        draw(iid, 280, 20, 64, 48, clip=(280, 20, 32, 48)),          # left half only
        draw(iid, 20.5, 140.5, 64, 48),                              # rounded edges: 21, 141
        draw(iid, 380, 20, 32, 24),                                  # shrunk 1/2
        draw(iid, 600, 200, 64, 48),                                 # past the 640 viewport
    ]
    # a tall image, drawn 1:1 across the first screen
    iid2, frames2 = s.image(8, 600, lambda x, y: RED if y < 300 else BLUE)
    objs += frames2 + [draw(iid2, 500, 20, 8, 600)]
    s.document(800, 1000, objs, title=b"images " + fmt.encode())
    def quad(x, y, w, h, c=None):
        return [P_px(x + w // 4, y + h // 4, RED), P_px(x + 3 * w // 4, y + h // 4, GREEN),
                P_px(x + w // 4, y + 3 * h // 4, BLUE), P_px(x + 3 * w // 4, y + 3 * h // 4, YELLOW)]
    probes = quad(20, 20, 64, 48) + quad(120, 20, 128, 96) + quad(380, 20, 32, 24) + [
        P_px(280 + 16, 20 + 12, RED), P_px(280 + 16, 20 + 36, BLUE), P_px(280 + 48, 20 + 12, WHITE),
        P_px(19, 30, WHITE), P_px(20, 30, RED), P_px(83, 30, GREEN), P_px(84, 30, WHITE),
        P_px(21, 141, RED), P_px(20, 141, WHITE), P_px(21, 140, WHITE),
        P_px(84, 188, YELLOW), P_px(85, 188, WHITE),
        P_px(504, 100, RED), P_px(504, 380, BLUE)]
    shots.add("I" + tag + "0", probes)
    shots.add("I" + tag + "1", [P_px(504, 319 - 200, RED), P_px(504, 320 - 200, BLUE),
                                P_px(504, 619 - 200, BLUE), P_px(504, 620 - 200, WHITE)])
    script = [f"go http://scene.invalid/images-{fmt}", f"shot I{tag}0.BMP", "compare",
              "scroll 200", f"shot I{tag}1.BMP", "compare", "scroll 0", "paint 5"]
    return s.out, script


def scene_layers(shots):
    s = Stream()
    objs = []
    for k in range(30):                       # stripes every 100 px
        objs.append(rect(0, 100 * k, 800, 100, WHITE if k % 2 == 0 else (255, 255, 0)))
        objs.append(rect(600, 100 * k + 40, 20, 20, BLACK))
    objs.append(region(20, 60, 200, 20, b"http://scene.invalid/rects"))   # under the header
    objs.append(region(20, 120, 200, 20, b"http://scene.invalid/text"))
    objs.append(rect(20, 120, 200, 20, GREEN))
    # FIXED header 0..40, a link on its right half only
    objs.append(layer(1000, 0, 0, 800, 40, 1))
    objs.append(rect(0, 0, 800, 40, BLUE, parent=1000))
    objs.append(region(400, 5, 200, 30, b"http://scene.invalid/images-rgb555", parent=1000))
    # STICKY bar at 600..630, sticks at 40, contained until 1500
    objs.append(layer(1001, 0, 600, 800, 30, 2, sticky_top=40, limit_bottom=1500))
    objs.append(rect(0, 600, 800, 30, RED, parent=1001))
    s.document(800, 3000, objs, title=b"layers")

    def sticky_y(sy):
        shift = min(max(sy + 40 - 600, 0), max(0, 1500 - 630))
        return 600 - sy + shift

    for name, sy in (("L0", 0), ("L1", 1000), ("L2", 2000), ("L3", 1450)):
        sy_ = sticky_y(sy)
        # the sticky bar comes later in paint order: it covers the header
        hdr = lambda row: RED if sy_ <= row < sy_ + 30 else BLUE
        pr = [P_px(100, 0, hdr(0)), P_px(100, 39, hdr(39)), P_px(700, 39, hdr(39))]
        pr += [P_px(300, sy_, RED), P_px(300, sy_ + 29, RED)]
        if 0 <= sy_ + 30 < VH and sy_ + 30 >= 40:
            # under the bar: the document
            doc_y = sy_ + 30 + sy
            pr.append(P_px(300, sy_ + 30, WHITE if (doc_y // 100) % 2 == 0 else YELLOW))
        if sy == 0:
            pr += [P_px(100, 125, GREEN), P_px(610, 50, BLACK)]
        shots.add(name, pr)
    script = ["go http://scene.invalid/layers"]
    for name, sy in (("L0", 0), ("L1", 1000), ("L2", 2000), ("L3", 1450)):
        script += [f"scroll {sy}", f"shot {name}.BMP", "compare"]
    # every scroll repaints: walk the sticky range in odd steps, comparing
    script += ["scroll 500"] + ["scrollby 37", "compare"] * 8
    script += ["scroll 0", "paint 5", "scrolltime 20 40"]
    # hit tests: the header's link, the header's opaque left half, a document link
    script += ["scroll 0", "click 450 20", "go http://scene.invalid/layers", "click 100 20",
               "click 100 125"]
    return s.out, script


def scene_tall(shots):
    s = Stream()
    objs = [rect(0, y, 800, 50, c) for y, c in ((100, RED), (32700, GREEN), (32760, BLUE),
                                                 (40000, MAGENTA), (65600, CYAN), (99900, BLACK))]
    iid, frames = s.image(8, 40000, lambda x, y: RED if y < 20000 else BLUE)
    objs = frames + objs + [draw(iid, 300, 20000, 8, 40000), draw(iid, 400, 20000, 16, 80000)]
    s.document(800, 100000, objs, title=b"tall")
    pts = {"H0": 0, "H1": 32600, "H2": 39900, "H3": 65500, "H4": 99600}
    exp = {
        "H0": [P_px(100, 120, RED)],
        # image 1: rows 20000..59999, red above 40000; image 2: 2x, red above 60000
        "H1": [P_px(100, 125, GREEN), P_px(100, 175, BLUE), P_px(304, 125, RED), P_px(404, 125, RED)],
        "H2": [P_px(100, 125, MAGENTA), P_px(304, 99, RED), P_px(304, 100, BLUE),
               P_px(404, 50, RED)],
        "H3": [P_px(100, 125, CYAN), P_px(304, 50, WHITE), P_px(404, 50, BLUE)],
        "H4": [P_px(100, 325, BLACK), P_px(304, 50, WHITE), P_px(404, 50, BLUE),
               P_px(404, 399, BLUE)],
    }
    script = ["go http://scene.invalid/tall"]
    for n, sy in pts.items():
        shots.add(n, exp[n])
        script += [f"scroll {sy}", f"shot {n}.BMP", "compare"]
    return s.out, script


def scene_broken():
    """A document whose fourth object repeats an object id: a violation."""
    s = Stream()
    objs = [rect(10, 10, 100, 100, RED), rect(120, 10, 100, 100, GREEN), rect(230, 10, 100, 100, BLUE)]
    s.document(800, 600, objs, title=b"before")
    s.rev += 1
    s.frame({"op": P.BEGIN_DOCUMENT, "revision": s.rev, "width": px(800), "height": px(600),
             "background": WHITE, "flags": 0, "cost": 96, "url": b"http://scene.invalid/broken",
             "title": b"broken"})
    for i, o in enumerate([rect(10, 200, 50, 50, BLUE), rect(70, 200, 50, 50, BLUE),
                           rect(130, 200, 50, 50, BLUE)]):
        o.update(object_id=1 if i == 2 else i + 1, paint_order=i, header_flags=0, clip=None)
        s.frame(o)
    s.frame({"op": P.END_DOCUMENT, "revision": s.rev, "object_count": 3, "build_ms": 0})
    return s.out


def check_stream(path, fmt, expect_ok=True):
    r = subprocess.run([sys.executable, str(ROOT / "refclient" / "decode.py"), str(path),
                        "--direction", "s2c", "--preamble", "--max-message", "65536",
                        "--charset", "1", "--pixel-format", str(FMT[fmt]), "--palette", "256",
                        "--features", "2,3"], capture_output=True, text=True)
    if (r.returncode == 0) != expect_ok:
        print(r.stdout[-2000:])
        raise SystemExit(f"{path.name}: the reference decoder's verdict is not the expected one")


def main():
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    shots = Shots()
    fixtures = []      # (url, file)
    scripts = {}

    def add(url, name, data, fmt="rgb555", ok=True):
        (out / name).write_bytes(bytes(data))
        check_stream(out / name, fmt, ok)
        fixtures.append((url, name))

    d, sc_r = scene_rects(shots)
    add("http://scene.invalid/rects", "S01.BIN", d)
    d, sc_t = scene_text(shots)
    add("http://scene.invalid/text", "S02.BIN", d)
    sc_i = []
    for fmt, tag, name in (("rgb555", "A", "S03.BIN"), ("pal8", "B", "S04.BIN"), ("rgb888", "C", "S05.BIN")):
        d, sc = scene_images(shots, fmt, tag)
        add(f"http://scene.invalid/images-{fmt}", name, d, fmt)
        sc_i += sc
    d, sc_l = scene_layers(shots)
    add("http://scene.invalid/layers", "S06.BIN", d)
    d, sc_h = scene_tall(shots)
    add("http://scene.invalid/tall", "S07.BIN", d)
    add("http://scene.invalid/broken", "S08.BIN", scene_broken(), ok=False)

    # the 2.5b workloads (D-072), as the libsplitweb Makefile generates them
    gen = ROOT / "libsplitweb" / "tests" / "workloads" / "gen_workload.py"
    prof = {2: ["--format", "pal8", "--max-message", "16384", "--image-cache", "655360",
                "--document-budget", "314572"],
            4: ["--format", "rgb555", "--max-message", "65536", "--image-cache", "917504",
                "--document-budget", "367001"],
            8: ["--format", "rgb555", "--max-message", "65536", "--image-cache", "3145728",
                "--document-budget", "838860"]}
    for p, args in prof.items():
        for kind, seq in (("SITES", "wikipedia,hn,github,g1,discourse"),
                          ("REVIS", "g1,wikipedia,g1,discourse,github,hn,wikipedia")):
            name = f"{kind}{p}.BIN"
            subprocess.run([sys.executable, str(gen), "-o", str(out / name), "--sequence", seq] + args,
                           check=True)
            fixtures.append((f"http://workload.invalid/{kind.lower()}{p}", name))

    common = ["info", f"size {VW} {VH}", "mem start"]
    # T1 keeps a shadow of the window (D-083): its compares check the copy to
    # the window even where the display cannot be read back
    scripts["T1.TXT"] = (common + ["shadow"] + sc_r + sc_t + sc_i + sc_l + sc_h
                         + ["go http://scene.invalid/broken", "expect ok", "next", "expect fatal",
                            "shot B0.BMP", "mem scenes", "cycle 20 http://scene.invalid/images-rgb555",
                            "quit"])
    shots.add("B0", [P_px(50, 50, RED), P_px(150, 50, GREEN), P_px(250, 50, BLUE),
                     P_px(30, 220, WHITE)])
    for p in (2, 4, 8):
        sc = common[:]
        for kind, n in (("sites", 5), ("revis", 7)):
            sc += [f"go http://workload.invalid/{kind}{p}", "mem doc1", "paint 3", "scrolltime 10 300"]
            for k in range(2, n + 1):
                sc += ["next", f"mem doc{k}", "paint 3", "scrolltime 10 300", "scroll 0"]
            sc += ["compare", "mem end"]
        sc += ["shot W%d.BMP" % p, "cycle 3 http://workload.invalid/sites%d" % p, "quit"]
        scripts[f"T{p}.TXT"] = sc
    # TS: scrolling by copy (ScrollWindowEx) against full repaints, in small
    # and odd steps both ways, each step compared with an offscreen rendering
    walk = ["scrollby 7", "compare", "scrollby 133", "compare", "scrollby -41", "compare",
            "scrollby 1", "compare", "scrollby -1", "compare", "scrollby 399", "compare",
            "scrollby -398", "compare"]
    pans = ["pan 1", "compare", "pan 77", "compare", "pan 3", "compare", "pan 0", "compare"]
    # timing first, without the shadow, whose own scrolling would be counted
    ts = ["info", f"size {VW} {VH}", "mem start"]
    for mode in ("full", "copy", "full", "copy"):
        ts += [f"scrollmode {mode}", "go http://scene.invalid/layers", "scrolltime 40 13",
               "scrolltime 40 -13", "go http://workload.invalid/sites8", "scrolltime 40 20",
               "scrolltime 40 -20"]
    ts += ["scrollmode copy", "shadow"]
    for url, start in (("http://scene.invalid/text", 0), ("http://scene.invalid/rects", 0),
                       ("http://scene.invalid/tall", 39000), ("http://scene.invalid/layers", 0),
                       ("http://scene.invalid/layers", 480), ("http://scene.invalid/layers", 1380)):
        ts += [f"go {url}", f"scroll {start}", "compare"] + walk + pans
    ts += ["go http://scene.invalid/layers", "scroll 500"] + ["scrollby 13", "compare"] * 20
    ts += ["scroll 500"] + ["scrollby -11", "compare"] * 20
    ts += ["go http://workload.invalid/sites8"]
    for k in range(5):
        ts += ([] if k == 0 else ["next"]) + ["compare"] + walk + ["scrollby 2000", "compare"] + walk
    ts += ["mem end", "quit"]
    scripts["TS.TXT"] = ts
    # TA: the address bar's rules (D-078), typed and entered
    scripts["TA.TXT"] = [
        "info", f"size {VW} {VH}",
        "type   http://scene.invalid/rects  ", "status Done: local fixture", "expect ok",
        "type http://scene.invalid/r\\x81", "status does not define",
        "type http://scene.invalid/\\x9D", "status does not define",
        "type http://scene.invalid/a\\x09b", "status control character",
        "type http://scene.invalid/\\x7F", "status control character",
        "type http://scene.invalid/caf\\xE9", "status No local fixture for http://scene.invalid/caf\xe9",
        "typelen 2048", "status No local fixture for http://scene.invalid/aaa",
        "typelen 2049", "status too long: 2049 bytes",
        "typelen 4095", "status too long",
        "type http://scene.invalid/text", "status Done: local fixture",
        "quit"]
    for name, lines in scripts.items():
        (out / name).write_text("\r\n".join(lines) + "\r\n", encoding="cp1252")
    ini = ["[fixtures]"] + [f"f{i + 1}={u} {f}" for i, (u, f) in enumerate(fixtures)]
    (out / "SPLITWEB.INI").write_text("\r\n".join(ini) + "\r\n")
    (out / "PROBES.JSN").write_text(json.dumps(shots.shots, indent=1))
    print(f"{len(fixtures)} fixtures, {len(scripts)} scripts, {len(shots.shots)} probed shots in {out}")


if __name__ == "__main__":
    main()
