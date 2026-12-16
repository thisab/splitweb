"""Local fixtures for the Win32 client (milestone 2.5c, phase A; protocol 0.4 since C2f).

Usage: python3 gen_scenes.py OUTDIR

Writes into OUTDIR (flat, 8.3 names, for the test runner):
- synthetic scene streams S01.BIN ... (server-to-client, with preamble), built with the
  reference encoder (refclient/splitweb/protocol.py), and S09.BIN, a synthetic web page
  (header, navigation, headings, paragraphs, pictures, sidebar, footer) for visual and
  usability checks, with advances from fonts metric-compatible with Arial and Times New
  Roman (Liberation, where installed; SW_FONT_DIR to point elsewhere), S10.BIN, coverage
  masks (features 9 and 10, D-117), and S11.BIN, the image codecs and placeholders of
  protocol 0.4 (DEFLATE images and masks, JPEG, IMAGE_PLACEHOLDER, an image never sent);
- the workload streams for the 2, 4 and 8 MiB profiles (libsplitweb/tests/workloads, D-072);
- SPLITWEB.INI, whose [fixtures] section maps URLs to the streams;
- test scripts T*.TXT for the client's test mode (TS.TXT: scrolling by copy);
- PROBES.JSN: the expected pixels of every screenshot the scripts take, for
  check_shots.py.

Scene functions take an optional stream object `s` with the methods of Stream
(document, font, image). The synthetic server (tools/synthetic) and gen_net.py use these
scenes at protocol 0.4 (C2g g3, g4).

Scenes are synthetic: they test drawing rules (rounding, borders, clipping, text pieces,
image formats and orientation, layers, scrolling, large coordinates); only S09 imitates a page.
Expected colors use only 0 and 255 components or static grays, so that they survive the
display's color depth. Every scene stream except the malformed one is checked with the
reference decoder: it must have no problems.
"""
import json
import os
import struct
import subprocess
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "refclient"))
from splitweb import protocol as P  # noqa: E402
from splitweb import images as IMG  # noqa: E402
from splitweb.palette import standin_palette  # noqa: E402

VW, VH = 640, 400          # the viewport the scripts ask for
WHITE, BLACK = (255, 255, 255), (0, 0, 0)
RED, GREEN, BLUE = (255, 0, 0), (0, 255, 0), (0, 0, 255)
YELLOW, CYAN, MAGENTA = (255, 255, 0), (0, 255, 255), (255, 0, 255)
GRAY = (128, 128, 128)
PLACEHOLDER = (192, 192, 192)
FMT = {"pal8": 1, "rgb555": 2, "rgb565": 3, "rgb888": 4}
PAL = standin_palette()


def px(v):
    return int(round(v * 64))


