"""tests/cyclewalk.py (D8.7 stage D diagnostic): finds cyclic garbage and the cycles that hold
watched objects, without collecting."""
import gc
import sys
import unittest
import weakref
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import cyclewalk  # noqa: E402


class Owner:
    pass


class Back:
    pass


def _make_held():
    """Owner <-> Back cycle; Owner.log is a closure over a watched object outside the cycle."""
    s = Owner()
    s.buf = b"x" * 300_000
    g, v = Owner(), Back()
    g.srv, v.guard = v, g
    g.log = lambda t: s
    return weakref.ref(s), weakref.ref(g)


class CycleWalkTest(unittest.TestCase):
    def test_garbage_live_and_retention_path(self):
        ws, wg = _make_held()
        live = Owner()
        wl = weakref.ref(live)
        before = [st["collections"] for st in gc.get_stats()]
        enabled = gc.isenabled()
        r = cyclewalk.walk({"session": [ws], "guard": [wg], "live": [wl]})
        self.assertEqual(gc.isenabled(), enabled)
        self.assertEqual([st["collections"] for st in gc.get_stats()], before)    # nothing collected
        self.assertEqual(r["watched"]["session"], {"garbage": 1})
        self.assertEqual(r["watched"]["guard"], {"garbage": 1})
        self.assertEqual(r["watched"]["live"], {"live": 1})
        held = [h for h in r["held_from_cycle"] if h["kind"] == "session"]
        self.assertEqual(len(held), 1)
        self.assertIn(".log", held[0]["path"][0])
        guard_cycles = [c for c in r["cycles"] if c["watched_in_cycle"].get("guard")]
        self.assertEqual(len(guard_cycles), 1)
        self.assertEqual(guard_cycles[0]["watched_reached"].get("session"), 1)
        self.assertTrue(guard_cycles[0]["reaches_bytes"] >= 300_000)
        self.assertIsNotNone(ws())         # still alive: the walk freed nothing
        del live

    def test_frame_local_cycle(self):
        def f():
            big = bytes(200_000)        # noqa: F841  (kept by the frame)
            h = Owner()
            h.frame = sys._getframe()
            return weakref.ref(h)
        wh = f()
        r = cyclewalk.walk({"holder": [wh]})
        self.assertEqual(r["watched"]["holder"], {"garbage": 1})
        self.assertTrue(any(leaf[3] == "local big" for leaf in r["largest_leaves"])
                        or any(c["watched_in_cycle"].get("holder") for c in r["cycles"]))


if __name__ == "__main__":
    unittest.main()
