"""Protected content (D-249, D-255, D-262): pictures of it never leave the browser; switching it off; never the end of a session.

A video of one colour, magenta, stands in for a protected one: what decides is whether the module that decrypts is in use,
and the tests say when it is."""
import os
import re
import time
import unittest
from types import SimpleNamespace
from unittest.mock import patch

from browsing import protected
from browsing.bitmaps import BandSource
from browsing.chromium import Browser
from browsing.convert import capture
from browsing.netguard import Policy
from tests import pagesrv
from tests.test_frames import FramesTest

SERVER = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KEYS_JS = """async () => { try { const a = await navigator.requestMediaKeySystemAccess('com.widevine.alpha', [{initDataTypes: ['cenc'],
  videoCapabilities: [{contentType: 'video/mp4; codecs="avc1.42E01E"'}]}]); await a.createMediaKeys(); return 'created'; }
  catch (e) { return e.name; } }"""


def magenta(img):
    r, g, b = (img.getchannel(k) for k in range(3))
    from PIL import ImageChops
    both = ImageChops.darker(r.point(lambda v: 255 * (v > 140)), b.point(lambda v: 255 * (v > 140)))
    return ImageChops.darker(both, g.point(lambda v: 255 * (v < 100))).histogram()[255]


class Pictures(FramesTest):
    """One browser; the camera of its tab is told whether the module is in use."""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()

    def setUp(self):
        self.camera = protected.Camera(self.browser.page, self.browser.cdp, lambda: self.answers.pop(0) if self.answers else self.now)
        self.camera.register()
        self.answers, self.now = [], False
        self.browser.page.goto(f"http://127.0.0.1:{self.port}/protected.html")
        self.browser.page.evaluate("() => window.ready")
        self.browser.page.wait_for_timeout(200)

    def take(self, frames="show", some=True):
        """What the client would show, the statistics, and the magenta pixels in all pictures that left the camera."""
        seen, real = [], BandSource.grab

        def grab(source, boxes):
            got = real(source, boxes)
            self.why = dict(source.why)
            seen.extend(got.values())
            return got
        with patch.object(BandSource, "grab", grab):
            page, st, img = self.convert(frames)
        if some is not None:
            self.assertEqual(bool(seen), some, self.why)
        self.texts = [o["text"] for o in page.objects if "text" in o and "font_id" in o]
        return img, st, sum(map(magenta, seen))

    def part(self, img, el):
        x, y, w, h = self.box(el)
        return img.crop((x, y, x + w, y + h)).tobytes()

    def test_in_use(self):
        shown, _, n = self.take()
        texts = self.texts
        self.assertGreater(n, 6 * 200 * 100)            # the test sees the colour where nothing is protected
        self.now = True
        for frames in ("show", "off"):
            img, st, n = self.take(frames)
            self.assertEqual((n, magenta(img)), (0, 0))
            self.assertEqual(self.part(img, "other"), self.part(shown, "other"))
            self.assertEqual(self.texts, texts)
            self.assertIn("protected", self.why.values())
        x, y, w, h = self.box("back")                   # the picture behind: there, without the video's place
        self.assertEqual(img.getpixel((x + 5, y + h - 5)), shown.getpixel((x + 5, y + h - 5)))

    def test_comes_into_use_while_the_pictures_are_taken(self):
        self.answers = [False, True]
        self.now = True
        _, st, n = self.take()
        self.assertEqual(n, 0)

    def test_an_element_that_comes_and_one_that_never_rests(self):
        self.now = True
        real, calls, when = self.camera.find, [], (2,)

        def find():
            calls.append(1)
            if len(calls) in when:
                self.browser.page.evaluate("() => { const v = document.createElement('video'); document.body.append(v); return play(v); }")
            return real()
        with patch.object(self.camera, "find", find):      # one that comes each time: no picture at all
            _, _, n = self.take()
            self.assertEqual((n, len(calls)), (0, 4))
            calls.clear()
            when = (2, 4)
            self.assertEqual(self.take(some=False)[2], 0)
        self.browser.page.evaluate("""() => { const v = document.getElementById('plain'); v.style.position = 'relative'; let k = 0;
            const f = () => { v.style.left = (k = (k + 37) % 300) + 'px'; requestAnimationFrame(f); }; f(); }""")
        for _ in range(3):              # where things stand is never certain: whole pictures are given up
            self.assertEqual(self.take(some=None)[2], 0)

    def test_effects_that_move_pixels(self):
        self.now = True
        for style in ("filter: drop-shadow(230px 0 0 red)", "-webkit-box-reflect: right 10px", "filter: blur(30px)"):
            self.browser.page.evaluate("s => { document.getElementById('plain').parentElement.style.cssText = s; }", style)
            with self.subTest(style):
                self.assertIsNone(self.camera.boxes() if self.camera.begin() is None else 0)
                self.assertEqual(self.take(some=False)[2], 0)
        self.browser.page.evaluate("() => { document.getElementById('plain').parentElement.style.cssText = 'transform: rotate(20deg) scale(1.3)'; }")
        self.assertEqual(self.take()[2], 0)

    def test_a_picture_outside_its_box(self):
        self.now = True
        for style, ok in (("overflow: visible; object-fit: cover", False), ("overflow-clip-margin: content-box 40px", False), ("object-fit: cover", True)):
            self.browser.page.evaluate("s => { document.getElementById('plain').style.cssText = s; }", style)
            with self.subTest(style):
                self.camera.begin()
                self.assertEqual(self.camera.boxes() is not None, ok)

    def test_a_look_that_fails(self):
        """An element that cannot be found is never taken for one that is not there (found by the review)."""
        self.now = True
        real, broken = self.browser.cdp.send, set()

        def send(method, params=None):
            if method in broken:
                raise RuntimeError("x")
            return real(method, params) if params is not None else real(method)
        with patch.object(self.camera.cdp, "send", send):
            self.camera.begin()
            self.assertGreater(len(self.camera.nodes), 5)           # some of them in frames of the same process
            self.assertTrue(self.camera.boxes())
            for method in ("DOM.resolveNode", "Runtime.callFunctionOn", "Page.createIsolatedWorld"):
                broken.add(method)
                self.assertIsNone(self.camera.boxes(), method)
                broken.clear()
            for method in ("DOM.describeNode", "DOM.performSearch", "DOM.disable"):     # as when an element goes meanwhile
                broken.add(method)
                self.assertEqual(self.take(some=None)[2], 0, method)
                broken.clear()
        self.browser.page.evaluate("() => document.getElementById('plain').remove()")
        self.assertIsNotNone(self.camera.boxes())                   # one that is really gone hides nothing

    def test_until_the_next_page_load(self):
        """The module's process may end before the picture goes."""
        self.now = True
        self.assertTrue(self.camera.in_use())
        self.now = False
        self.assertTrue(self.camera.in_use())
        self.assertEqual(self.take()[2], 0)
        self.browser.page.reload()
        self.assertFalse(self.camera.in_use())

    def test_whole_page_picture(self):
        self.now = True
        import io
        from PIL import Image
        cap, _ = capture(self.browser.page, self.browser.cdp, full_shot=True)
        self.assertEqual(magenta(Image.open(io.BytesIO(cap["screenshot"])).convert("RGB")), 0)
        self.now = False
        self.browser.page.reload()
        self.browser.page.evaluate("() => window.ready")
        cap, _ = capture(self.browser.page, self.browser.cdp, full_shot=True)
        self.assertGreater(magenta(Image.open(io.BytesIO(cap["screenshot"])).convert("RGB")), 1000)


