"""Frames and the half-page rule (D-230): MAX_PAGE_SHARE no longer applies to frame bitmaps; an
<img> keeps it. A box one row above and one row below half the page's area, at small legacy
viewports (320x240, 512x384, 640x480) and at 800x600: the frame is shown either side, the image
only below (above it, an UNAVAILABLE placeholder as before). The frame-specific caps
(FRAME_PX_MAX), the client's negotiated image limits and clipping still apply, and a frame
larger than half the page keeps its regions and its click checks (one dispatch, reaching the
element).

FrameShare: the converter on a Browser, as tests/test_frames.py.
FrameShareClicks: one Worker with --frames show, as tests/test_frames_click.py.

Run from server/: ../.venv/bin/python -m unittest tests.test_frame_share
(SPLITWEB_TEST_BROWSER=headed for the headed backend.)"""
import math
import os
import sys
import time
import unittest
from types import SimpleNamespace

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

from tests import BROWSER  # noqa: E402
from tests.test_frames import colour_count, green  # noqa: E402
import tests.test_frames_click as FC  # noqa: E402  (its helpers; a module, so its tests do not run here)

VIEWPORTS = ((320, 240), (512, 384), (640, 480), (800, 600))


def near_half(w, h):
    """(frame width, height one row below half the page's area, one row above)."""
    fw = w - 8
    half = w * h / 2
    below, above = math.ceil(half / fw) - 1, math.floor(half / fw) + 1
    assert fw * below < half < fw * above <= w * h
    return fw, below, above


