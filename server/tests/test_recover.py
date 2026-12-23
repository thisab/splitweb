"""Interaction: one bounded capture after the document is replaced during the capture that
follows the dispatch (PROTOCOL.md 10.12 step 6, D-207; G10 backend C finding).

In-process: a Worker with a Chromium tab on the page server (tests/pagesrv.py, tests/pages/
recover.html, whose click is counted by the page server), driven with interaction jobs. The
failure of the G10 session is injected deterministically: after the isolated world of the
capture has been created the page is made to navigate and the test waits for the commit, so the
next Runtime.evaluate fails with "Cannot find context with specified id". Checked: the answer
(NAVIGATED with the new page's document), one result, one dispatch (the page's own count, the
CDP count and Interaction.begin_dispatch), the log line; and that nothing is recovered twice or
past the deadline, and that a stop or the deadline are never recovered from. Then end to end,
through server/browse.py and the scripted client (the revision of the session). Needs the Chromium
sandbox (no ulimit -v). Run from server/: ../.venv/bin/python -m unittest tests.test_recover"""
from collections import Counter
import os
import re
import sys
import time
import unittest
from types import SimpleNamespace

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

import tests  # noqa: E402,F401  the browser asked for, checked (D-238)
from test_interaction import EndToEnd           # noqa: E402

NAV = "location.href = 'result.html?t=injected'"


class Probe:
    """What a run saw (the counters), and the state the injections share."""
    def __init__(self):
        self.dispatches = 0     # Interaction.begin_dispatch calls
        self.presses = 0        # Input.dispatchMouseEvent mousePressed sent to the tab
        self.captures = 0       # Worker.capture_for calls
        self.calls = Counter()  # (CDP method, type) of what was sent to the tab by Input.* methods
        self.errors = []        # what Interaction.recover was handed
        self.armed = False      # the capture after the click has begun
        self.fired = False      # the page was made to navigate
        self.worker = None


