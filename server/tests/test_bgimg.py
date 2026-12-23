"""Tile grids and CSS background images: the census (D2), flat bitmaps (D3), the log notes (D1),
background bitmaps of bare boxes (D-223), and the fidelity of tile grids measured by pixels,
Chromium's screenshot against the conversion drawn on the host (tests/render.py), never by
bitmap counts or encodings alone.

tests/pages/bgimg.html, a 3x3 grid of 96 px tiles in a fixed dialog with an instruction and a
Submit button, one variant each:
  F1 <img> tiles                         drawn (Chromium's pixels)
  F2 <div> tiles with background images   drawn from Chromium's pixels (D-223)
  F3 <button> tiles with background images        idem
  F4 <label> tiles over hidden checkboxes          idem
  F5 <img> tiles fading in (opacity transition)   drawn as Chromium shows them then: blank,
                                                  reported as flat (D3)
  F6 <canvas> tiles                       drawn
  F7 <img> tiles in an overflow: hidden container: drawn up to the clip
  F8 background images under foreground content: an opaque caption bar, text on the image,
     a translucent bar, child boxes, a gradient with text, image-set() and a ::before image
  census: one box per background-image case
  rules, root, many, big, mixed: the eligibility rules, caps and refusals of D-223
F8's boxes with content over their image stay without it (phase 1 draws bare boxes only).

Run from server/: ../.venv/bin/python -m unittest tests.test_bgimg
(SPLITWEB_TEST_BROWSER=headed for the headed backend.)
"""
import io
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

import tests  # noqa: E402,F401  the browser asked for, checked (D-238)

BOX_JS = ("(id) => { const e = document.getElementById(id); if (!e) return null;"
          " const r = e.getBoundingClientRect();"
          " return [Math.round(r.left + scrollX), Math.round(r.top + scrollY), Math.round(r.width), Math.round(r.height)]; }")
DRAWN_MAE = 3.0         # per tile: Chromium's pixels, cropped and drawn back
MISSING_MAE = 40.0      # per tile: a photograph-like image against a blank tile


class Classifier(unittest.TestCase):
    def test_layers(self):
        from browsing.convert import bg_layers
        cases = {
            "none": (),
            "": (),
            'url("a.png")': ("url",),
            'url("data:image/svg+xml,<svg a=\'(1,2)\'>"), linear-gradient(red, blue)': ("url", "gradient"),
            'image-set(url("a") 1x, url("b") 2x)': ("image-set",),
            '-webkit-image-set(url("x") 1x)': ("image-set",),
            "repeating-radial-gradient(circle, rgb(1, 2, 3) 0px, red 10px), conic-gradient(red, blue)":
                ("gradient", "gradient"),
            "-webkit-linear-gradient(top, red, blue)": ("gradient",),
            'cross-fade(url("a"), url("b"), 50%)': ("other",),
            'url("a\\"b,c(")': ("url",),
            "paint(foo)": ("other",),
            'url("unterminated': ("url",),
        }
        for v, want in cases.items():
            self.assertEqual(bg_layers(v), want, v)

    def test_long_value(self):
        """A data: URL of a megabyte costs one find per quoted string, not a scan per character."""
        import time
        from browsing.convert import bg_layers
        v = 'url("data:image/png;base64,' + "A" * (1 << 20) + '"), linear-gradient(red, blue)'
        t0 = time.perf_counter()
        self.assertEqual(bg_layers(v), ("url", "gradient"))
        self.assertLess(time.perf_counter() - t0, 0.05)


