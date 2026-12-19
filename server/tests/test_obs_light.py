"""The C2 light observer (tests/obs_light.py) and the cycle walk's classes (tests/cyclewalk.py),
host only: no strong reference to observed objects, no collection outside the final step,
the final order enforced, the walk retaining nothing. Run from server/."""
import gc
import os
import sys
import tempfile
import threading
import time
import types
import unittest
import weakref

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import cyclewalk  # noqa: E402
import obs_light as L  # noqa: E402


class Thing:
    pass


def no_collect(*a, **k):
    raise AssertionError("gc.collect() called outside the final collection")


class RegistryTest(unittest.TestCase):
    def test_no_strong_reference(self):
        reg = L.Registry()
        o = Thing()
        before = sys.getrefcount(o)
        reg.add("session", 1, o)
        reg.add("session", 1, o)                    # registering twice changes nothing
        self.assertEqual(sys.getrefcount(o), before)
        reg.started(1)
        self.assertEqual(reg.counts()["owned_live_session"], {"session": 1})
        reg.end(1)
        c = reg.counts()
        self.assertEqual(c["owned_ended_session"], {"session": 1})
        self.assertEqual(c["ended_session_objects_alive"], 1)
        w = weakref.ref(o)
        del o                                       # freed by reference counting at once
        self.assertIsNone(w())
        c = reg.counts()
        self.assertEqual(c["ended_session_objects_alive"], 0)
        self.assertEqual(c["freed_total"], {"session": 1})
        self.assertEqual(c["sessions_freed_since_last"], 1)
        self.assertEqual(c["table_entries"], 0)
        reg.add("page", 2, 42)                     # not weak-referenceable: counted, never held
        self.assertEqual(reg.counts()["unweakable"], {"page": 1})

    def test_buffer_not_retained(self):
        reg = L.Registry()
        o = Thing()
        o.buf = bytearray(1 << 20)
        wb = weakref.ref(o)
        reg.add("store", 3, o)
        refs = reg.refs()
        del o
        self.assertIsNone(wb())                     # the weak references in refs() hold nothing
        self.assertIsNone(refs["store"][0]())


