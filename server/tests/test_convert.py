"""Conversion tests: pixel packing, and real pages from server/tests/pages rendered by
Chromium and converted (needs the sandbox; no ulimit -v). Text positions are compared
with Chromium's own character boxes (Range.getClientRects): drift at most 1/2 px.

Run from server/: ../.venv/bin/python -m unittest discover -s tests -t .
"""
import functools
import http.server
import os
import random
import sys
import threading
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

from swcore.session import encode_pixels  # noqa: E402
from browsing.convert import pack  # noqa: E402
from tests import ENV  # noqa: E402

PAGES = os.path.join(HERE, "pages")

# every character of every text node: [x, top, char] (Chromium's layout, full precision)
CHARS_JS = r"""() => {
  const out = [], w = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
  const r = document.createRange();
  for (let n = w.nextNode(); n; n = w.nextNode()) {
    for (let i = 0; i < n.data.length; i++) {
      if (/\s/.test(n.data[i])) continue;
      r.setStart(n, i); r.setEnd(n, i + 1);
      const rs = r.getClientRects();
      if (rs.length) out.push([rs[0].left + scrollX, rs[0].top + scrollY, n.data[i]]);
    }
  }
  return out;
}"""


class PackTest(unittest.TestCase):
    def test_formats_match_reference(self):
        from PIL import Image
        rnd = random.Random(1)
        img = Image.new("RGB", (7, 5))
        img.putdata([(rnd.randrange(256), rnd.randrange(256), rnd.randrange(256)) for _ in range(35)])
        palette = [(0, 0, 0), (255, 255, 255), (255, 0, 0), (0, 255, 0), (0, 0, 255), (128, 128, 128)]
        for fmt in (1, 2, 3, 4):
            ref = encode_pixels(7, 5, lambda x, y: img.getpixel((x, y)), fmt, palette)
            got = pack(img, fmt, palette)
            self.assertEqual(got, ref, fmt)


class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *a):
        pass