class FrameShare(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from browsing.chromium import Browser
        from browsing.fonts import Fonts
        from browsing.netguard import Policy
        import pagesrv
        cls.srv = pagesrv.start()
        cls.port = cls.srv.server_address[1]
        cls.fonts = Fonts()
        cls.browser = Browser(Policy([("127.0.0.1", cls.port)]), 640, 480)

    @classmethod
    def tearDownClass(cls):
        cls.browser.close()
        cls.srv.shutdown()

    def load(self, vp, **q):
        self.browser.resize(*vp)
        p = self.browser.page
        qs = "&".join(f"{k}={v}" for k, v in q.items())
        p.goto(f"http://127.0.0.1:{self.port}/frames-share.html?{qs}", wait_until="load")
        p.wait_for_timeout(300)

    def convert(self, limits=None):
        from browsing.convert import Converter, capture
        from render import CLIENT_FACES, render
        from swcore import imgenc as E
        b = self.browser
        cap, _ = capture(b.page, b.cdp)
        conv = Converter(self.fonts, CLIENT_FACES, E.Policy(4, deflate=True, jpeg=True), limits,
                         interaction=True, frames="show")
        conv.prepare(cap, page=b.page, cdp=b.cdp)
        page, st = conv.to_page(cap, cap["url"])
        return page, st, render(page, self.fonts, fmt=4)

    @staticmethod
    def drawn(page, box):
        """The image of the DRAW_IMAGE object whose destination is box (x, y, w, h) px."""
        from swcore.session import P
        d = [o for o in page.objects if o["op"] == P.DRAW_IMAGE and tuple(v // 64 for v in o["dest"]) == box]
        assert len(d) == 1, d
        return page.images[d[0]["image_id"]]

    def test_backend(self):
        self.assertEqual(self.browser.backend, BROWSER)

    def test_frame_either_side_of_half(self):
        """A frame one row below and one row above half the page: shown both times, its pixels."""
        for vp in VIEWPORTS:
            fw, below, above = near_half(*vp)
            for fh in (below, above):
                with self.subTest(viewport=vp, height=fh):
                    self.load(vp, kind="frame", w=fw, h=fh)
                    page, st, img = self.convert()
                    self.assertEqual(st["frame_bitmaps"], {"shown": 1})
                    self.assertIsNotNone(self.drawn(page, (0, 0, fw, fh)).candidate)
                    self.assertGreater(colour_count(img, (0, 0, fw, fh), green), fw * fh * 0.9)

    def test_image_keeps_the_rule(self):
        """An <img> of the same sizes: shown below half the page, an UNAVAILABLE placeholder above
        (the rule and its threshold are unchanged for everything but frames)."""
        from swcore import imgplan as G
        for vp in VIEWPORTS:
            fw, below, above = near_half(*vp)
            with self.subTest(viewport=vp):
                self.load(vp, kind="img", w=fw, h=below)
                page, st, _ = self.convert()
                self.assertIsNotNone(self.drawn(page, (0, 0, fw, below)).candidate)
                self.load(vp, kind="img", w=fw, h=above)
                page, st, _ = self.convert()
                im = self.drawn(page, (0, 0, fw, above))
                self.assertIsNone(im.candidate)
                self.assertEqual(im.reason, G.UNAVAILABLE)
                self.assertEqual(st["bitmap_refused"], 1)

    def test_frame_pixel_cap_still_applies(self):
        """A single frame over FRAME_PX_MAX: a placeholder, as before (the frame cap, not the page
        share, bounds frames)."""
        from browsing.bitmaps import FRAME_PX_MAX
        from swcore import imgplan as G
        w, h = 1500, 1400
        self.assertGreater(w * h, FRAME_PX_MAX)
        self.load((640, 480), kind="frame", w=w, h=h, fit=0)
        page, st, _ = self.convert()
        self.assertEqual(st["frame_bitmaps"], {"UNAVAILABLE": 1})
        self.assertEqual(st["frames_over_cap"], 1)
        self.assertEqual(self.drawn(page, (0, 0, w, h)).reason, G.UNAVAILABLE)

    def test_client_limits_still_apply(self):
        """A client whose negotiated image budget cannot hold the frame: not shown, the planner's
        reason, never a crop past the limits."""
        from swcore import imgplan as G
        fw, _, above = near_half(640, 480)
        self.load((640, 480), kind="frame", w=fw, h=above)
        lim = G.Limits(4, 40_000, 0, 40_000, 40_000)
        page, st, _ = self.convert(limits=lim)
        im = self.drawn(page, (0, 0, fw, above))
        self.assertIsNone(im.candidate)
        self.assertNotIn("shown", st["frame_bitmaps"])

    def test_document_wide_frame(self):
        """A frame filling the whole legacy viewport (the page is only that frame): shown."""
        for vp in ((320, 240), (640, 480)):
            with self.subTest(viewport=vp):
                self.load(vp, kind="frame", w=vp[0], h=vp[1])
                page, st, img = self.convert()
                self.assertEqual(st["frame_bitmaps"], {"shown": 1})
                self.assertGreater(colour_count(img, (0, 0) + vp, green), vp[0] * vp[1] * 0.9)


class FrameShareClicks(unittest.TestCase):
    """A frame above the old threshold keeps its regions; a click on one is checked as before and
    reaches its element once."""
    VP = [640, 480]

    @classmethod
    def setUpClass(cls):
        import pagesrv
        from browsing.fonts import Fonts
        from browsing.netguard import Policy
        from browsing.worker import Worker
        from render import CLIENT_FACES
        from swcore import imgenc as E, imgplan as G
        cls.web = pagesrv.start()
        cls.port = cls.web.server_address[1]
        cls.log = []
        args = SimpleNamespace(policy=Policy([("127.0.0.1", cls.port)]), load_timeout=30, frames="show")
        conv = (Fonts(), CLIENT_FACES, E.Policy(2, deflate=True, jpeg=True),
                G.Limits(1024, 3 << 20, 1 << 20, 2 << 20, 3 << 20))
        cls.w = Worker(1, args, lambda: tuple(cls.VP), conv, lambda: 1, cls.log.append, interaction=True)
        cls.w.start()
        cls.w.ready.wait(120)
        if cls.w.browser is None:
            raise RuntimeError(cls.w.start_error)
        cls.seq = 0

    @classmethod
    def tearDownClass(cls):
        cls.w.stop()
        cls.web.shutdown()
        cls.web.server_close()
        text = "\n".join(cls.log)
        assert "internal error" not in text, text[-3000:]

    _h = FC.FrameClicks.__dict__
    results, region_object, region_at, click, frame = \
        _h["results"], _h["region_object"], _h["region_at"], _h["click"], _h["frame"]

    def load(self, vp, fh):
        type(self).VP[:] = vp
        type(self).seq += 1
        url = (f"http://127.0.0.1:{self.port}/frames-share.html?kind=frame&w={vp[0] - 8}&h={fh}"
               f"&src=frec-inner.html&n={self.seq}")
        self.w.submit({"gen": 1, "url": url, "alt": None, "reload": False, "referer": None})
        res = self.results()
        self.assertEqual(len(res), 1)
        self.assertIsNone(res[0].error, res[0].error)
        return res[0]

    def test_regions_and_click_above_the_old_threshold(self):
        from browsing.convert import BUTTON
        for vp in ((320, 240), (640, 480)):
            with self.subTest(viewport=vp):
                _, _, above = near_half(*vp)
                doc = self.load(vp, above)
                r = self.region_at(doc.page, (60, 105))          # frec-inner.html: #p
                self.assertIsNotNone(r, self.log[-12:])
                self.assertEqual(r[2], BUTTON)
                self.assertEqual(len(r[1]), 3, "a region inside a frame carries its frame chain")
                out, hits = self.click(doc, (60, 105),
                                       after=lambda pg: self.frame(pg, ["box"]).evaluate("window.hits"))
                self.assertIn(out, ("REFRESHED", "NO_CHANGE"))
                self.assertEqual(hits, ["p"], "dispatched once, to the element")


if __name__ == "__main__":
    unittest.main()