class Rig(unittest.TestCase):
    """One Worker for the class; each test loads recover.html and clicks its button."""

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
        args = SimpleNamespace(policy=Policy([("127.0.0.1", cls.port)]), load_timeout=30)
        conv = (Fonts(), CLIENT_FACES, E.Policy(2, deflate=True, jpeg=True),
                G.Limits(1024, 3 << 20, 1 << 20, 2 << 20, 3 << 20))
        cls.w = Worker(1, args, lambda: (640, 400), conv, lambda: 1, cls.log.append, interaction=True)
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

    def results(self, seconds=60, until=None):
        """The results that arrive: the first (and the ones with it), or until() is true."""
        out, t0 = [], time.monotonic()
        while time.monotonic() - t0 < seconds:
            time.sleep(0.1)
            out += self.w.take()
            if (out and until is None) or (until and until()):
                break
        return out

    def load(self, query, page="recover.html"):
        self.w.submit({"gen": 1, "url": f"http://127.0.0.1:{self.port}/{page}?{query}", "alt": None,
                       "reload": False, "referer": None})
        res = self.results()
        self.assertEqual(len(res), 1)
        self.assertIsNone(res[0].error, res[0].error)
        return res[0]

    def click_job(self, doc, text=None):
        """The job for the page's only region: a click on its centre, or (text) INPUT_TEXT with SUBMIT."""
        from swcore.session import P
        page = doc.page
        tn, (bid, kind) = next(iter(page.targets.items()))
        reg = next(o for o in page.objects if o["op"] == P.INTERACTIVE_REGION and o["target_node"] == tn)
        x, y, w, h = (v / 64 for v in reg["bounds"])
        type(self).seq += 1
        now = time.monotonic()
        job = {"task": "interact", "gen": 1, "seq": self.seq, "origin": now, "deadline": now + 58.0,
               "load": doc.load, "shown": page, "bid": bid, "kind": kind, "url": "(interaction)",
               "op": "click", "x": x + w / 2, "y": y + h / 2, "sx": 0, "sy": 0, "layer": None}
        if text is not None:
            job.update(op="text", text=text, submit=True, multiline=False, vkey=page.fields[tn][1])
        return job

    def hits(self, k):
        import pagesrv
        return pagesrv.COUNTS.get(k, 0)

    def interact(self, query, k, patches=(), until=None, page="recover.html", text=None):
        """Loads recover.html?k=K&query and clicks its button with the patches applied, each
        (class, name, factory(probe, original) -> replacement). Returns (results, probe)."""
        from browsing.interact import Interaction
        from browsing.worker import Worker
        doc = self.load(f"k={k}&{query}", page)
        probe = Probe()
        cdp = self.w.browser.cdp
        real_send = cdp.send

        def send(method, params=None, *a, **kw):
            if method.startswith("Input."):
                probe.calls[(method, (params or {}).get("type"))] += 1
            if method == "Input.dispatchMouseEvent" and (params or {}).get("type") == "mousePressed":
                probe.presses += 1
            return real_send(method, params, *a, **kw)

        def counting(cls, name, note):
            real = cls.__dict__[name]

            def f(*a, **kw):
                note(a)
                return real(*a, **kw)
            return real, f

        def note_capture(a):
            if not probe.captures:
                probe.armed, probe.worker = True, a[0]
            probe.captures += 1
        base = [(Interaction, "begin_dispatch", lambda a: setattr(probe, "dispatches", probe.dispatches + 1)),
                (Interaction, "recover", lambda a: probe.errors.append(str(a[1]))),
                (Worker, "capture_for", note_capture)]
        saved = []
        try:
            cdp.send = send
            for cls, name, note in base:
                real, f = counting(cls, name, note)
                saved.append((cls, name, real))
                setattr(cls, name, f)
            for cls, name, factory in patches:
                real = cls.__dict__[name]
                saved.append((cls, name, real))
                setattr(cls, name, factory(probe, real))
            self.w.submit(self.click_job(doc, text))
            res = self.results(60, until)
            time.sleep(0.3)
            res += self.w.take()
        finally:
            for cls, name, real in reversed(saved):
                setattr(cls, name, real)
            del cdp.send
        return res, probe

    def logged(self):
        return "\n".join(l for l in self.log if f"interaction {self.seq}:" in l)

    def only(self, res):
        self.assertEqual(len(res), 1, res)
        self.assertIsNotNone(res[0].interaction)
        return res[0], res[0].interaction


def lose_context(probe, real):
    """World.context: for the first world the capture after the click creates, make the page
    navigate and wait for the commit; the context it returns is then gone."""
    def context(self):
        if probe.armed and not probe.fired and self.ctx is None:
            probe.fired = True
            c = real(self)
            b = probe.worker.browser
            b.page.evaluate("() => { setTimeout(() => { " + NAV + "; }, 0); }")
            b.page.wait_for_url(re.compile("t=injected"), wait_until="commit")
            return c
        return real(self)
    return context


def replace_after_capture(probe, real):
    """Worker.capture_for: the first capture after the click succeeds, and the page is replaced
    before it returns."""
    def capture_for(self, job, acquire):
        out = real(self, job, acquire)
        if probe.captures == 1:
            probe.fired = True
            self.browser.page.evaluate("() => { setTimeout(() => { " + NAV + "; }, 0); }")
            self.browser.page.wait_for_url(re.compile("t=injected"), wait_until="commit")
        return out
    return capture_for


def slow_world(probe, real):
    """World.context: the first world of the capture after the click is created, and used
    0.8 s later (the page's own navigation, 700 ms after the click, has committed by then)."""
    def context(self):
        if probe.armed and not probe.fired and self.ctx is None:
            probe.fired = True
            c = real(self)
            time.sleep(0.8)
            return c
        return real(self)
    return context


def no_time_left(probe, real):
    return lambda self: time.monotonic() - 1 if probe.fired else real(self)


def second_capture_fails(probe, real):
    def capture_for(self, job, acquire):
        if probe.captures >= 1:
            probe.attempts = getattr(probe, "attempts", 0) + 1
            raise RuntimeError("the second capture fails")
        return real(self, job, acquire)
    return capture_for


def check_raises(exc):
    def factory(probe, real):
        def check(self, job):
            if probe.fired:
                raise exc()
            return real(self, job)
        return check
    return factory