class ConvertTest(unittest.TestCase):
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
        cls.alive = cls.browser.close()
        cls.srv.shutdown()

    def convert(self, name, fmt=4, limits=None, cap=None):
        from browsing.convert import Converter, capture
        from render import CLIENT_FACES
        from swcore import imgenc as E
        b = self.browser
        if cap is None:
            b.page.goto(f"http://127.0.0.1:{self.port}/{name}", wait_until="load")
            cap, _ = capture(b.page, b.cdp)
        conv = Converter(self.fonts, CLIENT_FACES, E.Policy(fmt, deflate=True, jpeg=True), limits)
        conv.prepare(cap, page=b.page, cdp=b.cdp)
        page, st = conv.to_page(cap, cap["url"])
        self.cap = cap
        return page, st, b.page.evaluate(CHARS_JS)

    def test_color_scheme(self):
        """The context states the light scheme (D-111), and a page that sets its own dark
        background keeps it: dark document background, light text."""
        from swcore.session import P
        self.assertTrue(self.browser.page.evaluate("matchMedia('(prefers-color-scheme: light)').matches"))
        page, st, _ = self.convert("dark.html")
        self.assertEqual(page.bg, (16, 20, 24))
        texts = {o["text"]: o["color"] for o in page.objects if o["op"] == P.TEXT}
        self.assertEqual(texts[b"Light text on a page that sets its own dark background."], (232, 238, 244))
        self.assertEqual(texts[b"This line is green under the light scheme."], (0, 255, 0))   # the light-scheme rule applies
        self.assertGreater(min(texts[b"A card with a modern colour syntax."]), 180)    # oklch, resolved

    def test_content_visibility(self):
        """content-visibility: auto content outside the viewport is revealed before the
        capture (its text present, above its section's background in paint order, at
        Chromium's geometry, its link clickable); content-visibility: hidden stays out."""
        from swcore.session import P
        page, st, _ = self.convert("cvis.html")
        self.assertEqual(self.cap["revealed"], 3)
        objs = page.objects
        texts = {o["text"]: o for o in objs if o["op"] == P.TEXT}
        for t in (b"CVLINE one", b"CVLINE nested", b"CVLINE far", b"CVLINK target"):
            self.assertIn(t, texts)
        self.assertFalse(any(b"CVHIDDEN" in t for t in texts))
        js = ("(id) => { const r = document.getElementById(id).getBoundingClientRect();"
              " return [r.left + scrollX, r.top + scrollY, r.width, r.height]; }")
        b = self.browser.page
        self.assertEqual(page.h // 64, b.evaluate("document.documentElement.scrollHeight"))
        whites = [o for o in objs if o["op"] == P.RECT and o["flags"] & 1 and o["fill"] == (255, 255, 255)]
        for t, el in ((b"CVLINE one", "l1"), (b"CVLINE nested", "l2"), (b"CVLINE far", "l3")):
            o = texts[t]
            x, y, w, h = b.evaluate(js, el)
            self.assertLessEqual(abs(o["x"] / 64 - x), 1, t)
            self.assertTrue(y <= o["baseline"] / 64 <= y + h, t)
            under = [r for r in whites if r["bounds"][1] <= o["baseline"] <= r["bounds"][1] + r["bounds"][3]]
            self.assertTrue(under, t)
            self.assertTrue(all(r["paint_order"] < o["paint_order"] for r in under), t)
        x, y, w, h = b.evaluate(js, "lk")
        regs = [o for o in objs if o["op"] == P.INTERACTIVE_REGION and page.links[o["target_node"]].endswith("/target.html")]
        self.assertEqual(len(regs), 1)
        rx, ry, rw, rh = (v / 64 for v in regs[0]["bounds"])
        for got, want in ((rx, x), (ry, y), (rx + rw, x + w), (ry + rh, y + h)):
            self.assertLessEqual(abs(got - want), 1)
        # content hidden on purpose keeps its own setting
        self.assertEqual(b.evaluate("getComputedStyle(document.querySelector('.cvh')).contentVisibility"), "hidden")

    def test_transparent_text(self):
        """Fully transparent glyphs: nothing drawn unless an effect shows them (a stroke:
        solid glyphs in its colour; a background clipped to the text or a shadow:
        Chromium's pixels). The fill colour is -webkit-text-fill-color. Links stay."""
        from swcore.session import P
        page, st, _ = self.convert("textfx.html")
        texts = {o["text"]: o["color"] for o in page.objects if o["op"] == P.TEXT}
        for t in (b"GHOSTTEXT", b"GHOSTLINK", b"GRADIENT", b"SOLIDCLIP", b"SHADOWED"):
            self.assertNotIn(t, texts)
        self.assertEqual(texts[b"OUTLINED"], (200, 0, 0))
        self.assertEqual(texts[b"FILLSTROKE"], (0, 0, 255))
        self.assertEqual(texts[b"FILLGREEN"], (0, 128, 0))
        self.assertEqual(texts[b"HALFTEXT"], (128, 128, 128))
        self.assertEqual((st["transparent_text"], st["stroke_text"], st["effect_text"]), (2, 2, 3))
        self.assertEqual(st["bitmap_kinds"].get("effect"), 3)
        self.assertFalse([o for o in page.objects if o["op"] == P.RECT and o["fill"] == (255, 0, 0)])
        self.assertTrue(any(page.links[o["target_node"]].endswith("/ghost-link")
                            for o in page.objects if o["op"] == P.INTERACTIVE_REGION))

    def test_color_syntax(self):
        """Colours Chromium serializes as oklch, oklab, lab, lch or color() are resolved
        through Chromium (capture()), for text, fills and borders."""
        from swcore.session import P
        page, st, _ = self.convert("colors.html")
        self.assertEqual(st["unknown_colors"], 0)
        texts = {o["text"]: o["color"] for o in page.objects if o["op"] == P.TEXT}
        near = lambda c, want, tol=3: all(abs(a - b) <= tol for a, b in zip(c, want))
        for t in (b"OKLCH", b"OKLAB", b"LAB", b"LCH"):
            self.assertTrue(near(texts[t], (255, 0, 0)), (t, texts[t]))
        self.assertTrue(near(texts[b"LINEAR"], (124, 124, 124)), texts[b"LINEAR"])
        r, g, bl = texts[b"PTHREE"]
        self.assertTrue(g > 100 and r < 40 and bl < 40, texts[b"PTHREE"])
        self.assertTrue(near(texts[b"MIXED"], (128, 0, 128), 1), texts[b"MIXED"])
        self.assertNotIn(b"CLEAR", texts)
        rects = [o for o in page.objects if o["op"] == P.RECT]
        self.assertTrue(any(o["flags"] & 1 and near(o["fill"], (0, 255, 0), 6) for o in rects),
                        [o["fill"] for o in rects])
        self.assertTrue(any(near(o["borders"][0][2], (255, 0, 0)) and o["borders"][0][0] == 4 * 64
                            for o in rects))

    def test_white_space(self):
        """Spaces and tabs are kept where white-space-collapse preserves them (pre,
        pre-wrap, break-spaces; tabs sized by tab-size, as Chromium lays them out), and
        collapsed elsewhere: each marker starts where Chromium draws it."""
        from swcore.session import P
        page, st, _ = self.convert("ws.html")
        js = """(m) => { const w = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
          for (let t; (t = w.nextNode()); ) { const i = t.data.indexOf(m); if (i < 0) continue;
            const r = document.createRange(); r.setStart(t, i); r.setEnd(t, i + 1);
            const b = r.getBoundingClientRect(); return [b.left + scrollX, b.top + scrollY]; } }"""
        texts = [o for o in page.objects if o["op"] == P.TEXT]
        for m in "ABCDEFGHIJKLMN":
            mark = b"MARK" + m.encode()
            o = next(o for o in texts if mark in o["text"])
            i = o["text"].index(mark)
            got = (o["x"] + sum(o["advances"][:i])) / 64
            want = self.browser.page.evaluate(js, mark.decode())
            self.assertLessEqual(abs(got - want[0]), 1, (mark, o["text"], got, want))
        starts = {m: next(o["text"] for o in texts if b"MARK" + m in o["text"]) for m in (b"A", b"G", b"I", b"L", b"M")}
        self.assertTrue(starts[b"A"].startswith(b"    MARKA"))
        self.assertTrue(starts[b"G"].startswith(b"        MARKG"))
        self.assertTrue(starts[b"I"].startswith(b"   MARKI"))
        self.assertTrue(starts[b"L"].startswith(b"MARKL"))        # collapsed
        self.assertTrue(starts[b"M"].startswith(b"MARKM"))
        self.assertFalse([o for o in texts if not o["text"].strip()])   # no box of white space alone

    def test_bitmaps(self):
        """Selective bitmap fallback (D-096) on the fidelity fixture: inline SVG drawn as
        a bitmap at its box, its text not converted, identical bitmaps shared, the
        capture limits applied from the top (D-137 U6), never a page-sized bitmap."""
        from swcore.session import P
        from swcore import imgenc as E, imgplan as G, imgsrc as S
        page, st, _ = self.convert("fidelity.html", fmt=2)
        kinds = st["bitmap_kinds"]
        self.assertGreaterEqual(kinds.get("svg", 0), 4, kinds)     # circle, diagram, the same icon twice
        self.assertEqual((kinds.get("img"), kinds.get("canvas"), kinds.get("mask")), (1, 1, 1), kinds)
        texts = b" ".join(o["text"] for o in page.objects if o["op"] == P.TEXT)
        self.assertNotIn(b"1234", texts)        # the diagram's <text>: inside its bitmap
        self.assertNotIn(b"5678", texts)
        self.assertGreater(st["replaced_text"], 0)
        self.assertNotIn(b"HIDDENCOPY", texts)  # CSS clip: rect(1px, 1px, 1px, 1px)
        self.assertGreaterEqual(st["bitmap_reused"], 1)
        draws = [o for o in page.objects if o["op"] == P.DRAW_IMAGE]
        box = self.browser.page.evaluate(
            "() => { const r = document.getElementById('diagram').getBoundingClientRect();"
            " return [r.left + scrollX, r.top + scrollY, r.width, r.height]; }")
        want = tuple(v * 64 for v in (round(box[0]), round(box[1]),
                                      round(box[0] + box[2]) - round(box[0]),
                                      round(box[1] + box[3]) - round(box[1])))
        self.assertIn(want, [o["dest"] for o in draws])
        same = self.browser.page.evaluate(
            "() => [...document.querySelectorAll('svg.same')].map(e => { const r = e.getBoundingClientRect();"
            " return [Math.round(r.left + scrollX), Math.round(r.top + scrollY)]; })")
        ids = {o["dest"][:2]: o["image_id"] for o in draws}
        a, b = (ids[(x * 64, y * 64)] for x, y in same)
        self.assertEqual(a, b)                  # one image, drawn twice
        area = page.w * page.h
        self.assertTrue(all(o["dest"][2] * o["dest"][3] <= area / 2 for o in draws))
        # every DRAW_IMAGE names an image of the page: a candidate (RAW size = S) or a reason
        for o in draws:
            im = page.images[o["image_id"]]
            self.assertIsNotNone(im.candidate, o)
            c = im.candidate
            self.assertEqual((c.width * 64, c.height * 64), tuple(o["dest"][2:]))
            self.assertEqual(c.size(E.RAW), E.decoded_size(c.width, c.height, E.RGB555))
        # C2 (D-137 U6): with room for a few crops (16 x (A - R)), the top ones are captured
        # in planner order, the others are CACHE_FULL without capture
        room = 1200
        lim = G.Limits(64, room + 100, 100, room, room + 100)
        page2, st2, _ = self.convert(None, fmt=2, limits=lim, cap=self.cap)
        made = [im for im in page2.images.values() if im.candidate is not None]
        refused = [im for im in page2.images.values() if im.candidate is None]
        self.assertTrue(made and refused)
        self.assertEqual({im.reason for im in refused} - {G.TOO_LARGE}, {G.CACHE_FULL})
        self.assertGreater(st2["not_captured"]["CACHE_FULL"], 0)
        self.assertLessEqual(sum(c.s for c in (im.candidate for im in made)), S.C2_FACTOR * room)
        self.assertLess(len(made), sum(1 for im in page.images.values() if im.candidate is not None))
        # the CACHE_FULL ones still have their DRAW_IMAGE (a placeholder at send time)
        keys = {o["image_id"] for o in page2.objects if o["op"] == P.DRAW_IMAGE}
        self.assertTrue(all(im.key in keys for im in refused))
        # C1: no room at all: nothing captured, every image TOO_LARGE
        page3, st3, _ = self.convert(None, fmt=2, limits=G.Limits(1, 0, 0, 0, 0), cap=self.cap)
        self.assertTrue(page3.images)
        self.assertTrue(all(im.candidate is None and im.reason == G.TOO_LARGE
                            for im in page3.images.values()))
        self.assertEqual(st3.get("captures", 0), 0)

    def drift(self, page, chars):
        """Largest distance between a TEXT character's origin and Chromium's box of the
        same character on the same line."""
        rows = {}
        for x, top, ch in chars:
            rows.setdefault(ch.upper(), []).append((x, top))
        worst, n = 0.0, 0
        for o in page.objects:
            if o["op"] != 0x0302:
                continue
            size = page.fonts[o["font_id"]][1] / 64
            x = o["x"]
            for c, a in zip(o["text"].decode("cp1252"), o["advances"]):
                if c not in " ?":
                    base = o["baseline"] / 64
                    cand = [abs(cx - x / 64) for cx, top in rows.get(c.upper(), ())
                            if 0 < base - top < size * 1.3]
                    self.assertTrue(cand, f"{c!r} of {o['text']!r} not found near its line")
                    if min(cand) > 0.5 and ENV.get("SW_VERBOSE"):
                        print(f"drift {min(cand):.2f} at {c!r} in {o['text'][:60]!r}")
                    worst, n = max(worst, min(cand)), n + 1
                x += a
        return worst, n

    def test_unicode(self):
        """Checkpoint 3.3 (D-098) on the fidelity fixture: compatible characters in
        windows-1252, invisible ones dropped, mathematical letters in their face, the
        rest as Chromium's pixels at their places, fonts mapped inside a shadow root and
        on a pseudo-element, and no "?" left where a bitmap could be made."""
        from swcore.session import P
        page, st, _ = self.convert("fidelity.html", fmt=2)
        objs = page.objects
        texts = [o for o in objs if o["op"] == P.TEXT]
        joined = b" ".join(o["text"] for o in texts)
        for want in (b"a-b", b"5-3", b"f'(x)", b"2*3", b"a\xb7b", b"1/2", b"thin space",
                     b"zerowidth", b"joiner", b"bom", b"hyphen", b"shadow text", b"[1] "):
            self.assertIn(want, joined)
        self.assertEqual(st["replaced_chars"], 0)
        self.assertNotIn(b"?", joined.replace(b"O(n log n)", b""))
        self.assertGreaterEqual(st["dropped_chars"], 6)
        self.assertGreaterEqual(st["math_letters"], 7)          # T n a b h a a (and MathML's)
        self.assertGreater(st["bitmap_kinds"].get("glyph", 0), 10)
        self.assertNotIn("font", st["bitmap_kinds"])         # pseudo-element and shadow fonts mapped
        # math italic T in Times New Roman Italic (face 7 in CLIENT_FACES)
        it = [o for o in texts if o["text"] == b"T" and page.fonts[o["font_id"]][0] == 7]
        self.assertTrue(it, "italic T")
        # x and q with a mark (no windows-1252 form): bitmaps, spaces in the text
        self.assertIn(b"Mark:    .", joined)

    def test_shaping(self):
        """Joiners, marks and contextual forms keep Chromium's shaping (D-098): a run of
        unsupported characters is measured and drawn as one shaped string, so its
        bitmap covers Chromium's box of it, and the text after it stays in place."""
        from swcore.session import P
        page, st, _ = self.convert("fidelity.html", fmt=2)
        boxes = self.browser.page.evaluate("""() => Object.fromEntries(['ar', 'ar2', 'hi', 'after'].map(id => {
            const r = document.getElementById(id).getBoundingClientRect();
            return [id, [r.left + scrollX, r.top + scrollY, r.right + scrollX, r.bottom + scrollY]]; }))""")
        draws = [o["dest"] for o in page.objects if o["op"] == P.DRAW_IMAGE]
        for key in ("ar", "ar2", "hi"):
            x0, y0, x1, y1 = boxes[key]
            near = [d for d in draws if abs(d[1] / 64 + d[3] / 128 - (y0 + y1) / 2) < 6
                    and d[0] / 64 < x1 and d[0] / 64 + d[2] / 64 > x0]
            self.assertTrue(near, key)
            left = min(d[0] for d in near) / 64
            right = max(d[0] + d[2] for d in near) / 64
            self.assertLessEqual(left, x0 + 1, key)      # the run's bitmap covers the word
            self.assertGreaterEqual(right, x1 - 1, key)
        ax0, ay0, _, ay1 = boxes["after"]
        found = []
        for o in page.objects:
            if o["op"] == P.TEXT and b"after" in o["text"] and ay0 <= o["baseline"] / 64 <= ay1:
                i = o["text"].index(b"after")
                found.append((o["x"] + sum(o["advances"][:i])) / 64)
        self.assertTrue(found)
        self.assertLessEqual(min(abs(f - ax0) for f in found), 0.5)
        self.assertIn(b"office", b" ".join(o["text"] for o in page.objects if o["op"] == P.TEXT))

    def test_text(self):
        page, st, chars = self.convert("text.html")
        worst, n = self.drift(page, chars)
        self.assertGreater(n, 300)
        self.assertLessEqual(worst, 0.5, f"drift {worst:.3f} px")
        # Ω ≈ → 漢 字: Chromium's pixels at their places (D-098), none left as "?"
        self.assertEqual((st["glyph_chars"], st["replaced_chars"]), (5, 0))
        self.assertEqual(st["bitmap_kinds"].get("glyph"), 4)   # 漢字 is one bitmap
        texts = b" ".join(o["text"] for o in page.objects if o["op"] == 0x0302)
        self.assertIn(b"italic and", texts)
        self.assertIn(b"TRANSFORMED TO UPPER CASE", texts)
        self.assertIn("café".encode("cp1252"), texts)
        faces = {f[0] for f in page.fonts.values()}
        self.assertTrue({1, 2, 3, 5, 9} <= faces, faces)   # Arial regular/bold/italic, Times, Courier
        self.assertTrue(any(f[3] & 1 for f in page.fonts.values()), "underlined link font")
        self.assertEqual(page.title, b"Splitweb test: text")

    def test_boxes(self):
        page, st, chars = self.convert("boxes.html")
        worst, _ = self.drift(page, chars)
        self.assertLessEqual(worst, 0.5, f"drift {worst:.3f} px")
        self.assertEqual(st["images"], 3)      # two <img> and the small masked icon (D-096)
        self.assertEqual(st["bitmap_kinds"], {"img": 2, "mask": 1})
        self.assertEqual(page.bg, (0xf6, 0xf6, 0xef))
        texts = [o for o in page.objects if o["op"] == 0x0302]
        self.assertFalse(any(b"invisible" in o["text"] for o in texts))
        clipped = [o for o in texts if o["clip"]]
        self.assertTrue(clipped and all(o["header_flags"] == 1 for o in clipped))
        rects = [o for o in page.objects if o["op"] == 0x0301]
        self.assertIn((128, 128, 255), [r["fill"] for r in rects])   # rgba(0,0,255,.5) over white
        self.assertNotIn((51, 51, 51), [r["fill"] for r in rects if r["flags"] & 1])  # masked icon
        self.assertEqual(st["masked"], 0)      # the small masked icon is a bitmap now (D-096)
        self.assertIn(2, [b[1] for r in rects for b in r["borders"]])  # dashed
        self.assertIn(3, [b[1] for r in rects for b in r["borders"]])  # dotted
        imgs = [o for o in page.objects if o["op"] == 0x0303]
        sizes = sorted((page.images[o["image_id"]].candidate.width,
                        page.images[o["image_id"]].candidate.height) for o in imgs)
        self.assertEqual(sizes, [(20, 20), (24, 16), (48, 32)])     # masked icon, two <img>
        self.assertGreater(page.h, 1500 * 64)
        orders = [o["paint_order"] for o in page.objects]
        self.assertEqual(orders, sorted(orders))

    def test_links(self):
        page, st, _ = self.convert("links.html")
        regions = [o for o in page.objects if o["op"] == 0x0304]
        objs = page.objects
        self.assertEqual([o["paint_order"] for o in objs], list(range(len(objs))))
        self.assertTrue(all(o["op"] == 0x0304 for o in objs[len(objs) - len(regions):]),
                        "regions come after everything drawn")
        origin = f"http://127.0.0.1:{self.port}/"

        def at(x, y):
            hit = [o for o in regions if o["bounds"][0] <= x * 64 < o["bounds"][0] + o["bounds"][2]
                   and o["bounds"][1] <= y * 64 < o["bounds"][1] + o["bounds"][3]]
            return page.links[hit[-1]["target_node"]] if hit else None

        self.assertEqual(at(20, 20), origin + "text.html")
        self.assertEqual(at(20, 50), origin + "boxes.html?from=links")
        self.assertEqual(at(20, 80), origin + "redirect?to=/text.html")
        self.assertEqual(at(310, 170), origin + "links.html#far")
        self.assertEqual(at(310, 80), origin + "text.html")          # target=_blank: same session
        self.assertIsNone(at(310, 110))                              # javascript:
        self.assertIsNone(at(310, 140))                              # mailto:
        self.assertEqual(st["links_other_scheme"], 2)
        wrapped = [o for o in regions if page.links[o["target_node"]] == origin + "boxes.html"
                   and 120 * 64 <= o["bounds"][1] < 250 * 64]
        self.assertGreaterEqual(len(wrapped), 3, "one region per line of the wrapped link")
        self.assertEqual(at(30, 275), origin + "boxes.html")         # image link
        self.assertEqual(at(190, 340), origin + "text.html")         # block link, beyond its text
        self.assertIsNone(at(310, 318), "a box drawn over a link hides it")
        self.assertGreaterEqual(st["regions_covered"], 1)
        for o in regions:
            self.assertTrue(o["text"].startswith((b"http://127.0.0.1:", b"http://10.0.0.1/")), o["text"])

    def test_regions_follow_hit_test(self):
        """D-200 (G10 A1-11): a LINK region is made only where the browser's own hit test
        reaches the link (its centre and corners): none for pointer-events: none (a descendant
        that sets auto keeps its own), none under a positioned box, transparent or with opacity
        0, that receives the hit test; a box without pointer events, an inert box, and the
        link's own positioned parts (a stretched link's ::after, an icon) hide nothing."""
        page, st, _ = self.convert("hittest.html")
        regions = [o for o in page.objects if o["op"] == 0x0304]
        found = {}
        for o in regions:
            url = page.links[o["target_node"]]
            found.setdefault(url.split("?")[-1], []).append(o)
        self.assertEqual(sorted(found), ["child", "icon", "inertunder", "inside", "plain", "stretched", "through"],
                         sorted(found))
        hit = """([x, y]) => { const e = document.elementFromPoint(x, y); const a = e && e.closest('a');
                                return a ? a.href.split('?').pop() : null; }"""
        for key, objs in found.items():
            for o in objs:
                x, y, w, h = (v / 64 for v in o["bounds"])
                for px, py in ((x + w / 2, y + h / 2), (x + 1.5, y + 1.5), (x + w - 1.5, y + 1.5),
                               (x + 1.5, y + h - 1.5), (x + w - 1.5, y + h - 1.5)):
                    self.assertEqual(self.browser.page.evaluate(hit, [px, py]), key, (key, o["bounds"], px, py))
        self.assertGreaterEqual(st["regions_covered"], 2)


if __name__ == "__main__":
    unittest.main()
