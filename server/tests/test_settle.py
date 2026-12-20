"""The automatic refresh after an interaction (D-232, PROTOCOL.md 10.13.2): the frames left without
regions because they changed while their pixels were taken, or the click's own frames, are watched
while the worker is idle (their digests only, every 0.1 s, every 0.25 s after 3 s); once they hold
still for 0.3 s the page is captured and sent as a refresh (SAME_PAGE, RESTORE), at most twice per
interaction and within 15 s of the result, only if every text field is unchanged, never with any
input repeated; any request cancels it.

SettleLogic: Worker.settle_plan, settle_watch, settle_turn and settle_capture with a fake clock,
synthetic frame digests and a synthetic capture (timelines, bounds, preemption, cancellation, the
text-field rule, continuous change, frames gone, the window's end).
SettleFrames: local pages (server/tests/pages/settle*.html) in one Worker, the session's part
played by the test: a long change, two changes, a change that starts late or too late, continuous
change, a text field changed by the page, an unrelated animated frame; each click counted by the
page exactly once.
SettleSession: server/browse.py with the scripted client (tools/synthetic/check.py), whose
reference check must report 0 problems: the refresh after the result, its revision and RESTORE,
and the cancellation by a request. The stream of one session is kept for the replay through
libsplitweb (SPLITWEB_SETTLE_RECORD, a directory).

Run from server/: ../.venv/bin/python -m unittest tests.test_settle
(SPLITWEB_TEST_BROWSER=headed for the headed backend.)"""
import math
import os
import queue
import re
import sys
import time
import unittest
from types import SimpleNamespace

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

from tests import BROWSER  # noqa: E402
from tests.test_interaction import EndToEnd  # noqa: E402  (its harness; its own tests do not run here)

READ_S = 0.004                  # one frame's digest, on the fake clock
COST_S = 0.2                    # one capture and conversion, on the fake clock
FRAME = (20, 20)                # settle.html: the content origin of #f
BTN = {"S": (60, 25), "T": (180, 25), "L": (60, 65), "V": (180, 65), "C": (60, 105), "X": (180, 105),
       "P": (60, 145)}          # settle-inner.html: the buttons' centres


def at(origin, p):
    return origin[0] + p[0], origin[1] + p[1]


class FakeClock:
    def __init__(self):
        self.t = 1000.0

    def monotonic(self):
        return self.t

    def sleep(self, s):
        self.t += max(0.0, s)


