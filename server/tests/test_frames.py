"""Frames (D-212): with frames "show", each visible <iframe>/<frame> box is a bitmap of Chromium's
pixels, planned after the page's other images, within a per-document cap, never clickable;
with "off" (the default) nothing is shown, as before. Local pages only (server/tests/pages):
a same-origin frame, a frame of another site (127.0.0.1 and localhost: its own process where
Chromium isolates sites, as under the headed backend), srcdoc, nested frames, overlays, hidden
and clipped frames, many frames, a frame over half the page (shown, D-230), a frame that moves and grows, and
frames below the first viewport (taken through the viewport tiles of D-191 C2).

Run from server/: ../.venv/bin/python -m unittest tests.test_frames
(SPLITWEB_TEST_BROWSER=headed for the headed backend.)
"""
import os
import sys
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

import tests  # noqa: E402,F401  the browser asked for, checked (D-238)

BOX_JS = ("(id) => { const r = document.getElementById(id).getBoundingClientRect();"
          " return [Math.round(r.left + scrollX), Math.round(r.top + scrollY), Math.round(r.width), Math.round(r.height)]; }")


def colour_count(img, box, test):
    """Pixels of the rendered page inside box (x, y, w, h) for which test(rgb) holds."""
    x, y, w, h = box
    crop = img.crop((x, y, x + w, y + h))
    return sum(1 for p in crop.getdata() if test(p))


def red(p):
    return p[0] > 180 and p[1] < 70 and p[2] < 70


def green(p):
    return p[1] > 130 and p[0] < 70 and p[2] < 70


def blue(p):
    return p[2] > 180 and p[0] < 70 and p[1] < 70


