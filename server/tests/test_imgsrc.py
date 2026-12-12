"""Image sources, capture limits and the candidate store (C2g g3; D-137 U6-U8, U16), and the
browsing pipeline's use of them (browsing/bitmaps.py) with a fake pixel source: no Chromium.
Run from server/."""
import os
import sys
import unittest

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

from swcore import imgenc as E  # noqa: E402
from swcore import imgplan as G  # noqa: E402
from swcore import imgsrc as S  # noqa: E402


def photo(w, h, seed):
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:h, 0:w].astype(np.float64)
    a = np.stack([128 + 90 * np.sin(x / (9 + k) + y / (13 + k)) for k in range(3)], -1)
    a = a + rng.normal(0, 12, (h, w, 3))
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGB")


def lim(a, r=0, max_images=1000, max_encoded=None, max_decoded=None):
    return G.Limits(max_images, a, r, a - r if max_encoded is None else max_encoded,
                    a if max_decoded is None else max_decoded)


class FakeSource:
    """A page of pixels; boxes in `fail` are not returned by grab() (a capture failure)."""

    def __init__(self, img, fail=()):
        self.img, self.fail = img, set(fail)
        self.width, self.height = img.size
        self.grabbed = []
        self.stats = {"captures": 0, "captured_px": 0, "capture_ms": 0}

    def grab(self, boxes):
        self.grabbed.append(set(boxes))
        return {b: self.img.crop(b) for b in boxes if b not in self.fail}


class Sources(unittest.TestCase):
    def test_expand_and_rgb_from_packed(self):
        """U16: e(v) = (v << 3) | (v >> 2) for 5 bits (PROTOCOL.md 4.7); each format back to RGB."""
        self.assertEqual([S.expand(v, 5) for v in (0, 1, 16, 31)], [0, 8, 132, 255])
        self.assertEqual([S.expand(v, 6) for v in (0, 1, 32, 63)], [0, 4, 130, 255])
        img = photo(13, 7, 1)
        for fmt in (E.RGB555, E.RGB565, E.RGB888):
            back = S.rgb_from_packed(13, 7, E.pack(img, fmt), fmt)
            self.assertEqual(E.pack(back, fmt), E.pack(img, fmt), fmt)
        self.assertEqual(S.rgb_from_packed(13, 7, E.pack(img, E.RGB888), E.RGB888).tobytes(), img.tobytes())
        pal = tuple((r, g, b) for r in (0, 128, 255) for g in (0, 128, 255) for b in (0, 128, 255))
        packed = E.pack(img, E.PAL8, pal)
        back = S.rgb_from_packed(13, 7, packed, E.PAL8, pal)
        self.assertTrue(set(map(tuple, np.asarray(back).reshape(-1, 3).tolist())) <= set(pal))
        self.assertEqual(E.pack(back, E.PAL8, pal), packed)

    def test_content_key(self):
        a, b = photo(10, 10, 1), photo(10, 10, 2)
        self.assertEqual(S.pixel_key(a), S.pixel_key(a.copy()))
        self.assertNotEqual(S.pixel_key(a), S.pixel_key(b))
        self.assertEqual(S.pixel_key(a)[:3], ("pixel", 10, 10))
        self.assertNotEqual(S.content_key("mask1", 8, 1, b"\0"), S.content_key("mask2", 8, 1, b"\0"))


