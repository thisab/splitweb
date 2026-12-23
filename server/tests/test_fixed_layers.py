"""Viewport-fixed layers, phase 1 (PROTOCOL.md 9.6 FIXED; fixed layers). Converted from real pages
rendered by Chromium (tests/pages/fixedlayers.html, fixedclip.html, fixedmany.html): LAYER objects,
the children's parent_id and coordinates normalised by the snapshot's scroll offset, clips, the
blockers and regions per layer, the fallbacks and their counts, the bitmaps of the document and of
the layers (pixel colours), the page left as it was; then end to end through the session: a click on
a layer's button after a scroll, a document link covered and not covered by the header; and
smooth scrolling (scroll-behavior: smooth must not defeat the capture's scrolls). Needs the
Chromium sandbox (no ulimit -v); run from server/ as the other tests."""
import os
import sys
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

import tests  # noqa: E402,F401  the browser asked for, checked (D-238)
from test_interaction import EndToEnd          # noqa: E402


class FixedConvertTest(unittest.TestCase):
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

    def convert(self, name, scroll=0, acquire=None, between=None):
        """(Page, statistics) of a page scrolled to `scroll` before the capture; between: a function
        called after the capture, before the conversion."""
        from browsing.convert import Converter, capture
        from render import CLIENT_FACES
        from swcore import imgenc as E
        b = self.browser
        b.page.goto(f"http://127.0.0.1:{self.port}/{name}", wait_until="load")
        if scroll:
            b.page.evaluate(f"scrollTo(0, {scroll})")
        cap, _ = capture(b.page, b.cdp, acquire_s=acquire)
        self.cap = cap
        if between:
            between()
        conv = Converter(self.fonts, CLIENT_FACES, E.Policy(4, deflate=True, jpeg=True), None, interaction=True)
        conv.prepare(cap, page=b.page, cdp=b.cdp)
        return conv.to_page(cap, cap["url"])

    @staticmethod
    def layers(page):
        from swcore.session import P
        return [o for o in page.objects if o["op"] == P.LAYER]

    @staticmethod
    def children(page, layer):
        return [o for o in page.objects if o["parent_id"] == layer["object_id"]]

    @staticmethod
    def px(v):
        return [v_ / 64 for v_ in v]

    def urls(self, page, objs):
        from swcore.session import P
        return sorted(page.links[o["target_node"]].rsplit("?", 1)[-1] for o in objs
                      if o["op"] == P.INTERACTIVE_REGION and o["kind"] == 1)

    def test_layers(self):
        """The header and the banner become FIXED layers, in paint order, with their own children
        and regions; the fixed elements under a transformed ancestor, with a filled
        pointer-events: none box, and painted below a later positioned box stay in the
        document (counted by reason). Nothing is clipped that lies within the viewport."""
        from swcore.session import P
        page, st = self.convert("fixedlayers.html")
        lay = self.layers(page)
        self.assertEqual(len(lay), 2)
        ban, hdr = lay
        for o in lay:
            self.assertEqual((o["mode"], o["sticky_top"], o["limit_bottom"], o["parent_id"], o["clip"]),
                             (1, 0, 0, 0, None))
        self.assertEqual(self.px(ban["bounds"]), [0, 430, 640, 50])
        self.assertEqual(self.px(hdr["bounds"]), [0, 0, 640, 40])
        self.assertLess(ban["paint_order"], hdr["paint_order"])      # z-index 40, 50
        self.assertEqual((st["layers"], st["layered_objects"]), (2, 10))
        self.assertEqual(st["layer_fallbacks"], {"ancestry": 1, "paint": 1, "pointer": 1})
        # a LAYER precedes its children (9.2); paint order never decreases
        ids = {}
        for o in page.objects:
            self.assertNotIn(o["object_id"], ids)
            ids[o["object_id"]] = o
            if o["parent_id"]:
                self.assertIn(o["parent_id"], ids)
                self.assertEqual(ids[o["parent_id"]]["op"], P.LAYER)
        self.assertEqual([o["paint_order"] for o in page.objects], list(range(len(page.objects))))
        hk = self.children(page, hdr)
        self.assertEqual(sorted(o["op"] for o in hk if o["op"] != P.INTERACTIVE_REGION),
                         sorted([P.RECT, P.TEXT, P.TEXT, P.DRAW_IMAGE]))
        self.assertEqual(set(self.urls(page, hk)), {"t=hdr"})           # t=hl2 is covered by the header's shield
        bk = self.children(page, ban)
        self.assertEqual([o["kind"] for o in bk if o["op"] == P.INTERACTIVE_REGION], [P.BUTTON])
        # a child within the viewport has no clip; a RECT of the header is the header's box
        self.assertTrue(all(o["clip"] is None for o in hk + bk))
        self.assertIn([0, 0, 640, 40], [self.px(o["bounds"]) for o in hk if o["op"] == P.RECT])
        # the fallbacks are in the document, at their snapshot place
        top = [o for o in page.objects if o["parent_id"] == 0 and o["op"] == P.RECT]
        want = {(0, 260, 150, 30): (255, 255, 0), (300, 200, 120, 30): (0, 255, 255), (530, 1400, 100, 30): (0, 204, 255)}
        got = {tuple(self.px(o["bounds"])): o["fill"] for o in top if o["flags"] & 1}
        for b, c in want.items():
            self.assertEqual(got.get(b), c, (b, got))

    def test_flat_equivalent(self):
        """fixedlayers.html?flat, the comparison page of the physical scroll timing: the same objects
        at scroll 0, with no layer and no fixed element left (the scroll cost of layers alone)."""
        from swcore.session import P
        page, st = self.convert("fixedlayers.html")
        flat, fst = self.convert("fixedlayers.html?flat")
        self.assertEqual((len(self.layers(flat)), fst.get("layer_fallbacks") or {}), (0, {}))
        self.assertTrue(all(o["parent_id"] == 0 for o in flat.objects))
        drawn = lambda pg: sorted((o["op"], o.get("bounds") or o.get("dest")) for o in pg.objects
                                  if o["op"] in (P.RECT, P.DRAW_IMAGE))
        self.assertEqual(drawn(flat), drawn(page))

    def test_scrolled_capture(self):
        """A capture taken scrolled: the layers' children are normalised by the snapshot's scroll
        offset (the same coordinates as at scroll 0); the document's objects keep document
        coordinates; the scroll is restored."""
        from swcore.session import P
        p0, s0 = self.convert("fixedlayers.html")
        page, st = self.convert("fixedlayers.html", scroll=500)
        self.assertEqual(self.cap["snapshot"]["documents"][0]["scrollOffsetY"], 500)
        a, b = self.layers(p0), self.layers(page)
        self.assertEqual(len(b), 2)
        for x, y in zip(a, b):
            self.assertEqual(x["bounds"], y["bounds"])
            cx, cy = self.children(p0, x), self.children(page, y)
            self.assertEqual(len(cx), len(cy))
            for o, q in zip(cx, cy):
                for k in ("bounds", "dest", "x", "baseline", "clip"):
                    self.assertEqual(o.get(k), q.get(k), k)
        # the document's own links keep their document coordinates, the one under the header too
        docl = [o for o in page.objects if o["parent_id"] == 0 and o["op"] == P.INTERACTIVE_REGION]
        by = {page.links[o["target_node"]].rsplit("?", 1)[-1]: self.px(o["bounds"]) for o in docl}
        self.assertEqual(by["t=top"], [220, 0, 100, 30])
        self.assertEqual(by["t=l1"], [20, 400, 200, 30])
        self.assertEqual(self.browser.page.evaluate("scrollY"), 500)         # restored

    def test_blockers_per_layer(self):
        """A fixed root that became a layer cuts no document region: the document's link under
        the header keeps its whole region at scroll 0 and 500, also where a positioned box of the
        header covers the same numbers; a positioned box of the header cuts the header's own
        link (an absolutely positioned shield over t=hl2)."""
        from swcore.session import P
        for scroll in (0, 500):
            page, st = self.convert("fixedlayers.html", scroll=scroll)
            doc = [o for o in page.objects if o["parent_id"] == 0 and o["op"] == P.INTERACTIVE_REGION]
            top = [o for o in doc if page.links[o["target_node"]].endswith("t=top")]
            self.assertEqual([self.px(o["bounds"]) for o in top], [[220, 0, 100, 30]], scroll)
            hdr = self.layers(page)[1]
            self.assertNotIn("t=hl2", self.urls(page, self.children(page, hdr)))
            self.assertEqual(st["layer_fallbacks"], {"ancestry": 1, "paint": 1, "pointer": 1})

    def test_clips(self):
        """A layer's clip is reset at the root (an ancestor's overflow does not clip a fixed box) and
        cut to the viewport; the layer's bounds are its visible area within the viewport; an
        element that never shows is left in the document."""
        from swcore.session import P
        page, st = self.convert("fixedclip.html", scroll=700)
        lay = self.layers(page)
        self.assertEqual(len(lay), 2, st["layer_fallbacks"])
        fx, tall = lay
        self.assertEqual(self.px(fx["bounds"]), [200, 100, 150, 60])
        self.assertEqual(self.px(tall["bounds"]), [600, 0, 40, 480])       # -30..570 cut to the viewport
        rect = [o for o in self.children(page, fx) if o["op"] == P.RECT][0]
        self.assertEqual((self.px(rect["bounds"]), rect["clip"]), ([200, 100, 150, 60], None))
        trect = [o for o in self.children(page, tall) if o["op"] == P.RECT]
        self.assertEqual(self.px(trect[0]["bounds"]), [600, -30, 40, 600])
        self.assertEqual(self.px(trect[0]["clip"]), [0, 0, 640, 480])
        link = [o for o in self.children(page, tall) if o["op"] == P.INTERACTIVE_REGION]
        self.assertEqual([self.px(o["bounds"]) for o in link], [[600, 20, 40, 30]])
        self.assertEqual(st["layer_fallbacks"], {"offscreen": 1})

    def test_fallback_reasons(self):
        """Fixed elements under an ancestor with a filter, paint containment or will-change, an open
        modal dialog and an open popover (the top layer), and light content slotted into a shadow
        tree stay in the document; a fixed element in an open shadow tree, and a plain one, are layers."""
        page, st = self.convert("fixedfall.html")
        self.assertEqual(st["layer_fallbacks"], {"ancestry": 3, "topLayer": 2, "shadow": 1})
        self.assertEqual([self.px(o["bounds"]) for o in self.layers(page)], [[0, 10, 40, 30], [500, 10, 40, 30]])
        self.assertEqual(st["layers"], 2)
        self.assertEqual(self.browser.page.evaluate("document.querySelectorAll('[data-sw-fixed]').length"), 0)

    def test_hostile_roots(self):
        """2000 fixed boxes, each over the previous: at most FIXED_MARKS_MAX are marked (the rest
        counted as cap), at most LAYERS_MAX are weighed, and the planning stays bounded."""
        from browsing.convert import FIXED_MARKS_MAX, LAYERS_MAX
        t0 = time.monotonic()
        page, st = self.convert("fixedhostile.html")
        took = time.monotonic() - t0
        self.assertEqual(self.cap["fixed"]["roots"], FIXED_MARKS_MAX)
        self.assertEqual(self.cap["fixed"]["cap"], 2000 - FIXED_MARKS_MAX)
        # the 16 weighed ones paint below the 1936 left unmarked (in the document, above them)
        self.assertEqual(st["layer_fallbacks"], {"cap": 2000 - LAYERS_MAX, "paint": LAYERS_MAX})
        self.assertEqual(len(self.layers(page)), 0)
        self.assertLess(took, 20.0)
        self.assertEqual(self.browser.page.evaluate("document.querySelectorAll('[data-sw-fixed]').length"), 0)

    def test_document_parts_above(self):
        """What the document paints above a fixed header, where it overlaps it, keeps the header in
        the document: a pseudo-element's text in a later stacking context, a positioned
        transparent link (it receives the clicks), and a positioned box with opacity 0; also a fixed
        box that is itself left in the document before the weighing: a transparent one that catches
        the clicks (empty) and a painted one with pointer-events: none."""
        for mode, layers, fb in (("none", 1, {}), ("pseudo", 0, {"paint": 1}), ("block", 0, {"paint": 1}),
                                 ("faded", 0, {"paint": 1}), ("catch", 0, {"empty": 1, "paint": 1}),
                                 ("veil", 0, {"pointer": 1, "paint": 1})):
            page, st = self.convert(f"fixedover.html?{mode}")
            self.assertEqual(len(self.layers(page)), layers, (mode, st["layer_fallbacks"]))
            self.assertEqual(st["layer_fallbacks"], fb, mode)

    def test_clipping_ancestors(self):
        """A fixed box under an ancestor with clip-path, a mask, clip: rect() on a positioned box, or
        in an inline <svg> (a foreignObject) is not a layer: those clip it (or are its bitmap)."""
        page, st = self.convert("fixedancestry.html")
        self.assertEqual(len(self.layers(page)), 1)
        self.assertEqual(st["layer_fallbacks"], {"ancestry": 4})

    def test_page_marker(self):
        """The page's own data-sw-fixed attributes are neither taken for marks nor removed: a
        scrolling element that carries one is not a root, a fixed box that carries one stays in the
        document (counted), and both keep their values."""
        page, st = self.convert("fixedmark.html")
        self.assertEqual(len(self.layers(page)), 1)
        self.assertEqual(st["layer_fallbacks"], {"marker": 1})
        self.assertEqual(self.browser.page.evaluate(
            "['sc', 'own', 'plain'].map(i => document.getElementById(i).getAttribute('data-sw-fixed'))"),
            ["mine", "x", None])

    def test_layer_pixels_need_the_snapshot_scroll(self):
        """A layer's bitmap is taken only where the snapshot had the page: if the page has been
        scrolled since, it is a placeholder (never a crop of another place); the document's is
        still taken."""
        from swcore.session import P
        page, st = self.convert("fixedlayers.html", scroll=500,
                                between=lambda: self.browser.page.evaluate("scrollTo(0, 0)"))
        hdr = self.layers(page)[1]
        lay = [o for o in self.children(page, hdr) if o["op"] == P.DRAW_IMAGE]
        doc = [o for o in page.objects if o["parent_id"] == 0 and o["op"] == P.DRAW_IMAGE]
        self.assertIsNone(page.images[lay[0]["image_id"]].candidate)
        self.assertIsNotNone(page.images[doc[0]["image_id"]].candidate)
        self.assertEqual(st["unreachable"], 1)

    def test_shot_source(self):
        """A capture that carries a full-page screenshot (its pixels are not the live page's): no
        layers, every root stays in the document, counted."""
        from browsing.convert import Converter, capture
        from render import CLIENT_FACES
        from swcore import imgenc as E
        b = self.browser
        b.page.goto(f"http://127.0.0.1:{self.port}/fixedlayers.html", wait_until="load")
        cap, _ = capture(b.page, b.cdp, full_shot=True, acquire_s=None)
        self.assertTrue(cap["screenshot"])
        conv = Converter(self.fonts, CLIENT_FACES, E.Policy(4, deflate=True, jpeg=True), None, interaction=True)
        conv.prepare(cap, page=b.page, cdp=b.cdp)
        page, st = conv.to_page(cap, cap["url"])
        self.assertEqual((self.layers(page), st["layers"]), ([], 0))
        self.assertEqual(st["layer_fallbacks"], {"ancestry": 1, "source": 4})
        self.assertTrue(all(o["parent_id"] == 0 for o in page.objects))

    def test_cap(self):
        """At most 16 layers per document: the rest stay in the document, counted."""
        page, st = self.convert("fixedmany.html")
        self.assertEqual(len(self.layers(page)), 16)
        self.assertEqual((st["layers"], st["layer_fallbacks"]), (16, {"cap": 4}))
        from swcore.session import P
        rects = [o for o in page.objects if o["parent_id"] == 0 and o["op"] == P.RECT and o["flags"] & 1]
        self.assertEqual(len(rects), 4)                    # the last four, flattened

    def pixels(self, page, o):
        """{(x, y): (r, g, b)} of the image a DRAW_IMAGE draws (fmt 4: B, G, R rows padded to 4)."""
        from swcore import imgenc as E
        c = page.images[o["image_id"]].candidate
        raw = c.data(E.RAW)
        st = E.stride(c.width, 4)
        return {(x, y): (raw[y * st + x * 3 + 2], raw[y * st + x * 3 + 1], raw[y * st + x * 3])
                for y in range(c.height) for x in range(c.width)}

    def test_bitmaps(self):
        """The document's bitmaps never hold a layer's pixels, also where the layer covers them in
        the snapshot (a canvas under the header at scroll 0 is all blue, the header being red);
        the layer's own bitmap is as the layer shows it (green)."""
        from swcore.session import P
        for scroll in (0, 300):
            page, st = self.convert("fixedlayers.html", scroll=scroll)
            hdr = self.layers(page)[1]
            doc = [o for o in page.objects if o["parent_id"] == 0 and o["op"] == P.DRAW_IMAGE]
            lay = [o for o in self.children(page, hdr) if o["op"] == P.DRAW_IMAGE]
            self.assertEqual((len(doc), len(lay)), (1, 1), scroll)
            self.assertEqual(self.px(doc[0]["dest"]), [0, 0, 200, 30])
            self.assertEqual(set(self.pixels(page, doc[0]).values()), {(0, 0, 255)}, scroll)
            self.assertEqual(self.px(lay[0]["dest"]), [590, 5, 40, 30])
            self.assertEqual(set(self.pixels(page, lay[0]).values()), {(0, 255, 0)}, scroll)
            self.assertEqual(st["not_captured"], {}, scroll)
            self.assertEqual((st["layer_tiles"] > 0, st["capture_stopped"]), (True, None))
            self.assertEqual(self.browser.page.evaluate("scrollY"), scroll)

    def test_page_untouched(self):
        """After a capture and its conversion the page holds no marker, no hidden element and no
        capture global (in the capture's world or the page's), and is scrolled as it was."""
        from browsing.world import World
        page, st = self.convert("fixedlayers.html", scroll=300)
        b = self.browser
        self.assertEqual(b.page.evaluate("""() => ({marks: document.querySelectorAll('[data-sw-fixed]').length,
            opacity: [...document.querySelectorAll('#hdr,#ban,#tfix,#pe,#under')].map(e => e.style.opacity),
            globals: Object.keys(globalThis).filter(k => k.startsWith('__sw')), scroll: scrollY})"""),
                         {"marks": 0, "opacity": [""] * 5, "globals": [], "scroll": 300})
        w = World.of(b.cdp)
        self.assertEqual(w.run("() => [Object.keys(globalThis).filter(k => k.startsWith('__sw')),"
                               " Object.getOwnPropertyNames(document).filter(k => k.startsWith('__sw'))]"),
                         [[], []])
        self.assertEqual(len(self.layers(page)), 2)

    def test_smooth_scrolling(self):
        """scroll-behavior: smooth on the page does not defeat the capture's scrolls: the
        acquisition pass restores the scroll at once (the snapshot is taken at 0), every bitmap
        is taken (none unreachable), and the page is not left scrolling."""
        page, st = self.convert("smoothscroll.html", acquire=9.0)
        self.assertEqual(self.cap["snapshot"]["documents"][0]["scrollOffsetY"], 0)
        self.assertIsNotNone(self.cap["lazy"]["pass"])
        self.assertEqual((st["unreachable"], st["fallback_tiles"], st["not_captured"], st["bitmaps"]), (0, 0, {}, 2))
        time.sleep(1.0)
        self.assertEqual(self.browser.page.evaluate("scrollY"), 0)