class Notes(unittest.TestCase):
    def test_paint_note(self):
        """D1: the lines of captures other than a load carry the bitmaps by kind and the boxes clipped out."""
        from browsing.worker import paint_note
        st = {"bitmaps": 3, "bitmap_kinds": {"img": 2, "svg": 1}, "bitmap_reused": 1,
              "not_captured": {"UNAVAILABLE": 1}, "clipped_out": 4}
        self.assertEqual(paint_note(st), "; 3 bitmaps {'img': 2, 'svg': 1} (1 reused, not captured "
                                         "{'UNAVAILABLE': 1}), 4 clipped out")
        self.assertEqual(paint_note({}), "; 0 bitmaps {} (0 reused, not captured 0), 0 clipped out")

    def test_bg_and_flat_notes(self):
        from browsing.worker import bg_note, flat_note
        self.assertEqual(bg_note({}), "")
        self.assertEqual(bg_note({"bg_images": {"boxes": 0}}), "")
        self.assertEqual(flat_note({"flat_bitmaps": {"checked": 0}}), "")
        b = {"boxes": 2, "in_view": 1, "pseudo": 1, "layers": {"url": 1, "gradient": 1}, "in_bitmap": 0,
             "text_clip": 0, "candidates": 2, "bare": 1, "with_content": 1, "by_element": {"DIV": 1, "::before": 1},
             "area": 100, "ms": 0.1}
        self.assertIn("2 candidates (1 bare, 1 with content over them)", bg_note({"bg_images": b}))
        r = {"candidates": 2, "eligible": 1, "excluded": {"content over it": 1}, "requested": 1, "px": 50,
             "drawn": 1, "refused": {}, "images": 1, "encoded_bytes": 30, "stored_bytes": 80, "decoded_bytes": 150,
             "ms": 0.1}
        self.assertIn("background bitmaps (D-223): 1 eligible of 2, excluded {'content over it': 1}, 1 requested "
                      "(50 px), 1 drawn", bg_note({"bg_images": b, "bg_render": r}))
        f = {"count": 1, "checked": 4, "kinds": {"img": 1}, "translucent": 1, "transitions": 1, "animated": 0, "ms": 0.2}
        self.assertEqual(flat_note({"flat_bitmaps": f}), "; 1 flat bitmaps of 4 checked {'img': 1} (1 translucent, "
                                                         "1 with transitions, 0 animated), 0.2 ms")


