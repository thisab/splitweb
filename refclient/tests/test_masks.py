"""Rendering references for coverage masks (PROTOCOL.md §9.9.4, §9.9.5; ROADMAP 0.x-M1).

The masks and DRAW_MASK objects of vectors 45-49 are drawn by the reference renderer
over a known background and checked against the rules: zero coverage leaves the pixel
unchanged, full coverage equals a solid fill (exact on an 8-bit-per-channel canvas),
MASK2 partial coverage equals the reference value R, and drawing in 16-row bands gives
the same pixels as drawing whole. Run from the repo root:
python3 -m unittest discover -s refclient/tests -v
"""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "refclient"))
sys.path.insert(0, str(ROOT / "protocol" / "tools"))

import vecasm  # noqa: E402
from splitweb import masks as M  # noqa: E402
from splitweb import protocol as P  # noqa: E402

VEC = ROOT / "protocol" / "vectors"
RENDERED = ["45_mask_handshake", "46_mask1_basic", "47_mask1_padding_ignored",
            "48_mask2_values", "49_mask_clip_layer"]


def background(x, y):
    """A known background with every channel varying."""
    return ((x * 37 + y * 11) % 256, (x * 5 + y * 101) % 256, (x * 151 + y * 3) % 256)


def decode(name):
    """(masks by id, DRAW_MASK messages) of a vector, as the checker holds them."""
    src = (VEC / f"{name}.vec").read_text(encoding="ascii")
    session = P.Session.from_meta(vecasm.read_meta(src))
    dec = P.StreamDecoder(session)
    draws, held, spans = [], {}, []
    data = vecasm.assemble(src, spans)
    starts = [0] + [off for off, _, _ in spans] + [len(data)]
    for i in range(len(starts) - 1):              # frame by frame: images as at each frame
        for f in dec.feed(data[starts[i]:starts[i + 1]]):
            if f.op == P.DRAW_MASK:
                im = dec.checker.images[f.msg["image_id"]]
                held[f.msg["image_id"]] = dict(im, data=bytes(im["data"]))
                draws.append(f.msg)
    assert not dec.finish(), name
    return held, draws


def canvas_for(draws):
    w = max(M.fx_round(d["dest"][0] + d["dest"][2]) for d in draws) + 4
    h = max(M.fx_round(d["dest"][1] + d["dest"][3]) for d in draws) + 4
    return M.Canvas(w, h, background)


def paint(canvas, held, draws, area=None):
    for d in draws:
        M.draw_mask(canvas, held[d["image_id"]], d["color"], d["dest"], d["clip"], area)


