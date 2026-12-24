"""Bounded frame capture recovery (D-228, D-229): after an interaction, a frame that changed while
its pixels were taken loses its regions (D-214); its digest is then read every 0.1 s until it holds
still, and the page is captured again: at most twice, all within 2.5 s (readings, captures and
conversions counted) and before the request's deadline, once per request, and not again for a frame
that kept changing through an earlier recovery of the same page load, until any capture reads it
unchanged again (D-231). Nothing is dispatched again;
one result and one document per request. When the frames do not settle, their regions stay left
out.

FrameRecoveryLogic: Worker.frame_recovery with a fake clock, synthetic conversion statistics and
synthetic frame digests (attempts, budget, deadline, nesting, page loads, frames known to keep
changing, frames that hold still and frames that do not).
FrameRecovery: local pages (server/tests/pages/frec*.html) in one Worker, as
tests/test_frames_click.py, whose helpers this reuses: a temporary change, a longer one, a delayed
replacement, continuous change, same-origin, cross-origin and nested frames, two frames changing
independently, the frame removed or the page navigating during the recovery, a deadline that
leaves no room, and the user's input counted by the page (each click, text and submission exactly
once). The pages' own timing starts with the recovery, not with the click, and the recovery gets
more time than in service: a busy computer changes neither what is seen nor the result.

Run from server/: ../.venv/bin/python -m unittest tests.test_frame_recovery
(SPLITWEB_TEST_BROWSER=headed for the headed backend.)"""
import math
import os
import random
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

SAME, CROSS, NEST = (20, 20), (20, 200), (20, 410)      # frec.html: the frames' content origins
B, R, K, N, PLAIN, LONG = (60, 25), (180, 25), (60, 65), (180, 65), (60, 105), (180, 105)   # frec-inner.html
READ_S = 0.005                                          # one frame's digest, on the fake clock


def at(origin, p):
    return origin[0] + p[0], origin[1] + p[1]


# ------------------------------------------------------------------------------------- the logic
class FakeClock:
    def __init__(self):
        self.t = 1000.0

    def monotonic(self):
        return self.t

    def sleep(self, s):
        self.t += s