class Capture(unittest.TestCase):
    def test_c1_no_room(self):
        for limits in (lim(0), lim(5000, 5000)):
            c = S.CaptureLimits(limits, E.RGB555)
            self.assertEqual(c.admit((0, 0, 1, 1), 1, 1), G.TOO_LARGE)

    def test_hopeless_is_too_large_without_capture(self):
        c = S.CaptureLimits(lim(100000, max_encoded=1000, max_decoded=1000), E.RGB555)
        self.assertEqual(c.admit((0, 0, 30, 30), 30, 30), G.TOO_LARGE)  # S 1800, cost 1864
        self.assertIsNone(c.admit((0, 0, 20, 20), 20, 20))               # S 800: RAW fits
        c = S.CaptureLimits(lim(100000, max_encoded=1000, max_decoded=5000), E.RGB555)
        self.assertIsNone(c.admit((0, 0, 30, 30), 30, 30))              # a codec may fit

    def test_c2_and_c3(self):
        # room A - R = 1000 (C2: 16 000), max_decoded A: a codec form may still fit
        c = S.CaptureLimits(lim(100000, 99000), E.RGB555)
        self.assertIsNone(c.admit((0, 0, 40, 100), 40, 100))             # S 8000
        self.assertIsNone(c.admit((0, 0, 40, 100), 40, 100))             # same box: counted once
        self.assertIsNone(c.admit((40, 0, 80, 100), 40, 100))            # 16000
        self.assertEqual(c.admit((0, 100, 1, 101), 1, 1), G.CACHE_FULL)  # 16004 > 16000
        self.assertEqual(c.stats["c2"], 1)
        c = S.CaptureLimits(None, E.RGB555)                              # no client limits: C3 only
        self.assertIsNone(c.admit((0, 0, 4096, 1024), 4096, 1024))
        self.assertIsNone(c.admit((0, 1024, 4096, 2048), 4096, 1024))    # exactly 8 Mpx
        self.assertEqual(c.admit((0, 4096, 1, 4097), 1, 1), G.UNAVAILABLE)


class Store(unittest.TestCase):
    def test_encoded_once_and_pruned(self):
        pol = E.Policy(E.RGB555, deflate=True, jpeg=True)
        st = S.CandidateStore(pol, lim(10 << 20, 1 << 20))
        img = photo(160, 120, 3)
        key = S.pixel_key(img)
        c1 = st.pixel(key, img)
        c2 = st.pixel(key, img)
        self.assertIs(c1, c2)
        self.assertEqual((st.stats["encoded"], st.stats["hits"]), (1, 1))
        # a photograph: J eligible, L > 2 J, J saves 10 %: L's bytes are not kept (U7)
        self.assertIn(E.DEFLATE, c1.sizes)
        self.assertEqual(set(c1.forms), {E.JPEG})
        self.assertEqual(c1.preferred(st.limits.per_image), E.JPEG)
        self.assertEqual(c1.pressure_form(st.limits.per_image), E.JPEG)
        self.assertGreater(st.stats["pruned_bytes"], 0)
        # the key covers the session parameters (U7)
        other = S.CandidateStore(E.Policy(E.RGB555, deflate=True), st.limits)
        self.assertNotEqual(other.full_key(key), st.full_key(key))

    def test_j_dropped_when_not_eligible(self):
        pol = E.Policy(E.RGB555, deflate=True, jpeg=True)
        img = photo(100, 80, 4)
        st = S.CandidateStore(pol, lim(100000, max_encoded=500))        # J > 500: not eligible
        c = st.pixel(S.pixel_key(img), img)
        self.assertIn(E.JPEG, c.sizes)
        self.assertNotIn(E.JPEG, c.forms)
        self.assertIsNone(c.preferred(st.limits.per_image))             # TOO_LARGE
        st = S.CandidateStore(pol, lim(100000, max_decoded=1000))       # no codec form made
        c = st.pixel(S.pixel_key(img), img)
        self.assertEqual(set(c.sizes), {E.RAW})
        self.assertEqual(c.data(E.RAW), E.pack(img, E.RGB555))

    def test_pinned_pages_and_lru(self):
        pol = E.Policy(E.RGB555, deflate=True)
        st = S.CandidateStore(pol, None, lru_bytes=0)
        imgs = [photo(40, 30, k) for k in range(5)]
        keys = [S.pixel_key(i) for i in imgs]
        st.pixel(keys[0], imgs[0])
        st.page_done()                          # page 1: {0}
        st.pixel(keys[1], imgs[1])
        st.page_done()                          # page 2: {1}
        self.assertEqual(len(st.entries), 2)    # both pinned
        st.pixel(keys[2], imgs[2])
        st.page_done()                          # page 3: {2}; 0 is no longer pinned: evicted
        self.assertEqual({k[0] for k in st.entries}, {keys[1], keys[2]})
        self.assertEqual(st.stats["evicted"], 1)
        st = S.CandidateStore(pol, None, lru_bytes=10 ** 9)
        for k, i in zip(keys, imgs):
            st.pixel(k, i)
            st.page_done()
        self.assertEqual(len(st.entries), 5)    # within the LRU bound
        st.clear()
        self.assertEqual(len(st.entries), 0)