class BgImageTest(unittest.TestCase):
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

    def convert(self, variant):
        """(page, stats, Chromium's viewport pixels, the conversion's pixels) of a variant, both
        int16 arrays of 480 x 640 x 3; the screenshot is taken right after the capture."""
        import numpy as np
        from PIL import Image
        from browsing.convert import Converter, capture
        from render import CLIENT_FACES, render
        from swcore import imgenc as E
        b = self.browser
        b.page.goto(f"http://127.0.0.1:{self.port}/bgimg.html?{variant}", wait_until="load")
        b.page.wait_for_timeout(300)
        cap, _ = capture(b.page, b.cdp)
        conv = Converter(self.fonts, CLIENT_FACES, E.Policy(4, deflate=True, jpeg=True), None, interaction=True)
        conv.prepare(cap, page=b.page, cdp=b.cdp)
        page, st = conv.to_page(cap, cap["url"])
        shot = np.asarray(Image.open(io.BytesIO(b.page.screenshot())).convert("RGB"), dtype=np.int16)
        split = np.asarray(render(page, self.fonts, fmt=4, height=480).convert("RGB"), dtype=np.int16)
        return page, st, shot[:480, :640], split[:480, :640]

    def box(self, el):
        return self.browser.page.evaluate(BOX_JS, el)

    def tile_mae(self, shot, split, k, bottom=None):
        """Mean absolute difference over tile k (within the viewport and above bottom, if given)."""
        x, y, w, h = self.box(f"t{k}")
        y1 = min(y + h, 480, bottom if bottom is not None else 480)
        if y1 <= y:
            return None
        return float(abs(shot[y:y1, x:x + w] - split[y:y1, x:x + w]).mean())

    def test_census(self):
        """D2: url(), image-set() (both spellings), gradients (linear, repeating radial, conic), a
        url and a gradient on one box, a box with text, an <img> with a background (inside its
        bitmap), background-clip: text, ::before and ::after, and a box below the viewport; a hidden
        and a clipped-out box are not counted."""
        page, st, _, _ = self.convert("census")
        b = dict(st["bg_images"])
        b.pop("ms")
        self.assertEqual(b, {"boxes": 13, "in_view": 12, "pseudo": 2,
                             "layers": {"url": 7, "image-set": 2, "gradient": 5},
                             "in_bitmap": 1, "text_clip": 1, "candidates": 11,
                             "by_element": {"DIV": 8, "SPAN": 1, "::before": 1, "::after": 1},
                             "area": 15200, "bare": 10, "with_content": 1})
        r = st["bg_render"]
        self.assertEqual((r["candidates"], r["eligible"], r["excluded"], r["drawn"]),
                         (11, 10, {"content over it": 1}, 10))
        self.assertEqual(st["bitmap_kinds"], {"img": 1, "effect": 1, "background": 10})
        self.assertEqual(st["clipped_out"], 1)

    def test_drawn(self):
        """F1 <img>, F6 <canvas>, F7 <img> clipped by its container: every tile matches Chromium."""
        for v, kind in (("f1", "img"), ("f6", "canvas"), ("f7", "img")):
            with self.subTest(v):
                page, st, shot, split = self.convert(v)
                self.assertEqual(st["bitmap_kinds"], {kind: 9})
                self.assertEqual(st["bg_images"]["boxes"], 0)
                bottom = self.box("grid")[1] + 250 if v == "f7" else None
                maes = [self.tile_mae(shot, split, k, bottom) for k in range(9)]
                for k, m in enumerate(maes):
                    if v == "f7" and k >= 6:
                        self.assertIsNotNone(m)         # the third row is partly visible
                    self.assertLessEqual(m, DRAWN_MAE, (v, k, maes))
                if v == "f7":
                    # below the clip, beside the Submit button, both show the dialog's own background
                    x, y, w, _ = self.box("grid")
                    area = (slice(y + 252, y + 300), slice(x + 110, x + w))
                    self.assertLessEqual(float(abs(shot[area] - split[area]).mean()), DRAWN_MAE)

    def test_backgrounds(self):
        """F2-F4: tiles made of div, button or label boxes with background images are drawn from
        Chromium's pixels (D-223) and match it; each tile is one image, after the box's own colour."""
        from swcore.session import P
        for v, name in (("f2", "DIV"), ("f3", "BUTTON"), ("f4", "LABEL")):
            with self.subTest(v):
                page, st, shot, split = self.convert(v)
                b, r = st["bg_images"], st["bg_render"]
                self.assertEqual((b["candidates"], b["bare"], b["in_view"], b["by_element"], b["layers"]),
                                 (9, 9, 9, {name: 9}, {"url": 9}))
                self.assertEqual((r["eligible"], r["requested"], r["drawn"], r["images"], r["excluded"], r["refused"]),
                                 (9, 9, 9, 9, {}, {}))
                self.assertEqual(r["px"], 9 * 96 * 96)
                self.assertEqual(st["bitmap_kinds"], {"background": 9})
                for k in range(9):
                    self.assertLessEqual(self.tile_mae(shot, split, k), DRAWN_MAE, (v, k))
                    x, y, w, h = self.box(f"t{k}")
                    i_img = [i for i, o in enumerate(page.objects) if o["op"] == P.DRAW_IMAGE
                             and tuple(c // 64 for c in o["dest"]) == (x, y, w, h)]
                    i_rect = [i for i, o in enumerate(page.objects) if o["op"] == P.RECT
                              and tuple(c // 64 for c in o["bounds"]) == (x, y, w, h)]
                    self.assertEqual(len(i_img), 1, (v, k))
                    self.assertTrue(i_rect and i_rect[0] < i_img[0], (v, k))       # colour first, image over it

    def test_off_keeps_regions(self):
        """With background bitmaps off the tiles are blank (as before D-223); on or off, the
        interactive regions and every other object are the same: the images are added, nothing else."""
        from browsing import convert as C
        from swcore.session import P
        for v in ("f3", "f4", "rules"):
            with self.subTest(v):
                on, st_on, _, _ = self.convert(v)
                C.BACKGROUNDS = False
                try:
                    off, st_off, shot, split = self.convert(v)
                finally:
                    C.BACKGROUNDS = True
                self.assertEqual(st_off["bg_render"]["excluded"].get("off"), st_off["bg_render"]["candidates"])
                self.assertEqual(st_off.get("bitmap_kinds", {}).get("background", 0), 0)
                strip = lambda pg: [(o["op"], o.get("bounds"), o.get("kind"), o.get("target_node"))
                                    for o in pg.objects if o["op"] != P.DRAW_IMAGE]
                self.assertEqual(strip(on), strip(off))
                added = sum(1 for o in on.objects if o["op"] == P.DRAW_IMAGE) - \
                    sum(1 for o in off.objects if o["op"] == P.DRAW_IMAGE)
                self.assertEqual(added, st_on["bg_render"]["drawn"])
                if v == "f3":
                    for k in range(9):
                        self.assertGreaterEqual(self.tile_mae(shot, split, k), MISSING_MAE, k)

    def test_fade(self):
        """F5: <img> tiles whose opacity transition has not progressed are blank in Chromium's pixels
        at the capture; the conversion shows the same, and D3 reports them as flat, translucent and
        with transitions."""
        page, st, shot, split = self.convert("f5")
        f = st["flat_bitmaps"]
        self.assertEqual((f["count"], f["checked"], f["kinds"], f["translucent"], f["transitions"], f["animated"]),
                         (9, 9, {"img": 9}, 9, 9, 0))
        for k in range(9):
            self.assertLessEqual(self.tile_mae(shot, split, k), DRAWN_MAE)
        _, st1, _, _ = self.convert("f1")           # the same images, shown: none flat
        self.assertEqual(st1["flat_bitmaps"]["count"], 0)

    def test_foreground(self):
        """F8: the backgrounds are missing, what is over them is drawn natively, once: the opaque
        bar and its text match Chromium; text and child boxes are where Chromium has them."""
        from swcore.session import P
        page, st, shot, split = self.convert("f8")
        b = st["bg_images"]
        self.assertEqual((b["candidates"], b["with_content"], b["bare"], b["pseudo"], b["layers"], b["by_element"]),
                         (9, 7, 2, 1, {"url": 7, "gradient": 1, "image-set": 1}, {"DIV": 8, "::before": 1}))
        r = st["bg_render"]
        self.assertEqual((r["eligible"], r["drawn"], r["excluded"]), (2, 2, {"content over it": 7}))
        for k in (7, 8):                    # image-set() and ::before, bare: drawn
            self.assertLessEqual(self.tile_mae(shot, split, k), DRAWN_MAE, k)
        texts = [o["text"] for o in page.objects if o["op"] == P.TEXT]
        for k in (1, 2, 3, 7):
            self.assertEqual(texts.count(b"Tile %d" % k), 1, texts)
        badges = [o for o in page.objects if o["op"] == P.RECT and o["flags"] & 1 and o["fill"] == (208, 0, 0)]
        self.assertEqual(len(badges), 3)
        x, y, w, h = self.box("t0")
        bar = (slice(y + h - 22, y + h), slice(x, x + w))
        self.assertLessEqual(float(abs(shot[bar] - split[bar]).mean()), 12.0)   # glyphs differ a little
        for k in (0, 3):                    # content over the image: not drawn in phase 1
            x, y, w, h = self.box(f"t{k}")
            top = (slice(y, y + 60), slice(x + 24, x + 70))         # no foreground content there
            self.assertGreaterEqual(float(abs(shot[top] - split[top]).mean()), MISSING_MAE, k)

    def test_rules(self):
        """The eligibility rules: a box overlapped by a later sibling, with a fixed attachment, or
        smaller than 4 px is left out; over an earlier sibling, with text clipped to nothing or an
        invisible child, inside a fixed layer, under a fixed layer (faded while captured), clipped
        by its container, or a button: drawn, and equal to Chromium's pixels."""
        from swcore.session import P
        page, st, shot, split = self.convert("rules")
        r = st["bg_render"]
        self.assertEqual((r["candidates"], r["eligible"], r["drawn"], r["excluded"]),
                         (11, 8, 8, {"fixed attachment": 1, "small": 1, "overlapped": 1}))
        self.assertEqual(st["layers"], 1)

        def mae(el):
            x, y, w, h = self.box(el)
            return float(abs(shot[y:y + h, x:x + w] - split[y:y + h, x:x + w]).mean())

        for el in ("r1", "r3", "r6", "r7", "r8", "r9", "r10", "r11"):
            self.assertLessEqual(mae(el), DRAWN_MAE, el)
        for el in ("r2", "r4"):
            self.assertGreaterEqual(mae(el), MISSING_MAE, el)
        ids = {o["object_id"]: o for o in page.objects}

        def draw_at(el):
            x, y, w, h = self.box(el)
            return [o for o in page.objects if o["op"] == P.DRAW_IMAGE and tuple(c // 64 for c in o["dest"])[2:] == (w, h)
                    and abs(o["dest"][0] // 64 - x) <= 1 and abs(o["dest"][1] // 64 - y) <= 1]

        (icon,) = draw_at("r8")                                     # inside the header's layer
        self.assertEqual(ids[icon["parent_id"]]["op"], P.LAYER)
        (under,) = draw_at("r9")                                    # in the document, under the layer
        self.assertEqual(under["parent_id"], 0)
        (r3,) = draw_at("r3")
        green = [o for o in page.objects if o["op"] == P.RECT and o["flags"] & 1 and o["fill"] == (0, 170, 0)]
        self.assertTrue(green and green[0]["paint_order"] < r3["paint_order"])
        x, y, w, _ = self.box("r10")                                # clipped to its container's 40 px
        (r10,) = [o for o in page.objects if o["op"] == P.DRAW_IMAGE and o["dest"][0] // 64 == x and o["dest"][1] // 64 == y]
        self.assertEqual(r10["dest"][3] // 64, 40)
        regions = [o for o in page.objects if o["op"] == P.INTERACTIVE_REGION and o["kind"] == P.BUTTON]
        self.assertEqual(len(regions), 1)                           # the button keeps its region

    def test_root(self):
        """The body's background image (the canvas) is never a background bitmap."""
        page, st, _, _ = self.convert("root")
        self.assertEqual(st["bg_render"]["excluded"], {"root": 1})
        self.assertEqual(st.get("bitmap_kinds", {}).get("background", 0), 0)

    def test_caps(self):
        """At most BG_MAX bitmaps and BG_PX_MAX pixels per document, top to bottom, before any
        capture; identical boxes share one image."""
        from browsing import convert as C
        page, st, _, _ = self.convert("many")
        r = st["bg_render"]
        self.assertEqual((r["candidates"], r["requested"], r["drawn"], r["excluded"], r["images"]),
                         (300, C.BG_MAX, C.BG_MAX, {"cap count": 300 - C.BG_MAX}, 5))
        page, st, _, _ = self.convert("big")
        r = st["bg_render"]
        self.assertEqual((r["requested"], r["px"], r["excluded"]), (6, 6 * 600 * 400, {"cap pixels": 2}))
        self.assertLessEqual(r["px"], C.BG_PX_MAX)

    def test_capture_bound(self):
        """Background bitmaps may make the capture visit at most BG_NEW_BANDS viewport heights that no
        other bitmap needs: twelve boxes 600 px apart on a page without other images, four drawn."""
        from browsing import convert as C
        page, st, _, _ = self.convert("spread")
        r = st["bg_render"]
        self.assertEqual((r["candidates"], r["requested"], r["drawn"], r["excluded"]),
                         (12, C.BG_NEW_BANDS, C.BG_NEW_BANDS, {"cap capture": 12 - C.BG_NEW_BANDS}))

    def test_refused_without_placeholder(self):
        """Under a client budget with room for three tile images, the <img> tiles come first; the
        background tiles are refused and draw nothing: no placeholder, no image, no other object."""
        from browsing.convert import Converter, capture
        from render import CLIENT_FACES
        from swcore import imgenc as E, imgplan as G
        from swcore.session import P
        b = self.browser
        b.page.goto(f"http://127.0.0.1:{self.port}/bgimg.html?mixed", wait_until="load")
        b.page.wait_for_timeout(300)
        cap, _ = capture(b.page, b.cdp)
        lim = G.Limits(1024, 40000, 34000, 6000, 40000)        # room 6,000: C2 admits 3 tiles of 27,648
        conv = Converter(self.fonts, CLIENT_FACES, E.Policy(4, deflate=True, jpeg=True), lim, interaction=True)
        conv.prepare(cap, page=b.page, cdp=b.cdp)
        page, st = conv.to_page(cap, cap["url"])
        r = st["bg_render"]
        self.assertEqual(st["bitmap_kinds"], {"img": 3})
        self.assertEqual((r["requested"], r["drawn"], r["refused"]), (6, 0, {"CACHE_FULL": 6}))
        self.assertEqual(st["not_captured"], {})
        draws = [o for o in page.objects if o["op"] == P.DRAW_IMAGE]
        self.assertEqual(len(draws), 3)
        self.assertTrue(all(page.images[o["image_id"]].candidate is not None for o in draws))

    def test_fill(self):
        """D-224: a box whose only background image is a gradient, with text standing directly on it,
        is filled with the mean of the stops when that raises the worst contrast ratio by 0.5 at
        least from below 4.5; an adequate background (white, or the box's own colour), a fill that
        would not help, an image, text on a box of its own, or another colour space: unchanged."""
        from browsing import convert as C
        from swcore.session import P
        page, st, shot, split = self.convert("fill")
        f = dict(st["bg_fill"])
        f.pop("ms", None)
        self.assertEqual(f, {"considered": 8, "filled": 1, "adequate": 2, "no gain": 1, "not one gradient": 2,
                             "no text on it": 1, "unparsed": 1})

        def fills_at(el):
            x, y, w, h = self.box(el)
            return [o["fill"] for o in page.objects if o["op"] == P.RECT and o["flags"] & 1
                    and tuple(c // 64 for c in o["bounds"]) == (x, y, w, h)]

        self.assertEqual(fills_at("g1"), [(20, 60, 125)])
        self.assertEqual(fills_at("g7"), [(34, 34, 34)])            # its own colour is kept
        for el in ("g2", "g3", "g4", "g5", "g6", "g8"):
            self.assertEqual(fills_at(el), [], el)
        C.BG_FILL = False
        try:
            _, st_off, shot_off, split_off = self.convert("fill")
        finally:
            C.BG_FILL = True
        self.assertEqual(st_off["bg_fill"], {"considered": 0, "filled": 0})
        x, y, w, h = self.box("g1")
        on = float(abs(shot[y:y + h, x:x + w] - split[y:y + h, x:x + w]).mean())
        off = float(abs(shot_off[y:y + h, x:x + w] - split_off[y:y + h, x:x + w]).mean())
        self.assertLess(on, off / 4)                                # much closer to Chromium

    def test_fill_f8(self):
        """F8's gradient tile with white text on it is filled; its other tiles with content are not."""
        from browsing import convert as C
        page, st, shot, split = self.convert("f8")
        self.assertEqual(st["bg_fill"]["filled"], 1)
        on = self.tile_mae(shot, split, 6)
        C.BG_FILL = False
        try:
            _, _, shot_off, split_off = self.convert("f8")
        finally:
            C.BG_FILL = True
        self.assertLess(on, self.tile_mae(shot_off, split_off, 6) / 3)
        self.assertGreaterEqual(self.tile_mae(shot, split, 0), MISSING_MAE)

    def test_log_notes(self):
        """The D1-D3 notes of a real conversion hold counts and names only: no URL, host or query."""
        from browsing.worker import bg_note, flat_note, paint_note
        for v in ("f8", "census", "f5"):
            _, st, _, _ = self.convert(v)
            line = paint_note(st) + bg_note(st) + flat_note(st)
            for bad in ("photo", "http", "127.0.0.1", "seed", "url(", "data:"):
                self.assertNotIn(bad, line, v)


if __name__ == "__main__":
    unittest.main()