def stopped(probe, real):
    return lambda self, job: True if probe.fired else real(self, job)


class RecoverTest(Rig):
    def injected(self, k, name, factory, query="m=none", more=(), **kw):
        from browsing.world import World
        from browsing.worker import Worker
        patch = (World if name == "context" else Worker, name, factory)
        return self.interact(query, k, [patch, *more], **kw)

    def probe_of(self, probe):
        return (probe.dispatches, probe.presses)

    def test_context_lost_after_the_click(self):
        """a) The G10 failure: the page navigates after the isolated world of the capture was
        created. One bounded second capture: NAVIGATED with the new page's document, one
        result, the click dispatched once."""
        res, probe = self.injected("lost", "context", lose_context)
        r, ia = self.only(res)
        self.assertEqual((ia["outcome"], ia["doc"]), (2, "new"), self.logged())      # NAVIGATED
        self.assertTrue(r.url.endswith("/result.html?t=injected"), r.url)
        self.assertNotEqual(r.load, None)
        self.assertEqual(ia["load"], r.load)
        self.assertEqual((probe.dispatches, probe.presses, self.hits("lost")), (1, 1, 1))
        self.assertEqual(probe.captures, 2)
        self.assertEqual(len(probe.errors), 1)
        self.assertIn("Cannot find context with specified id", probe.errors[0])
        log = self.logged()
        self.assertRegex(log, r"the document was replaced during the capture \(.*\): captured again once")
        self.assertNotIn("internal error", log)
        self.assertEqual(log.count("captured again once"), 1)
        self.assertRegex(log, r"NAVIGATED, new document")

    def test_replaced_after_a_successful_capture(self):
        """The capture returned, but the page load is no longer the one it began with: the
        same single recovery, never a document of the old load."""
        res, probe = self.injected("after", "capture_for", replace_after_capture)
        r, ia = self.only(res)
        self.assertEqual((ia["outcome"], ia["doc"]), (2, "new"), self.logged())
        self.assertTrue(r.url.endswith("/result.html?t=injected"), r.url)
        self.assertEqual((probe.dispatches, probe.presses, self.hits("after"), probe.captures), (1, 1, 1, 2))
        self.assertEqual(probe.errors and "load changed" in probe.errors[0], True, probe.errors)
        self.assertIn("captured again once", self.logged())

    def test_page_navigates_after_the_quiet_window(self):
        """b) A click handler that navigates 700 ms after the click (after the 500 ms quiet
        window), the capture slowed so that the document is replaced during it: NAVIGATED with
        the target page's document, however it was found; one click."""
        res, probe = self.injected("delay", "context", slow_world, query="m=delay")
        r, ia = self.only(res)
        self.assertEqual((ia["outcome"], ia["doc"]), (2, "new"), self.logged())
        self.assertTrue(r.url.endswith("/result.html?t=recovered"), r.url)
        self.assertEqual((probe.dispatches, probe.presses, self.hits("delay")), (1, 1, 1))
        self.assertNotIn("internal error", self.logged())     # found by the settling, the recheck or the recovery

    def test_no_time_left(self):
        """c) The document was replaced but the deadline leaves no time: FAILED, once, no
        second capture, no second dispatch."""
        from browsing.interact import Interaction
        res, probe = self.injected("late", "context", lose_context, more=[(Interaction, "capture_by", no_time_left)])
        r, ia = self.only(res)
        self.assertEqual(ia["outcome"], 6, self.logged())                              # FAILED
        self.assertIsNone(ia["doc"])
        self.assertEqual((probe.dispatches, probe.presses, self.hits("late"), probe.captures), (1, 1, 1, 1))
        self.assertIn("no second capture is possible: no time is left", self.logged())
        self.assertNotIn("captured again once", self.logged())

    def test_second_capture_fails(self):
        """c) The recovery capture fails too: FAILED, once; no third capture, no dispatch."""
        from browsing.worker import Worker
        res, probe = self.injected("twice", "context", lose_context, more=[(Worker, "capture_for", second_capture_fails)])
        r, ia = self.only(res)
        self.assertEqual(ia["outcome"], 6, self.logged())
        self.assertEqual((probe.dispatches, probe.presses, self.hits("twice"), probe.captures), (1, 1, 1, 1))
        self.assertEqual((len(probe.errors), probe.attempts), (1, 1))
        self.assertEqual(self.logged().count("captured again once"), 1)

    def test_abandoned_and_overdue_propagate(self):
        """d) A stop or a passed deadline during the recovery is not recovered from: a stop
        gives no answer (as without recovery), the deadline FAILED; one capture only."""
        from browsing.worker import Worker, Abandoned, Overdue
        n = self.seq + 1
        res, probe = self.injected("abandon", "context", lose_context,
                                   more=[(Worker, "check", check_raises(Abandoned))],
                                   until=lambda: f"interaction {n}: abandoned" in self.log)
        self.assertEqual(res, [])
        self.assertEqual((probe.dispatches, probe.presses, self.hits("abandon"), probe.captures), (1, 1, 1, 1))
        self.assertNotIn("captured again once", self.logged())
        res, probe = self.injected("overdue", "context", lose_context, more=[(Worker, "check", check_raises(Overdue))])
        r, ia = self.only(res)
        self.assertEqual(ia["outcome"], 6, self.logged())
        self.assertEqual((probe.dispatches, probe.presses, self.hits("overdue"), probe.captures), (1, 1, 1, 1))
        self.assertIn("deadline passed", self.logged())
        self.assertNotIn("captured again once", self.logged())

    def test_stop_during_the_failed_capture(self):
        """d) The request is no longer the session's when the capture fails: no recovery, no answer."""
        from browsing.worker import Worker
        n = self.seq + 1
        res, probe = self.injected("stop", "context", lose_context, more=[(Worker, "stale", stopped)],
                                   until=lambda: f"interaction {n}: abandoned" in self.log)
        self.assertEqual(res, [])
        self.assertEqual((probe.dispatches, probe.presses, self.hits("stop"), probe.captures), (1, 1, 1, 1))
        self.assertNotIn("captured again once", self.logged())

    def test_generic_error_in_the_capture(self):
        """An error in the capture with the page load unchanged and no navigation is not a
        replaced document: FAILED as before, one capture, no recovery."""
        from browsing.worker import Worker

        def fails_after(probe, real):
            def capture_for(self, job, acquire):
                real(self, job, acquire)
                raise RuntimeError("the conversion failed")
            return capture_for
        res, probe = self.interact("m=none", "generic", [(Worker, "capture_for", fails_after)])
        r, ia = self.only(res)
        self.assertEqual((ia["outcome"], ia["doc"]), (6, None), self.logged())
        self.assertEqual((probe.dispatches, probe.presses, self.hits("generic"), probe.captures), (1, 1, 1, 1))
        self.assertEqual(len(probe.errors), 1)
        self.assertNotIn("captured again once", self.logged())
        self.assertNotIn("no second capture", self.logged())

    def test_error_outside_a_capture(self):
        """An error of step 6 that is not in a capture, after a click that navigated: FAILED, no
        recovery (D-207 considers errors raised inside a capture only)."""
        from browsing.interact import Interaction

        def navigate_in_settle(probe, real):
            def settle(self, nav0):
                probe.fired = True
                b = self.b
                b.page.evaluate("() => { setTimeout(() => { " + NAV + "; }, 0); }")
                b.page.wait_for_url(re.compile("t=injected"), wait_until="commit")
            return settle

        def fails_after_waiting(probe, real):
            def wait_navigation(self, nav0):
                real(self, nav0)
                raise RuntimeError("an error that is not the capture's")
            return wait_navigation
        res, probe = self.interact("m=none", "outside", [(Interaction, "settle", navigate_in_settle),
                                                         (Interaction, "wait_navigation", fails_after_waiting)])
        r, ia = self.only(res)
        self.assertEqual((ia["outcome"], ia["doc"]), (6, None), self.logged())
        self.assertEqual((probe.dispatches, probe.presses, self.hits("outside"), probe.captures), (1, 1, 1, 0))
        self.assertNotIn("captured again once", self.logged())

    def test_text_with_submit(self):
        """INPUT_TEXT with SUBMIT, the document replaced during the capture after Enter: the text
        is entered once and Enter pressed once (the form was submitted once), NAVIGATED."""
        from browsing.world import World
        res, probe = self.interact("m=none", "form", [(World, "context", lose_context)], page="recoverform.html",
                                   text="hello")
        r, ia = self.only(res)
        self.assertEqual((ia["outcome"], ia["doc"]), (2, "new"), self.logged())
        self.assertTrue(r.url.endswith("/result.html?t=injected"), r.url)
        self.assertEqual(probe.dispatches, 1)
        self.assertEqual(probe.calls[("Input.insertText", None)], 1, probe.calls)
        self.assertEqual(probe.calls[("Input.dispatchKeyEvent", "keyDown")], 1, probe.calls)
        self.assertEqual(self.hits("form"), 1)
        self.assertEqual(probe.captures, 2)
        self.assertIn("captured again once", self.logged())
        self.assertNotIn("not submitted", self.logged())

    def test_no_replay_guard(self):
        """The dispatch cannot be entered twice, or after a recovery (3)."""
        from browsing.interact import Interaction
        ia = Interaction(self.w, {"seq": 0})
        ia.begin_dispatch()
        with self.assertRaises(AssertionError):
            ia.begin_dispatch()
        ia = Interaction(self.w, {"seq": 0})
        ia.recovered = True
        with self.assertRaises(AssertionError):
            ia.begin_dispatch()

    def test_same_page_click_unchanged(self):
        """e) A click that changes nothing: NO_CHANGE, one capture, no recovery."""
        res, probe = self.interact("m=none", "plain")
        r, ia = self.only(res)
        self.assertEqual((ia["outcome"], ia["doc"]), (0, None), self.logged())
        self.assertEqual((probe.dispatches, probe.presses, self.hits("plain"), probe.captures, probe.errors),
                         (1, 1, 1, 1, []))
        self.assertNotIn("captured again once", self.logged())