for name in [n for n in dir(FramesTest) if n.startswith("test_")]:     # only the helpers are wanted from there
    setattr(Pictures, name, None)


class Module(unittest.TestCase):
    """The real module, where the build has it. It comes with the test browser and is not part of this project."""

    def setUp(self):
        self.srv = pagesrv.start()
        self.addCleanup(self.srv.shutdown)
        self.port = self.srv.server_address[1]
        self.log = []
        with patch.object(Browser, "switch_off_protected_content"):     # the system source does it at the start; here each test decides
            self.b = Browser(Policy([("127.0.0.1", self.port)]), 640, 480, self.log.append)
        self.addCleanup(self.b.close)
        if not self.b.has_module:
            self.assertEqual(self.b.backend, "shell")
            self.skipTest("this build has no module")

    def ask(self):
        self.b.page.goto(f"http://127.0.0.1:{self.port}/protected.html")
        return self.b.page.evaluate(KEYS_JS)

    def test_used_by_a_page(self):
        """A page that uses it is noticed at once; the session goes on."""
        self.b.page.goto(f"http://127.0.0.1:{self.port}/text.html")
        self.assertFalse(self.b.page._splitweb_camera.in_use())
        self.assertEqual(self.ask(), "created")
        self.assertTrue(self.b.page._splitweb_camera.in_use())
        self.b.page.wait_for_timeout(2500)
        self.assertIsNone(self.b.watcher.reason)
        self.assertTrue([s for s in self.log if "protected-content module" in s])
        self.b.fresh_page()
        self.b.page.goto(f"http://127.0.0.1:{self.port}/text.html")
        self.assertEqual(self.b.page.title(), "Splitweb test: text")

    def test_used_and_given_up_between_two_captures(self):
        """The process has ended before the next picture is taken; the watch has seen it."""
        self.assertEqual(self.ask(), "created")
        end = time.monotonic() + 5
        while not self.b.watcher.module_used and time.monotonic() < end:
            time.sleep(0.05)
        with patch.object(protected, "cdm_running", lambda pids: False):
            camera = self.b.page._splitweb_camera
            self.assertTrue(camera.in_use())
            self.assertTrue(camera.in_use())                # until the next page load
            self.b.watcher.module_used = False
            self.b.page.goto(f"http://127.0.0.1:{self.port}/text.html")
            self.b.watcher.module_used = False
            self.assertFalse(camera.in_use())

    def test_switched_off(self):
        self.b.switch_off_protected_content()
        self.assertIn("switched off for pages", self.b.protected_content)
        self.assertEqual(self.ask(), "NotSupportedError")
        inner = self.b.page.frames[-1]
        self.assertEqual(inner.evaluate(KEYS_JS), "NotSupportedError")
        self.assertFalse(self.b.page._splitweb_camera.in_use())

    def test_cannot_be_switched_off(self):
        for what in ({"LIMIT_S": 0}, {"SETTING": "x"}, {"SETTINGS_PAGE": "chrome://version"}, {"SETTINGS_PAGE": "no address"}):
            change = dict(what)
            if "SETTING" in change:
                change = {"SET_JS": protected.SET_JS.replace(protected.SETTING, "no.such.setting")}
            if "SETTINGS_PAGE" in change:
                change["LIMIT_S"] = 0.5
            with self.subTest(what), patch.multiple(protected, **change):
                self.b.switch_off_protected_content()
                self.assertIn("could not be switched off", self.b.protected_content)
                self.assertIn("WARNING", self.log[-1])
        self.assertEqual(self.ask(), "created")         # and everything goes on


