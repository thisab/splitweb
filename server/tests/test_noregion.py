"""The no-region diagnostic (D-227, log only): the drawn pictures whose centre lies in no region are
counted with one reason each (a state that forbids a region, a role without an action, a tabindex
or an inline handler alone, nothing at all), their clipping and place against the viewport; after
the page was sent, the browser's hit test at their centre and the click, mouse, pointer and touch
listeners of the element, its ancestors, the document and the window are read, within a budget.
Pictures under a region (a link, cursor: pointer, an ARIA button around them) and tiny ones are
not counted. Nothing the page says (ids, classes, text, addresses) reaches the log, and no
interaction changes: the diagnostic adds no region.

Local pages only (server/tests/pages/noregion*.html). One Worker for the class, as
tests/test_frames_click.py, whose helpers this reuses.

Run from server/: ../.venv/bin/python -m unittest tests.test_noregion
(SPLITWEB_TEST_BROWSER=headed for the headed backend.)"""
import os
import re
import sys
import time
import unittest
from types import SimpleNamespace
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

from tests import BROWSER  # noqa: E402
import tests.test_frames_click as FC  # noqa: E402  (its helpers; a module, so its tests do not run here)

SECRETS = ("secretclass", "SECRETTEXT", "grid", "grad.png", "next.html", "127.0.0.1", "acts")


def dict_after(line, label):
    """The dict literal that follows label in line."""
    import ast
    m = re.search(re.escape(label) + r" (\{[^}]*\})", line)
    return ast.literal_eval(m.group(1)) if m else None


