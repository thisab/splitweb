"""D-219. Record the boundary between live target checks and input."""
import unittest
from unittest.mock import Mock, patch

import tests  # noqa: F401  the browser asked for, checked (D-238)
from browsing import interact
from browsing.worker import Abandoned


class Dispatch(unittest.TestCase):
    def setUp(self):
        self.events = []
        self.now = 0
        self.final = lambda: None
        self.focus = lambda: None
        self.worker = Mock()
        self.b = self.worker.browser
        self.b.page.url = "about:blank"
        self.b.nav_requests = 7
        self.b.cdp.send.side_effect = self.send
        self.world = Mock()
        self.world.call_on.side_effect = self.call_on
        self.world.release.side_effect = lambda _: self.events.append("release")
        self.frame = Mock()
        self.frame.call_on.side_effect = self.frame_hit
        self.frame.release.side_effect = lambda _: self.events.append("release frame")

    def send(self, method, arg=None):
        self.events.append(arg["type"] if method == "Input.dispatchMouseEvent" else method)
        if method == "Page.getFrameTree":
            return {"frameTree": {"frame": {"id": "main", "loaderId": "original"}}}
        if method == "Page.getNavigationHistory":
            return {"currentIndex": 3}
        if method == "DOM.focus":
            self.focus()

    def call_on(self, fn, oid, arg, group):
        if arg is None:
            self.events.append("select")
            return 0
        phase = arg.get("phase") or arg["op"]
        self.events.append(phase)
        if phase in ("hit", "text"):
            self.final()
        return {"r": "ok", "vx": 5, "vy": 8}

    def frame_levels(self, world, r, chain, levels):
        levels.append((self.frame, "target", {}))
        return {"r": "ok"}

    def frame_hit(self, fn, oid, arg, group):
        self.events.append("frame " + arg["phase"])
        return {"r": "ok"}

    def dispatch(self, op):
        job = dict(seq=1, origin=0, load=("main", "original"), bid=2, kind=1,
                   op=op, x=5, y=8, sx=0, sy=0, text="test")
        if op == "frame":
            job.update(op="click", frame={"chain": [{"owner": 1, "box": (0, 0, 20, 20)}]})
        ia = self.ia = interact.Interaction(self.worker, job)
        ia.frame_levels = self.frame_levels
        ia.complete = Mock(return_value=ia.answer(interact.NO_CHANGE))
        ia.refresh = Mock(return_value=ia.answer(interact.STALE))
        ia.wait_navigation = Mock()
        with patch.object(interact.World, "of", return_value=self.world), patch.object(interact, "time") as clock:
            clock.monotonic.side_effect = lambda: self.now
            return ia.run()

    def test_dispatch_order(self):
        for op in ("click", "frame", "text"):
            with self.subTest(op=op):
                self.events.clear()
                self.assertEqual(self.dispatch(op)["outcome"], interact.NO_CHANGE)
                self.assertEqual(self.ia.dispatches, 1)
                self.ia.complete.assert_called_once_with(7, "about:blank", 3)
                if op == "text":
                    i = self.events.index("text")
                    self.assertEqual(self.events[i + 1], "DOM.focus")
                else:
                    i = self.events.index("hit")
                    tail = ["mousePressed", "mouseReleased"]
                    if op == "frame":
                        self.assertEqual(self.events[i - 1], "frame hit")
                        tail.append("release frame")
                    self.assertEqual(self.events[i + 1:], tail + ["release"])
                self.assertLess(self.events.index("Page.getNavigationHistory"), i)

    def test_expiration_during_final_check(self):
        def expire():
            self.now = interact.DISPATCH_MAX_S + 0.001

        self.final = expire
        for op in ("click", "frame", "text"):
            with self.subTest(op=op):
                self.now = 0
                self.events.clear()
                self.assertEqual(self.dispatch(op), self.ia.answer(interact.STALE))
                self.assertEqual(self.ia.dispatches, 0)
                self.assertNotIn("mousePressed", self.events)
                self.assertNotIn("DOM.focus", self.events)
                self.assertIn("release", self.events)
                self.ia.refresh.assert_not_called()

    def test_stop_during_last_hit(self):
        self.worker.check.side_effect = [None, Abandoned()]
        with self.assertRaises(Abandoned):
            self.dispatch("frame")
        self.assertEqual(self.ia.dispatches, 0)
        self.assertEqual(self.events[-3:], ["hit", "release frame", "release"])

    def test_focus_error_with_navigation(self):
        def fail():
            self.b.nav_requests += 1
            raise RuntimeError("document changed during focus")

        self.focus = fail
        self.assertEqual(self.dispatch("text")["outcome"], interact.STALE)
        self.ia.wait_navigation.assert_called_once_with(7)
        self.assertEqual(self.ia.dispatches, 1)
        self.assertNotIn("Input.insertText", self.events)
        self.assertNotIn("Input.dispatchKeyEvent", self.events)