class Rules(unittest.TestCase):
    def test_one_place_for_screenshots(self):
        """A capture path added later cannot forget the protection: nothing else takes a screenshot."""
        found = []
        for d, _, names in os.walk(SERVER):
            if os.path.basename(d) in ("tests", "__pycache__") or f"{os.sep}tests{os.sep}" in d:
                continue
            for n in names:
                if n.endswith(".py"):
                    with open(os.path.join(d, n), encoding="utf-8") as f:
                        found += [(n, m[0]) for m in re.finditer(r'"Page\.captureScreenshot"|"Page\.startScreencast"|"Page\.printToPDF"'
                                                                 r'|"HeadlessExperimental[^"]*"|\.screenshot\(|\.pdf\(', f.read().replace("'", '"'))]
        # qualify.py: a local page, and only a digest of it
        self.assertEqual(sorted(found), [("protected.py", '"Page.captureScreenshot"'), ("protected.py", ".screenshot("),
                                         ("qualify.py", ".screenshot(")])

    def test_share(self):
        c = protected.Camera(SimpleNamespace(), SimpleNamespace())
        c.painted = [(0, 0, 100, 50), (0, 25, 100, 50), (200, 0, 300, 100)]
        self.assertTrue(c.covered((0, 0, 100, 100)))
        self.assertFalse(c.covered((0, 0, 100, 101)))
        self.assertFalse(c.covered((0, 0, 100, 100), since=2))
        self.assertFalse(c.covered((100, 0, 200, 100)))

    def test_still(self):
        still = protected.Camera.still
        self.assertTrue(still([(0, 0, 5, 5)], [(0, 0.5, 5, 5)]) and still([], []) and still(None, None))
        self.assertFalse(still([(0, 0, 5, 5)], [(0, 2, 5, 5)]) or still([], None) or still([(0, 0, 5, 5)], []))


if __name__ == "__main__":
    unittest.main()