class NoRegion(unittest.TestCase):
    _h = FC.FrameClicks.__dict__
    setUpClass, tearDownClass = _h["setUpClass"], _h["tearDownClass"]

    def setUp(self):
        """What the live part finds is tested here, not how fast this computer is: 0.25 s are too
        short for the 12 pictures when other programs want the processor. The time budget has a test
        of its own, with a clock (TimeBudget)."""
        from browsing import noregion
        p = mock.patch.object(noregion, "LIVE_BUDGET_S", 60.0)
        p.start()
        self.addCleanup(p.stop)

    results, load, region_object = _h["results"], _h["load"], _h["region_object"]

    def lines(self, page):
        """(static line, live line, the lines of this load) after loading page; the live part runs
        after the page was posted, so its line is waited for."""
        start = len(self.log)
        doc = self.load(page)
        t0 = time.monotonic()
        while time.monotonic() - t0 < 30:
            mine = self.log[start:]
            live = next((ln for ln in mine if ln.startswith("no region, live (D-227)")), None)
            if live is not None or any(re.match(r"no-region diagnostic: \d+ ms", ln) for ln in mine):
                break
            time.sleep(0.05)
        mine = self.log[start:]
        static = next((ln for ln in mine if ln.startswith("no region (D-227)")), None)
        live = next((ln for ln in mine if ln.startswith("no region, live (D-227)")), None)
        return doc, static, live, mine

    def test_backend(self):
        self.assertEqual(self.w.browser.backend, BROWSER)

    def test_reasons(self):
        doc, static, live, mine = self.lines("noregion.html")
        self.assertIsNotNone(static, mine[-20:])
        self.assertIsNotNone(live, mine[-20:])
        m = re.search(r"no region \(D-227\): (\d+) of (\d+) pictures", static)
        # t1..t13 have no region; p1 (in a link), p2 (cursor: pointer), p3 (inside a role=button) have one
        self.assertEqual((int(m.group(1)), int(m.group(2))), (13, 16), static)
        why = dict_after(static, "why")
        self.assertEqual(why, {"no signal": 7, "inline handler only": 1, "tabindex only": 1,
                               "role without action": 1, "pointer-events": 1, "inert": 1, "aria-disabled": 1},
                         static)
        self.assertIn("1 clipped", static)
        self.assertIn("1 outside the viewport", static)
        kinds = dict_after(static, "pictures without a region at their centre")
        self.assertEqual(kinds, {"background": 10, "img": 3}, static)
        # live: listeners on the element (t1, t4's attribute), its parent (t2, t3), none elsewhere
        where = dict_after(live, "nearest listener")
        self.assertEqual(where.get("self"), 2, live)
        self.assertEqual(where.get("parent"), 2, live)
        self.assertEqual(where.get("none"), 8, live)
        self.assertEqual(sum(where.values()), 12, live)       # LIVE_MAX of the 13
        # t8 is under #cover; the hit test passes through t9 (pointer-events: none) and t11 (inert) to
        # the body; t13 is below the viewport, never scrolled to
        self.assertEqual(dict_after(live, "hit at the centre"),
                         {"self": 8, "other": 1, "ancestor": 2, "outside the viewport": 1}, live)
        self.assertEqual(dict_after(live, "with listeners"), {"click": 2, "pointer": 2}, live)
        for ln in (static, live):
            for s in SECRETS:
                self.assertNotIn(s, ln)
        # the diagnostic adds no region: the pictures without one still have none
        for p in ((40, 40), (320, 40), (600, 40)):
            self.assertIsNone(self.region_object(doc.page, p), p)
        for p in ((40, 210), (110, 210), (180, 210)):
            self.assertIsNotNone(self.region_object(doc.page, p), p)

    def test_document_and_window(self):
        _, static, live, mine = self.lines("noregion-doc.html")
        self.assertIsNotNone(live, mine[-20:])
        self.assertEqual(dict_after(live, "nearest listener"), {"document": 1}, live)
        self.assertEqual(dict_after(live, "with listeners"), {"mouse": 1}, live)
        self.assertIn("mouse@document", live)
        _, static, live, mine = self.lines("noregion-win.html")
        self.assertIsNotNone(live, mine[-20:])
        self.assertEqual(dict_after(live, "nearest listener"), {"window": 1}, live)
        self.assertIn("touch@window", live)

    def test_caps_and_budget(self):
        from browsing import noregion
        _, static, live, mine = self.lines("noregion-many.html")
        self.assertIn("40 of 40 pictures", static)
        self.assertEqual(static.count(": no signal"), noregion.DESCRIBE_MAX, static)
        self.assertEqual(dict_after(live, "nearest listener"), {"parent": noregion.LIVE_MAX}, live)
        calls = int(re.search(r"(\d+) CDP calls", live).group(1))
        self.assertLessEqual(calls, noregion.LIVE_CALLS_MAX)
        # a smaller budget: the rest is counted as left over, never read
        old = noregion.LIVE_CALLS_MAX
        noregion.LIVE_CALLS_MAX = 6
        try:
            _, static, live, mine = self.lines("noregion-many.html")
        finally:
            noregion.LIVE_CALLS_MAX = old
        self.assertRegex(live, r"\d+ left over the budget")
        self.assertLessEqual(int(re.search(r"(\d+) CDP calls", live).group(1)), 6 + 4)

    def test_once_per_set(self):
        """A second capture of the same page load with the same pictures does not read them again."""
        from browsing.noregion import LIVE_RUNS_PER_LOAD
        self.assertGreaterEqual(LIVE_RUNS_PER_LOAD, 1)
        _, static, live, mine = self.lines("noregion-doc.html")
        self.assertIsNotNone(live)
        start = len(self.log)
        self.w.noregion_pending = None
        key = self.w.noregion_runs["key"]
        nr = {"live": [{"chain": [1]}]}
        self.w.noregion_runs["seen"].add((1,))
        self.w.noregion_pending = (key, nr)
        self.w.noregion_after({"gen": 1})
        self.assertFalse(any("no region, live" in ln for ln in self.log[start:]))


class TimeBudget(unittest.TestCase):
    def test_pictures_beyond_the_time_budget_are_left_over(self):
        """live() with a clock that each call moves by 20 ms."""
        from browsing import noregion
        now = [100.0]

        def took(answer):
            now[0] += 0.02
            return answer
        cdp = SimpleNamespace(send=lambda method, params: took(
            {"listeners": []} if method == "DOMDebugger.getEventListeners" else {"object": {"objectId": "o"}, "result": {"objectId": "w"}}))
        world = SimpleNamespace(resolve=lambda bid, group: took("o"), call_on=lambda *a: took({"hit": "self", "tag": "div"}),
                                release=lambda group: None)
        st = {"document": 1, "live": [{"chain": [10 + i], "tag": "div", "box": (0, 0, 60, 60)} for i in range(noregion.LIVE_MAX)]}
        with mock.patch.object(noregion, "time", SimpleNamespace(monotonic=lambda: now[0])):
            res = noregion.live(cdp, world, st)
        self.assertEqual(res["checked"] + res["over_budget"], noregion.LIVE_MAX)
        self.assertGreater(res["checked"], 0)
        self.assertGreater(res["over_budget"], 0)
        self.assertLessEqual(res["ms"], noregion.LIVE_BUDGET_S * 1000 + 40)     # the calls under way may end


if __name__ == "__main__":
    unittest.main()
