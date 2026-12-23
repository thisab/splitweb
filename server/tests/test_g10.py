"""G10 remediation (D-191): the capture defects found in human acceptance (D8-VALIDATION §11.15), on
local pages rendered by Chromium (needs the sandbox; no ulimit -v):
- C1, lazy images: native and script-driven lazy loading acquired within bounds; an image still
  loading, or without a source, sent as an UNAVAILABLE placeholder, never as a crop of what is
  behind it; a feed that grows as it is scrolled is not followed; the page's scroll restored;
- C2, viewport capture: the same pixels as the former capture beyond the viewport; fixed and
  sticky elements not baked into crops further down; images taller than the viewport stitched;
  the capture stopped by the request's deadline or by a slow call, with placeholders and a
  document still produced; a tall page within bounds;
- C3, page-controlled element properties: elements whose `style` a page redefines do not stop
  the capture, and get their font mapping through the browser's own accessors;
- X3: tests/compare.py's emulated session builds a document again.
Run from server/: ../.venv/bin/python -m unittest tests.test_g10
"""
import io
import os
import sys
import time
import unittest
from types import SimpleNamespace

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

import tests  # noqa: E402,F401  the browser asked for, checked (D-238)


def photo_key(w, h, seed):
    from PIL import Image
    import pagesrv
    from swcore.imgsrc import pixel_key
    return pixel_key(Image.open(io.BytesIO(pagesrv.photo_png(w, h, seed))).convert("RGB"))


