"""Resize handling (checkpoint 3.2, D-097): a RESIZE that arrives while a page is being
laid out is followed, a result laid out for a size the client no longer has is never
shown, and a RESIZE back to the size shown produces nothing. The worker test needs the
Chromium sandbox (no ulimit -v). Run from server/."""
import os
import sys
import time
import unittest
from types import SimpleNamespace

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

import tests  # noqa: E402,F401  the browser asked for, checked (D-238)


class WorkerResizeTest(unittest.TestCase):
    def test_resize_during_capture_is_followed(self):
        import pagesrv
        import browsing.convert as convert
        from browsing.fonts import Fonts
        from browsing.netguard import Policy
        from browsing.worker import Worker
        from render import CLIENT_FACES
        web = pagesrv.start()
        port = web.server_address[1]
        size = [640, 400]
        args = SimpleNamespace(policy=Policy([("127.0.0.1", port)]), load_timeout=30)
        from swcore import imgenc as E, imgplan as G
        conv_args = (Fonts(), CLIENT_FACES, E.Policy(2, deflate=True, jpeg=True),
                     G.Limits(1024, 3 << 20, 1 << 20, 2 << 20, 3 << 20))
        w = Worker(1, args, lambda: tuple(size), conv_args,
                   lambda: 1, lambda s: None)
        real, calls = convert.capture, []

        def capture(page, cdp, **kw):
            calls.append(dict(page.viewport_size))
            if len(calls) == 1:
                size[:] = [800, 500]        # a RESIZE read by the session meanwhile
            return real(page, cdp, **kw)
        convert.capture = capture
        try:
            w.start()
            w.ready.wait(120)
            self.assertIsNotNone(w.browser, w.start_error)
            w.submit({"gen": 1, "url": f"http://127.0.0.1:{port}/text.html", "alt": None,
                      "reload": False, "referer": None})
            res, t0 = [], time.monotonic()
            while not res and time.monotonic() - t0 < 60:
                time.sleep(0.1)
                res = w.take()
        finally:
            convert.capture = real
            w.stop()
            web.shutdown()
        self.assertEqual(len(res), 1)
        r = res[0]
        self.assertIsNone(r.error)
        self.assertEqual(r.size, (800, 500))
        self.assertEqual(calls, [{"width": 640, "height": 400}, {"width": 800, "height": 500}])
        self.assertEqual(r.page.w // 64, 800)


class SessionResizeTest(unittest.TestCase):
    def session(self):
        import browse
        s = browse.BrowseSession.__new__(browse.BrowseSession)
        s.sid, s.gen, s.vw, s.vh = 1, 5, 700, 450
        s.history, s.shown, s.at = [("http://a.test/", "http://a.test/")], -1, 0
        s.job = {"gen": 5, "index": 0, "new": True, "t0": time.monotonic()}
        s.last_page = s.shown_size = None
        s.links, s.reloading = {}, False
        s.presented, s.submitted = [], []
        s.present = lambda page, t0, **kw: s.presented.append(page)
        s.ia = s.recap = s.shown_load = s.watch = None     # watch: D-232
        s.features, s.a = [], SimpleNamespace()
        return s

    def run_tick(self, s, results):
        import browse
        s.worker = SimpleNamespace(take=lambda: results, submit=s.submitted.append, browser_end=None)
        orig = browse.Session.tick
        browse.Session.tick = lambda self: None
        try:
            s.tick()
        finally:
            browse.Session.tick = orig

    def test_outdated_size_is_laid_out_again(self):
        from browsing.worker import Result
        s = self.session()
        page = SimpleNamespace(links={})
        self.run_tick(s, [Result(5, page=page, url="http://a.test/x", size=(800, 500))])
        self.assertEqual(s.presented, [])
        self.assertEqual(s.gen, 6)
        self.assertEqual(s.job["gen"], 6)
        self.assertEqual([j["url"] for j in s.submitted], ["http://a.test/x"])
        self.assertEqual(s.history[0], ("http://a.test/x", "http://a.test/x"))
        # the next result, for the current size, is shown
        self.run_tick(s, [Result(6, page=page, url="http://a.test/x", size=(700, 450))])
        self.assertEqual(s.presented, [page])
        self.assertEqual(s.shown_size, (700, 450))
        self.assertIsNone(s.job)

    def test_stale_generation_is_ignored(self):
        from browsing.worker import Result
        s = self.session()
        self.run_tick(s, [Result(4, page=SimpleNamespace(links={}), url="http://a.test/", size=(700, 450))])
        self.assertEqual(s.presented, [])
        self.assertEqual(s.job["gen"], 5)

    def test_resize_to_the_shown_size_does_nothing(self):
        s = self.session()
        s.job, s.shown, s.shown_size = None, 0, (640, 400)
        s.request = lambda idx, new: s.submitted.append(idx)
        s.on_resize({"width": 640, "height": 400})
        self.assertEqual(s.submitted, [])
        s.on_resize({"width": 641, "height": 400})
        self.assertEqual(s.submitted, [0])


if __name__ == "__main__":
    unittest.main()