class FixedEndToEnd(EndToEnd):
    SERVER_ARGS = ["--late-recapture", "0"]

    def test_clicks(self):
        """A click on the banner's button with the layer's id after a scroll is dispatched to the
        button; a document link at a scroll where the header does not cover it is followed; the
        same link where the header covers it, sent in layer 0 as a client does when it hit no
        layer, is STALE and nothing is clicked. Also: the document's link under the header at scroll
        0 has its region, and the log counts the layers."""
        page = "fixedlayers.html"
        acts = [self.url(page), "wait:2", "ckind:button#1@500",
                self.url(page), "wait:2", "ckind:link#3@300",
                self.url(page), "wait:2", "ckind:link#3@380",
                self.url(page), "wait:2", "ckind:link#1",
                self.url(page), "wait:2", "ckind:link#8@200"]
        out = self.check(*acts)
        st = self.steps(out)
        first = st[self.url(page)]
        regions = [ln for ln in first if ln.startswith("region ")]
        self.assertEqual(sum(1 for ln in regions if "t=top" in ln), 1, regions)       # not cut by the header
        self.assertEqual([ln.split()[2] for ln in regions].count("LINK"), 8)
        b = st["ckind:button#1@500"]
        self.assertTrue(self.result(b).startswith("RESULT 1 NAVIGATED"), b)
        self.assertIn("result.html?t=banner", self.docs(b)[0])
        far = st["ckind:link#3@300"]
        self.assertTrue(self.result(far).startswith("RESULT 2 NAVIGATED"), far)
        self.assertIn("result.html?t=l1", self.docs(far)[0])
        covered = st["ckind:link#3@380"]                       # viewport y 35: the header (0..40)
        self.assertTrue(self.result(covered).startswith("RESULT 3 STALE"), covered)
        self.assertFalse(self.docs(covered))
        under = st["ckind:link#1"]                             # t=top at scroll 0: under the header
        self.assertTrue(self.result(under).startswith("RESULT 4 STALE"), under)
        self.assertFalse(self.docs(under))
        hdr = st["ckind:link#8@200"]                           # the header's own link, in its layer
        self.assertTrue(self.result(hdr).startswith("RESULT 5 NAVIGATED"), hdr)
        self.assertIn("result.html?t=hdr", self.docs(hdr)[0])

    def test_smooth_click(self):
        """A click after the client's scroll on a page with scroll-behavior: smooth: the scroll
        is instantaneous, so it is reached, and the link is followed; the bitmaps are all there
        (the document registered its two images, none drawn as a placeholder)."""
        out = self.check(self.url("smoothscroll.html"), "wait:3", "ckind:link#2@1000")
        st = self.steps(out)
        doc = st[self.url("smoothscroll.html")]
        images = [ln for ln in doc if ln.startswith("images:")]
        self.assertEqual(len(images), 1, doc)
        self.assertRegex(images[0], r"^images: registered 1:\w+ 2:\w+; freed -; placeholders -$")
        res = st["ckind:link#2@1000"]
        self.assertTrue(self.result(res).startswith("RESULT 1 NAVIGATED"), res)
        self.assertIn("result.html?t=smooth", self.docs(res)[0])

    def result(self, lines):
        return next((ln for ln in lines if ln.startswith("RESULT ")), None)

    def docs(self, lines):
        return [ln for ln in lines if ln.startswith("document ")]