# ------------------------------------------------------------------------------------- the logic
class SettleLogic(unittest.TestCase):
    def setUp(self):
        from browsing import interact, worker as W
        self.W, self.I = W, interact
        self.clock = FakeClock()
        self.real_time, self.real_key = W.time, interact.load_key
        W.time = SimpleNamespace(monotonic=self.clock.monotonic, sleep=self.clock.sleep,
                                 perf_counter=time.perf_counter, thread_time=time.thread_time)
        interact.load_key = lambda cdp: self.load
        self.load = "L1"
        self.moving = {}            # frame id -> [(start, end)] on the fake clock
        self.gone = set()
        self.text = b"before"
        self.visible = True             # the frames' digests show in the page (else a change not seen)
        self.reads, self.on_read, self.captures = 0, None, []
        self.genv = [1]
        w = W.Worker.__new__(W.Worker)
        w.log_lines = []
        w.log = w.log_lines.append
        w.current_gen = lambda: self.genv[0]
        w.jobs = queue.Queue()
        w.posted = []
        w.post = w.posted.append
        w.a = SimpleNamespace(frames="show")
        w.interaction = True
        w.browser = SimpleNamespace(cdp=None)
        w.settle_watching, w.watch_ids = None, 0
        w.watch_unstable = {"key": None, "ids": set()}
        w.watch_loads = {"key": None, "n": 0}
        w.watch_stats = {"watches": 0, "refreshes": 0, "unchanged": 0, "cancelled": 0, "expired": 0,
                         "readings": 0, "captures": 0, "read_ms": 0, "capture_ms": 0, "cpu_ms": 0}
        w.last_cost, w.cur = COST_S, None
        w.frame_digests = self.digests
        w.capture_for = self.capture
        self.w = w

    def tearDown(self):
        self.W.time = self.real_time
        self.I.load_key = self.real_key

    # the page
    def dig(self, f, t):
        if f in self.gone:
            return None
        spans = self.moving.get(f, ())
        if any(a <= t < b for a, b in spans):
            return ("moving", f, round(t, 3))
        return ("still", f, sum(1 for a, b in spans if b <= t))

    def digests(self, docs):
        out = {}
        for fd in docs:
            self.clock.t += READ_S
            out[fd.frame_id] = self.dig(fd.frame_id, self.clock.t)
        self.reads += 1
        if self.on_read:
            self.on_read()
        return out

    def page(self, state):
        from browsing.convert import P, TEXT_INPUT
        return SimpleNamespace(url="http://t/", title="t", w=640, h=400, bg=0, fonts=(), images={}, targets={},
                               objects=[{"op": "frames", "state": sorted(state.items()) if self.visible else []},
                                        {"op": P().INTERACTIVE_REGION, "kind": TEXT_INPUT, "target_node": 9,
                                         "action": 1, "flags": 0, "text": self.text}])

    def capture(self, job, acquire):
        t0 = self.clock.t
        self.clock.t += COST_S
        st = {"frames_stable": set(), "frames_changed": {}}
        docs, state = [], {}
        for f in sorted(set(self.moving) - self.gone):
            a, b = self.dig(f, t0), self.dig(f, self.clock.t)
            docs.append(SimpleNamespace(frame_id=f, digest=a))
            if a != b:
                st["frames_changed"][f] = True
                state[f] = None
            else:
                st["frames_stable"].add(f)
                state[f] = a
        self.w.last_stats, self.w.last_fscan = st, SimpleNamespace(docs=docs)
        self.captures.append(self.clock.t)
        return self.page(state), (640, 400), self.load

    # the interaction, then the session's part
    def interact(self, left=(), chain=(), had=None, outcome=1, doc="refresh"):
        """The interaction's last capture: frames left without regions (changing) and the frames of
        the click's chain; returns the settle plan."""
        frames = sorted(set(left) | set(chain) | set(had or ()) | set(self.moving))
        st = {"frames_changed": {f: True for f in left},
              "frames_stable": {f for f in frames if f not in left}}
        self.w.last_stats = st
        self.w.last_fscan = SimpleNamespace(docs=[SimpleNamespace(frame_id=f, digest=self.dig(f, self.clock.t))
                                                  for f in frames])
        self.w.last_cap_gen = 1
        shown = self.page({f: (None if f in left else self.dig(f, self.clock.t)) for f in frames})
        shown.targets = {i: (i, 2, {"chain": [{"frame": f}], "image": None}) for i, f in enumerate(had or left)}
        job = {"gen": 1, "seq": 7, "load": self.load, "shown": shown}
        if chain:
            job["frame"] = {"chain": [{"frame": f} for f in chain], "image": None}
        self.shown = shown
        return self.w.settle_plan(job, {"outcome": outcome, "doc": doc, "load": self.load})

    def session(self, plan, preempt_first=False):
        """Turns until the watch ends; returns [(state, seconds after the result, why)]."""
        origin, shown, out = self.clock.t, self.shown, []
        if preempt_first:
            self.w.jobs.put("another")
        while True:
            job = {"task": "settle", "gen": self.genv[0], "soft": True, "id": plan["id"], "origin": origin,
                   "deadline": origin + 15.0, "shown": shown, "url": "(settle watch)"}
            self.w.cur = {"job": job, "stage": None, "deadline": job["deadline"], "ended": None}
            n = len(self.w.posted)
            self.w.settle_watch(job)
            if len(self.w.posted) == n:
                out.append(("cancelled", round(self.clock.t - origin, 2), None))
                return out
            st = self.w.posted[-1].settle
            out.append((st["state"], round(self.clock.t - origin, 2), st.get("why")))
            if st["state"] == "paused":
                self.w.jobs.get()
                continue
            if st["state"] == "refresh":
                shown = self.w.posted[-1].page
                if st.get("last"):
                    return out
                continue
            return out

    def states(self, out):
        return [s for s, _, _ in out]

    # the cases
    def test_delayed_change(self):
        """A frame left without regions that changes for 4 s: one refresh once it held still for
        0.3 s, then read until the window ends, with no second refresh."""
        self.moving["A"] = [(self.clock.t - 2.5, self.clock.t + 1.5)]
        plan = self.interact(left=["A"], had=["A"])
        self.assertEqual(plan["frames"], 1)
        out = self.session(plan)
        self.assertEqual(self.states(out), ["refresh", "done"], out)
        self.assertTrue(1.8 <= out[0][1] <= 2.3, out)
        self.assertEqual(out[1][2], "the window ended")
        self.assertLessEqual(out[1][1], 15.0)
        self.assertEqual(len(self.captures), 1)
        self.assertNotIn(None, dict(self.w.posted[0].page.objects[0]["state"]).values())  # its regions are back

    def test_two_changes(self):
        t = self.clock.t
        self.moving["A"] = [(t - 2.5, t + 1.0), (t + 2.5, t + 4.5)]
        out = self.session(self.interact(left=["A"], had=["A"]))
        self.assertEqual(self.states(out), ["refresh", "refresh"], out)
        self.assertTrue(4.8 <= out[1][1] <= 5.4, out)           # 4.5 + 0.3 quiet + a reading (0.25) + 0.2
        self.assertIsNone(self.w.settle_watching)
        self.assertIn("ended for interaction 7: 2 refreshes", self.w.log_lines[-1])

    def test_third_change_not_sent(self):
        t = self.clock.t
        self.moving["A"] = [(t - 1, t + 0.5), (t + 2, t + 3), (t + 5, t + 6)]
        out = self.session(self.interact(left=["A"], had=["A"]))
        self.assertEqual(self.states(out), ["refresh", "refresh"], out)
        self.assertLess(out[-1][1], 5.0)
        self.assertEqual(self.w.watch_stats["refreshes"], 2)

    def test_late_start_within_arming(self):
        t = self.clock.t
        self.moving["B"] = [(t + 1.5, t + 4.0)]
        plan = self.interact(chain=["B"])
        out = self.session(plan)
        self.assertEqual(self.states(out)[0], "refresh", out)
        self.assertTrue(4.2 <= out[0][1] <= 4.7, out)

    def test_start_after_arming(self):
        t = self.clock.t
        self.moving["B"] = [(t + 6.0, t + 7.0)]
        out = self.session(self.interact(chain=["B"]))
        self.assertEqual(out[-1][0], "done")
        self.assertEqual(out[-1][2], "nothing changed")
        self.assertTrue(3.0 <= out[-1][1] <= 3.3, out)
        self.assertEqual(self.captures, [])

    def test_continuous(self):
        """Never still: no capture, the window ends, and the frame is not watched again in this page
        load until a capture reads it unchanged."""
        self.moving["A"] = [(self.clock.t - 1, math.inf)]
        out = self.session(self.interact(left=["A"], had=["A"]))
        self.assertEqual(out, [("done", out[0][1], "1 frames still changing at the end of the window")])
        self.assertTrue(14.4 <= out[0][1] <= 15.0, out)
        self.assertEqual(self.captures, [])
        self.assertEqual(self.w.watch_stats["expired"], 1)
        readings = self.w.watch_stats["readings"]
        self.assertTrue(70 <= readings <= 82, readings)          # 10/s for 3 s, then 4/s until 14.5 s
        self.assertIsNone(self.interact(left=["A"], had=["A"]))
        self.w.watch_unstable["ids"].discard("A")                   # read unchanged by a capture (D-231)
        self.assertIsNotNone(self.interact(left=["A"], had=["A"]))

    def test_continuous_does_not_hold_back_another(self):
        t = self.clock.t
        self.moving["A"] = [(t - 1, math.inf)]
        self.moving["B"] = [(t - 1, t + 1.0)]
        out = self.session(self.interact(left=["A", "B"], had=["A", "B"]))
        self.assertEqual(out[0][0], "refresh", out)
        self.assertTrue(3.0 <= out[0][1] <= 3.4, out)              # A has changed for 3 s

    def test_unrelated_frame_not_watched(self):
        """A frame left without regions that had none before and is not on the click's chain (an
        animated advertisement): not watched."""
        t = self.clock.t
        self.moving["AD"] = [(t - 5, math.inf)]
        self.assertIsNone(self.interact(left=["AD"], had=["X"]))
        plan = self.interact(left=["AD"], chain=["B"], had=["X"])
        self.assertEqual(set(self.w.settle_watching["frames"]), {"B"})
        self.assertEqual(plan["frames"], 1)

    def test_text_field_changed(self):
        self.moving["A"] = [(self.clock.t - 1, self.clock.t + 1)]
        plan = self.interact(left=["A"], had=["A"])
        self.text = b"changed by the page"
        out = self.session(plan)
        self.assertEqual(out[-1][0], "done", out)
        self.assertIn("a text field differs", out[-1][2])
        self.assertFalse(any(r.settle["state"] == "refresh" for r in self.w.posted))

    def test_shows_what_the_client_has(self):
        """The frame changes, but nothing visible differs from the document the client has: one
        capture, no refresh, reading on to the window's end."""
        t = self.clock.t
        self.moving["B"] = [(t + 0.5, t + 1.0)]
        self.visible = False
        plan = self.interact(chain=["B"])
        out = self.session(plan)
        self.assertNotIn("refresh", self.states(out))
        self.assertEqual((self.w.watch_stats["unchanged"], len(self.captures)), (1, 1))
        self.assertEqual(out[-1][2], "the window ended")

    def test_comes_back(self):
        """The frame changes and comes back to the digest of the document the client has: nothing
        to capture."""
        t = self.clock.t
        self.moving["B"] = [(t + 0.5, t + 1.0)]
        plan = self.interact(chain=["B"])
        self.dig = lambda f, tt, o=self.dig: ("still", f, 0) if o(f, tt)[0] == "still" else o(f, tt)
        out = self.session(plan)
        self.assertEqual(self.captures, [])
        self.assertEqual(out[-1][0], "done")

    def test_preempted_then_resumed(self):
        self.moving["A"] = [(self.clock.t - 1, self.clock.t + 1)]
        out = self.session(self.interact(left=["A"], had=["A"]), preempt_first=True)
        self.assertEqual(self.states(out)[:2], ["paused", "refresh"], out)
        self.assertEqual(out[0][1], 0.0)                            # nothing read while a job waited

    def test_cancelled(self):
        self.moving["A"] = [(self.clock.t - 1, self.clock.t + 5)]
        plan = self.interact(left=["A"], had=["A"])

        def cancel():
            if self.reads == 5:
                self.genv[0] = 2
        self.on_read = cancel
        out = self.session(plan)
        self.assertEqual(out, [("cancelled", out[0][1], None)])
        self.assertEqual(self.captures, [])
        self.assertIsNone(self.w.settle_watching)
        self.assertIn("cancelled by a request", self.w.log_lines[-1])
        self.assertEqual(self.w.watch_stats["cancelled"], 1)

    def test_frame_gone(self):
        self.moving["A"] = [(self.clock.t - 1, self.clock.t + 5)]
        plan = self.interact(left=["A"], had=["A"])
        self.on_read = lambda: self.gone.add("A") if self.reads == 3 else None
        out = self.session(plan)
        self.assertEqual(out[-1][:1], ("done",))
        self.assertEqual(self.captures, [])

    def test_changed_during_capture(self):
        """The frame held still, then changed while the capture ran: nothing sent, reading on."""
        t = self.clock.t
        self.moving["A"] = [(t - 1, t + 0.5), (t + 0.85, t + 0.9), (t + 2, t + 2.5)]
        out = self.session(self.interact(left=["A"], had=["A"]))
        self.assertTrue(any("changed during the capture" in ln for ln in self.w.log_lines), self.w.log_lines)
        self.assertIn("refresh", self.states(out))

    def test_window_leaves_no_room_for_the_capture(self):
        self.w.last_cost = 3.0
        self.moving["A"] = [(self.clock.t - 1, self.clock.t + 12.0)]
        out = self.session(self.interact(left=["A"], had=["A"]))
        self.assertEqual(out[-1][0], "done")
        self.assertEqual(self.captures, [])
        self.assertLessEqual(out[-1][1], 15.0 - 3.0)

    def test_captures_bounded(self):
        """Captures that send nothing (the frame keeps coming back to what the client has) are
        bounded."""
        t = self.clock.t
        self.moving["B"] = [(t + 0.2 + k, t + 0.4 + k) for k in range(12)]
        self.visible = False
        plan = self.interact(chain=["B"])
        out = self.session(plan)
        self.assertLessEqual(len(self.captures), 4)
        self.assertEqual(out[-1][2], "4 captures")

    def test_plan_bounds(self):
        self.assertIsNone(self.interact(left=["A"], had=["A"], outcome=2, doc="new"))     # NAVIGATED
        self.assertIsNone(self.interact(left=["A"], had=["A"], outcome=3))                # STALE
        many = [f"F{i}" for i in range(6)]
        plan = self.interact(left=many, had=many)
        self.assertEqual(plan["frames"], 4)
        for i in range(3):                                              # 3 watches that ended with
            self.assertIsNotNone(self.interact(left=[f"B{i}"], had=[f"B{i}"]))     # frames still changing
            self.w.settle_end(self.w.settle_watching, "the window ended", "expired")
        self.assertIsNone(self.interact(left=["A"], had=["A"]))
        self.assertIn("3 watches in this page load ended with frames still changing", self.w.log_lines[-1])
        self.load = "L2"
        self.assertIsNotNone(self.interact(left=["A"], had=["A"]))

    def test_many_clicks_in_one_page_load(self):
        """D-233: a challenge clicked tile after tile. Watches the next click cancels, or that end
        with nothing changed, do not count toward the page load's limit: the 12th click is still
        watched (before D-233, the 4th was not, and a tile left without regions stayed so)."""
        for i in range(12):
            plan = self.interact(left=["A"] if i % 2 else [], chain=["A"], had=["A"])
            self.assertIsNotNone(plan, f"click {i + 1}")
            W = self.w.settle_watching
            if i % 3 == 0:
                self.w.settle_end(W, "nothing changed", None)
            else:
                self.w.settle_end(W, "cancelled by a request", "cancelled")
        self.assertEqual(self.w.watch_stats["watches"], 12)
        self.assertFalse(any("not planned" in ln for ln in self.w.log_lines))


