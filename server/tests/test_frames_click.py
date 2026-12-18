"""Clicks inside frames (D-214; PROTOCOL.md 9.5.1, 10.12 step 4 item 4.4): regions for the LINK,
BUTTON and CHECKBOX elements of frames shown as they are, none for text fields, password fields,
disabled controls or altered frames; a click validated at every level of the frame chain and
dispatched only to the element actually under the point; STALE when anything changed, inside a
frame whose element did not move as well as outside it.

Local pages only (server/tests/pages/fclick*.html): a same-origin frame with a border and padding,
a frame of another site (127.0.0.1 and localhost: its own process where Chromium isolates sites,
as under the headed backend), a same-origin frame holding a frame of another site, an altered
frame, a scaled frame and a frame whose text changes all the time. One Worker for the class, as
tests/test_recover.py; the page is changed, and what the page received is read, on the worker's
thread (Playwright's objects belong to it), through a wrapper of Interaction.run.

ARIA selection roles (D-215; pages/aria*.html): checkbox, switch, radio, menuitemcheckbox and
menuitemradio elements in the main document and in a frame of another site, checked, unchecked,
mixed and disabled; the role table's first-role rule; clicks, and REFUSED or STALE when the
element was disabled, given another role, or (inside a frame) checked meanwhile; the diagnostic.

Run from server/: ../.venv/bin/python -m unittest tests.test_frames_click
(SPLITWEB_TEST_BROWSER=headed for the headed backend.)"""
import os
import sys
import time
import unittest
from types import SimpleNamespace

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

from tests import BROWSER  # noqa: E402

# the content-box origins of the frames (fclick.html, page px) and the centres of the inner
# page's elements (fclick-inner.html, frame px)
SAME, CROSS, NEST = (25, 25), (20, 200), (20, 410)
B, LINK, C, PTR, D, T, PW = (60, 25), (145, 23), (20, 60), (240, 25), (160, 62), (60, 95), (160, 95)
L2, L3 = (222, 68), (225, 93)       # links inside an inline box and a display: contents box with overflow: hidden
ARIA = (20, 20)                     # the content-box origin of aria.html's frame


def aria_at(origin, el):
    """The centre of element el of aria-inner.html (20x20 boxes) from origin."""
    col, row = {"c1": (10, 10), "c2": (40, 10), "c3": (70, 10), "c4": (100, 10), "sw": (130, 10), "mc": (160, 10),
                "r1": (10, 40), "r2": (40, 40), "mr": (70, 40), "pc": (100, 40), "fc": (130, 40), "ac": (160, 40),
                "bs": (190, 40), "tb": (10, 70), "cp": (40, 70)}[el]
    return origin[0] + col + 10, origin[1] + row + 10


def at(origin, p):
    return origin[0] + p[0], origin[1] + p[1]