class ObserverTest(unittest.TestCase):
    def setUp(self):
        self.real_collect = L.gc.collect

    def tearDown(self):
        L.gc.collect = self.real_collect

    def test_reading_never_collects(self):
        obs = L.Observer(lambda s: None)
        L.gc.collect = no_collect
        d = obs.reading(1, "b1 idle 15 s")
        for key in ("process", "allocator", "py_blocks_indicator", "gc_stats", "sessions", "observer"):
            self.assertIn(key, d)
        self.assertIn("heap_in_use", d["allocator"])
        self.assertIn("Anonymous", d["process"])
        self.assertGreaterEqual(d["observer"]["point_ms"], 0)

    def test_final_order_enforced(self):
        fs = L.FinalSequence()
        for step in ("final-gc", "cyclewalk", "bogus"):
            self.assertFalse(fs.allow(step)[0], step)
        fs.mark("final pre")
        self.assertFalse(fs.allow("final-gc")[0])  # never before the walk step
        fs.mark("cyclewalk")
        with self.assertRaises(RuntimeError):
            fs.mark("cyclewalk")
        fs.mark("final-gc")
        with self.assertRaises(RuntimeError):
            fs.mark("final-gc")

    def test_final_sequence_walk_then_one_collection(self):
        obs = L.Observer(lambda s: None)
        obs.gcs.install()
        try:
            o = Thing()
            o.me = o                                # a cycle: garbage after del
            o.buf = bytes(200_000)
            obs.reg.started(7)
            obs.reg.add("session", 7, o)
            obs.reg.end(7)
            w = weakref.ref(o)
            del o
            calls = []

            def counting():
                calls.append(1)
                return self.real_collect()
            L.gc.collect = no_collect
            with self.assertRaises(RuntimeError):
                obs.final_step(1, "final-gc")       # refused before pre and walk
            obs.final = L.FinalSequence()
            obs.final_step(1, "final pre")
            # The step reads the process after the walk; an automatic collection there
            # (which depends on the heap the earlier tests left) would free the cycle.
            was = gc.isenabled()
            gc.disable()
            try:
                rec = obs.final_step(2, "cyclewalk", 4096)
                self.assertNotIn("skipped", rec)
                self.assertTrue(rec["gc_enabled_restored"])
                self.assertFalse(gc.isenabled())
                self.assertEqual(rec["collections_during_walk"], [0, 0, 0])
                self.assertEqual(rec["report"]["watched"]["session"], {"garbage": 1})
                self.assertIsNotNone(w())           # the walk freed nothing
            finally:
                if was:
                    gc.enable()
            L.gc.collect = counting
            rec = obs.final_step(3, "final-gc")
            self.assertEqual(len(calls), 1)
            self.assertIsNone(w())                  # and kept nothing: the collection frees it
            self.assertEqual(rec["surviving_ended_owned"], {})
            self.assertEqual(rec["after"]["sessions"]["ended_session_objects_alive"], 0)
        finally:
            obs.gcs.uninstall()

    def test_walk_skipped_over_budget(self):
        obs = L.Observer(lambda s: None)
        obs.final_step(1, "final pre")
        rec = obs.final_step(2, "cyclewalk", 0)
        self.assertIn("skipped", rec)
        self.assertNotIn("report", rec)

    def test_control_loop_order_and_refusal(self):
        obs = L.Observer(lambda s: None)
        L.gc.collect = no_collect
        out = []
        with tempfile.TemporaryDirectory() as d:
            ctl = os.path.join(d, "ctl")
            with open(ctl, "w") as f:
                f.write("1 b1 idle 15 s\n2 final-gc\n3 final pre\n4 cyclewalk 0\n")
            threading.Thread(target=L.control_loop, args=(obs, ctl, lambda k, r: out.append((k, r)), 0.01),
                             daemon=True).start()
            end = time.monotonic() + 10
            while time.monotonic() < end and sum(1 for k, _ in out if k == "done") < 4:
                time.sleep(0.02)
        kinds = [k for k, _ in out]
        self.assertEqual(kinds, ["point", "done", "failed", "done", "point", "done", "point", "done"])
        self.assertIn("out of order", out[2][1]["error"])


class ClassifyTest(unittest.TestCase):
    def test_classes(self):
        def capture_library_stack_trace():
            stack = [sys._getframe()]          # noqa: F841  (P1 shape: a frame in its own local list)
            return weakref.ref(Thing())
        capture_library_stack_trace()

        def make_s1():
            Guard = type("Guard", (), {"__module__": "fake.netguard"})
            Server = type("_Server", (), {"__module__": "fake.netguard"})
            g, srv, sess = Guard(), Server(), Thing()
            g.srv, srv.guard, g.log = srv, g, (lambda s: sess)
            return weakref.ref(sess)
        ws = make_s1()

        def to_page():
            big = bytes(150_000)

            def content_state(n):
                return content_state(n - 1) if n > 0 else len(big)
            return content_state
        cs = to_page()
        wcs = weakref.ref(cs)
        del cs
        rep = cyclewalk.walk({"session": [ws], "s2": [wcs]}, classify=True)
        by = rep["by_class"]
        for name in ("P1", "S1", "S2"):
            self.assertIn(name, by, name)
            self.assertGreaterEqual(by[name]["cycles"], 1)
        self.assertEqual(by["S1"]["watched_only"].get("session"), 1)
        self.assertGreaterEqual(by["S2"]["only_bytes"], 150_000)
        self.assertEqual(cyclewalk.cycle_class([types.SimpleNamespace()]), "other")


if __name__ == "__main__":
    unittest.main()