# ------------------------------------------------------------------------------------- the pages
class SettleFrames(unittest.TestCase):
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
        cls.genv = [1]
        args = SimpleNamespace(policy=Policy([("127.0.0.1", cls.port)]), load_timeout=30, frames="show")
        conv = (Fonts(), CLIENT_FACES, E.Policy(2, deflate=True, jpeg=True),
                G.Limits(1024, 3 << 20, 1 << 20, 2 << 20, 3 << 20))
        cls.w = Worker(1, args, lambda: (800, 700), conv, lambda: cls.genv[0], cls.log.append, interaction=True)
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
        out = os.environ.get("SPLITWEB_SETTLE_RECORD")
        if out:
            with open(os.path.join(out, f"worker-{BROWSER}.log"), "w") as f:
                f.write(text)
        assert "internal error" not in text, text[-3000:]

    def results(self, seconds=60):
        out, t0 = [], time.monotonic()
        while time.monotonic() - t0 < seconds and not out:
            time.sleep(0.05)
            out += self.w.take()
        return out

    def load(self):
        type(self).seq += 1
        self.genv[0] += 1
        self.w.submit({"gen": self.genv[0], "url": f"http://127.0.0.1:{self.port}/settle.html?n={self.seq}",
                       "alt": None, "reload": False, "referer": None})
        res = self.results()
        self.assertEqual(len(res), 1)
        self.assertIsNone(res[0].error, res[0].error)
        return res[0]

    def region_at(self, page, p):
        from swcore.session import P
        hit = None
        for o in page.objects:
            if o["op"] == P.INTERACTIVE_REGION:
                x, y, w, h = (v / 64 for v in o["bounds"])
                if x <= p[0] < x + w and y <= p[1] < y + h:
                    hit = o
        return hit

    def click(self, doc, name):
        """CLICK on button name of the frame, as the session dispatches it: (its Result, the time
        it was posted)."""
        p = at(FRAME, BTN[name])
        o = self.region_at(doc.page, p)
        self.assertIsNotNone(o, f"no region at {name}")
        info = doc.page.targets[o["target_node"]]
        type(self).seq += 1
        self.genv[0] += 1
        now = time.monotonic()
        job = {"task": "interact", "gen": self.genv[0], "seq": self.seq, "origin": now, "deadline": now + 58.0,
               "load": doc.load, "shown": doc.page, "bid": info[0], "kind": o["kind"], "url": "(interaction)",
               "op": "click", "x": p[0], "y": p[1], "sx": 0, "sy": 0, "layer": None}
        if len(info) > 2 and info[2]:
            job["frame"] = info[2]
        self.w.submit(job)
        res = self.results()
        self.assertEqual(len(res), 1)
        return res[0], time.monotonic()

    def watch(self, res, t_result, shown, stop_after=None):
        """The session's part (browse.py settle_tick, end_settle): turns until the watch ends, or
        stop_after refreshes (then cancelled). [(state, seconds after the result, why, page)]."""
        plan = res.interaction.get("settle")
        if not plan:
            return []
        out = []
        while True:
            self.genv[0] += 1
            self.w.submit({"task": "settle", "gen": self.genv[0], "soft": True, "id": plan["id"],
                           "origin": t_result, "deadline": t_result + 15.0, "shown": shown, "url": "(settle watch)"})
            r = self.results(30)
            self.assertEqual(len(r), 1, "one answer per turn")
            st = r[0].settle
            out.append((st["state"], round(time.monotonic() - t_result, 2), st.get("why"), r[0].page))
            if st["state"] == "paused":
                continue
            if st["state"] != "refresh" or st.get("last"):
                return out
            shown = r[0].page
            if stop_after is not None and sum(1 for o in out if o[0] == "refresh") >= stop_after:
                self.genv[0] += 1               # a request: the watch is cancelled
                return out

    def hits_text(self, page):
        """The value of #count in a page (the clicks the frame received, as the page counted them)."""
        from browsing.convert import TEXT_INPUT
        from swcore.session import P
        vals = [o["text"] for o in page.objects if o["op"] == P.INTERACTIVE_REGION and o["kind"] == TEXT_INPUT]
        return [v.decode("cp1252") for v in vals]

    def lines_since(self, n):
        return self.log[n:]

    def test_backend(self):
        self.assertEqual(self.w.browser.backend, BROWSER)

    def test_long_change(self):
        """S changes the frame for 4 s: the result leaves its regions out (the in-request recovery
        lasts 2.5 s at most); one refresh brings them back, and S was clicked once."""
        doc = self.load()
        n = len(self.log)
        res, t = self.click(doc, "S")
        a = res.interaction
        self.assertEqual(a["outcome"], 1, self.log[-12:])                       # REFRESHED
        self.assertIsNotNone(a.get("settle"), self.lines_since(n)[-12:])
        shown = res.page or doc.page
        out = self.watch(res, t, shown, stop_after=1)
        self.assertEqual(out[0][0], "refresh", out)
        self.assertLess(out[0][1], 15.0)
        page = out[0][3]
        self.assertIsNotNone(self.region_at(page, at(FRAME, BTN["P"])), "the frame's regions are back")
        self.assertIn("S1 T0 L0 V0 C0 X0 P0", self.hits_text(page))

    def test_two_changes(self):
        doc = self.load()
        res, t = self.click(doc, "T")
        out = self.watch(res, t, res.page or doc.page)
        refreshes = [o for o in out if o[0] == "refresh"]
        self.assertEqual(len(refreshes), 2, [o[:3] for o in out])
        self.assertGreater(refreshes[1][1] - refreshes[0][1], 1.5)
        self.assertIsNotNone(self.region_at(refreshes[1][3], at(FRAME, BTN["P"])))
        self.assertIn("S0 T1 L0 V0 C0 X0 P0", self.hits_text(refreshes[1][3]))

    def test_late_start(self):
        doc = self.load()
        n = len(self.log)
        res, t = self.click(doc, "L")
        self.assertTrue(any("1 of the click's frames" in ln for ln in self.lines_since(n)), self.lines_since(n)[-8:])
        out = self.watch(res, t, res.page or doc.page, stop_after=1)
        self.assertEqual(out[0][0], "refresh", [o[:3] for o in out])
        self.assertIsNotNone(self.region_at(out[0][3], at(FRAME, BTN["P"])))

    def test_too_late(self):
        doc = self.load()
        res, t = self.click(doc, "V")
        out = self.watch(res, t, res.page or doc.page)
        self.assertEqual([o[:1] for o in out], [("done",)], [o[:3] for o in out])
        self.assertEqual(out[0][2], "nothing changed")
        self.assertLess(out[0][1], 4.0)

    def test_text_field_changed_by_the_page(self):
        doc = self.load()
        res, t = self.click(doc, "X")
        out = self.watch(res, t, res.page or doc.page)
        self.assertEqual(out[-1][0], "done", [o[:3] for o in out])
        self.assertIn("a text field differs", out[-1][2])
        self.assertFalse(any(o[0] == "refresh" for o in out))

    def test_no_change_and_the_animated_frame(self):
        """P changes nothing: its frame is watched 3 s for a late change and the watch ends; the
        animated frame next to it, with nothing to click, is never watched."""
        doc = self.load()
        n = len(self.log)
        res, t = self.click(doc, "P")
        lines = self.lines_since(n)
        self.assertTrue(any("planned for interaction" in ln and "0 frames left without regions, 1 of the click's"
                            in ln for ln in lines), lines[-10:])
        out = self.watch(res, t, res.page or doc.page)
        self.assertEqual([o[0] for o in out], ["done"])
        self.assertEqual(out[0][2], "nothing changed")

    def test_continuous_change(self):
        """C changes the frame forever: no refresh; the watch ends at the window's end, counted as
        expired (a second watch in the page load is then refused: SettleLogic.test_continuous)."""
        doc = self.load()
        res, t = self.click(doc, "C")
        out = self.watch(res, t, res.page or doc.page)
        self.assertEqual([o[0] for o in out], ["done"], [o[:3] for o in out])
        self.assertIn("still changing at the end of the window", out[0][2])
        self.assertTrue(13.5 <= out[0][1] <= 15.5, out[0][:3])
        # the frame stays without regions (nothing in it can be clicked until it holds still)
        self.assertIsNone(self.region_at(res.page or doc.page, at(FRAME, BTN["P"])))
        self.assertIn(":expired", ":" + ("expired" if self.w.watch_stats["expired"] else ""))