class SessionRecoverTest(EndToEnd):
    """Through server/browse.py: a heavy page whose click navigates 700 ms later (the capture
    after the quiet window is still running when the document is replaced): NAVIGATED, one
    document, the revision up by one, one click."""
    SERVER_ARGS = ["--late-recapture", "0"]

    def test_delayed_navigation(self):
        import pagesrv
        st = self.steps(self.check(self.url("recover.html?k=e2e&m=delay&n=2500"), "ckind:button#1", "wait:3"))
        step = st["ckind:button#1"]
        self.assertEqual(self.result(step), "RESULT 1 NAVIGATED revision 2", step)
        docs = self.docs(step) + self.docs(st["wait:3"])
        self.assertEqual(len(docs), 1, docs)
        self.assertIn("/result.html?t=recovered", docs[0])
        self.assertEqual(pagesrv.COUNTS.get("e2e"), 1)


class SessionLateRecaptureTest(EndToEnd):
    """The same with the late recapture enabled (its default): one result, the recovery document
    revision 2, and no document of the late recapture before it or equal to it."""
    SERVER_ARGS = []

    def test_recovery_then_late_recapture(self):
        import pagesrv
        st = self.steps(self.check(self.url("recover.html?k=latecap&m=delay&n=2500"), "ckind:button#1", "wait:9"))
        click, later = st["ckind:button#1"], st["wait:9"]
        self.assertEqual(self.result(click), "RESULT 1 NAVIGATED revision 2", click)
        self.assertEqual(sum(1 for ln in click + later if ln.startswith("RESULT ")), 1)
        docs = self.docs(click)
        self.assertEqual(len(docs), 1, docs)
        self.assertIn("/result.html?t=recovered", docs[0])
        self.assertRegex(docs[0], r"^document 2: ")
        revs = [int(re.match(r"document (\d+)", d).group(1)) for d in self.docs(later)]
        self.assertTrue(all(r > 2 for r in revs) and len(revs) <= 1, self.docs(later))
        self.assertEqual(pagesrv.COUNTS.get("latecap"), 1)


if __name__ == "__main__":
    unittest.main()