class FramesTest(unittest.TestCase):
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

    def load(self, name):
        p = self.browser.page
        p.goto(f"http://127.0.0.1:{self.port}/{name}", wait_until="load")
        p.wait_for_timeout(300)

    def convert(self, frames="show", limits=None, draw=True):
        from browsing.convert import Converter, capture
        from render import CLIENT_FACES, render
        from swcore import imgenc as E
        b = self.browser
        cap, _ = capture(b.page, b.cdp)
        conv = Converter(self.fonts, CLIENT_FACES, E.Policy(4, deflate=True, jpeg=True), limits,
                         interaction=True, frames=frames)
        conv.prepare(cap, page=b.page, cdp=b.cdp)
        page, st = conv.to_page(cap, cap["url"])
        img = render(page, self.fonts, fmt=4) if draw else None
        return page, st, img

    def box(self, el):
        return self.browser.page.evaluate(BOX_JS, el)

    def draws_at(self, page, box):
        """The DRAW_IMAGE objects whose destination is exactly box (x, y, w, h) px."""
        from swcore.session import P
        x, y, w, h = box
        return [o for o in page.objects if o["op"] == P.DRAW_IMAGE
                and tuple(v // 64 for v in o["dest"]) == (x, y, w, h)]

    def regions_over(self, page, box):
        from swcore.session import P
        x, y, w, h = box
        out = []
        for o in page.objects:
            if o["op"] != P.INTERACTIVE_REGION:
                continue
            rx, ry, rw, rh = (v / 64 for v in o["bounds"])
            if rx < x + w and rx + rw > x and ry < y + h and ry + rh > y:
                out.append(o)
        return out

    def test_off_by_default(self):
        """frames "off": no bitmap and no region for any frame, as before D-212; the report still
        counts the frames."""
        from browsing.convert import Converter
        self.assertEqual(Converter.__init__.__defaults__[-1], "off")
        self.load("frames.html")
        page, st, img = self.convert(frames="off")
        for el in ("same", "cross", "doc", "nest"):
            bx = self.box(el)
            self.assertEqual(self.draws_at(page, bx), [], el)
            self.assertEqual(colour_count(img, bx, red) + colour_count(img, bx, green), 0, el)
        self.assertEqual(st["frames"]["states"], {"omitted": 4})
        self.assertEqual(st.get("frame_bitmaps"), {})

    def test_shown(self):
        """frames "show": the same-origin, cross-site, srcdoc and nested frames are drawn from
        Chromium's pixels at their boxes; the nested frame's own frame is inside its parent's
        pixels. Text around them stays native."""
        from swcore.session import P
        self.load("frames.html")
        page, st, img = self.convert()
        for el, test in (("same", red), ("cross", red), ("doc", green), ("nest", red)):
            bx = self.box(el)
            self.assertEqual(len(self.draws_at(page, bx)), 1, el)
            self.assertGreater(colour_count(img, bx, test), 1000, el)
        self.assertGreater(colour_count(img, self.box("nest"), green), 1000)    # the outer frame's own block
        self.assertEqual(st["frames"]["states"], {"asked": 4})
        self.assertEqual(st["frame_bitmaps"], {"shown": 4})
        self.assertEqual(st["bitmap_kinds"].get("frame"), 4)
        texts = [o["text"] for o in page.objects if o["op"] == P.TEXT]
        self.assertIn(b"TOP TEXT", texts)
        self.assertIn(b"AFTER THE FRAMES", texts)
        self.assertFalse(any(b"INNER FRAME TEXT" in t for t in texts))     # inside the bitmap only
        # every frame is listed, with its host only; the cross-site one is outside the snapshot
        # when Chromium isolates sites (headed backend), inside it otherwise
        hosts = sorted(e[1] for e in st["frames"]["listed"])
        self.assertEqual(hosts, ["127.0.0.1", "127.0.0.1", "localhost", "srcdoc"])
        from tests import BROWSER
        self.assertEqual(st["frames"]["outside_snapshot"], 1 if BROWSER == "headed" else 0)

    def test_overlays_and_no_regions(self):
        """An element positioned over a frame is drawn above the frame's bitmap. A frame is never a
        region, even with role=button and cursor:pointer, and the click check refuses a point on a
        frame inside a link (D-212: no click acts inside a frame)."""
        from browsing.interact import INTERACT_JS
        self.load("frames-overlay.html")
        page, st, img = self.convert()
        under, over = self.box("under"), self.box("over")
        self.assertGreater(colour_count(img, over, blue), over[2] * over[3] * 0.9)
        self.assertGreater(colour_count(img, under, red), 1000)
        self.assertEqual(self.regions_over(page, self.box("pointer")), [])
        self.assertEqual(self.regions_over(page, under), [])
        # the link's region covers its text and the frame it contains; the hit test refuses the frame
        link = self.browser.page.query_selector("#wrap")
        inlink = self.box("inlink")
        a = {"op": "click", "kind": 1, "x": inlink[0] + 150, "y": inlink[1] + 60, "sx": 0, "sy": 0,
             "phase": "hit", "layer": None, "multiline": False, "line_break": False, "submit": False}
        r = link.evaluate(INTERACT_JS, a)
        self.assertEqual(r.get("r"), "stale", r)
        self.assertIn("a frame is at the point", r.get("why", ""))
        wrap = self.box("wrap")
        r = link.evaluate(INTERACT_JS, dict(a, x=wrap[0] + 20, y=wrap[1] + 8))
        self.assertEqual(r.get("r"), "ok", r)

    def test_hidden_and_clipped(self):
        """Hidden, transparent, empty, undisplayed and clipped-out frames: no bitmap, each state
        reported."""
        self.load("frames-hidden.html")
        page, st, img = self.convert()
        self.assertEqual(st.get("frame_bitmaps"), {})
        states = st["frames"]["states"]
        self.assertEqual(states.get("hidden"), 2)          # visibility:hidden, opacity:0
        self.assertEqual(states.get("no box"), 2)          # display:none, 0x0
        self.assertEqual(states.get("clipped"), 1)
        self.assertEqual(colour_count(img, (0, 0, 640, img.height), red), 0)

    def test_cap_and_planning_order(self):
        """Twenty small frames: FRAME_MAX are captured and the rest are UNAVAILABLE placeholders;
        the content image below them is planned before every frame (the client's image budget
        and the capture time go to content first)."""
        from browsing.bitmaps import FRAME_MAX
        self.load("frames-many.html")
        page, st, img = self.convert()
        self.assertEqual(st["frames"]["states"], {"asked": 20})
        self.assertEqual(st["frame_bitmaps"], {"shown": FRAME_MAX, "UNAVAILABLE": 20 - FRAME_MAX})
        self.assertEqual(st["frames_over_cap"], 20 - FRAME_MAX)
        kinds = [b["kind"] for b in st["boxes"]]
        self.assertIn("img", kinds)
        self.assertLess(kinds.index("img"), kinds.index("frame"))
        self.assertTrue(all(k == "frame" for k in kinds[kinds.index("frame"):]))
        photo = self.draws_at(page, self.box("photo"))
        self.assertEqual(len(photo), 1)
        self.assertIsNotNone(page.images[photo[0]["image_id"]].candidate)
        # admission follows planner order (C2, test_convert): content images take the room first

    def test_over_page_share(self):
        """A frame over half the page's area is shown (D-230: the half-page rule is not applied to
        frames; FRAME_PX_MAX bounds them), taken through the viewport tiles."""
        self.load("frames-big.html")
        page, st, img = self.convert()
        b = self.box("big")
        d = self.draws_at(page, b)
        self.assertEqual(len(d), 1)
        self.assertIsNotNone(page.images[d[0]["image_id"]].candidate)
        self.assertEqual(st["frame_bitmaps"], {"shown": 1})
        self.assertGreater(colour_count(img, b, green), b[2] * b[3] * 0.9)

    def test_geometry_and_viewport_tiles(self):
        """A frame that moves and grows between two captures is drawn at its new box with its own
        pixels; frames far below the first viewport are taken through the viewport tiles (D-191 C2);
        a loading=lazy frame is reported as such."""
        self.load("frames-geometry.html")
        page, st, img = self.convert()
        b1 = self.box("mover")
        self.assertEqual(len(self.draws_at(page, b1)), 1)
        below = self.box("below")
        self.assertGreater(below[1], 1400)
        self.assertEqual(len(self.draws_at(page, below)), 1)
        self.assertGreater(colour_count(img, below, red), 1000)
        self.assertTrue(any(e[6] == 1 for e in st["frames"]["listed"]))      # the lazy one
        self.browser.page.evaluate("move()")
        time.sleep(0.3)
        page2, st2, img2 = self.convert()
        b2 = self.box("mover")
        self.assertGreater(b2[1] - b1[1], 30)              # moved down (margins collapse)
        self.assertEqual(b2[3], 140)
        self.assertEqual(len(self.draws_at(page2, b2)), 1)
        self.assertEqual(self.draws_at(page2, b1), [])
        self.assertGreater(colour_count(img2, b2, red), 1000)


if __name__ == "__main__":
    unittest.main()