class Stream:
    def __init__(self, fmt="rgb555", features=(2, 3)):
        self.fmt = FMT[fmt]
        self.out = bytearray(P.server_preamble())          # the current version (0.4)
        tl = [P.encode_tlv(P.T_FEATURES, {"features": list(features)})] if features else []
        self.frame({"op": P.HELLO_ACK, "session_id": 1, "max_message": 65536, "ping_interval": 30,
                    "charset": 1, "pixel_format": self.fmt, "tlvs": tl})
        self.rev = 0
        self.fonts = {}
        self.next_image = 1

    def frame(self, m):
        self.out += P.encode_frame(m)

    def document(self, w, h, objects, url, bg=WHITE, title=b"scene"):
        self.rev += 1
        objs = [o for o in objects if o["op"] in (P.RECT, P.TEXT, P.DRAW_IMAGE, P.INTERACTIVE_REGION, P.LAYER,
                                                  P.DRAW_MASK, P.IMAGE_PLACEHOLDER)]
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

    def register(self, w, h, fmt, codec, decoded, encoded):
        """REGISTER_IMAGE and the IMAGE_DATA frames of encoded bytes."""
        iid = self.next_image
        self.next_image += 1
        frames = [{"op": P.REGISTER_IMAGE, "image_id": iid, "width": w, "height": h, "format": fmt,
                   "codec": codec, "decoded_size": decoded, "encoded_size": len(encoded)}]
        for off in range(0, len(encoded), 32768):
            frames.append({"op": P.IMAGE_DATA, "image_id": iid, "offset": off,
                           "data": bytes(encoded[off:off + 32768])})
        return iid, frames

    def image(self, w, h, pixel, codec=IMG.RAW):
        """REGISTER_IMAGE and IMAGE_DATA frames; pixel(x, y) -> (r, g, b); RAW or DEFLATE."""
        bpp = {1: 8, 2: 16, 3: 16, 4: 24}[self.fmt]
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
                elif self.fmt == 3:
                    row += struct.pack("<H", (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3))
                else:
                    row += bytes((b, g, r))
            row += bytes(stride - len(row))
            rows.append(bytes(row))
        data = b"".join(rows)
        return self.register(w, h, self.fmt, codec, len(data),
                             zlib.compress(data, 9) if codec == IMG.DEFLATE else data)

    def jpeg(self, w, h, data):
        """A JPEG image, decoded by the client to the session's format."""
        return self.register(w, h, self.fmt, IMG.JPEG, P.image_stride(w, self.fmt) * h, data)

    def mask(self, fmt, w, h, value, codec=IMG.RAW):
        """REGISTER_IMAGE and IMAGE_DATA of a coverage mask (fmt P.MASK1 or P.MASK2);
        value(x, y) -> 0..1 or 0..3. Rows go top first on the wire (9.9.1)."""
        stride = P.image_stride(w, fmt)
        data = bytearray(stride * h)
        for y in range(h):
            for x in range(w):
                v = value(x, y)
                if fmt == P.MASK1:
                    data[y * stride + x // 8] |= v << (7 - x % 8)
                else:
                    data[y * stride + x // 4] |= v << (6 - 2 * (x % 4))
        return self.register(w, h, fmt, codec, len(data),
                             zlib.compress(bytes(data), 9) if codec == IMG.DEFLATE else bytes(data))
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


def mdraw(iid, x, y, w, h, color, clip=None, parent=0):
    return {"op": P.DRAW_MASK, "image_id": iid, "color": color, "dest": (px(x), px(y), px(w), px(h)),
            "clip": (px(clip[0]), px(clip[1]), px(clip[2]), px(clip[3])) if clip else None,
            "parent_id": parent}


def placeholder(x, y, w, h, reason, clip=None, parent=0):
    return {"op": P.IMAGE_PLACEHOLDER, "dest": (px(x), px(y), px(w), px(h)), "reason": reason,
            "clip": (px(clip[0]), px(clip[1]), px(clip[2]), px(clip[3])) if clip else None,
            "parent_id": parent}


def region(x, y, w, h, href, parent=0):
    return {"op": P.INTERACTIVE_REGION, "bounds": (px(x), px(y), px(w), px(h)), "kind": 1,
            "action": 1, "flags": 0, "target_node": 0, "text": href, "parent_id": parent}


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

def scene_rects(shots, s=None):
    s = s or Stream()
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
    s.document(800, 1200, objs, title=b"rects", url=b"http://scene.invalid/rects")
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


def scene_text(shots, s=None):
    s = s or Stream()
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
    s.document(800, y + 18 * 40 + 40, objs, title=b"text", url=b"http://scene.invalid/text")
    shots.add("T0", [P_ink(8, 15, 400, 36, WHITE, 40),
                     P_all(115, clip_y - 14, 400, clip_y + 5, WHITE),
                     P_ink(10, clip_y - 14, 110, clip_y + 4, WHITE, 30),
                     P_all(0, 0, 8, 25, WHITE)])
    script = ["go http://scene.invalid/text", "shot T0.BMP", "compare", "scroll 200", "shot T1.BMP",
              "compare", "scroll 0", "paint 5", "pan 160", "shot T2.BMP", "compare", "pan 0"]
    return s.out, script


def scene_images(shots, fmt, tag, s=None):
    s = s or Stream(fmt)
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
    s.document(800, 1000, objs, title=b"images " + fmt.encode(),
               url=b"http://scene.invalid/images-" + fmt.encode())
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


def scene_layers(shots, s=None):
    s = s or Stream()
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
    s.document(800, 3000, objs, title=b"layers", url=b"http://scene.invalid/layers")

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


def scene_tall(shots, s=None):
    s = s or Stream()
    objs = [rect(0, y, 800, 50, c) for y, c in ((100, RED), (32700, GREEN), (32760, BLUE),
                                                 (40000, MAGENTA), (65600, CYAN), (99900, BLACK))]
    iid, frames = s.image(8, 40000, lambda x, y: RED if y < 20000 else BLUE)
    objs = frames + objs + [draw(iid, 300, 20000, 8, 40000), draw(iid, 400, 20000, 16, 80000)]
    s.document(800, 100000, objs, title=b"tall", url=b"http://scene.invalid/tall")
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


# ------------------------------------------------------------------ the page

# Advances for the page scene come from fonts metric-compatible with the
# client's faces (Liberation Sans and Serif: Arial and Times New Roman widths),
# read from their hmtx and cmap tables; without them, widths() above. Neither
# is a measurement of the Windows fonts (milestone 2.5d).
FONT_DIR = Path(os.environ.get("SW_FONT_DIR", "/usr/share/fonts/truetype/liberation"))
TTF = {1: "LiberationSans-Regular.ttf", 2: "LiberationSans-Bold.ttf", 3: "LiberationSans-Italic.ttf",
       5: "LiberationSerif-Regular.ttf", 6: "LiberationSerif-Bold.ttf", 7: "LiberationSerif-Italic.ttf"}
_metrics = {}


def ttf_metrics(face):
    """(units per em, {code point: advance in font units}) or None."""
    if face in _metrics:
        return _metrics[face]
    path = FONT_DIR / TTF.get(face, "")
    m = None
    if face in TTF and path.exists():
        d = path.read_bytes()
        n = struct.unpack_from(">H", d, 4)[0]
        tab = {d[12 + 16 * i:16 + 16 * i].decode("latin-1"): struct.unpack_from(">I", d, 20 + 16 * i)[0]
               for i in range(n)}
        upm = struct.unpack_from(">H", d, tab["head"] + 18)[0]
        nhm = struct.unpack_from(">H", d, tab["hhea"] + 34)[0]
        hm = [struct.unpack_from(">H", d, tab["hmtx"] + 4 * i)[0] for i in range(nhm)]
        c = tab["cmap"]
        cmap = {}
        for i in range(struct.unpack_from(">H", d, c + 2)[0]):
            plat, enc, off = struct.unpack_from(">HHI", d, c + 4 + 8 * i)
            if (plat, enc) != (3, 1) or struct.unpack_from(">H", d, c + off)[0] != 4:
                continue
            t = c + off
            seg = struct.unpack_from(">H", d, t + 6)[0] // 2
            ends, starts = t + 14, t + 16 + 2 * seg
            deltas, ranges = starts + 2 * seg, starts + 4 * seg
            for k in range(seg):
                e, st = struct.unpack_from(">H", d, ends + 2 * k)[0], struct.unpack_from(">H", d, starts + 2 * k)[0]
                de, ro = struct.unpack_from(">h", d, deltas + 2 * k)[0], struct.unpack_from(">H", d, ranges + 2 * k)[0]
                for cp in range(st, min(e, 0x2122) + 1):
                    if ro == 0:
                        g = (cp + de) & 0xFFFF
                    else:
                        g = struct.unpack_from(">H", d, ranges + 2 * k + ro + 2 * (cp - st))[0]
                        g = (g + de) & 0xFFFF if g else 0
                    cmap[cp] = hm[min(g, nhm - 1)]
            break
        m = (upm, cmap)
    _metrics[face] = m
    return m


def advances(face, size, s):
    m = ttf_metrics(face)
    if not m:
        return widths(s, size)
    upm, cmap = m
    return [round(cmap.get(ord(ch), upm // 2) * size / upm * 4) / 4 for ch in s.decode("cp1252")]


def wrap(face, size, s, width):
    """Lines of s (windows-1252 bytes) that fit width, broken at spaces."""
    lines, cur = [], b""
    for w in s.split(b" "):
        cand = cur + b" " + w if cur else w
        if cur and sum(advances(face, size, cand)) > width:
            lines.append(cur)
            cur = w
        else:
            cur = cand
    if cur:
        lines.append(cur)
    return lines


def landscape(w, h, hue):
    """A small procedural picture: sky, sun, hills, water."""
    def pixel(x, y):
        if (x - w * 0.75) ** 2 + (y - h * 0.3) ** 2 < (h * 0.12) ** 2:
            return (255, 220, 80)
        hill = h * 0.55 + h * 0.12 * ((x * 7 // w) % 2) - (x % (w // 3)) * h * 0.1 / (w // 3)
        if y > h * 0.8:
            return (40, 90 + (y % 4) * 10, 160)
        if y > hill:
            return (60 + hue, 140 - hue // 2, 60)
        t = y / h
        return (int(120 + 100 * t), int(170 + 70 * t), 255)
    return pixel


PAGE_URL = b"http://scene.invalid/page"
PAGE_LINKS = {}     # label: (x, y, w, h) of the page's navigation links (network scripts)
PAGE_TEXT = [
    (b"h2", b"About this page"),
    (b"p", b"This page is synthetic. It was written for the visual check of the Windows 98 "
           b"client: a header, navigation, headings, paragraphs, pictures, a sidebar and a "
           b"footer, laid out the way a simple website would be. Nothing on it comes from a "
           b"real site, and the server that will send real pages is not involved."),
    (b"p", b"The text uses the faces the client declares. Its advances are those of fonts "
           b"with the same widths as Arial and Times New Roman, so words should look evenly "
           b"spaced; small differences of a pixel are expected until the client\x92s own font "
           b"metrics are measured."),
    (b"img", 0),
    (b"cap", b"Figure 1. A generated landscape, 360 \xd7 180 pixels, drawn 1:1."),
    (b"h2", b"Characters of windows-1252"),
    (b"p", b"Accented letters (caf\xe9, na\xefve, Bj\xf6rk, S\xe3o Paulo, \xc5ngstr\xf6m), "
           b"\x93curly quotes\x94, an em dash \x97 like this \x97, the euro sign (\x80 12,50), "
           b"\xa9 and \xae, fractions such as \xbd and \xbe, and the section sign \xa7 all "
           b"belong to the session charset and are drawn by the client\x92s fonts."),
    (b"h2", b"Scrolling and layers"),
    (b"p", b"The grey navigation bar under the header is a STICKY layer: it scrolls with the "
           b"page until it reaches the top of the viewport, then stays there. Everything "
           b"else scrolls normally. Scroll slowly and quickly, with the wheel, the arrow "
           b"keys and the scrollbar, and watch for strips that are not repainted, smeared "
           b"copies of the bar, or flicker."),
    (b"p", b"Make the window narrower than 800 pixels to get the horizontal scrollbar; the "
           b"sidebar on the right then pans into view."),
    (b"img", 1),
    (b"cap", b"Figure 2. The same picture scaled to 240 \xd7 120 pixels by the client."),
    (b"h2", b"Links"),
    (b"p", b"The links in the navigation bar, in the sidebar and in the footer lead to the "
           b"other local fixtures. Their target appears in the status strip when the pointer "
           b"is over them. In local fixture mode Back and Forward are disabled: the server "
           b"will own the history."),
    (b"h2", b"A longer section"),
] + [(b"p", b"Paragraph %d. " % k + b"Lorem-free filler for scrolling: the quick brown fox "
           b"jumps over the lazy dog, while five boxing wizards jump quickly and a wizard\x92s "
           b"job is to vex chumps quickly in fog. Sphinx of black quartz, judge my vow.")
     for k in range(1, 9)]


def scene_page(s=None):
    s = s or Stream()
    objs, pre = [], []

    def font(face, size, deco=0):
        fid, f = s.font(face, size, deco)
        pre.extend(f)
        return fid

    def line(face, size, x, base, txt, color=BLACK, deco=0, parent=0):
        objs.append(text(font(face, size, deco), x, base, txt, advances(face, size, txt), color,
                         parent=parent))
        return sum(advances(face, size, txt))

    W, NAVY, LIGHT, LINK = 800, (31, 58, 95), (238, 240, 244), (0, 51, 153)
    iid, f = s.image(360, 180, landscape(360, 180, 40))
    pre.extend(f)
    small, f = s.image(100, 100, landscape(100, 100, 90))
    pre.extend(f)
    # header
    objs.append(rect(0, 0, W, 64, NAVY))
    line(6, 28, 20, 42, b"The Splitweb Gazette", WHITE)
    line(3, 13, 22, 58, b"A synthetic page for checking the Windows 98 client", (200, 210, 230))
    # main column
    mx, mw, y = 20, 500, 140
    line(6, 30, mx, y, b"A page for the visual check")
    y += 24
    line(3, 12, mx, y, b"6 December 2026 \x97 synthetic content, local fixture", GRAY)
    y += 16
    for kind, v in PAGE_TEXT:
        if kind == b"h2":
            y += 22
            line(2, 20, mx, y + 18, v, NAVY)
            objs.append(rect(mx, y + 26, mw, 1, (190, 196, 210)))
            y += 38
        elif kind == b"p":
            for ln in wrap(5, 16, v, mw):
                y += 22
                line(5, 16, mx, y, ln)
            y += 12
        elif kind == b"img":
            y += 6
            if v == 0:
                objs.append(draw(iid, mx, y, 360, 180))
                objs.append(rect(mx, y, 360, 180, None, borders=[(1, 1, GRAY)] * 4))
                y += 180
            else:
                objs.append(draw(iid, mx + 60, y, 240, 120))
                y += 120
        elif kind == b"cap":
            y += 18
            line(3, 13, mx, y, v, (80, 80, 80))
            y += 12
    main_end = y + 30
    # sidebar
    sx, sw, sy = 560, 220, 120
    box_top = sy
    objs.append(rect(sx, box_top, sw, 470, LIGHT, borders=[(1, 1, (190, 196, 210))] * 4))
    line(2, 16, sx + 14, sy + 30, b"In this issue", NAVY)
    sy += 44
    for label, href in ((b"Rectangles and borders", b"http://scene.invalid/rects"),
                        (b"Fonts and characters", b"http://scene.invalid/text"),
                        (b"PAL8 pictures", b"http://scene.invalid/images-pal8"),
                        (b"RGB888 pictures", b"http://scene.invalid/images-rgb888"),
                        (b"Fixed and sticky layers", b"http://scene.invalid/layers")):
        sy += 22
        w = line(1, 14, sx + 14, sy, label, LINK, deco=1)
        objs.append(region(sx + 12, sy - 15, w + 4, 20, href))
    sy += 24
    objs.append(draw(small, sx + 60, sy, 100, 100))
    sy += 100
    for ln in wrap(1, 13, b"The sidebar is a second column: its text wraps to 192 pixels and its "
                          b"links are underlined.", sw - 28):
        sy += 18
        line(1, 13, sx + 14, sy, ln, (60, 60, 60))
    # footer
    fy = max(main_end, box_top + 480)
    objs.append(rect(0, fy, W, 90, (52, 56, 64)))
    line(1, 13, 20, fy + 30, b"\xa9 2026 Splitweb test fixtures. Synthetic content for the "
                             b"Windows 98 client.", (220, 220, 220))
    x = 20
    for label, href in ((b"Top of the page", PAGE_URL), (b"Rectangles", b"http://scene.invalid/rects"),
                        (b"Text", b"http://scene.invalid/text")):
        w = line(1, 13, x, fy + 58, label, (150, 190, 255), deco=1)
        objs.append(region(x - 2, fy + 44, w + 4, 20, href))
        x += w + 24
    # sticky navigation bar, last in paint order: it covers the page under it
    nav = 1000
    objs.append(layer(nav, 0, 64, W, 30, 2, sticky_top=0, limit_bottom=fy + 90))
    objs.append(rect(0, 64, W, 30, (200, 204, 212), borders=[(0, 0, BLACK), (0, 0, BLACK),
                                                             (1, 1, (150, 150, 160)), (0, 0, BLACK)],
                     parent=nav))
    x = 20
    for label, href in ((b"Home", PAGE_URL), (b"Text", b"http://scene.invalid/text"),
                        (b"Pictures", b"http://scene.invalid/images-rgb555"),
                        (b"Layers", b"http://scene.invalid/layers"), (b"Long page", b"http://scene.invalid/tall")):
        w = line(2, 14, x, 84, label, LINK, parent=nav)
        objs.append(region(x - 4, 66, w + 8, 26, href, parent=nav))
        PAGE_LINKS[label.decode()] = (x - 4, 66, w + 8, 26)
        x += w + 28
    s.document(W, fy + 90, pre + objs, url=PAGE_URL, title=b"The Splitweb Gazette (synthetic page)")
    return s.out

SECTIONS_URL = b"http://scene.invalid/sections"
SECTION_TOP = [400 + 560 * i for i in range(5)]     # y of the headings s1..s5
SECTION_LINKS = {}  # label: (x, y, w, h) of the links, document coordinates (network scripts)


def scene_sections(s=None):
    """A page of five sections with fragment targets s1..s5 and end, and links to them,
    to the top and to a missing fragment (scroll position, D-115). 640 x 3200."""
    s = s or Stream()
    objs, pre = [], []

    def font(face, size, deco=0):
        fid, f = s.font(face, size, deco)
        pre.extend(f)
        return fid

    def line(face, size, x, base, txt, color=BLACK, deco=0):
        objs.append(text(font(face, size, deco), x, base, txt, advances(face, size, txt), color))
        return sum(advances(face, size, txt))

    def link(label, x, base, frag):
        w = line(1, 14, x, base, label, (0, 51, 153), deco=1)
        objs.append(region(x - 2, base - 15, w + 4, 20, SECTIONS_URL + b"#" + frag))
        SECTION_LINKS[label.decode()] = (x - 2, base - 15, w + 4, 20)
        return w

    W, H, NAVY = 640, 3200, (31, 58, 95)
    objs.append(rect(0, 0, W, 48, NAVY))
    line(6, 24, 16, 34, b"Sections", WHITE)
    y = 80
    for i in range(5):
        link(b"Section %d" % (i + 1), 24, y, b"s%d" % (i + 1))
        y += 24
    link(b"Missing target", 24, y, b"missing")
    link(b"End of the page", 200, y, b"end")
    for i, top in enumerate(SECTION_TOP):
        objs.append(rect(0, top, W, 36, (200, 204, 212)))
        line(2, 20, 16, top + 26, b"Section %d" % (i + 1), NAVY)
        for k in range(6):
            line(5, 16, 16, top + 70 + 24 * k, b"Line %d of section %d." % (k + 1, i + 1))
        link(b"Back to top %d" % (i + 1), 16, top + 240, b"top")
        if i == 1:
            link(b"To section 4", 200, top + 240, b"s4")
    objs.append(rect(0, H - 50, W, 50, (52, 56, 64)))
    line(1, 13, 16, H - 20, b"End of the page.", (220, 220, 220))
    s.anchors = {"s%d" % (i + 1): (0, px(t)) for i, t in enumerate(SECTION_TOP)}
    s.anchors["end"] = (0, px(H - 50))
    s.document(W, H, pre + objs, url=SECTIONS_URL, title=b"Sections (fragment targets)")
    return s.out

# ------------------------------------------------------------------ masks

def disc(w, h, cx, cy, rad, levels=3):
    """Coverage of a disc by 4 x 4 samples per pixel, in 0..levels."""
    def value(x, y):
        n = 0
        for j in range(4):
            for i in range(4):
                dx, dy = x + (i + 0.5) / 4 - cx, y + (j + 0.5) / 4 - cy
                n += dx * dx + dy * dy <= rad * rad
        return (n * levels + 8) // 16
    return value


def scene_masks(s=None):
    """S10: coverage masks (D-117) over solid colours, an image, each other and a
    fixed layer; clipped, past the left edge, taller than a band, and one small
    glyph-like mask drawn many times. Checked on the client by "mask verify"."""
    s = s or Stream(features=(2, 3, 9, 10))
    objs = []
    # backgrounds: bands of colour and a gradient picture, so partial coverage
    # mixes with many destination levels
    for k, c in enumerate((WHITE, (200, 220, 255), GRAY, (40, 40, 40), (255, 240, 200), WHITE)):
        objs.append(rect(0, 400 * k, 800, 400, c))
    gid, frames = s.image(400, 200, lambda x, y: ((x * 255) // 399, (y * 255) // 199, ((x + y) * 255) // 598))
    regs = frames      # registrations in id order (0.4: ids increase, 9.4.1)
    objs = objs + [draw(gid, 50, 250, 400, 200)]
    a, f = s.mask(P.MASK2, 120, 120, disc(120, 120, 60, 60, 57))
    regs = regs + f
    objs.append(mdraw(a, 30.3, 20.6, 120, 120, BLACK))
    objs.append(mdraw(a, 100, 60, 120, 120, (200, 30, 90)))                     # over the first
    b, f = s.mask(P.MASK1, 333, 41, lambda x, y: int((x // 3 + y // 5) % 3 == 0 or x % 37 == 0))
    regs = regs + f
    objs.append(mdraw(b, 300.5, 30, 333, 41, BLUE))
    c, f = s.mask(P.MASK2, 400, 200, lambda x, y: (x // 25 + y // 50) % 4)
    regs = regs + f
    objs.append(mdraw(c, 50, 250, 400, 200, WHITE))                             # over the picture
    objs.append(mdraw(a, 380, 300, 120, 120, YELLOW))                           # over both
    d, f = s.mask(P.MASK2, 300, 100, lambda x, y: (x * 7 + y * 3) % 4)
    regs = regs + f
    objs.append(mdraw(d, 500, 300, 300, 100, (17, 240, 130), clip=(520, 310, 200, 60)))
    e, f = s.mask(P.MASK1, 16, 700, lambda x, y: int((x + y // 4) % 5 < 2))
    regs = regs + f
    objs.append(mdraw(e, 760, 100, 16, 700, RED))                               # many bands tall
    g, f = s.mask(P.MASK2, 100, 50, disc(100, 50, 50, 25, 40))
    regs = regs + f
    objs.append(mdraw(g, -20, 900, 100, 50, MAGENTA))                           # past the left edge
    # glyph-like: one 9x12 mask, many times, in two colours
    h, f = s.mask(P.MASK2, 9, 12, lambda x, y: 3 if x in (1, 7) or y == 6 else (1 if x in (0, 8) else 0))
    regs = regs + f
    for k in range(120):
        objs.append(mdraw(h, 20 + 10.5 * (k % 60), 1200 + 16 * (k // 60), 9, 12, BLACK if k % 2 else (0, 0, 238)))
    # a fixed header with a mask inside
    objs.append(layer(1000, 0, 0, 800, 40, 1))
    objs.append(rect(0, 0, 800, 40, (30, 60, 120), parent=1000))
    t, f = s.mask(P.MASK2, 200, 24, lambda x, y: (x // 2 + y) % 4)
    regs = regs + f
    objs.append(mdraw(t, 10, 8, 200, 24, WHITE, parent=1000))
    s.document(800, 2400, regs + objs, title=b"masks", url=b"http://scene.invalid/masks")
    return s.out


JPEG_FILE = ROOT / "libsplitweb" / "tests" / "jpeg" / "j420_q85_64x48.jpg"   # C2d fixture


def scene_codecs(shots, s=None, fmt="rgb555", tag="K"):
    """S11: the image codecs and placeholders of protocol 0.4 (C2f): DEFLATE images 1:1,
    stretched and clipped, a JPEG, DEFLATE masks of both depths, the four IMAGE_PLACEHOLDER
    reasons (one tall, its text repeated down the area), and a DRAW_IMAGE of an image never
    sent ("Image unavailable"). Placeholder fill 192, border 128 (9.10.2)."""
    s = s or Stream(fmt, features=(2, 3, 9, 10, 11, 12))
    suffix = "" if fmt == "rgb555" else "-" + fmt
    q = quadrants(64, 48)
    iid, frames = s.image(64, 48, q, IMG.DEFLATE)
    jid, jframes = s.jpeg(64, 48, JPEG_FILE.read_bytes())
    m1, f1 = s.mask(P.MASK1, 64, 32, lambda x, y: int(x < 32), IMG.DEFLATE)
    m2, f2 = s.mask(P.MASK2, 64, 32, lambda x, y: 3 if y < 16 else 0, IMG.DEFLATE)
    objs = frames + jframes + f1 + f2 + [
        draw(iid, 20, 20, 64, 48),                                   # DEFLATE 1:1
        draw(iid, 120, 20, 128, 96),                                 # stretched 2x
        draw(iid, 280, 20, 64, 48, clip=(280, 20, 32, 48)),          # left half only
        draw(jid, 380, 20, 64, 48),                                  # JPEG
        mdraw(m1, 20, 140, 64, 32, RED),                             # MASK1: left half
        mdraw(m2, 120, 140, 64, 32, BLUE),                           # MASK2: top half
        placeholder(20, 200, 120, 60, 1),                            # TOO_LARGE
        placeholder(160, 200, 120, 60, 2),                           # CACHE_FULL
        placeholder(300, 200, 120, 60, 3),                           # UNAVAILABLE
        placeholder(440, 200, 160, 60, 4),                           # DECODING_FAILED
        placeholder(20, 300, 12, 8, 3),                              # too small for text
        draw(999, 60, 300, 100, 40),                                 # never registered
        placeholder(620, 20, 150, 900, 2),                           # tall: text every 256 px
    ]
    s.document(800, 1000, objs, title=b"codecs", url=b"http://scene.invalid/codecs" + suffix.encode())

    def quad(x, y, w, h):
        return [P_px(x + w // 4, y + h // 4, RED), P_px(x + 3 * w // 4, y + h // 4, GREEN),
                P_px(x + w // 4, y + 3 * h // 4, BLUE), P_px(x + 3 * w // 4, y + 3 * h // 4, YELLOW)]

    def ph(x, y, w, h):         # fill inside the border, clear of the centred text
        return [P_px(x, y + h // 2, GRAY), P_px(x + 2, y + 2, PLACEHOLDER),
                P_px(x + w - 3, y + h - 3, PLACEHOLDER)]
    probes = quad(20, 20, 64, 48) + quad(120, 20, 128, 96) + [
        P_px(280 + 16, 20 + 12, RED), P_px(280 + 48, 20 + 12, WHITE),
        P_ink(380, 20, 444, 68, PLACEHOLDER, 2000),                  # the JPEG, not a placeholder
        P_px(30, 156, RED), P_px(70, 156, WHITE), P_px(150, 146, BLUE), P_px(150, 166, WHITE),
        P_px(20, 300, GRAY), P_px(25, 303, PLACEHOLDER)]
    probes += ph(20, 200, 120, 60) + ph(160, 200, 120, 60) + ph(300, 200, 120, 60) + ph(440, 200, 160, 60)
    probes += ph(60, 300, 100, 40) + [P_px(622, 22, PLACEHOLDER)]
    probes += [P_ink(20, 200, 140, 260, PLACEHOLDER, 20), P_ink(60, 300, 160, 340, PLACEHOLDER, 20),
               P_ink(620, 20 + 4, 770, 20 + 40, PLACEHOLDER, 20)]
    shots.add("I" + tag + "0", probes)
    # scrolled by 300: the tall placeholder's label at document row 20 + 8 + 256
    shots.add("I" + tag + "1", [P_ink(620, 20 + 4 + 256 - 300, 770, 20 + 40 + 256 - 300, PLACEHOLDER, 20),
                      P_px(622, 100, PLACEHOLDER)])
    script = ["go http://scene.invalid/codecs" + suffix, f"shot I{tag}0.BMP", "compare", "imgstat codecs",
              "scroll 300", f"shot I{tag}1.BMP", "compare", "scroll 0", "paint 5", "imgstat repaint"]
    return s.out, script


def scene_broken():
    """A document whose fourth object repeats an object id: a violation."""
    s = Stream()
    objs = [rect(10, 10, 100, 100, RED), rect(120, 10, 100, 100, GREEN), rect(230, 10, 100, 100, BLUE)]
    s.document(800, 600, objs, title=b"before", url=b"http://scene.invalid/broken")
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


def check_stream(path, fmt, expect_ok=True, features="2,3", allow=()):
    """allow: problems a scene makes on purpose (texts the decoder prints); any
    other problem fails the stream."""
    r = subprocess.run([sys.executable, str(ROOT / "refclient" / "decode.py"), str(path),
                        "--direction", "s2c", "--preamble", "--max-message", "65536",
                        "--charset", "1", "--pixel-format", str(FMT[fmt]), "--palette", "256",
                        "--features", features], capture_output=True, text=True)
    problems = [ln for ln in r.stdout.splitlines() if ln.lstrip().startswith("!!")]
    if allow and problems and all(any(a in ln for a in allow) for ln in problems):
        return
        print(r.stdout[-2000:])
        raise SystemExit(f"{path.name}: the reference decoder's verdict is not the expected one")


def main():
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    shots = Shots()
    fixtures = []      # (url, file)
    scripts = {}

    def add(url, name, data, fmt="rgb555", ok=True, features="2,3", allow=()):
        (out / name).write_bytes(bytes(data))
        check_stream(out / name, fmt, ok, features, allow)
        fixtures.append((url, name))

    d, sc_r = scene_rects(shots)
    add("http://scene.invalid/rects", "S01.BIN", d)
    d, sc_t = scene_text(shots)
    add("http://scene.invalid/text", "S02.BIN", d)
    sc_i = []
    for fmt, tag, name in (("rgb555", "A", "S03.BIN"), ("pal8", "B", "S04.BIN"), ("rgb888", "C", "S05.BIN"),
                           ("rgb565", "D", "S12.BIN")):
        d, sc = scene_images(shots, fmt, tag)
        add(f"http://scene.invalid/images-{fmt}", name, d, fmt)
        sc_i += sc
    d, sc_l = scene_layers(shots)
    add("http://scene.invalid/layers", "S06.BIN", d)
    d, sc_h = scene_tall(shots)
    add("http://scene.invalid/tall", "S07.BIN", d)
    add("http://scene.invalid/broken", "S08.BIN", scene_broken(), ok=False)
    add("http://scene.invalid/page", "S09.BIN", scene_page())
    add("http://scene.invalid/masks", "S10.BIN", scene_masks(), features="2,3,9,10")
    d, sc_k = scene_codecs(shots)
    add("http://scene.invalid/codecs", "S11.BIN", d, features="2,3,9,10,11,12",
        allow=("image 999 is not registered",))
    d, sc_k565 = scene_codecs(shots, fmt="rgb565", tag="L")
    add("http://scene.invalid/codecs-rgb565", "S13.BIN", d, "rgb565", features="2,3,9,10,11,12",
        allow=("image 999 is not registered",))

    # the workloads (D-072), at protocol 0.4: the image budget the server assumes is
    # the 0.3 profile's image cache, so a client with a smaller A refuses images
    # (CACHE_OVERFLOW) and shows placeholders, as on a machine with less memory
    gen = ROOT / "libsplitweb" / "tests" / "workloads" / "gen_workload.py"
    prof = {2: ["--format", "pal8", "--max-message", "16384", "--image-budget", "655360",
                "--document-budget", "314572"],
            4: ["--format", "rgb555", "--max-message", "65536", "--image-budget", "917504",
                "--document-budget", "367001"],
            8: ["--format", "rgb555", "--max-message", "65536", "--image-budget", "3145728",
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
    sc_p = ["go http://scene.invalid/page", "compare", "scrollby 37", "compare", "scrollby 300",
            "compare", "pan 160", "compare", "pan 0"]
    scripts["T1.TXT"] = (common + ["shadow"] + sc_r + sc_t + sc_i + sc_l + sc_h + sc_p + sc_k + sc_k565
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
        "address http://scene.invalid/text",
        # without a scheme: https:// then http:// (D-085); a scheme is kept as typed
        "type scene.invalid/rects", "status Done: local fixture", "address http://scene.invalid/rects",
        "type   scene.invalid/page ", "status Done: local fixture", "address http://scene.invalid/page",
        "type https://scene.invalid/rects", "status No local fixture for https://scene.invalid/rects",
        "type scene.invalid/rects?a=1#b", "status No local fixture for scene.invalid/rects?a=1#b",
        "quit"]
    # TR: a minimal regression (no screenshots, small fixtures): rendering
    # compared with the window's shadow, address-bar navigation, a broken
    # stream, repaint and scroll timing, open/release cycles; the exit checks
    # heap and GDI balance. The palette expectation follows the display class
    # (no palette on direct colour, an active one at 8 bpp); TP and TB8 hold
    # the 8 bpp palette checks themselves
    scripts["TR.TXT"] = [
        "info", f"size {VW} {VH}", "mem start", "palette expect display", "palette", "shadow",
        "go http://scene.invalid/rects", "compare",
        "go http://scene.invalid/text", "compare", "scrollby 37", "compare",
        "go http://scene.invalid/images-rgb555", "compare",
        "go http://scene.invalid/images-pal8", "compare",
        "go http://scene.invalid/images-rgb888", "compare",
        "go http://scene.invalid/images-rgb565", "compare",
        "go http://scene.invalid/layers", "compare", "scroll 480", "compare", "scroll 0",
        "go http://scene.invalid/page", "compare", "scrollby 300", "compare", "pan 160", "compare", "pan 0",
        "go http://scene.invalid/codecs", "compare", "imgstat codecs", "scroll 300", "compare", "scroll 0",
        "type scene.invalid/rects", "status Done: local fixture", "address http://scene.invalid/rects", "compare",
        "type http://scene.invalid/text", "status Done: local fixture", "address http://scene.invalid/text",
        "type https://scene.invalid/rects", "status No local fixture for https://scene.invalid/rects",
        "go http://scene.invalid/broken", "expect ok", "next", "expect fatal",
        "go http://scene.invalid/page", "paint 3", "scrolltime 10 300", "compare", "palette",
        "mem scenes", "cycle 10 http://scene.invalid/images-pal8", "cycle 10 http://scene.invalid/page",
        "palette", "mem end", "quit"]
    # TB: the 5-6-5 DIB drawing path (D6.1), in-memory checks only (no screenshots): the production blit
    # drawn as RGB555 through BI_RGB and as RGB565 through BI_BITFIELDS into the band and read back
    # from the band's bits (dibcheck), and the driver's stretch geometry and colour mapping (dibmap,
    # report only). Both report "skipped" on a display whose band is not a 5-6-5 DIB section.
    scripts["TB.TXT"] = ["timeout 400", "info", "dibcheck", "dibmap", "mem end", "quit"]
    # TB8: the same pixel check for a 256-colour display (identity palette, index table): a PAL8
    # source drawn at even and odd origins and offsets, stretched and 1:1, clipped, read back as raw indices
    scripts["TB8.TXT"] = ["timeout 400", "info", "palette session identity", "palette expect index",
                          "dibcheck", "mem end", "quit"]
    # TC: start-up detection of display modes outside the intended scope (D-174), no screenshots.
    # TC for a mode within it (at least 256 colours, 640x480 or more): the real classification, the
    # messages of the other classes (display simulate, no message box), then the display-change path
    # with a pretended mode: the "Unsupported display" indicator survives navigation and clears when
    # the pretence ends. TC16 for a 16-colour mode set by the operator: the real classification, then
    # drawing, scrolling and open/release cycles in that mode (memory safety and cleanup).
    tc_sim = ["display simulate 4 640 480", "display simulate 1 640 480", "display simulate 8 320 200",
              "display simulate 4 640 400", "display simulate 8 640 480"]
    ind = "indicator Unsupported display"
    scripts["TC.TXT"] = (["info", "mem start", "display expect none", "indicator none"] + tc_sim
                         + ["display pretend 4 1024 768", "display expect colours", ind,
                            "status fewer than 256 colours (4 bits per pixel)",
                            "go http://scene.invalid/rects", "paint 1", ind, "go http://scene.invalid/text",
                            "scrollby 40", ind, "display pretend 8 320 200", "display expect small", ind,
                            "display pretend 1 640 400", "display expect both", ind,
                            "display pretend off", "display expect none", "indicator none",
                            "status requirements again", "go http://scene.invalid/rects", "indicator none",
                            "mem end", "quit"])
    # TL: window geometry for the D8.3 usability assessment (no screenshots): navigation controls,
    # menu bar, viewport and scroll bars at the default size, scrolled to the far corner, maximized
    # and restored; the Connection dialog measured against the work area; the minimum tracking size
    # reported only; then the initial placement for pretended work areas (window fit).
    scripts["TL.TXT"] = ["info", "mem start", "layout default", "go http://scene.invalid/tall", "layout tall",
                         "scroll 1000000", "pan 1000000", "layout tall-corner", "scroll 0", "pan 0",
                         "window maximize", "layout maximized", "go http://scene.invalid/page",
                         "layout page-maximized", "settings measure", "window restore", "layout restored",
                         "window size 320 200", "layout minimum report", "window size 640 480",
                         "layout default-again",
                         # the initial placement for pretended work areas (D8.3): 640x480 with the taskbar
                         # at each edge, 800x600, smaller than 640x480, and below the minimum (report only)
                         "window fit 0 0 640 452", "layout fit-640-bottom", "go http://scene.invalid/tall",
                         "scroll 1000000", "pan 1000000", "layout fit-640-bottom-corner", "scroll 0", "pan 0",
                         "window fit 0 28 640 480", "layout fit-640-top", "window fit 60 0 640 480",
                         "layout fit-640-left", "window fit 0 0 580 480", "layout fit-640-right",
                         "window fit 0 0 800 572", "layout fit-800-bottom", "window fit 0 0 400 300",
                         "layout fit-400x300", "window size 320 200", "window fit 10 20 300 180",
                         "layout fit-below-minimum report", "mem end", "quit"]
    scripts["TC16.TXT"] = (["info", "mem start", "display expect colours", ind] + tc_sim
                           + ["go http://scene.invalid/rects", "paint 3", ind, "go http://scene.invalid/images-pal8",
                              "paint 3", "go http://scene.invalid/text", "scrollby 40", "scroll 0",
                              "go http://scene.invalid/masks", "paint 3", "scroll 640", "scroll 0", ind,
                              "cycle 5 http://scene.invalid/images-pal8", "cycle 5 http://scene.invalid/masks",
                              ind, "mem end", "quit"])
    # TM: coverage masks (D-117), in-memory checks only (no screenshots): each
    # visible mask against the same paint without masks, band by band, at
    # several scroll positions; the synthetic self-test; drawing time with and
    # without masks; the band's transfer time against a compatible bitmap; a
    # document without masks; the WM_DISPLAYCHANGE path. On
    # displays without a mask renderer the checks report "skipped".
    scripts["TM.TXT"] = [
        "info", f"size {VW} {VH}", "mem start", "mask", "shadow",
        "mask selftest",
        "go http://scene.invalid/masks", "mask mark", "paint 1", "mask expect drawn", "compare", "mask verify",
        "scrollby 37", "compare", "mask verify", "scroll 250", "mask verify", "scroll 640", "mask verify",
        "scroll 1100", "compare", "mask verify", "pan 160", "mask verify", "compare", "pan 0", "scroll 0",
        "mask off", "paint 5", "mask on", "paint 5", "mask blit 2", "scrolltime 10 300", "compare", "mask",
        "go http://scene.invalid/rects", "mask mark", "paint 1", "mask expect none", "compare",
        "mask display", "go http://scene.invalid/masks", "compare", "mask verify",
        "cycle 5 http://scene.invalid/masks", "mask", "mem end", "quit"]
    # TP: the 8-bit identity palette (D-108), for a 256-colour display; on other
    # displays the palette commands are skipped and "palette expect off" holds
    scripts["TP.TXT"] = [
        "info", f"size {VW} {VH}", "mem start", "shadow", "sleep 300",
        # the state after start-up, then an explicit activation (WM_QUERYNEWPALETTE)
        "palette", "palette other off", "sleep 300",
        "palette session identity", "palette expect index",
        "palette check auto 0", "palette check colours 0", "palette solid", "palette rgbnear ref",
        "palette time 20", "palette lookups 100", "palette bench 50",
        # local fixtures (stand-in palette): colour table, window = rendering
        "go http://scene.invalid/images-pal8", "palette expect colours", "compare",
        # RGB555 images: at 8 bits the compare reads raw indices (D-110)
        "go http://scene.invalid/page", "palette seams", "compare",
        # the index table on a document (its pixels are the stand-in's indices:
        # this checks the path and the copy to the window, not the colours)
        "go http://scene.invalid/images-pal8", "palette session identity", "paint 3",
        "palette expect index", "compare", "palette",
        # quiet: no palette messages, realizations or paints by themselves
        "palette mark", "sleep 500", "palette events 0 0",
        # another window realizes other colours: system-colour palette (D-110),
        # nearest available colours for PAL8, solid colours and RGB images
        "palette mark", "palette other on", "sleep 300", "palette events 2 2",
        "palette expect colours", "palette check auto -1", "palette nearest colours",
        "palette solid", "palette rgbnear check", "compare",
        "go http://scene.invalid/page", "compare", "scrolltime 5 300", "compare",
        "go http://scene.invalid/images-pal8", "palette session identity", "palette expect colours",
        "palette time 10", "palette time 10 rebuild", "palette",
        # activation: timed, then counted; exact again
        "palette mark", "palette activate", "sleep 300", "palette events 2 2",
        "palette expect index", "palette check auto 0", "palette solid", "compare",
        # the same colours in another order: exact through the colour table
        "palette mark", "palette other same", "sleep 300", "palette events 2 2", "palette",
        "palette expect colours", "palette check auto 0", "palette nearest auto", "palette solid", "compare",
        "palette mark", "palette activate", "sleep 300", "palette events 2 2", "palette expect index",
        "palette check auto 0",
        # a new palette generation: the old session's indices are not trusted
        "palette fallback", "palette expect colours", "palette check auto -1", "palette check index -1",
        "palette session identity", "palette expect index", "palette check auto 0",
        "palette halftone", "palette session identity", "palette expect index", "palette check auto 0",
        "mem palette", "cycle 5 http://scene.invalid/images-pal8", "palette", "mem end", "quit"]
    # TD: 2.5e diagnosis at 256 colours, report only: the page compare in raw
    # indices (forced repaint, shadow round trip, paint-time palette state),
    # and background remap variants, with a foreground control first
    scripts["TD.TXT"] = [
        "info", f"size {VW} {VH}", "mem start", "shadow", "sleep 300",
        "palette", "palette other off", "sleep 300", "palette session identity",
        "go http://scene.invalid/page", "sleep 300", "palette rgbcmp",
        "go http://scene.invalid/images-pal8", "palette session identity",
        "palette mark", "palette remap", "sleep 300", "palette events -1 -1",
        "palette mark", "palette other on", "sleep 300", "palette events -1 -1",
        "palette mark", "palette remap", "sleep 300", "palette events -1 -1",
        "palette activate", "sleep 300",
        "palette mark", "palette other same", "sleep 300", "palette remap", "sleep 300", "palette events -1 -1",
        "palette activate", "sleep 300", "palette expect index", "palette check auto 0",
        "palette", "mem end", "quit"]
    # TI: the image store of protocol 0.4 (C2f), in-memory checks only (no
    # screenshots): codecs and placeholders compared with the shadow, the store's
    # counters after paints, scrolls and repaints, forced copy failures (memory
    # failures: "Image cache full", DECODE_NO_MEMORY), the workloads' images, and
    # open/release cycles; the exit checks heap and GDI balance
    scripts["TI.TXT"] = [
        "info", f"size {VW} {VH}", "mem start", "shadow",
        "go http://scene.invalid/codecs", "compare", "imgstat first", "paint 3", "imgstat repaint",
        "scrollby 300", "compare", "scroll 0", "compare", "imgstat scrolled", "mem codecs",
        "imgfail 2", "go http://scene.invalid/codecs", "compare", "imgstat forced", "paint 1",
        "compare", "imgstat after",
        "go http://scene.invalid/masks", "compare", "imgstat masks",
        "go http://workload.invalid/sites8", "imgstat sites8", "scrolltime 10 300", "imgstat scrolled8",
        "next", "next", "imgstat doc3", "mem sites8",
        "cycle 5 http://scene.invalid/codecs", "imgstat end", "mem end", "quit"]
    for name, lines in scripts.items():
        (out / name).write_text("\r\n".join(lines) + "\r\n", encoding="cp1252")
    ini = ["[fixtures]"] + [f"f{i + 1}={u} {f}" for i, (u, f) in enumerate(fixtures)]
    (out / "SPLITWEB.INI").write_text("\r\n".join(ini) + "\r\n")
    (out / "PROBES.JSN").write_text(json.dumps(shots.shots, indent=1))
    print(f"{len(fixtures)} fixtures, {len(scripts)} scripts, {len(shots.shots)} probed shots in {out}")


if __name__ == "__main__":
    main()