class FrameClicks(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        import pagesrv
        from browsing.fonts import Fonts
        from browsing.netguard import Policy
        from browsing.worker import Worker
        from render import CLIENT_FACES
        from swcore import imgenc as E, imgplan as G
        cls.web = pagesrv.start()
        cls.port = cls.web.server_address[1]
        cls.log = []
        args = SimpleNamespace(policy=Policy([("127.0.0.1", cls.port)]), load_timeout=30, frames="show")
        conv = (Fonts(), CLIENT_FACES, E.Policy(2, deflate=True, jpeg=True),
                G.Limits(1024, 3 << 20, 1 << 20, 2 << 20, 3 << 20))
        cls.w = Worker(1, args, lambda: (800, 700), conv, lambda: 1, cls.log.append, interaction=True)
        cls.w.start()
        cls.w.ready.wait(120)
        if cls.w.browser is None:
            raise RuntimeError(cls.w.start_error)
        cls.seq = 0

    @classmethod
    def tearDownClass(cls):
        cls.w.stop()
        cls.web.shutdown()
        cls.web.server_close()
        text = "\n".join(cls.log)
        assert "internal error" not in text, text[-3000:]

    def results(self, seconds=60):
        out, t0 = [], time.monotonic()
        while time.monotonic() - t0 < seconds and not out:
            time.sleep(0.1)
            out += self.w.take()
        return out

    def load(self, page="fclick.html"):
        type(self).seq += 1             # a new address each time: a new page load, its frames afresh
        self.w.submit({"gen": 1, "url": f"http://127.0.0.1:{self.port}/{page}?n={self.seq}", "alt": None,
                       "reload": False, "referer": None})
        res = self.results()
        self.assertEqual(len(res), 1)
        self.assertIsNone(res[0].error, res[0].error)
        return res[0]

    @staticmethod
    def region_object(page, p):
        """The topmost INTERACTIVE_REGION object at page point p, or None."""
        from swcore.session import P
        hit = None
        for o in page.objects:
            if o["op"] == P.INTERACTIVE_REGION:
                x, y, w, h = (v / 64 for v in o["bounds"])
                if x <= p[0] < x + w and y <= p[1] < y + h:
                    hit = o
        return hit

    def region_at(self, page, p):
        """(target_node, its targets entry, kind) of the topmost region at page point p, or None."""
        hit = self.region_object(page, p)
        return (hit["target_node"], page.targets[hit["target_node"]], hit["kind"]) if hit else None

    def click(self, doc, p, before=None, after=None):
        """Clicks page point p (no scroll) on the region there; before(page) runs on the worker
        thread just before the checks, after(page) just after the interaction. Returns
        (outcome name, after's value)."""
        from browsing import interact
        from browsing.interact import Interaction, OUTCOME_NAMES
        tn, info, kind = self.region_at(doc.page, p)
        type(self).seq += 1
        now = time.monotonic()
        job = {"task": "interact", "gen": 1, "seq": self.seq, "origin": now, "deadline": now + 58.0,
               "load": doc.load, "shown": doc.page, "bid": info[0], "kind": kind, "url": "(interaction)",
               "op": "click", "x": p[0], "y": p[1], "sx": 0, "sy": 0, "layer": None}
        if len(info) > 2:
            job["frame"] = info[2]
        seen = {}
        real = Interaction.run

        def run(ia):
            if before:
                before(ia.b.page)
            try:
                return real(ia)
            finally:
                if after:
                    seen["v"] = after(ia.b.page)
        Interaction.run = run
        try:
            self.w.submit(job)
            res = self.results()
        finally:
            Interaction.run = real
        self.assertEqual(len(res), 1)
        self.assertIs(interact.Interaction.run, real)
        return OUTCOME_NAMES[res[0].interaction["outcome"]], seen.get("v")

    @staticmethod
    def frame(page, path):
        """The Playwright frame at path (element ids, outermost first)."""
        f = page.main_frame
        for el in path:
            f = f.query_selector("#" + el).content_frame()
        return f

    def hits(self, path):
        return lambda page: self.frame(page, path).evaluate("window.hits")

    # -------------------------------------------------------------------------- regions
    def test_regions(self):
        from browsing.convert import BUTTON, CHECKBOX, LINK as KLINK
        doc = self.load()
        page = doc.page
        # under the headed backend #cross is out of process (and the frame inside #nest, not counted here)
        note = next(line for line in reversed(self.log) if line.startswith("frames (show)"))
        self.assertIn("1 frames outside it" if BROWSER == "headed" else "0 frames outside it", note)
        for origin in (SAME, CROSS, NEST):
            for p, kind in ((B, BUTTON), (LINK, KLINK), (C, CHECKBOX), (PTR, BUTTON), (L2, KLINK), (L3, KLINK)):
                r = self.region_at(page, at(origin, p))
                self.assertIsNotNone(r, (origin, p))
                self.assertEqual(r[2], kind, (origin, p))
                self.assertEqual(len(r[1]), 3, "a region inside a frame carries its frame chain")
            for p in (D, T, PW):            # disabled, text and password fields: no region
                self.assertIsNone(self.region_at(page, at(origin, p)), (origin, p))
        # the chain: one level for #same and #cross, two for the frame inside #nest
        self.assertEqual(len(self.region_at(page, at(SAME, B))[1][2]["chain"]), 1)
        self.assertEqual(len(self.region_at(page, at(NEST, B))[1][2]["chain"]), 2)
        # target_node values are distinct for the same element of different frames
        tns = {self.region_at(page, at(o, B))[0] for o in (SAME, CROSS, NEST)}
        self.assertEqual(len(tns), 3)
        # altered and scaled frames: none; the frame that keeps changing: none
        for p in ((420, 45), (420, 225), (420, 405)):
            self.assertIsNone(self.region_at(page, p), p)
        note = next(line for line in reversed(self.log) if "regions inside frames" in line)
        self.assertIn("'opacity'", note)
        self.assertIn("'transform'", note)

    # -------------------------------------------------------------------------- clicks
    def test_clicks(self):
        for origin, path in ((SAME, ["same"]), (CROSS, ["cross"]), (NEST, ["nest", "in"])):
            for p, name in ((B, "b"), (C, "c"), (PTR, "ptr")):
                doc = self.load()
                out, hits = self.click(doc, at(origin, p), after=self.hits(path))
                self.assertIn(out, ("REFRESHED", "NO_CHANGE"), (path, name))
                self.assertEqual(hits, [name], (path, name))

    def test_link_navigates_the_frame_only(self):
        doc = self.load()
        out, hits = self.click(doc, at(CROSS, LINK), after=lambda page: (self.frame(page, ["cross"]).url,
                                                                        page.url))
        self.assertIn(out, ("REFRESHED", "NO_CHANGE"))
        self.assertTrue(hits[0].endswith("#anchor"))
        self.assertIn("/fclick.html?n=", hits[1])

    # -------------------------------------------------------------------------- stale
    def stale(self, origin, path, before, expect="STALE"):
        doc = self.load()
        out, hits = self.click(doc, at(origin, B), before=before, after=self.hits(path))
        self.assertEqual(out, expect)
        self.assertEqual(hits, [], "nothing may be clicked")

    def test_relabelled_inside_a_frame_that_did_not_move(self):
        for origin, path in ((SAME, ["same"]), (CROSS, ["cross"]), (NEST, ["nest", "in"])):
            self.stale(origin, path, lambda page, path=path: self.frame(page, path).evaluate("relabel()"))

    def test_other_change_inside_the_frame(self):
        # the target's own text is unchanged; another element of the frame changed
        self.stale(CROSS, ["cross"], lambda page: self.frame(page, ["cross"]).evaluate("inner()"))

    def test_swapped_element(self):
        doc = self.load()
        out, hits = self.click(doc, at(CROSS, B), before=lambda page: self.frame(page, ["cross"]).evaluate("swap()"),
                               after=self.hits(["cross"]))
        self.assertEqual(out, "STALE")
        self.assertEqual(hits, [])

    def test_frame_covered(self):
        self.stale(SAME, ["same"], lambda page: page.evaluate("cover()"))

    def test_frame_moved(self):
        self.stale(SAME, ["same"], lambda page: page.evaluate("move()"))

    def test_frame_altered(self):
        self.stale(CROSS, ["cross"], lambda page: page.evaluate("fade()"))

    def test_frame_navigated(self):
        def nav(page):
            f = self.frame(page, ["cross"])
            f.evaluate("location.href = location.pathname + '?again'")
            f.wait_for_load_state("load")
        doc = self.load()
        out, _ = self.click(doc, at(CROSS, B), before=nav)
        self.assertEqual(out, "STALE")

    def test_nested_outer_frame_navigated(self):
        def nav(page):
            f = self.frame(page, ["nest"])
            f.evaluate("location.reload()")
            f.wait_for_load_state("load")
        doc = self.load()
        out, _ = self.click(doc, at(NEST, B), before=nav)
        self.assertEqual(out, "STALE")

    def test_disabled_since(self):
        self.stale(CROSS, ["cross"],
                   lambda page: self.frame(page, ["cross"]).evaluate("document.getElementById('b').disabled = true"),
                   expect="REFUSED")

    # -------------------------------------------------------------------------- ARIA roles (D-215)
    def aria_cases(self):
        """(page, origin, frame path) for the main document and the frame of another site."""
        return (("aria-inner.html", (0, 0), []), ("aria.html", ARIA, ["cross"]))

    def test_aria_regions(self):
        from browsing.convert import BUTTON, CHECKBOX, LINK as KLINK
        CHK, RAD = 1, 2
        want = {"c1": (CHECKBOX, 0), "c2": (CHECKBOX, CHK), "c3": (CHECKBOX, 0), "sw": (CHECKBOX, CHK),
                "mc": (CHECKBOX, CHK), "r1": (CHECKBOX, RAD | CHK), "r2": (CHECKBOX, RAD), "mr": (CHECKBOX, RAD),
                "fc": (CHECKBOX, 0), "ac": (KLINK, 0), "bs": (BUTTON, 0), "cp": (CHECKBOX, 0)}
        for page_name, origin, path in self.aria_cases():
            doc = self.load(page_name)
            for el, (kind, flags) in want.items():
                o = self.region_object(doc.page, aria_at(origin, el))
                self.assertIsNotNone(o, (page_name, el))
                self.assertEqual((o["kind"], o["flags"]), (kind, flags), (page_name, el))
                self.assertEqual(len(doc.page.targets[o["target_node"]]) > 2, bool(path), (page_name, el))
            # disabled (aria-disabled), the first role is presentation, a role not in the table: none
            for el in ("c4", "pc", "tb"):
                self.assertIsNone(self.region_object(doc.page, aria_at(origin, el)), (page_name, el))
            # one region for the checkbox and its pointer-cursor child
            tn = self.region_object(doc.page, aria_at(origin, "cp"))["target_node"]
            p = aria_at(origin, "cp")
            self.assertEqual(self.region_object(doc.page, (p[0] - 7, p[1] - 7))["target_node"], tn)
        # the diagnostic of the frame (log only): elements that look like controls, left out, by reason
        line = next(ln for ln in reversed(self.log) if ln.startswith("frames: document 1 "))
        self.assertIn("(depth 1, 300x150)", line)
        self.assertIn("'aria-disabled': 1", line)
        self.assertIn("'no kind': 2", line)           # pc (presentation), tb (tab)
        self.assertIn("'not outermost': 1", line)     # cp's child
        self.assertIn("div role=checkbox cursor=auto aria-checked=false aria-disabled tabindex=0 20x20@100,10: "
                      "aria-disabled", line)
        self.assertIn("div role=tab cursor=auto tabindex=0 20x20@10,70: no kind", line)
        self.assertNotIn("#x", line)

    def test_aria_clicks(self):
        for page_name, origin, path in self.aria_cases():
            for el, after in (("c1", "true"), ("sw", "false"), ("r2", "true"), ("mr", "true"), ("c3", "true")):
                doc = self.load(page_name)
                out, seen = self.click(doc, aria_at(origin, el), after=lambda page: self.frame(page, path).evaluate(
                    "[window.hits, document.getElementById('%s').getAttribute('aria-checked')]" % el))
                self.assertIn(out, ("REFRESHED", "NO_CHANGE"), (page_name, el))
                self.assertEqual(seen[0], [el], (page_name, el))
                self.assertEqual(seen[1], after, (page_name, el))     # the page's own handler ran

    def aria_changed(self, el, change, expect):
        for page_name, origin, path in self.aria_cases():
            doc = self.load(page_name)
            out, hits = self.click(doc, aria_at(origin, el),
                                   before=lambda page: self.frame(page, path).evaluate(change),
                                   after=lambda page: self.frame(page, path).evaluate("window.hits"))
            self.assertEqual(out, expect[bool(path)], (page_name, el))
            self.assertEqual(hits, [], (page_name, el))

    def test_aria_disabled_since(self):
        self.aria_changed("c1", "set('c1', 'aria-disabled', 'true')", {False: "REFUSED", True: "REFUSED"})

    def test_aria_role_changed(self):
        self.aria_changed("c1", "set('c1', 'role', 'tab')", {False: "STALE", True: "STALE"})

    def test_aria_checked_since_inside_a_frame(self):
        # inside a frame, the frame's visible state changed (10.12 step 4 item 4.4.4); in the main
        # document, as for a native checkbox, the state is not compared
        doc = self.load("aria.html")
        out, hits = self.click(doc, aria_at(ARIA, "c1"),
                               before=lambda page: self.frame(page, ["cross"]).evaluate("set('c1', 'aria-checked', 'true')"),
                               after=lambda page: self.frame(page, ["cross"]).evaluate("window.hits"))
        self.assertEqual(out, "STALE")
        self.assertEqual(hits, [])

    def test_roles(self):
        from browsing.roles import role_kind, role_of
        self.assertEqual(role_of("presentation checkbox"), "presentation")
        self.assertEqual(role_of("foo  Checkbox"), "checkbox")
        self.assertEqual(role_of("doc-noteref switch"), "doc-noteref")
        self.assertIsNone(role_of("doc- x"))
        self.assertIsNone(role_of(None))
        self.assertEqual(role_kind("radio", " true\t"), (4, 3))
        self.assertEqual(role_kind("checkbox", "mixed"), (4, 0))
        self.assertEqual(role_kind("button", "true"), (2, 0))
        self.assertIsNone(role_kind("tab", "true"))

    # -------------------------------------------------------------------------- the session's side
    def test_image_delivered(self):
        from swcore.session import Session
        from swcore import imgplan as G
        s = Session.__new__(Session)
        s.planner = G.Planner(G.Limits(1024, 3 << 20, 1 << 20, 2 << 20, 3 << 20))
        s.drawn = {"k": 5}
        self.assertFalse(s.image_delivered("k"))          # not registered (refused, or never sent)
        s.planner.entries[5] = G.Entry(5, "k", 1, 100, 100, False, 0)
        self.assertTrue(s.image_delivered("k"))
        s.planner.failed_keys.add("k")
        self.assertFalse(s.image_delivered("k"))          # DECODE_FAILED
        self.assertFalse(s.image_delivered("other"))      # a placeholder in that document


from test_interaction import EndToEnd  # noqa: E402


class FrameClicksEndToEnd(EndToEnd):
    """server/browse.py --frames show with the scripted 0.5 client: regions inside frames and
    clicks on them pass the client's reference stream check (0 problems), with no client change."""
    SERVER_ARGS = ["--frames", "show"]

    def test_click_in_frames(self):
        b_same, b_cross = at(SAME, B), at(CROSS, B)
        out = self.check(self.url("fclick.html"), f"iclick:{b_same[0]},{b_same[1]}",
                         f"iclick:{b_cross[0]},{b_cross[1]}")
        results = [ln.strip() for ln in out.splitlines() if ln.strip().startswith("RESULT ")]
        self.assertEqual(len(results), 2, out[-3000:])
        for r in results:
            self.assertRegex(r, r"^RESULT \d+ (REFRESHED|NO_CHANGE)", out[-3000:])