class G10Test(unittest.TestCase):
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
        """As the worker loads a page: a fresh tab, the load event, then network idle (bounded)."""
        from browsing.worker import SETTLE_MAX_MS
        from playwright.sync_api import TimeoutError as PT
        b = self.browser
        b.fresh_page()
        b.page.goto(f"http://127.0.0.1:{self.port}/{name}", wait_until="load", timeout=30000)
        try:
            b.page.wait_for_load_state("networkidle", timeout=SETTLE_MAX_MS)
        except PT:
            pass
        return b.page

    def convert(self, cap, method="viewport", deadline=None, fmt=4):
        from browsing.convert import Converter
        from render import CLIENT_FACES
        from swcore import imgenc as E
        b = self.browser
        conv = Converter(self.fonts, CLIENT_FACES, E.Policy(fmt, deflate=True, jpeg=True))
        conv.prepare(cap, page=b.page, cdp=b.cdp, deadline=deadline, method=method)
        return conv.to_page(cap, cap["url"])

    def box(self, sel):
        r = self.browser.page.evaluate(
            "(s) => { const r = document.querySelector(s).getBoundingClientRect();"
            " return [r.left + scrollX, r.top + scrollY, r.width, r.height]; }", sel)
        x0, y0 = round(r[0]), round(r[1])
        return tuple(v * 64 for v in (x0, y0, round(r[0] + r[2]) - x0, round(r[1] + r[3]) - y0))

    def image_at(self, page, sel):
        """The image drawn at the box of the element sel (its ImageIn)."""
        from swcore.session import P
        want = self.box(sel)
        for o in page.objects:
            if o["op"] == P.DRAW_IMAGE and o["dest"] == want:
                return page.images[o["image_id"]]
        self.fail(f"no DRAW_IMAGE at the box of {sel} {want}")

    def scroll(self):
        return self.browser.page.evaluate("() => [scrollX, scrollY]")

    # ------------------------------------------------------------------ C1

    def test_lazy_images_acquired(self):
        from browsing.convert import ACQUIRE_MAX_S, capture
        from swcore import imgplan as G
        page = self.load("lazy.html")
        before = page.evaluate("() => [...document.images].filter(i => i.complete && i.naturalWidth > 2).length")
        t0 = time.monotonic()
        cap, _ = capture(page, self.browser.cdp)
        took = time.monotonic() - t0
        lz = cap["lazy"]
        self.assertLessEqual(lz["ms"], ACQUIRE_MAX_S * 1000 + 500, lz)
        self.assertLess(took, ACQUIRE_MAX_S + 10)
        self.assertGreaterEqual(lz["eager"], 3, lz)
        self.assertIsNotNone(lz["pass"], lz)               # the script-driven images needed it
        self.assertEqual(self.scroll(), [0, 0])            # restored
        doc, st = self.convert(cap)
        for sel, seed in (("#near", 1), ("#far1", 2), ("#far2", 3), ("#js1", 4), ("#js2", 5)):
            im = self.image_at(doc, sel)
            self.assertEqual(im.key, photo_key(300, 200, seed), sel)     # the photograph itself
        for sel in ("#nosrc", "#slow"):                    # no source; still loading
            im = self.image_at(doc, sel)
            self.assertIsNone(im.candidate, sel)
            self.assertEqual(im.reason, G.UNAVAILABLE, sel)
        self.assertIsNotNone(self.image_at(doc, "#spacer").candidate)   # a loaded 1x1 spacer stays a crop
        self.assertEqual(st.get("unloaded"), 2, st)
        sp = cap["unloaded_split"]                         # the split, for the log (F2 a)
        self.assertEqual((sp["n"], sp["loading"], sp["nosrc"], sp["below"]), (2, 1, 1, 0), sp)
        self.assertGreater(sp["height"], 0, sp)
        from browsing.worker import lazy_note
        self.assertIn("2 unloaded at capture (1 loading, 1 without a source, 0 below the pass; height ",
                      lazy_note(cap))
        self.assertLess(before, 5)                         # the page really was lazy before

    def test_acquisition_within_the_time_given(self):
        """No time left: nothing is waited for, and an image that is not there is a placeholder,
        never an empty crop."""
        from browsing.convert import capture
        from swcore import imgplan as G
        page = self.load("lazy.html")
        cap, _ = capture(page, self.browser.cdp, acquire_s=0.0)
        self.assertLess(cap["lazy"]["ms"], 1000, cap["lazy"])
        self.assertIsNone(cap["lazy"]["pass"])
        self.assertIsNone(cap["unloaded_split"]["below"])   # no pass: no height to compare with
        doc, st = self.convert(cap)
        im = self.image_at(doc, "#js1")                    # its script never ran: not in view
        self.assertEqual((im.candidate, im.reason), (None, G.UNAVAILABLE))
        for sel, seed in (("#far1", 2), ("#far2", 3)):     # either the photograph or a placeholder
            im = self.image_at(doc, sel)
            self.assertTrue(im.key == photo_key(300, 200, seed) or im.reason == G.UNAVAILABLE, sel)

    def test_endless_feed_not_followed(self):
        from browsing.convert import SCROLL_STEPS_MAX, capture
        page = self.load("feed.html")
        self.assertEqual(page.evaluate("feedBatches()"), 1)
        cap, _ = capture(page, self.browser.cdp)
        ps = cap["lazy"]["pass"]
        self.assertIsNotNone(ps)
        vh = page.viewport_size["height"]
        self.assertLessEqual(ps["steps"], min(SCROLL_STEPS_MAX, -(-ps["h0"] // vh)))
        self.assertLessEqual(page.evaluate("feedBatches()"), 2)    # at most the batch at its end
        self.assertEqual(self.scroll(), [0, 0])

    def test_scroll_position_restored(self):
        """A page shown scrolled (a fragment) is captured and left where it was."""
        from browsing.convert import capture
        page = self.load("lazy.html")
        page.evaluate("() => window.scrollTo(0, 2500)")
        cap, _ = capture(page, self.browser.cdp)
        self.assertEqual(self.scroll(), [0, 2500])
        self.convert(cap)
        self.assertEqual(self.scroll(), [0, 2500])

    # ------------------------------------------------------------------ C2

    def test_viewport_capture_matches_former_method(self):
        """The same crops, pixel for pixel, as the capture beyond the viewport, on pages without
        fixed or sticky elements: the fidelity fixture and a generated gallery (several viewport
        heights, many images)."""
        from browsing.convert import capture
        for name in ("fidelity.html", "gallery?set=1"):
            page = self.load(name)
            cap, _ = capture(page, self.browser.cdp)
            old, st_old = self.convert(cap, method="cdp")
            new, st_new = self.convert(cap, method="viewport")
            keys = lambda d: sorted(k for k, im in d.images.items() if im.candidate is not None)
            self.assertTrue(keys(old), name)
            self.assertEqual(keys(new), keys(old), name)
            self.assertGreater(st_new["tiles"], 0, name)
            self.assertEqual(st_new["fallback_tiles"], 0, name)
            self.assertEqual(self.scroll(), [0, 0], name)

    def test_fixed_and_sticky_not_in_crops(self):
        page = self.load("overlays.html")
        from browsing.convert import capture
        cap, _ = capture(page, self.browser.cdp)
        doc, st = self.convert(cap)
        self.assertGreaterEqual(st["overlays"], 2, st)
        self.assertEqual(self.image_at(doc, "#logo").key, photo_key(40, 40, 30))    # inside the fixed header
        for sel, w, h, seed in (("#a", 300, 200, 31), ("#b", 300, 200, 32), ("#c", 300, 700, 33),
                                ("#d", 600, 200, 34)):
            self.assertEqual(self.image_at(doc, sel).key, photo_key(w, h, seed), sel)
        self.assertEqual(self.scroll(), [0, 0])
        self.assertEqual(page.evaluate("() => [getComputedStyle(bar).opacity, bar.style.getPropertyValue('opacity')]"),
                         ["1", ""])                        # restored, no inline opacity left

    def test_capture_stopped_by_deadline_and_slow_call(self):
        from browsing import bitmaps
        from browsing.convert import capture
        from swcore import imgplan as G
        page = self.load("overlays.html")
        cap, _ = capture(page, self.browser.cdp)
        doc, st = self.convert(cap, deadline=time.monotonic())          # no time left
        self.assertEqual(st["capture_stopped"], "deadline")
        ims = [im for im in doc.images.values()]
        self.assertTrue(ims and all(im.candidate is None and im.reason == G.UNAVAILABLE for im in ims))
        self.assertTrue(doc.objects)                                    # the document is still made
        saved = bitmaps.SLOW_CAPTURE_S
        bitmaps.SLOW_CAPTURE_S = 0.0                                    # every call "slow"
        try:
            doc, st = self.convert(cap)
        finally:
            bitmaps.SLOW_CAPTURE_S = saved
        self.assertEqual(st["capture_stopped"], "slow")
        made = [im for im in doc.images.values() if im.candidate is not None]
        refused = [im for im in doc.images.values() if im.candidate is None]
        self.assertTrue(made and refused)
        self.assertTrue(all(im.reason == G.UNAVAILABLE for im in refused))
        self.assertEqual(self.scroll(), [0, 0])

    def test_tall_page(self):
        from browsing.convert import capture
        page = self.load("tall.html")
        t0 = time.monotonic()
        cap, _ = capture(page, self.browser.cdp)
        doc, st = self.convert(cap)
        took = time.monotonic() - t0
        self.assertGreater(doc.h // 64, 40000)
        for k in range(0, 4000, 250):
            self.assertIn(photo_key(160, 100, 100 + k), doc.images)
        self.assertLess(took, 30.0, st)
        self.assertIsNone(st["capture_stopped"])

    # ------------------------------------------------------------------ C3

    def test_page_controlled_style(self):
        from browsing.convert import capture
        from swcore.session import P
        page = self.load("hostile.html")
        cap, _ = capture(page, self.browser.cdp)
        self.assertEqual(cap["mapped"].get("style_failed"), 0, cap["mapped"])
        fams = page.evaluate("() => ['#s1', '#s2', '#s3', '#s4'].map(s => getComputedStyle(document.querySelector(s)).fontFamily)")
        self.assertTrue(all("Liberation Serif" in f for f in fams), fams)
        doc, st = self.convert(cap)
        texts = b" ".join(o["text"] for o in doc.objects if o["op"] == P.TEXT)
        self.assertIn(b"Symbol", texts)
        self.assertIn(photo_key(120, 80, 40), doc.images)

    def test_body_overflow_belongs_to_the_viewport(self):
        # found by the A1 host recheck: once the capture no longer failed (A1-05), YouTube's
        # page converted to nothing, its zero-height body taken as a clipping box
        from browsing.convert import capture
        from swcore.session import P
        page = self.load("viewport-overflow.html")
        cap, _ = capture(page, self.browser.cdp)
        doc, st = self.convert(cap)
        clip = {o["text"].split()[0]: o["clip"] for o in doc.objects if o["op"] == P.TEXT}
        self.assertIsNone(clip.get(b"Text", "missing"))     # the body clips nothing
        self.assertIsNotNone(clip.get(b"Clipped"))          # other boxes still clip
        self.assertIn(photo_key(120, 80, 41), doc.images)

    # ------------------------------------------------------------------ R1, isolated world

    def no_capture_beyond(self):
        """Records every Page.captureScreenshot sent with captureBeyondViewport (A1-04): none may be."""
        cdp, seen = self.browser.cdp, []
        real = cdp.send

        def send(method, params=None):
            if method == "Page.captureScreenshot" and (params or {}).get("captureBeyondViewport"):
                seen.append(params)
            return real(method, params)
        cdp.send = send
        self.addCleanup(lambda: delattr(cdp, "send"))
        return seen

    def world_box(self, sel):
        """box() measured in the capture's world (for a page that replaced the methods in its own)."""
        from browsing.world import World
        r = World.of(self.browser.cdp).run(
            "(s) => { const r = document.querySelector(s).getBoundingClientRect();"
            " return [r.left + scrollX, r.top + scrollY, r.width, r.height]; }", sel)
        x0, y0 = round(r[0]), round(r[1])
        return tuple(v * 64 for v in (x0, y0, round(r[0] + r[2]) - x0, round(r[1] + r[3]) - y0))

    def registered(self, doc):
        """{dest box: key} of the images drawn with pixels; and the boxes sent as placeholders."""
        from swcore.session import P
        got, ph = {}, []
        for o in doc.objects:
            if o["op"] == P.DRAW_IMAGE:
                im = doc.images[o["image_id"]]
                (got.__setitem__(o["dest"], im.key) if im.candidate is not None else ph.append(o["dest"]))
        return got, ph

    def test_scroll_reactive_page_never_mismatched(self):
        # the capture's scrolling makes the page insert blocks above its images: the first
        # capture sends no crop of the wrong place (moved ones are placeholders), the second
        # (as the worker takes it, without acquisition) has every image right
        from browsing.convert import capture
        want = {photo_key(200 + 20 * i, 120 + 10 * i, 50 + i) for i in range(6)}
        beyond = self.no_capture_beyond()
        page = self.load("reactive.html")
        cap, _ = capture(page, self.browser.cdp)
        doc, st = self.convert(cap)
        got, ph = self.registered(doc)
        self.assertGreater(st["moved"], 0, st)
        self.assertTrue(set(got.values()) <= want, "a crop that is no image of the page")
        self.assertEqual(len(got) + len(ph), 6)
        self.assertEqual(self.scroll(), [0, 0])
        cap, _ = capture(page, self.browser.cdp, acquire_s=None)
        doc, st = self.convert(cap)
        got, ph = self.registered(doc)
        self.assertEqual((st["moved"], ph), (0, []), st)
        self.assertEqual(set(got.values()), want)
        for i in range(6):          # each at its element's place now
            self.assertEqual(self.image_at(doc, f"#p{i}").key, photo_key(200 + 20 * i, 120 + 10 * i, 50 + i))
        self.assertEqual(page.evaluate("() => [getComputedStyle(bar).opacity, bar.style.getPropertyValue('opacity'),"
                                       " stick.style.getPropertyValue('opacity')]"), ["1", "", ""])
        self.assertEqual(beyond, [])

    def test_owner_moved_while_scrolled_is_relocated(self):
        # a title bar 4.4 px shorter while the page is scrolled: the images below it stand
        # elsewhere in every scrolled tile; each is taken where it stands then, verified there,
        # and is the image itself, in one capture, with nothing sent as a placeholder (D-192)
        from browsing.convert import capture
        want = {f"#s{i}": photo_key(180 + 10 * i, 100 + 10 * i, 90 + i) for i in range(4)}
        beyond = self.no_capture_beyond()
        page = self.load("shrink.html")
        cap, _ = capture(page, self.browser.cdp)
        doc, st = self.convert(cap)
        got, ph = self.registered(doc)
        self.assertGreater(st["relocated"], 0, st)
        self.assertEqual((st["moved"], ph), (0, []), st)
        self.assertEqual(self.scroll(), [0, 0])
        self.assertEqual(page.evaluate("() => document.body.className"), "")
        for sel, key in want.items():   # at the element's place in the snapshot (scroll 0)
            self.assertEqual(self.image_at(doc, sel).key, key, sel)
        self.assertEqual(beyond, [])

    def test_page_that_keeps_moving(self):
        # content above the images changes height every 200 ms: every crop sent is verified
        # (the image itself, nothing shifted), the others are placeholders
        from browsing.convert import capture
        want = {photo_key(200 + 10 * i, 120 + 5 * i, 60 + i) for i in range(4)}
        page = self.load("moving.html")
        beyond = self.no_capture_beyond()
        for _ in range(2):
            cap, _ = capture(page, self.browser.cdp)
            doc, st = self.convert(cap)
            got, ph = self.registered(doc)
            self.assertTrue(set(got.values()) <= want, (st, "a shifted crop was sent"))
            self.assertEqual(len(got) + len(ph), 4)
            self.assertEqual(len(ph), st["moved"] + st["unreachable"], st)
        self.assertGreater(st["checks"], 0, st)
        self.assertEqual(beyond, [])

    def test_tile_clipped_by_scroll(self):
        """D-220. The owners stay put. Scrolling just before or during capture
        must never deliver an image with a white strip outside the viewport."""
        from unittest.mock import patch
        from browsing.bitmaps import SCROLL_JS
        from browsing.convert import capture
        from browsing.world import World
        page = self.load("moving.html")
        page.add_style_tag(content="#pulse { height: 0px !important }")
        beyond = self.no_capture_beyond()
        cdp = self.browser.cdp
        world = World.of(cdp)
        send, run = cdp.send, world.run
        dest = self.box("#m2")
        top = dest[1] // 64
        want = {photo_key(200 + 10 * i, 120 + 5 * i, 60 + i) for i in range(4)}

        def scroll(fn, arg=None):
            result = run(fn, arg)
            if phase == "before" and fn == SCROLL_JS and arg[1] == top:
                page.evaluate("scrollBy(0, 37)")
            return result

        def screenshot(method, params=None):
            if method == "Page.captureScreenshot" and params["clip"]["y"] == top:
                shots.append(top)
                if phase == "during":
                    page.evaluate("scrollBy(0, 37)")
            return send(method, params)

        for phase in ("stable", "before", "during"):
            with self.subTest(phase=phase):
                shots = []
                cap, _ = capture(page, cdp)
                with patch.object(world, "run", scroll), patch.object(cdp, "send", screenshot):
                    doc, st = self.convert(cap)
                got, ph = self.registered(doc)
                self.assertEqual(shots, [] if phase == "before" else [top])
                self.assertEqual(self.scroll(), [0, 0])
                if phase == "stable":
                    self.assertEqual(set(got.values()), want)
                    self.assertEqual(ph, [])
                else:
                    self.assertEqual(set(got.values()), want - {photo_key(220, 130, 62)})
                    self.assertEqual(ph, [dest])
                    self.assertEqual(st["unreachable"], 1)
        self.assertEqual(beyond, [])

    def test_growing_feed_verified(self):
        # the capture reaching the bottom makes the feed append: the images already in the
        # snapshot do not move, so all are verified and none is lost
        from browsing.convert import capture
        page = self.load("feed.html")
        cap, _ = capture(page, self.browser.cdp)
        doc, st = self.convert(cap)
        got, ph = self.registered(doc)
        self.assertEqual(st["moved"], 0, st)
        self.assertGreater(len(got), 0)
        n = page.evaluate("() => feedBatches()") * 10
        self.assertTrue(set(got.values()) <= {photo_key(200, 120, 10 + k) for k in range(n)}, "unexpected crop")

    def test_scripts_in_isolated_world(self):
        # the page replaces querySelectorAll, getBoundingClientRect, setAttribute, getAttribute,
        # getComputedStyle, img.complete and scrollTo in its own world: the capture is unaffected
        from browsing.convert import capture
        page = self.load("tamper.html")
        cap, _ = capture(page, self.browser.cdp)
        self.assertGreaterEqual(cap["lazy"]["eager"], 1, cap["lazy"])
        self.assertGreater(sum(cap["mapped"].get(k, 0) for k in ("sans", "serif", "mono")), 0, cap["mapped"])
        doc, st = self.convert(cap)
        self.assertGreaterEqual(st["overlays"], 1, st)
        from swcore.session import P
        want = self.world_box("#far")
        ims = [doc.images[o["image_id"]] for o in doc.objects if o["op"] == P.DRAW_IMAGE and o["dest"] == want]
        self.assertEqual([im.key for im in ims], [photo_key(180, 100, 70)])
        self.assertEqual(page.evaluate("() => document.querySelectorAll('img').length"), 0)   # still the page's own

    def test_state_restored_on_failure(self):
        # a failure in the middle of the capture: scroll, overlay styles, the snapshot marks and
        # the capture's world are left as they were
        from browsing import bitmaps
        from browsing.convert import capture
        from browsing.world import World
        page = self.load("overlays.html")
        cap, _ = capture(page, self.browser.cdp)
        real, calls = bitmaps.BandSource.tile, []

        def failing(self_, *a, **k):
            calls.append(1)
            if len(calls) == 2:
                raise RuntimeError("injected")
            return real(self_, *a, **k)
        bitmaps.BandSource.tile = failing
        try:
            with self.assertRaises(RuntimeError):
                self.convert(cap)
        finally:
            bitmaps.BandSource.tile = real
        self.assertEqual(self.scroll(), [0, 0])
        self.assertEqual(page.evaluate("() => [...document.querySelectorAll('*')].filter(e => e.style &&"
                                       " e.style.getPropertyValue('opacity')).length"), 0)
        self.assertEqual(page.evaluate("() => document.querySelectorAll('[data-sw-unloaded]').length"), 0)
        self.assertEqual(World.of(self.browser.cdp).run("() => typeof globalThis.__swAnchors"), "undefined")

    def test_unreachable_box_is_a_placeholder(self):
        # the page shrinks when scrolled, so the window can no longer reach the second image's
        # box: a placeholder at once, never a capture beyond the viewport (A1-04)
        from browsing.convert import capture
        from swcore import imgplan as G
        from swcore.session import P
        beyond = self.no_capture_beyond()
        page = self.load("unreachable.html")
        cap, _ = capture(page, self.browser.cdp)
        t0 = time.monotonic()
        doc, st = self.convert(cap)
        self.assertLess(time.monotonic() - t0, 5)
        self.assertEqual(self.image_at(doc, "#near").key, photo_key(120, 80, 80))
        far = [doc.images[o["image_id"]] for o in doc.objects
               if o["op"] == P.DRAW_IMAGE and o["dest"][1] >= 2000 * 64]
        self.assertEqual([(im.candidate, im.reason) for im in far], [(None, G.UNAVAILABLE)])
        self.assertEqual(st["unreachable"] + st["moved"], 1, st)
        self.assertEqual(beyond, [])

    # ------------------------------------------------------------------ X3

    def test_compare_tool_session(self):
        from browsing.convert import capture
        import compare
        page = self.load("fidelity.html")
        cap, _ = capture(page, self.browser.cdp)
        doc, _ = self.convert(cap, fmt=2)
        a = SimpleNamespace(format=2, image_budget=3 << 20, decode_reserve=1 << 20, width=640, height=480)
        r = compare.protocol_bytes(doc, a)
        self.assertGreater(r["bytes"], 0)
        self.assertGreater(r["image_bytes"], 0)


if __name__ == "__main__":
    unittest.main()