class FrameRecoveryLogic(unittest.TestCase):
    def setUp(self):
        from browsing import worker as W
        self.W = W
        self.clock = FakeClock()
        self.real_time = W.time
        W.time = SimpleNamespace(monotonic=self.clock.monotonic, sleep=self.clock.sleep, perf_counter=time.perf_counter)
        w = W.Worker.__new__(W.Worker)
        w.log_lines = []
        w.log = w.log_lines.append
        w.current_gen = lambda: 1
        w.frames_unstable = {"key": None, "ids": set()}
        w.frames_unsure = set()
        w.watch_unstable = {"key": None, "ids": set()}      # D-232: frames the automatic refresh gave up on
        w.frame_recovery_stats = {"attempts": 0, "recovered": 0, "exhausted": 0, "skipped": 0, "ms": 0, "samples": 0}
        w.frame_digests = self.digests
        self.w = w
        self.until, self.gone, self.read, self.on_read = {}, set(), [], None
        self.read_s = lambda: READ_S                        # how long the next frame's reading takes
        self.job()

    def tearDown(self):
        self.W.time = self.real_time

    def digests(self, docs):
        """The frames' digests now: changing until self.until[id] (a moment on the clock; none:
        still from the start), None once gone."""
        out = {}
        self.began = self.clock.t
        for fd in docs:
            self.read.append(fd.frame_id)
            self.clock.t += self.read_s()
            t = self.clock.t
            out[fd.frame_id] = (None if fd.frame_id in self.gone else
                                ("moving", round(t, 3)) if t < self.until.get(fd.frame_id, 0) else ("still",))
        self.last = out
        if self.on_read:
            self.on_read()
        return out

    def moving(self, f, s=math.inf):
        self.until[f] = self.clock.t + s

    def job(self, task="interact", deadline=60.0):
        self.j = {"gen": 1, "task": task}
        self.w.cur = {"job": self.j, "stage": None, "deadline": self.clock.t + deadline, "ended": None}

    def step(self, changed=(), stable=(), key="L1", cost=0.1, no_regions=(), shown=()):
        st = {"frames_changed": {f: True for f in changed}, "frames_stable": set(stable)}
        st["frames_changed"].update({f: False for f in no_regions})
        fscan = SimpleNamespace(docs=[SimpleNamespace(frame_id=f) for f in sorted(set(changed) | set(shown))])
        r = self.w.frame_recovery(self.j, st, key, cost, fscan)
        self.clock.t += cost if r else 0
        return r

    def stats(self):
        return self.w.frame_recovery_stats

    def test_recovered(self):
        """A frame already still: three readings 0.1 s apart, then one capture."""
        t0 = self.clock.t
        self.assertTrue(self.step(changed={"A"}))
        self.assertIn("held still after 2", self.w.log_lines[-1])
        self.assertAlmostEqual(self.clock.t - t0, 0.3, delta=0.02)      # 0.2 s of readings + the capture
        self.assertFalse(self.step(stable={"A"}))
        self.assertEqual((self.stats()["attempts"], self.stats()["recovered"], self.stats()["exhausted"],
                          self.stats()["samples"]), (1, 1, 0, 3))
        self.assertIn("read unchanged", self.w.log_lines[-1])

    def test_longer_animation(self):
        """A change that lasts 1.8 s: one capture once it is over, about 2 s in all."""
        self.moving("A", 1.8)
        t0 = self.clock.t
        self.assertTrue(self.step(changed={"A"}, cost=0.3))
        self.assertGreaterEqual(self.clock.t - t0, 1.8 + 0.2)
        self.assertFalse(self.step(stable={"A"}))
        self.assertEqual((self.stats()["attempts"], self.stats()["recovered"]), (1, 1))
        self.assertLessEqual(self.stats()["ms"], 2500)

    def test_continuous_change(self):
        """A frame that never holds still: readings only, no capture, within 2.5 s; then known."""
        self.moving("A")
        t0 = self.clock.t
        self.assertFalse(self.step(changed={"A"}, cost=0.3))
        self.assertIn("(time budget)", self.w.log_lines[-1])
        self.assertEqual((self.stats()["attempts"], self.stats()["exhausted"]), (0, 1))
        self.assertLessEqual(self.clock.t - t0 + 0.3, 2.5 + 1e-6)       # room for the capture never used
        self.assertGreaterEqual(self.stats()["samples"], 15)
        n = self.stats()["samples"]
        self.job()
        self.assertFalse(self.step(changed={"A"}))
        self.assertEqual((self.stats()["skipped"], self.stats()["samples"]), (1, n), "no readings for a known frame")

    def test_one_holds_still_the_other_does_not(self):
        """Two frames, one never still: a last capture near the budget's end recovers the one that
        holds still; the other is left out and known for the page load."""
        self.moving("A", 0.5)
        self.moving("C")
        t0 = self.clock.t
        self.assertTrue(self.step(changed={"A", "C"}, cost=0.3))
        self.assertIn("1 of them held still", self.w.log_lines[-1])
        self.assertLessEqual(self.clock.t - t0, 2.5 + 1e-6)
        self.assertFalse(self.step(changed={"C"}, stable={"A"}, cost=0.3))
        self.assertIn("1 frames still changing, regions left out (time budget), 1 others read unchanged",
                      self.w.log_lines[-1])
        self.assertEqual(self.stats()["attempts"], 1)
        self.job()
        self.read.clear()
        self.assertFalse(self.step(changed={"C"}))
        self.assertEqual(self.read, [])

    def test_last_capture_is_never_lost_to_a_reading(self):
        """D-251: whatever the moment at which a frame comes to rest, the capture's cost and the
        readings' length up to the reserve, alone or next to a frame that never rests: once a
        reading shows it still while the capture fits, the capture is taken; it ends within the
        budget; and only frames seen to change are taken for frames that keep changing."""
        from browsing.worker import FRAME_READ_RESERVE_S, FRAME_RECOVERY_BUDGET_S
        rnd = random.Random(251)
        taken = lost = 0
        for n in range(6000):
            others = rnd.choice(({"C"}, set()))
            top = rnd.choice((0.001, 0.005, 0.01, 0.02, 0.04, FRAME_READ_RESERVE_S / 2))
            self.read_s = lambda: rnd.uniform(0, top)
            self.w.frames_unstable = {"key": None, "ids": set()}
            self.until = {}
            self.job()
            for f in others:
                self.moving(f)
            self.moving("A", rnd.uniform(-0.1, 2.6))
            cost, t0, seen, ends = rnd.uniform(0.05, 1.2), self.clock.t, [], []

            def on_read():
                seen.append(self.last["A"])
                ends.append(self.clock.t - t0)
            self.on_read = on_read
            got = self.step(changed={"A"} | others, cost=cost)
            rest = [t for i, t in enumerate(ends) if i >= 2 and seen[i] == seen[i - 1] == seen[i - 2]]
            fits = bool(rest) and rest[0] + cost <= FRAME_RECOVERY_BUDGET_S
            self.assertEqual(got, fits, (n, others, top, cost, rest[:1], self.w.log_lines[-1]))
            self.assertLessEqual(self.clock.t - t0, FRAME_RECOVERY_BUDGET_S + 1e-6)
            if got:
                taken += 1
                self.assertFalse(self.step(changed=others, stable={"A"}, cost=cost))
                self.assertEqual(self.w.frames_unstable["ids"], others)
            else:
                lost += 1
                known = {"A"} if not rest and len(set(seen)) > 1 else set()
                if not rest:                                    # it did not stop too soon either
                    self.assertGreater(max(self.began + 0.1, self.clock.t) - t0 + cost, FRAME_RECOVERY_BUDGET_S - 1e-6)
                self.assertEqual(self.w.frames_unstable["ids"], known | others, self.w.log_lines[-1])
        self.assertGreater(min(taken, lost), 1000, "both sides of the boundary were met")

    def test_one_slow_reading(self):
        """D-251: a first reading of 1 s (a busy page) neither ends the recovery early nor counts
        for its later readings: the frame at rest is captured; with a second frame that comes to
        rest later, the capture waits for both."""
        for other in (set(), {"C"}):
            self.w.frames_unstable = {"key": None, "ids": set()}
            self.job()
            self.until = {}
            for f in other:
                self.moving(f, 1.3)
            n = len(self.read)
            self.read_s = lambda: 1.0 if len(self.read) == n + 1 else READ_S
            t0 = self.clock.t
            self.assertTrue(self.step(changed={"A"} | other, cost=0.6), self.w.log_lines[-1])
            self.assertIn("held still after", self.w.log_lines[-1])
            self.assertNotIn("of them", self.w.log_lines[-1])
            self.assertLessEqual(self.clock.t - t0, 2.5 + 1e-6)

    def test_not_marked_without_a_change_seen(self):
        """D-251: a frame that was read too few times to tell is not taken for one that keeps
        changing; one that changed again during a second capture is."""
        self.assertFalse(self.step(changed={"A"}, cost=2.45))
        self.assertIn("0 frames still changing, regions left out (time budget), 1 not read long enough to tell",
                      self.w.log_lines[-1])
        self.assertEqual(self.w.frames_unstable["ids"], set())
        self.job()
        self.assertTrue(self.step(changed={"A"}, cost=1.2))
        self.assertFalse(self.step(changed={"A"}, cost=1.2))
        self.assertEqual(self.w.frames_unstable["ids"], {"A"})

    def test_undecided_only_once_in_a_row(self):
        """D-251: a frame whose readings are so slow that no recovery can tell costs two requests at
        most; a capture that reads it unchanged in between makes the next one the first again."""
        self.read_s = lambda: 0.9
        self.assertFalse(self.step(changed={"A"}, cost=1.8))
        self.assertEqual(self.w.frames_unstable["ids"], set())
        self.job()
        self.assertFalse(self.step(stable={"A"}, cost=1.8))
        self.job()
        self.assertFalse(self.step(changed={"A"}, cost=1.8))
        self.assertEqual(self.w.frames_unstable["ids"], set())
        self.job()
        self.assertFalse(self.step(changed={"A"}, cost=1.8))
        self.assertEqual((self.w.frames_unstable["ids"], self.w.frames_unsure), ({"A"}, set()))
        n = self.stats()["samples"]
        self.job()
        self.assertFalse(self.step(changed={"A"}, cost=1.8))
        self.assertEqual((self.stats()["samples"], self.stats()["skipped"]), (n, 1))

    def test_undecided_in_turns(self):
        """D-251: two frames that are undecided in turns do not start a recovery for ever (found by the review)."""
        self.read_s = lambda: 0.9
        for n in range(8):
            self.job()
            self.assertFalse(self.step(changed={"AB"[n % 2]}, cost=1.8))
        self.assertEqual((self.w.frames_unstable["ids"], self.w.frames_unsure), ({"A", "B"}, set()))
        self.assertEqual(self.stats()["skipped"], 4)

    def test_an_abandoned_request_decides_nothing(self):
        for _ in range(3):
            self.job()
            self.w.cur["ended"] = "abandoned"
            self.assertFalse(self.step(changed={"A"}))
            self.assertIn("request abandoned", self.w.log_lines[-1])
        self.assertEqual((self.w.frames_unstable["ids"], self.w.frames_unsure), (set(), set()))

    def test_abandoned_after_it_was_seen_to_change(self):
        """Also what the abandoned request did see marks no frame, now or with the next one (found by the review)."""
        self.assertTrue(self.step(changed={"A"}))
        self.w.cur["ended"] = "abandoned"
        self.assertFalse(self.step(changed={"A"}))
        self.job()
        self.moving("A")
        self.on_read = lambda: self.stats()["samples"] >= 3 and self.w.cur.update(ended="abandoned")
        self.assertFalse(self.step(changed={"A"}))
        self.assertIn("(request abandoned)", self.w.log_lines[-1])
        self.assertEqual((self.w.frames_unstable["ids"], self.w.frames_unsure), (set(), set()))

    def test_two_frames_that_come_to_rest(self):
        """D-251: whatever the two moments, a capture that both frames can be in is not taken before the second one rests."""
        rnd, both = random.Random(252), 0
        for n in range(3000):
            self.w.frames_unstable, self.w.frames_unsure = {"key": None, "ids": set()}, set()
            self.job()
            self.until = {}
            self.moving("A", rnd.uniform(-0.1, 1.5))
            self.moving("C", rnd.uniform(-0.1, 2.4))
            cost, t0, seen = rnd.uniform(0.05, 1.0), self.clock.t, []
            self.on_read = lambda: seen.append((self.clock.t - t0, dict(self.last)))
            got = self.step(changed={"A", "C"}, cost=cost)
            rest = max(self.until.values()) - t0
            # three equal readings after it, each at most a sample and a reading later, and room for the reserve of 0.1 s before the last
            if max(rest, 0) + 4 * (self.W.FRAME_SAMPLE_S + 2 * READ_S) + self.W.FRAME_READ_RESERVE_S + cost <= self.W.FRAME_RECOVERY_BUDGET_S:
                both += 1
                self.assertTrue(got, (n, rest, cost, self.w.log_lines[-1]))
                self.assertNotIn("of them", self.w.log_lines[-1])
        self.assertGreater(both, 800)

    def test_a_slow_reading_after_a_fast_one(self):
        """D-251: readings of up to twice the longer of the two before them never cost the capture, wherever the budget ends."""
        for ms in range(300, 900, 7):
            self.w.frames_unstable, self.w.frames_unsure, self.until = {"key": None, "ids": set()}, set(), {}
            self.job()
            self.moving("C")
            t0, n = self.clock.t, []

            def read():
                n.append(1)
                return (0.39, 0.01, 0.2, 0.01)[(len(n) - 1) // 2 % 4] / 2           # two frames in each reading
            self.read_s = read
            self.assertTrue(self.step(changed={"A", "C"}, cost=ms / 1000), (ms, self.w.log_lines[-1]))
            self.assertLessEqual(self.clock.t - t0, 2.5 + 1e-6)

    def test_slow_readings_raise_the_reserve(self):
        """D-251: readings of 0.15 s each (a busy frame), up to twice that near the end: the reserve
        follows the last two, and the capture still fits."""
        for late in (0.15, 0.2, 0.3):
            self.w.frames_unstable = {"key": None, "ids": set()}
            self.job()
            self.until = {}
            self.moving("C")
            t0 = self.clock.t
            self.read_s = lambda: (0.15 if self.clock.t - t0 < 1.5 else late) / 2
            self.assertTrue(self.step(changed={"A", "C"}, cost=0.3), self.w.log_lines[-1])
            self.assertLessEqual(self.clock.t - t0, 2.5 + 1e-6)

    def test_stalled_reading(self):
        """D-251: a reading that stalls beyond any reserve leaves no time for the capture. None is
        started late, and the frame that held still is not taken for one that keeps changing: the
        next request recovers it. The same when all the frames hold still, but too late."""
        for never in ({"C"}, set()):
            self.w.frames_unstable = {"key": None, "ids": set()}
            self.job()
            self.until = {}
            for f in never:
                self.moving(f)
            n, t0, a0 = self.stats()["samples"], self.clock.t, self.stats()["attempts"]
            self.read_s = lambda: 2.6 if self.stats()["samples"] == n + (5 if never else 2) else READ_S
            self.assertFalse(self.step(changed={"A"} | never, cost=0.3))
            self.assertGreater(self.clock.t - t0, 2.5)
            self.assertIn("(time budget), 1 held still too late for a capture", self.w.log_lines[-1])
            self.assertEqual((self.stats()["attempts"], self.w.frames_unstable["ids"]), (a0, never))
            self.read_s = lambda: READ_S
            self.job()
            self.assertTrue(self.step(changed={"A"} | never, cost=0.3))

    def test_no_reserve_while_nothing_holds_still(self):
        """D-251: before any frame holds still there is no capture to lose: a slow capture keeps the
        room it had (three readings, 0.2 s, and 2.25 s)."""
        self.assertTrue(self.step(changed={"A"}, cost=2.25))
        self.assertFalse(self.step(stable={"A"}))
        self.assertLessEqual(self.stats()["ms"], 2500)

    def test_only_changed_frames_are_read(self):
        self.assertTrue(self.step(changed={"A"}, shown={"B", "D"}))
        self.assertEqual(set(self.read), {"A"})

    def test_frame_gone(self):
        self.assertTrue(self.step(changed={"A", "B"}))
        self.assertFalse(self.step(stable={"B"}))                # A is no longer in the page
        self.assertIn("1 frames gone, the others read unchanged", self.w.log_lines[-1])

    def test_gone_while_read(self):
        """A frame that cannot be read any more counts as still: captured at once."""
        self.moving("A")
        self.gone.add("A")
        self.assertTrue(self.step(changed={"A"}))
        self.assertEqual(self.stats()["samples"], 1)

    def test_attempts_bounded_then_known(self):
        self.assertTrue(self.step(changed={"A"}))
        self.assertTrue(self.step(changed={"A"}))
        self.assertFalse(self.step(changed={"A"}))            # two attempts, no third
        self.assertEqual((self.stats()["attempts"], self.stats()["exhausted"]), (2, 1))
        self.assertIn("(attempts)", self.w.log_lines[-1])
        # the next request of the same page load: no latency for the frame that keeps changing
        self.job()
        self.assertFalse(self.step(changed={"A"}))
        self.assertEqual((self.stats()["attempts"], self.stats()["skipped"]), (2, 1))
        # read unchanged later: it may be recovered again
        self.job()
        self.assertFalse(self.step(stable={"A"}))
        self.job()
        self.assertTrue(self.step(changed={"A"}))
        # a new page load forgets the frames that kept changing
        self.w.frames_unstable["ids"].add("B")
        self.job()
        self.assertTrue(self.step(changed={"B"}, key="L2"))

    def test_marker_cleared_by_any_capture(self):
        """D-231: a frame known to keep changing becomes recoverable again when any capture of the
        page load reads it unchanged: a relayout's, a refresh's or a late recapture's, not only an
        interaction's. Such a capture reads no digests and starts no recovery."""
        self.w.frames_unstable.update(key="L1", ids={"A", "B"})
        self.job(task=None)                                    # a relayout (or a load of the same page)
        self.assertFalse(self.step(stable={"A"}))
        self.assertEqual(self.w.frames_unstable["ids"], {"B"})
        self.assertIn("frame recovery (D-231): 1 frames that kept changing were read unchanged", self.w.log_lines[-1])
        self.job(task="recapture")
        self.assertFalse(self.step(changed={"B"}))              # read changing again: still known
        self.assertEqual(self.w.frames_unstable["ids"], {"B"})
        self.assertEqual((self.stats()["attempts"], self.stats()["samples"]), (0, 0))
        self.job()
        self.assertTrue(self.step(changed={"A"}))               # recovered again after a click
        self.job()
        self.assertFalse(self.step(changed={"B"}))              # B: still no recovery
        self.assertEqual(self.stats()["skipped"], 1)
        n = len(self.w.log_lines)
        self.job(task=None)
        self.assertFalse(self.step(stable={"B"}, key="L2"))     # another page load: forgotten, no note
        self.assertEqual((self.w.frames_unstable, len(self.w.log_lines)), ({"key": "L2", "ids": set()}, n))

    def test_time_budget_counts_captures(self):
        self.assertTrue(self.step(changed={"A"}, cost=1.2))     # 0.2 s of readings + 1.2 <= 2.5
        self.assertFalse(self.step(changed={"A"}, cost=1.2))    # 1.4 + 0.1 + 1.2 > 2.5
        self.assertIn("(time budget)", self.w.log_lines[-1])
        self.assertEqual(self.stats()["attempts"], 1)

    def test_slow_capture_never_attempts(self):
        self.assertFalse(self.step(changed={"A"}, cost=2.4))
        self.assertEqual((self.stats()["attempts"], self.stats()["exhausted"]), (0, 1))

    def test_deadline(self):
        from browsing.convert import CAPTURE_RESERVE_S
        self.job(deadline=CAPTURE_RESERVE_S + 0.15)
        self.assertFalse(self.step(changed={"A"}))
        self.assertIn("(deadline)", self.w.log_lines[-1])
        self.assertEqual(self.stats()["attempts"], 0)

    def test_abandoned_while_reading(self):
        self.moving("A")

        def drop():
            if self.stats()["samples"] >= 2:
                self.w.current_gen = lambda: 2
        self.on_read = drop
        self.assertFalse(self.step(changed={"A"}))
        self.assertIn("(request abandoned)", self.w.log_lines[-1])
        self.assertEqual((self.stats()["attempts"], self.stats()["samples"]), (0, 3))

    def test_one_recovery_per_request(self):
        """A second capture of the same request (D-207's) starts no recovery of its own."""
        self.assertTrue(self.step(changed={"A"}))
        self.assertFalse(self.step(stable={"A"}))
        self.assertFalse(self.step(changed={"A"}))            # same request: done
        self.assertEqual(self.stats()["attempts"], 1)

    def test_not_after_loads_and_not_without_regions(self):
        self.job(task=None)
        self.assertFalse(self.step(changed={"A"}))
        self.job()
        self.assertFalse(self.step(no_regions={"A"}))
        self.assertEqual((self.stats()["attempts"], self.stats()["samples"]), (0, 0))
        self.assertFalse(self.w.frame_recovery(self.j, {}, "L1", 0.1))       # no frames shown

    def test_page_load_changed(self):
        self.assertTrue(self.step(changed={"A"}))
        self.assertFalse(self.step(changed={"A"}, key="L2"))
        self.assertIn("another page load", self.w.log_lines[-1])

    def test_abandoned(self):
        self.assertTrue(self.step(changed={"A"}))
        self.w.current_gen = lambda: 2
        self.assertFalse(self.step(changed={"A"}))
        self.assertIn("(request abandoned)", self.w.log_lines[-1])

    def test_counters_in_log(self):
        self.assertTrue(self.step(changed={"A"}, cost=0.2))
        self.assertFalse(self.step(stable={"A"}))
        self.assertRegex(self.w.log_lines[-1], r"1 more captures, 3 readings, \+\d+ ms \(session: 1 captures, "
                                               r"1 recovered, 0 exhausted, 0 skipped, 3 readings, \+\d+ ms\)")
        self.assertGreaterEqual(self.stats()["ms"], 400)


# ------------------------------------------------------------------------------------- the pages
class FrameRecovery(unittest.TestCase):
    _h = FC.FrameClicks.__dict__
    setUpClass, tearDownClass = _h["setUpClass"], _h["tearDownClass"]
    results, load, region_at, region_object, frame = _h["results"], _h["load"], _h["region_at"], \
        _h["region_object"], _h["frame"]

    def setUp(self):
        self.budget(30.0)           # the real one, 2.5 s, is tested above with a clock

    def budget(self, seconds):
        from browsing import worker as W
        p = mock.patch.object(W, "FRAME_RECOVERY_BUDGET_S", seconds)
        p.start()
        self.addCleanup(p.stop)

    @staticmethod
    def frames(page, script):
        """Runs script in every frame of the page that is still there (worker thread)."""
        for f in page.frames:
            try:
                f.evaluate(script)
            except Exception:
                pass                # removed or navigating

    def act(self, doc, p, op="click", text=None, submit=False, deadline_s=58.0, after=None):
        """One interaction on the region at page point p: (outcome name, after(page), its log lines,
        seconds from receipt to the result). Exactly one result is required."""
        from browsing import interact
        from browsing.interact import Interaction, OUTCOME_NAMES
        tn, info, kind = self.region_at(doc.page, p)
        type(self).seq += 1
        now = time.monotonic()
        job = {"task": "interact", "gen": 1, "seq": self.seq, "origin": now, "deadline": now + deadline_s,
               "load": doc.load, "shown": doc.page, "bid": info[0], "kind": kind, "url": "(interaction)"}
        if op == "click":
            job.update(op="click", x=p[0], y=p[1], sx=0, sy=0, layer=None)
        else:
            fl = doc.page.fields.get(tn)
            job.update(op="text", text=text, submit=submit, vkey=fl[1] if fl else None, multiline=False)
        if len(info) > 2:
            job["frame"] = info[2]
        seen, real = {}, Interaction.run
        w, settle = self.w, self.w.frame_settle

        def run(ia):
            self.frames(ia.b.page, "window.hold = true")
            try:
                return real(ia)
            finally:
                if after:
                    seen["v"] = after(ia.b.page)

        def released(*args):        # the recovery begins to read the frames: their timing starts
            self.frames(w.browser.page, "window.release && window.release()")
            return settle(*args)
        start = len(self.log)
        Interaction.run = run
        w.frame_settle = released
        try:
            self.w.submit(job)
            res = self.results()
            time.sleep(0.3)
            res += self.w.take()
        finally:
            Interaction.run = real
            del w.frame_settle
        self.assertEqual(len(res), 1, "exactly one result per request")
        self.assertIs(interact.Interaction.run, real)
        r = res[0]
        if r.page is not None:
            doc = SimpleNamespace(page=r.page, load=r.load)
        self.last = doc
        return OUTCOME_NAMES[r.interaction["outcome"]], seen.get("v"), self.log[start:], time.monotonic() - now

    @staticmethod
    def rec_lines(lines):
        return [ln for ln in lines if ln.startswith("frame recovery (D-229)")]

    def hits(self, path):
        return lambda page: self.frame(page, path).evaluate("window.hits")

    def test_backend(self):
        self.assertEqual(self.w.browser.backend, BROWSER)

    def test_temporary_change(self):
        """A frame that changes for 0.8 s after the click: captured again until it is unchanged;
        its regions are in the document sent, and the click was dispatched once."""
        for origin, path in ((SAME, ["same"]), (CROSS, ["cross"]), (NEST, ["nest", "in"])):
            doc = self.load("frec.html")
            out, hits, lines, _ = self.act(doc, at(origin, B), after=self.hits(path))
            rec = self.rec_lines(lines)
            self.assertEqual(out, "REFRESHED", (path, lines[-12:]))
            self.assertEqual(hits, ["b"], path)
            self.assertTrue(any("capturing again" in ln for ln in rec), (path, rec))
            self.assertIn("read unchanged", rec[-1], (path, rec))
            self.assertIsNotNone(self.region_object(self.last.page, at(origin, PLAIN)), path)

    def test_longer_change(self):
        """A frame that changes for 1.8 s (longer than D-228's budget of 1 s): read until it holds
        still, then captured once; its regions are in the document sent."""
        for origin, path in ((SAME, ["same"]), (CROSS, ["cross"])):
            doc = self.load("frec.html")
            out, hits, lines, dt = self.act(doc, at(origin, LONG), after=self.hits(path))
            rec = self.rec_lines(lines)
            self.assertEqual((out, hits), ("REFRESHED", ["l"]), (path, lines[-12:]))
            self.assertEqual(sum("capturing again" in ln for ln in rec), 1, (path, rec))
            self.assertIn("read unchanged", rec[-1], (path, rec))
            self.assertIsNotNone(self.region_object(self.last.page, at(origin, PLAIN)), path)

    def test_delayed_replacement(self):
        """The clicked button is replaced after 0.25 s and the new one fades in: once the frame is
        read unchanged, the new button has a region and a click on it reaches it, once."""
        doc = self.load("frec.html")
        out, hits, lines, _ = self.act(doc, at(SAME, R), after=self.hits(["same"]))
        self.assertEqual((out, hits), ("REFRESHED", ["r"]), lines[-12:])
        rec = self.rec_lines(lines)
        self.assertTrue(rec and "read unchanged" in rec[-1], rec)
        out, hits, lines, _ = self.act(self.last, at(SAME, R), after=self.hits(["same"]))
        self.assertEqual(hits, ["r", "r2"], lines[-12:])

    def test_continuous_change(self):
        """A frame that never stops changing, next to one that changes for 0.8 s: the second is
        recovered by one capture near the end of the budget, the first keeps no regions;
        later requests of the same page load add no recovery for it."""
        self.budget(8.0)
        doc = self.load("frec-multi.html")
        out, hits, lines, dt = self.act(doc, at(SAME, B), after=self.hits(["a"]))
        rec = self.rec_lines(lines)
        self.assertEqual(hits, ["b"])
        self.assertIn("still changing", rec[-1], rec)
        self.assertIn("1 others read unchanged", rec[-1], rec)
        self.assertEqual(sum("capturing again" in ln for ln in rec), 1, rec)
        self.assertIsNone(self.region_object(self.last.page, at(CROSS, PLAIN)))      # #c: left out
        self.assertIsNotNone(self.region_object(self.last.page, at(SAME, PLAIN)))    # #a: recovered
        out, hits, lines, dt2 = self.act(self.last, at(SAME, PLAIN), after=self.hits(["a"]))
        rec = self.rec_lines(lines)
        self.assertEqual(hits, ["b", "p"])
        self.assertFalse(any("capturing again" in ln for ln in rec), rec)
        self.assertTrue(any("no recovery" in ln for ln in rec), rec)

    def test_relayout_makes_recoverable_again(self):
        """D-231: a frame that kept changing through a recovery (its regions left out) holds still
        later; a relayout of the same page load reads it unchanged, and its regions are back. The
        next click in it that makes it change for a while is recovered, not skipped as before."""
        type(self).seq += 1
        url = f"http://127.0.0.1:{self.port}/frec-settle.html?n={self.seq}"

        def submit(url):
            start = len(self.log)
            self.w.submit({"gen": 1, "url": url, "alt": None, "reload": False, "referer": None})
            res = self.results()
            self.assertEqual(len(res), 1)
            self.assertIsNone(res[0].error, res[0].error)
            return res[0], self.log[start:]
        doc, _ = submit(url)
        self.budget(2.5)                                                             # over before #c stops
        out, hits, lines, _ = self.act(doc, at(SAME, B), after=self.hits(["a"]))
        rec = self.rec_lines(lines)
        self.assertEqual(hits, ["b"])
        self.assertIn("still changing", rec[-1], rec)
        self.assertIsNone(self.region_object(self.last.page, at(CROSS, PLAIN)))      # #c: left out
        time.sleep(5.5)                                         # #c stops 4.5 s after that recovery began
        self.budget(30.0)
        doc, lines = submit(url)                                                     # a relayout
        self.assertTrue(any("laid out again" in ln for ln in lines), lines[-8:])
        relayout = lines
        self.assertEqual(doc.load, self.last.load)
        self.assertIsNotNone(self.region_object(doc.page, at(CROSS, PLAIN)))         # #c: regions back
        out, hits, lines, _ = self.act(doc, at(CROSS, B), after=self.hits(["c"]))
        rec = self.rec_lines(lines)
        self.assertEqual((out, hits), ("REFRESHED", ["b"]), lines[-12:])
        self.assertFalse(any("no recovery" in ln for ln in rec), rec)
        self.assertTrue(any("capturing again" in ln for ln in rec), rec)
        self.assertIn("read unchanged", rec[-1], rec)
        self.assertIsNotNone(self.region_object(self.last.page, at(CROSS, PLAIN)))
        # 2 when the computer is so busy that #a had not come to rest within the short budget either
        self.assertRegex("\n".join(relayout), r"(?m)^frame recovery \(D-231\): [12] frames that kept changing were read unchanged")

    def test_multiple_frames(self):
        """A form submission makes two frames (one of another site) change for a while at once:
        the recovery waits for both; the text is typed and submitted exactly once, and an
        earlier click is not dispatched again."""
        doc = self.load("frec.html")
        out, _, lines, _ = self.act(doc, at(SAME, PLAIN), after=self.hits(["same"]))
        doc = self.last

        def go(pg):
            return (pg.evaluate("[window.subs, window.typed]"), self.frame(pg, ["same"]).evaluate("window.hits"))
        from browsing.convert import TEXT_INPUT
        q = next(tuple(v / 64 for v in o["bounds"]) for o in doc.page.objects
                 if o.get("kind") == TEXT_INPUT and "target_node" in o)
        out, (sub, hits), lines, _ = self.act(doc, (q[0] + 5, q[1] + 5), op="text", text="abc", submit=True,
                                              after=go)
        self.assertEqual(sub, [1, "abc"], "typed and submitted exactly once")
        self.assertEqual(hits, ["p"], "the earlier click was not dispatched again")
        rec = self.rec_lines(lines)
        self.assertTrue(any("2 frames changed" in ln for ln in rec), rec)
        self.assertTrue(rec and "read unchanged" in rec[-1], rec)
        for origin in (SAME, CROSS):
            self.assertIsNotNone(self.region_object(self.last.page, at(origin, PLAIN)), origin)

    def test_frame_removed_during_recovery(self):
        doc = self.load("frec.html")
        out, n, lines, _ = self.act(doc, at(SAME, K), after=lambda pg: pg.evaluate("localStorage.getItem('frec-k')"))
        self.assertEqual(n, "1", lines[-12:])
        self.assertIn(out, ("REFRESHED", "NO_CHANGE"))
        rec = self.rec_lines(lines)
        self.assertTrue(rec and ("frames gone" in rec[-1] or "(attempts)" in rec[-1] or "(time budget)" in rec[-1]), rec)
        self.assertIsNone(self.region_object(self.last.page, at(SAME, PLAIN)))

    def test_navigation_during_recovery(self):
        doc = self.load("frec.html")
        out, n, lines, _ = self.act(doc, at(SAME, N), after=lambda pg: pg.evaluate("localStorage.getItem('frec-n')"))
        self.assertIn(out, ("NAVIGATED", "REFRESHED"), lines[-12:])
        self.assertEqual(n, "1")
        if out == "NAVIGATED":
            self.assertNotEqual(self.last.load, doc.load)

    def test_deadline_leaves_no_room(self):
        from browsing.convert import CAPTURE_RESERVE_S
        doc = self.load("frec.html")
        out, hits, lines, _ = self.act(doc, at(SAME, B), deadline_s=CAPTURE_RESERVE_S + 0.6,
                                       after=self.hits(["same"]))
        rec = self.rec_lines(lines)
        self.assertEqual(hits, ["b"])
        self.assertTrue(rec and "(deadline)" in rec[-1], rec)
        self.assertFalse(any("capturing again" in ln for ln in rec), rec)


if __name__ == "__main__":
    unittest.main()