class ReferenceValueTests(unittest.TestCase):
    def test_reference_formula(self):
        for v in range(4):
            for c in range(256):
                for d in range(0, 256, 5):
                    r = M.reference(v, c, d)
                    self.assertEqual(r, (v * c + (3 - v) * d + 1) // 3)
                    self.assertTrue(min(c, d) <= r <= max(c, d))
        for c in range(256):
            for d in range(256):
                self.assertEqual(M.reference(0, c, d), d)     # weights 0 and 1 are exact
                self.assertEqual(M.reference(3, c, d), c)

    def test_known_values(self):
        self.assertEqual(M.reference(1, 255, 0), 85)
        self.assertEqual(M.reference(2, 255, 0), 170)
        self.assertEqual(M.reference(1, 0, 255), 170)
        self.assertEqual(M.reference(2, 0, 255), 85)
        self.assertEqual(M.reference(1, 1, 0), 0)       # (1 + 0 + 1) / 3
        self.assertEqual(M.reference(2, 1, 0), 1)       # (2 + 0 + 1) / 3

    def test_coverage_layout(self):
        held, _ = decode("48_mask2_values")
        im = held[30]
        st = P.image_stride(im["w"], im["fmt"])
        self.assertEqual([M.coverage(im["data"], st, im["fmt"], x, 0) for x in range(6)],
                         [0, 1, 2, 3, 3, 2])
        self.assertEqual([M.coverage(im["data"], st, im["fmt"], x, 1) for x in range(6)],
                         [3, 3, 0, 0, 1, 1])
        held, _ = decode("46_mask1_basic")
        im = held[20]
        st = P.image_stride(im["w"], im["fmt"])
        rows = ["".join(str(M.coverage(im["data"], st, im["fmt"], x, y)) for x in range(13))
                for y in range(3)]
        self.assertEqual(rows, ["1010110011101", "0111111111110", "1000000000001"])


class RenderingTests(unittest.TestCase):
    def check_rules(self, name):
        held, draws = decode(name)
        before = canvas_for(draws)
        after = before.copy()
        paint(after, held, draws)
        expected = before.copy()
        for d in draws:                       # an independent statement of §9.9.4-9.9.5
            im = held[d["image_id"]]
            st = P.image_stride(im["w"], im["fmt"])
            m = M.MASK_MAX[im["fmt"]]
            x0, y0 = M.fx_round(d["dest"][0]), M.fx_round(d["dest"][1])
            cx0, cy0, cx1, cy1 = M.device_box(d["clip"]) if d["clip"] else (-10**9, -10**9, 10**9, 10**9)
            for j in range(im["h"]):
                for i in range(im["w"]):
                    x, y = x0 + i, y0 + j
                    if not (cx0 <= x < cx1 and cy0 <= y < cy1):
                        continue
                    v = M.coverage(im["data"], st, im["fmt"], i, j)
                    dst = expected.get(x, y)
                    if v == m:
                        expected.set(x, y, tuple(d["color"]))
                    elif v:
                        expected.set(x, y, tuple((v * c + (3 - v) * e + 1) // 3
                                                 for c, e in zip(d["color"], dst)))
        self.assertEqual(after.px, expected.px)
        return held, draws, before, after

    def test_vectors_follow_the_rules(self):
        for name in RENDERED:
            with self.subTest(vector=name):
                self.check_rules(name)

    def test_mask1_is_exact(self):
        held, draws, before, after = self.check_rules("46_mask1_basic")
        d = draws[0]
        changed = {(x, y) for y in range(after.height) for x in range(after.width)
                   if after.get(x, y) != before.get(x, y)}
        self.assertEqual(len(changed), 8 + 11 + 2)       # the 1 bits of rows 0-2
        self.assertTrue(all(after.get(x, y) == d["color"] for x, y in changed))

    def test_padding_does_not_change_pixels(self):
        _, _, _, a46 = self.check_rules("46_mask1_basic")
        _, _, _, a47 = self.check_rules("47_mask1_padding_ignored")
        self.assertEqual(a46.px, a47.px)

    def test_clip_and_fractional_dest(self):
        held, draws, before, after = self.check_rules("49_mask_clip_layer")
        changed = sorted((x, y) for y in range(after.height) for x in range(after.width)
                         if after.get(x, y) != before.get(x, y))
        self.assertEqual(changed, [(x, y) for x in range(100, 104) for y in (300, 301)])

    def test_bands_equal_whole(self):
        for name in RENDERED:
            for band in (16, 1, 3):
                with self.subTest(vector=name, band=band):
                    held, draws = decode(name)
                    whole = canvas_for(draws)
                    banded = whole.copy()
                    paint(whole, held, draws)
                    for top in range(0, banded.height, band):
                        paint(banded, held, draws, (0, top, banded.width, top + band))
                    self.assertEqual(whole.px, banded.px)

    def test_tiles_equal_whole(self):
        held, draws = decode("48_mask2_values")
        whole = canvas_for(draws)
        tiled = whole.copy()
        paint(whole, held, draws)
        for top in range(0, tiled.height, 5):
            for left in range(0, tiled.width, 3):
                paint(tiled, held, draws, (left, top, left + 3, top + 5))
        self.assertEqual(whole.px, tiled.px)


if __name__ == "__main__":
    unittest.main()