# ------------------------------------------------------------------------------- the whole session
class SettleSession(EndToEnd):
    SERVER_ARGS = ["--frames", "show", "--late-recapture", "0"]

    @classmethod
    def check_log(cls, log):
        out = os.environ.get("SPLITWEB_SETTLE_RECORD")
        if out:
            with open(os.path.join(out, f"server-{BROWSER}.log"), "w") as f:
                f.write(log)
        super().check_log(log)

    def check(self, *acts, record=None):
        import subprocess
        extra = ["--record", record] if record else []
        r = subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.dirname(HERE)), "tools", "synthetic",
                                                         "check.py"), "--port", str(self.sp), "--interaction",
                            "--viewport", "640x480"] + extra + list(acts),
                           capture_output=True, text=True, timeout=240)
        out = r.stdout + r.stderr
        self.assertIn(" 0 problems", out, out[-4000:])
        return out

    def test_refresh_after_the_result(self):
        """S: the result, then one document with SAME_PAGE and RESTORE, a later revision; the
        stream checks clean. The stream is kept for the libsplitweb replay when asked."""
        rec = os.environ.get("SPLITWEB_SETTLE_RECORD")
        x, y = at(FRAME, BTN["S"])
        st = self.steps(self.check(self.url("settle.html"), f"iclick:{x},{y}", "wait:12",
                                   record=os.path.join(rec, f"stream-{BROWSER}.bin") if rec else None))
        click = st[f"iclick:{x},{y}"]
        res = next(ln for ln in click if ln.startswith("RESULT "))
        rev = int(res.split()[-1])
        docs = [ln for ln in st["wait:12"] if ln.startswith("document ")]
        self.assertEqual(len(docs), 1, st["wait:12"])
        self.assertEqual(int(docs[0].split()[1].rstrip(":")), rev + 1)
        self.assertRegex(docs[0], r" flags 4 ")                         # SAME_PAGE
        self.assertTrue(any(ln.startswith("SCROLL_TO RESTORE") for ln in st["wait:12"]))

    def test_cancelled_by_a_request(self):
        """S, then a RESIZE at once: the watch is cancelled, the relayout is the only document."""
        x, y = at(FRAME, BTN["S"])
        st = self.steps(self.check(self.url("settle.html"), f"iclick:{x},{y}", "resize:640x460", "wait:9"))
        self.assertEqual([ln for ln in st["wait:9"] if ln.startswith("document ")], [], st["wait:9"])
        self.assertEqual(len([ln for ln in st["resize:640x460"] if ln.startswith("document ")]), 1)