class BitmapsTest(unittest.TestCase):
    def bitmaps(self, source, limits, fmt=E.RGB555):
        from browsing.bitmaps import Bitmaps
        pol = E.Policy(fmt, deflate=True, jpeg=True)
        return Bitmaps(source, pol, limits, S.CandidateStore(pol, limits), page_area=10 ** 9)

    def run_requests(self, bm, reqs):
        got = {}
        for name, kind, box in reqs:
            x0, y0, x1, y1 = box
            bm.request(kind, x0, y0, x1 - x0, y1 - y0, None, lambda o, n=name: got.__setitem__(n, o))
        images = bm.resolve()
        return got, images

    def test_capture_failure_and_glyph(self):
        """A box the source did not return: UNAVAILABLE for an image, None ("?") for a glyph."""
        src = FakeSource(photo(400, 300, 5), fail={(10, 10, 60, 40), (100, 5, 110, 15)})
        bm = self.bitmaps(src, lim(1 << 20, 1 << 18))
        got, images = self.run_requests(bm, [("ok", "img", (200, 100, 300, 180)),
                                             ("bad", "img", (10, 10, 60, 40)),
                                             ("g", "glyph", (100, 5, 110, 15)),
                                             ("g2", "glyph", (120, 5, 130, 15))])
        self.assertIsNone(got["g"])
        bad = images[got["bad"]["image_id"]]
        self.assertEqual((bad.candidate, bad.reason), (None, G.UNAVAILABLE))
        self.assertIsNotNone(images[got["ok"]["image_id"]].candidate)
        g2 = images[got["g2"]["image_id"]]
        self.assertTrue(g2.glyph and g2.candidate is not None)
        self.assertEqual(bm.stats["capture_failed"], 2)
        self.assertEqual(list(images)[0], got["g2"]["image_id"])       # glyphs first

    def test_no_room_captures_nothing(self):
        """C1 (B7, B8): nothing grabbed, every request TOO_LARGE, glyphs included."""
        src = FakeSource(photo(200, 100, 6))
        bm = self.bitmaps(src, lim(0))
        got, images = self.run_requests(bm, [("a", "img", (0, 0, 50, 50)), ("g", "glyph", (60, 0, 70, 10))])
        self.assertEqual(src.grabbed, [])
        self.assertTrue(all(images[o["image_id"]].reason == G.TOO_LARGE for o in got.values()))
        self.assertTrue(all(im.candidate is None for im in images.values()))

    def test_planner_order_and_limits(self):
        """Requests in planner order (glyphs, then top to bottom, then left to right); C2 stops
        the capture of the lower ones (CACHE_FULL); identical crops are one image."""
        img = photo(600, 600, 7)
        img.paste(img.crop((0, 0, 50, 50)), (300, 0))                    # same pixels twice
        src = FakeSource(img)
        bm = self.bitmaps(src, lim(100000, 98800))                       # C2: 16 x 1200 = 19200
        got, images = self.run_requests(bm, [("low", "img", (0, 400, 100, 500)),       # S 20000
                                             ("b", "img", (300, 0, 350, 50)),           # 5000
                                             ("a", "img", (0, 0, 50, 50)),              # 5000
                                             ("g", "glyph", (500, 500, 510, 510))])     # 200
        self.assertEqual(got["a"]["image_id"], got["b"]["image_id"])
        low = images[got["low"]["image_id"]]
        self.assertEqual((low.candidate, low.reason), (None, G.CACHE_FULL))
        self.assertEqual(src.grabbed, [{(500, 500, 510, 510), (0, 0, 50, 50), (300, 0, 350, 50)}])
        self.assertEqual(list(images)[:2], [got["g"]["image_id"], got["a"]["image_id"]])
        self.assertEqual(bm.stats["bitmap_reused"], 1)

    def test_box_log_p0(self):
        """D6 P0: stats["boxes"] lists every request with its outcome; the first-screen
        population and the intrinsic sizes are logged; nothing changes for the result."""
        from browsing.bitmaps import Bitmaps
        img = photo(600, 900, 8)
        pol = E.Policy(E.RGB555, deflate=True, jpeg=True)
        # a 100 x 50 image at (200, 100): intrinsic 400 x 200; a 60 x 60 one at (10, 700): below the
        # 400-row viewport; a 50 x 500 one at (0, 350): cut by the viewport edge
        nat = [[200, 100, 100, 50, 400, 200, "I"], [10, 700, 60, 60, 60, 60, "C"]]
        bm = Bitmaps(FakeSource(img), pol, lim(1 << 20, 1 << 18), S.CandidateStore(pol, lim(1 << 20, 1 << 18)),
                     page_area=10 ** 9, viewport={"width": 640, "height": 400}, natural=nat)
        got, images = self.run_requests(bm, [("a", "img", (200, 100, 300, 150)),
                                             ("b", "img", (10, 700, 70, 760)),
                                             ("c", "img", (0, 350, 50, 850)),
                                             ("g", "glyph", (100, 5, 110, 15))])
        st = bm.stats
        boxes = {tuple(b["box"]): b for b in st["boxes"]}
        self.assertEqual(len(st["boxes"]), 4)
        a = boxes[(200, 100, 300, 150)]
        self.assertEqual((a["kind"], a["w"], a["h"], a["reason"], a["natural"]), ("img", 100, 50, None, [400, 200, "I"]))
        self.assertEqual(len(a["key"]), 12)
        self.assertEqual(boxes[(10, 700, 70, 760)]["natural"], [60, 60, "C"])
        self.assertIsNone(boxes[(0, 350, 50, 850)]["natural"])
        # first screen (640 x 400): a (100 x 50) and c (50 x 50 of its 50 x 500); the glyph is no image
        self.assertEqual((st["vp_images"], st["vp_px"]), (2, 5000 + 2500))
        self.assertEqual(st["box_px"], 5000 + 3600 + 25000)
        self.assertEqual(st["boxes_dropped"], 0)
        self.assertIsNotNone(images[got["a"]["image_id"]].candidate)

    def test_box_log_reasons_and_bound(self):
        """A refused box is listed with its placeholder reason; the list is bounded."""
        import browsing.bitmaps as BM
        src = FakeSource(photo(200, 100, 9))
        bm = self.bitmaps(src, lim(0))                                   # no room: C1, TOO_LARGE
        self.run_requests(bm, [("a", "img", (0, 0, 50, 50))])
        self.assertEqual([b["reason"] for b in bm.stats["boxes"]], ["TOO_LARGE"])
        self.assertIsNone(bm.stats["boxes"][0]["key"])
        old = BM.BOX_LOG_MAX
        BM.BOX_LOG_MAX = 2
        try:
            bm = self.bitmaps(FakeSource(photo(200, 100, 9)), lim(1 << 20, 1 << 18))
            self.run_requests(bm, [(str(i), "img", (i * 10, 0, i * 10 + 8, 8)) for i in range(5)])
        finally:
            BM.BOX_LOG_MAX = old
        self.assertEqual((len(bm.stats["boxes"]), bm.stats["boxes_dropped"]), (2, 3))


if __name__ == "__main__":
    unittest.main()
