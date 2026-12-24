"""HTML label activation (D-225): a <label> of a checkbox, a radio button or a button has a region
of its control's kind over its own boxes, in the main document and inside a frame of another site;
the click is dispatched once, at its point, as the user's click, after the browser's own
label.control was found to be the same control, of the same kind, enabled. STALE when the label's
control changed or an interactive element inside the label is at the point; REFUSED when the
control was disabled meanwhile. No region for a label of a disabled control, of a text field, of
nothing, or of an element of another tree, and none for an invisible control without a label;
independent elements inside a label keep their own regions. The backend in use is the one asked for.

Local pages only (server/tests/pages/labels*.html). One Worker for the class, as
tests/test_frames_click.py, whose helpers this reuses.

Run from server/: ../.venv/bin/python -m unittest tests.test_labels
(SPLITWEB_TEST_BROWSER=headed for the headed backend.)"""
import ast
import os
import re
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

from tests import BROWSER  # noqa: E402
import tests.test_frames_click as FC  # noqa: E402  (its helpers; a module, so its tests do not run here)

ORIGIN = (20, 20)       # labels.html: the content-box origin of its frame
TILES = {"w1": (10, 10), "w2": (60, 10), "w3": (110, 10), "w5": (160, 10), "w7": (210, 10), "w4": (260, 10),
         "n1": (10, 60), "n2": (60, 60), "n3": (110, 60), "n4": (160, 60), "n5": (210, 60), "k11": (260, 60),
         "n6": (310, 60)}
K6, A6, W6 = (23, 130), (125, 130), (60, 130)       # inside label w6: its checkbox, a link, the label itself


def centre(origin, el):
    x, y = TILES[el]
    return origin[0] + x + 20, origin[1] + y + 20


def at(origin, p):
    return origin[0] + p[0], origin[1] + p[1]


LABEL_NOTE = re.compile(r"(\d+) labels, (\d+) with regions (\{.*?\}), excluded (\{.*?\}), "
                        r"invisible controls (\{.*?\}) \(labelled (\{.*?\})\)")


def counters(line):
    """[(labels, with regions, kinds, excluded, invisible controls, invisible labelled controls)]
    of a log line: the main document's, then the frames' (D-225)."""
    return [(int(a), int(b)) + tuple(ast.literal_eval(x) for x in rest)
            for a, b, *rest in LABEL_NOTE.findall(line)]