class FixedLogTest(EndToEnd):
    """The server's log: the layers and the fallbacks counted by reason, the reason a covered click
    stopped, no text of the page. One test, which stops the server to read its log."""
    SERVER_ARGS = ["--late-recapture", "0"]
    stopped = False

    def test_log(self):
        page = self.url("fixedlayers.html")
        out = self.check(page, "wait:2", "ckind:link#3@380")           # viewport y 35: the header covers it
        self.assertIn("RESULT 1 STALE", out)
        import subprocess
        time.sleep(2)
        self.srv.terminate()
        try:
            log = self.start + self.srv.communicate(timeout=30)[0]
        except subprocess.TimeoutExpired:
            self.srv.kill()
            log = self.start + self.srv.communicate()[0]
        type(self).stopped = True
        self.check_log(log)
        self.assertRegex(log, r"2 fixed layers \(10 objects\), 1 ancestry, 1 paint, 1 pointer left in the document")
        self.assertIn("stale: another element is at the point (div)", log)
        self.assertNotIn("data-sw-fixed", log)

    @classmethod
    def tearDownClass(cls):
        if not cls.stopped:
            return super().tearDownClass()
        cls.web.shutdown()
        cls.web.server_close()


class MarkTest(unittest.TestCase):
    def test_mark_without_result(self):
        """A marking script that returns nothing, or throws, gives an error entry (which makes the
        caller unmark), never a failure of its own."""
        from browsing.convert import mark_fixed

        class Silent:
            def run(self, src, arg=None):
                return None

        class Throws:
            def run(self, src, arg=None):
                raise RuntimeError("no context")
        for w, why in ((Silent(), "no result"), (Throws(), "no context")):
            r = mark_fixed(w, "mark", "tok")
            self.assertEqual((r["roots"], r["error"], r["token"]), (0, why, "tok"))
        self.assertEqual(mark_fixed(Silent(), "unmark", "tok"), 0)


if __name__ == "__main__":
    unittest.main()