class Labels(unittest.TestCase):
    _h = FC.FrameClicks.__dict__
    setUpClass, tearDownClass = _h["setUpClass"], _h["tearDownClass"]
    results, load, region_at, hits = _h["results"], _h["load"], _h["region_at"], _h["hits"]
    region_object, frame = _h["region_object"], _h["frame"]
    base_click = _h["click"]
    def cases(self):
        """(page, origin, frame path) for the main document and the frame of another site."""
        return (("labels-inner.html", (0, 0), []), ("labels.html", ORIGIN, ["cross"]))

    def label_click(self, doc, p, path, before=None):
        """A click at p through the region there, with the label's control in the job as the session
        sets it (browse.py); returns (outcome, the page's acts)."""
        def after(page):
            return self.frame(page, path).evaluate("window.acts")
        return self.click(doc, p, before=(lambda page: self.frame(page, path).evaluate(before)) if before else None,
                          after=after)

    def click(self, doc, p, before=None, after=None):
        # FrameClicks.click with the job's "label" entry (browse.py: targets entry 4)
        from browsing.interact import Interaction
        real_init = Interaction.__init__
        _, info, _ = self.region_at(doc.page, p)

        def init(ia, w, job):
            if len(info) > 3 and info[3]:
                job["label"] = info[3]
            real_init(ia, w, job)
        Interaction.__init__ = init
        try:
            return self.base_click(doc, p, before, after)
        finally:
            Interaction.__init__ = real_init

    # ------------------------------------------------------------------- backend
    def test_backend(self):
        """The Chromium in use is the backend asked for: the headless shell says so in its user
        agent, the full build does not."""
        self.assertEqual(self.w.browser.backend, BROWSER)
        doc = self.load("labels-inner.html")
        _, ua = self.click(doc, centre((0, 0), "w1"), after=lambda page: page.evaluate("navigator.userAgent"))
        self.assertEqual("HeadlessChrome" in ua, BROWSER != "headed", ua)

    # ------------------------------------------------------------------- regions
    def test_regions(self):
        from browsing.convert import BUTTON, CHECKBOX, LINK
        CHK, RAD = 1, 2
        want = {"w1": (CHECKBOX, 0), "w2": (CHECKBOX, 0), "w3": (CHECKBOX, RAD), "w5": (BUTTON, 0),
                "w7": (CHECKBOX, 0), "w4": (CHECKBOX, 0)}
        for page_name, origin, path in self.cases():
            doc = self.load(page_name)
            for el, (kind, flags) in want.items():
                o = self.region_object(doc.page, centre(origin, el))
                self.assertIsNotNone(o, (page_name, el))
                self.assertEqual((o["kind"], o["flags"] & (CHK | RAD)), (kind, flags), (page_name, el))
                info = doc.page.targets[o["target_node"]]
                self.assertEqual(len(info), 4, (page_name, el))            # the label's control rides along
                self.assertIn("control", info[3])
                self.assertEqual(bool(info[2]), bool(path), (page_name, el))
            for el in ("n1", "n2", "n3", "n5", "k11", "n6"):
                self.assertIsNone(self.region_object(doc.page, centre(origin, el)), (page_name, el))
            # a label of nothing keeps the other rules: cursor: pointer makes it a button, no label
            o = self.region_object(doc.page, centre(origin, "n4"))
            self.assertEqual(o["kind"], BUTTON, page_name)
            self.assertEqual(len(doc.page.targets[o["target_node"]]), 3 if path else 2, page_name)
            # independent elements inside a label keep their own regions, above the label's
            for p, kind, n in ((K6, CHECKBOX, 3 if path else 2), (A6, LINK, 3 if path else 2), (W6, CHECKBOX, 4)):
                o = self.region_object(doc.page, at(origin, p))
                self.assertEqual(o["kind"], kind, (page_name, p))
                self.assertEqual(len(doc.page.targets[o["target_node"]]), n, (page_name, p))

    def test_counters(self):
        """Counters only (log), the same in the main document and inside a frame."""
        want = (13, 7, {"checkbox": 5, "radio": 1, "button": 1},
                {"no control": 3, "other control": 1, "disabled control": 2},
                {"tiny": 1, "opacity 0": 2}, {"tiny": 3, "no box": 1, "opacity 0": 1})

        def norm(c):
            return c[:2] + tuple(dict(sorted(d.items())) for d in c[2:])
        self.load("labels-inner.html")
        line = next(x for x in reversed(self.log) if "labels (D-225)" in x)
        self.assertEqual([norm(c) for c in counters(line)], [norm(want)], line)
        self.load("labels.html")
        line = next(x for x in reversed(self.log) if "labels (D-225)" in x)
        self.assertIn("labels (D-225): none; in frames: ", line)
        self.assertEqual([norm(c) for c in counters(line)], [norm(want)], line)

    # ------------------------------------------------------------------- clicks
    def test_clicks(self):
        """One activation of the control per click, through the label (its own click on the
        control, then change), whatever hides the control."""
        expect = {"w1": ("k1", ["click", "change"]), "w2": ("k2", ["click", "change"]),
                  "w3": ("k3", ["click", "change"]), "w5": ("k5", ["click"]),
                  "w7": ("k7", ["click", "change"]), "w4": ("k4", ["click", "change"])}
        for page_name, origin, path in self.cases():
            for el, (ctl, acts) in expect.items():
                doc = self.load(page_name)
                out, seen = self.label_click(doc, centre(origin, el), path)
                self.assertIn(out, ("REFRESHED", "NO_CHANGE"), (page_name, el))
                self.assertEqual(seen, {ctl: acts}, (page_name, el))

    def test_inside_label(self):
        """The label's own part, its checkbox, and a link inside it: each acts once on its own."""
        for page_name, origin, path in self.cases():
            for p, want in ((W6, {"k6": ["click", "change"]}), (K6, {"k6": ["click", "change"]}),
                            (A6, {"a6": ["click"]})):
                doc = self.load(page_name)
                out, seen = self.label_click(doc, at(origin, p), path)
                self.assertIn(out, ("REFRESHED", "NO_CHANGE"), (page_name, p))
                self.assertEqual(seen, want, (page_name, p))

    def changed(self, el, change, expect):
        for page_name, origin, path in self.cases():
            doc = self.load(page_name)
            out, seen = self.label_click(doc, centre(origin, el), path, before=change)
            self.assertEqual(out, expect, (page_name, el, change))
            self.assertEqual(seen, {}, (page_name, el, change))      # nothing activated

    def test_association_changed(self):
        self.changed("w2", "el('w2').htmlFor = 'k1'", "STALE")

    def test_association_removed(self):
        self.changed("w2", "el('w2').htmlFor = 'nothing'", "STALE")

    def test_control_replaced(self):
        # another element takes the id first in tree order: label.control is no longer the control seen
        self.changed("w2", "const c = document.createElement('input'); c.type = 'checkbox'; c.id = 'k2';"
                           " c.style.display = 'none'; document.body.prepend(c)", "STALE")

    def test_control_kind_changed(self):
        self.changed("w2", "el('k2').type = 'text'", "STALE")

    def test_control_disabled_since(self):
        self.changed("w1", "el('k1').disabled = true", "REFUSED")

    def test_control_inert_since(self):
        self.changed("w2", "el('k2').inert = true", "REFUSED")

    def test_interactive_element_inside_since(self):
        self.changed("w2", "const b = document.createElement('button'); b.type = 'button';"
                           " b.style.cssText = 'position:absolute;left:0;top:0;width:40px;height:40px';"
                           " el('w2').append(b)", "STALE")

    def test_label_gone(self):
        self.changed("w2", "el('w2').remove()", "STALE")



if __name__ == "__main__":
    unittest.main()
