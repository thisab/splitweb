"""D8.7 stage C harness (d85run.py --soak, soak.py), host only, without Chromium: the fixed
configuration, the deadline, the preventive stop and the emergency abort, cleanup and
containment failures, the C1/C2 separation and the order of the final C2 steps, on a
simulated run (fake clock, fake bursts). Negative controls included. Run from server/."""
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import d85run as H  # noqa: E402
import soak as SK  # noqa: E402

MIB = 1 << 20


def args(*extra, out=None):
    base = ["run", "--mode", "concurrent", "--configs", "A,B,C,D", "--out", out or tempfile.mkdtemp(),
            "--reference", "REF", "--gallery-files"]
    return H.build_parser().parse_args(base + list(extra))


class SimRun(H.Run):
    """A Run whose processes are simulated: the decisions are the real ones."""

    def __init__(self, a, burst_samples=None, released=None, peaks=None):
        super().__init__(a)
        self.clock = 0.0
        self.burst_samples = burst_samples or {}    # burst -> [cg_current bytes] fed to on_sample during it
        self.released_map = released or {}          # burst -> wait_released result before it
        self.peaks = peaks or {}
        self.tags, self.killed, self.burst_k, self.started_bursts = [], [], 0, []

    def now(self):
        return round(self.clock, 3)

    def idle(self, seconds):
        end = self.clock + seconds
        while self.clock < end and not self.abort:
            self.clock = min(end, self.clock + 1.0)

    def load_reference(self):
        return {}

    def wait_released(self, timeout=60):
        return self.released_map.get(self.burst_k + 1, True)

    def owned_extra(self):
        return []

    def kill_clients(self):
        self.killed.append(self.now())

    def server_state(self, tag):
        return {"tag": tag, "t": self.now(), "smaps_kib": {"Anonymous": 100 * 1024}, "cg_current": 0,
                "server_rss_kib": 1, "harness_rss_kib": 1, "server_tree_procs": 1}

    def diag_point(self, tag, timeout=120):
        if self.diag_mode() in (None, "1"):
            return None
        self.tags.append(tag)
        return True

    def burst_once(self, k, names, script_of, ref):
        self.burst_k = k
        self.started_bursts.append(k)
        b = {"burst": k, "before": self.server_state("before"), "diag": {}, "t_start": self.now()}
        for cg in self.burst_samples.get(k, []):
            self.clock += 1.0
            self.on_sample({"cg_current": cg, "avail_kib": 10 << 20, "psi_some10": 0.0, "server_tree_procs": 5})
        self.clock += 35.0
        b["released"] = True
        b["after_release"] = self.server_state("after release")
        b["cgroup_peak_burst"] = self.peaks.get(k, 1200 * MIB)
        if self.guards.burst_peak(k, b["cgroup_peak_burst"], self.now()):
            self.events.append({"t": self.now(), "preventive_stop": self.guards.stop[1]})
        b["server_peak_kib"] = 1
        return b


def run_sim(soak, **kw):
    a = args("--soak", soak)
    H.validate(a)
    r = SimRun(a, **kw)
    info = {"soak": SK.plan(soak, a.bursts)}
    r.run_bursts(["A", "B", "C", "D"], {}, info)
    info["abort"] = r.abort
    info["safeguards"] = {"abort": r.guards.abort, "preventive_stop": r.guards.stop}
    return r, info


class ConfigTest(unittest.TestCase):
    def test_soak_fixed_configuration(self):
        for soak, n in (("c1", 30), ("c2", 8)):        # C2 capped at 8 bursts (D-187)
            a = args("--soak", soak)
            H.validate(a)
            self.assertEqual(a.bursts, n)
            p = SK.plan(soak, a.bursts)
            self.assertEqual((p["bursts"], p["sessions"], p["preventive_stop_mib"], p["emergency_abort_mib"]),
                             (n, 4 * n, 1600, 1792))
            self.assertEqual(p["final_idle_s"], [15, 60, 300])
            self.assertEqual(SK.EMERGENCY_ABORT_MIB << 20, H.ABORT_CGROUP)
            self.assertEqual(p["deadline_s"], SK.deadline_s(soak))
            self.assertEqual(SimRun(a).deadline, SK.deadline_s(soak))
        self.assertEqual(SK.deadline_s("c1"), 3480)
        self.assertEqual(SK.deadline_s("c2"), 4080)                 # unchanged by the cap
        self.assertEqual(SK.outer_timeout_s("c2"), 4380)
        self.assertLessEqual(SK.deadline_s("c2"), H.MAX_DEADLINE_S)
        a = args("--soak", "c2", "--bursts", "8")
        H.validate(a)
        self.assertEqual(a.bursts, 8)

    def test_negative_controls_rejected(self):
        bad = [("--soak", "c1", "--diag"), ("--soak", "c2", "--diag-cycles"), ("--soak", "c1", "--bursts", "29"),
               ("--soak", "c2", "--bursts", "30"), ("--soak", "c2", "--bursts", "9"), ("--soak", "c2", "--bursts", "7"),
               ("--soak", "c1", "--preventive-stop-mib", "1700"), ("--soak", "c1", "--abort-cgroup-mib", "1900"),
               ("--soak", "c1", "--deadline-s", "9000"), ("--soak", "c1", "--session-bus", "keep"),
               ("--soak", "c2", "--allow-unbounded"), ("--bursts", "4"), ("--bursts", "31"),
               ("--preventive-stop-mib", "1792")]
        for extra in bad:
            with self.assertRaises(SystemExit, msg=extra):
                H.validate(args(*extra))
        a = H.build_parser().parse_args(["run", "--mode", "concurrent", "--configs", "A,B", "--out",
                                         tempfile.mkdtemp(), "--reference", "R", "--gallery-files", "--soak", "c1"])
        with self.assertRaises(SystemExit):
            H.validate(a)
        H.validate(args("--bursts", "3"))      # D8.5 repeated bursts unchanged

    def test_c1_has_no_instrumentation_c2_light(self):
        os.environ["D85_DIAG"] = "points"       # a stray variable must not reach C1's server
        try:
            a = args("--soak", "c1")
            H.validate(a)
            r = H.Run(a)
            self.assertIsNone(r.diag_mode())
            env = r.server_env()
            self.assertNotIn("D85_DIAG", env)
            self.assertNotIn("D85_DIAG_CTL", env)
            self.assertNotIn("DBUS_SESSION_BUS_ADDRESS", env)
            self.assertIsNone(r.diag_point("x"))
            self.assertFalse(r.diag_ctl.exists())
            a2 = args("--soak", "c2")
            H.validate(a2)
            env2 = H.Run(a2).server_env()
            self.assertEqual(env2["D85_DIAG"], "light")
            self.assertTrue(env2["D85_DIAG_CTL"])
        finally:
            del os.environ["D85_DIAG"]

    def test_runtime_recorded(self):
        rt = H.runtime_info()
        self.assertEqual(rt["python"], sys.version.split()[0])
        self.assertIn("playwright", rt)
        self.assertIn("gc_threshold_default", rt)


class SafeguardTest(unittest.TestCase):
    def g(self, **kw):
        return SK.Safeguards(1792 * MIB, 1600 * MIB, deadline=3480, n_sessions=4, **kw)

    def s(self, mib, **kw):
        return {"cg_current": mib * MIB, "avail_kib": 10 << 20, "psi_some10": 0.0, "server_tree_procs": 5} | kw

    def test_preventive_latches(self):
        g = self.g()
        self.assertIsNone(g.check(self.s(1599), 10))
        self.assertEqual(g.check(self.s(1600), 11), "stop")
        self.assertIsNone(g.check(self.s(900), 12))         # never cleared
        self.assertIsNotNone(g.stop)
        self.assertIsNone(g.abort)
        self.assertIn("preventive stop", g.may_start(5, 13))
        self.assertEqual(g.check(self.s(1793), 14), "abort")  # the emergency abort stays effective

    def test_emergency_conditions(self):
        for s, now in ((self.s(1793), 1), (self.s(800, avail_kib=(4 << 20) - 1), 1),
                       (self.s(800, psi_some10=20.5), 1), (self.s(800, server_tree_procs=4 * 40 + 2), 1),
                       (self.s(800), 3481)):
            g = self.g()
            self.assertEqual(g.check(s, now), "abort", s)
            self.assertIn("emergency", g.may_start(2, now))
        g = self.g()
        self.assertEqual(g.check(self.s(1792), 1), "stop")     # at the abort limit: preventive only
        self.assertIsNone(g.abort)
        with self.assertRaises(ValueError):
            SK.Safeguards(1792 * MIB, 1792 * MIB)

    def test_burst_peak_and_deadline_guard(self):
        g = self.g()
        self.assertFalse(g.burst_peak(3, 1599 * MIB, 5))
        self.assertTrue(g.burst_peak(3, 1600 * MIB, 5))
        g = self.g()
        self.assertIsNone(g.may_start(2, 1000, 100, 360))
        self.assertIn("deadline", g.may_start(30, 3100, 100, 360))

    def test_plateau(self):
        v = {k: 100 for k in range(1, 31)}
        self.assertTrue(SK.plateau(v, 0)["pass"])
        v[25] = 110
        self.assertFalse(SK.plateau(v, 5)["pass"])
        self.assertTrue(SK.plateau(v, 10)["pass"])
        del v[30]
        r = SK.plateau(v, 1000)
        self.assertFalse(r["evaluable"])
        self.assertIsNone(r["pass"])                           # incomplete is never a pass


class SimulatedCampaignTest(unittest.TestCase):
    def test_c2_eight_bursts_and_final_order(self):
        r, info = run_sim("c2")
        self.assertEqual(r.started_bursts, list(range(1, 9)))
        self.assertEqual(len(info["bursts"]), 8)
        self.assertTrue(H.soak_criteria(info | {"final": {}}, [])["complete"])
        self.assertIsNone(r.abort)
        self.assertEqual(r.killed, [])
        final = [t for t in r.tags if not t.startswith("b")]
        self.assertEqual(final[:2], ["final idle 60 s", "final idle 300 s"])
        self.assertEqual(final[2], "final pre")
        self.assertTrue(final[3].startswith("cyclewalk "))
        self.assertEqual(final[4:], ["final-gc"])
        self.assertEqual([t for t in r.tags if t == "final-gc"], ["final-gc"])
        f = info["final"]
        t_rel = info["bursts"][-1]["after_release"]["t"]
        self.assertGreaterEqual(f["readings"]["idle 60 s"]["t"], t_rel + 60)
        self.assertGreaterEqual(f["readings"]["idle 300 s"]["t"], t_rel + 300)
        # no collection or walk before the last natural reading
        self.assertLess(r.tags.index("final idle 300 s"), r.tags.index("final pre"))
        self.assertLess(r.now(), SK.deadline_s("c2"))

    def test_c1_no_diagnostic_steps(self):
        r, info = run_sim("c1")
        self.assertEqual(len(info["bursts"]), 30)
        self.assertEqual(r.tags, [])
        self.assertEqual([o["step"] for o in info["final"]["order"]], ["idle 60 s", "idle 300 s"])
        self.assertNotIn("walk_budget_mib", info["final"])

    def test_preventive_stop_no_further_burst(self):
        r, info = run_sim("c2", burst_samples={6: [1500 * MIB, 1650 * MIB, 1550 * MIB]})
        self.assertEqual(r.started_bursts, list(range(1, 7)))
        self.assertEqual(info["not_started"]["burst"], 7)
        self.assertIn("preventive stop", info["not_started"]["why"])
        self.assertEqual(r.killed, [])                         # the burst in progress finished
        self.assertIsNone(r.abort)
        self.assertIn("final pre", r.tags)                     # final readings still taken
        crit = H.soak_criteria(info | {"bursts": info["bursts"]}, [])
        self.assertFalse(crit["complete"])
        self.assertIsNone(crit["c4_heap_in_use"]["pass"])

    def test_c2_preventive_stop_in_last_burst(self):
        # A stop latched in burst 8 of C2 starts nothing further; the planned count has run, and the
        # final readings, walk and collection follow once, in order.
        r, info = run_sim("c2", peaks={8: 1641 * MIB})
        self.assertEqual(r.started_bursts, list(range(1, 9)))
        self.assertNotIn("not_started", info)
        self.assertIsNotNone(info["safeguards"]["preventive_stop"])
        self.assertEqual(r.killed, [])
        self.assertIsNone(r.abort)
        self.assertEqual([t for t in r.tags if not t.startswith("b")][2:3], ["final pre"])
        self.assertEqual([t for t in r.tags if t == "final-gc"], ["final-gc"])

    def test_preventive_stop_from_burst_peak(self):
        r, info = run_sim("c1", peaks={7: 1601 * MIB})
        self.assertEqual(r.started_bursts, list(range(1, 8)))
        self.assertIn("burst 7 cgroup peak", info["not_started"]["why"])

    def test_emergency_abort_during_burst(self):
        r, info = run_sim("c2", burst_samples={5: [1700 * MIB, 1800 * MIB]})
        self.assertEqual(r.started_bursts, [1, 2, 3, 4, 5])
        self.assertTrue(r.killed)                              # clients ended at once, in the burst
        self.assertIn("1800 MiB", r.abort)
        self.assertNotIn("final", info)                        # nothing after an emergency abort
        self.assertNotIn("final pre", r.tags)

    def test_abort_after_preventive_stop(self):
        r, info = run_sim("c2", burst_samples={7: [1610 * MIB, 1795 * MIB]})
        self.assertEqual(r.started_bursts, list(range(1, 8)))
        self.assertTrue(r.killed)
        self.assertIsNotNone(r.guards.stop)
        self.assertIsNotNone(r.abort)

    def test_deadline(self):
        a = args("--soak", "c1")
        H.validate(a)
        r = SimRun(a)
        r.clock = SK.deadline_s("c1") - SK.final_budget_s("c1") - 50     # one cycle no longer fits
        info = {}
        r.run_bursts(["A", "B", "C", "D"], {}, info)
        self.assertEqual(r.started_bursts, [])
        self.assertIn("deadline", info["not_started"]["why"])
        r2 = SimRun(a)
        r2.clock = SK.deadline_s("c1") + 1
        r2.on_sample({"cg_current": 500 * MIB, "avail_kib": 10 << 20, "psi_some10": 0.0, "server_tree_procs": 1})
        self.assertIn("deadline", r2.abort)
        self.assertTrue(r2.killed)

    def test_incomplete_cleanup(self):
        r, info = run_sim("c2", released={3: False})
        self.assertEqual(r.started_bursts, [1, 2])
        self.assertIn("incomplete cleanup", r.abort)
        self.assertNotIn("final", info)

    def test_containment_violation(self):
        a = args("--soak", "c1")
        H.validate(a)
        r = SimRun(a)

        class Checker:
            def scan(_self, t):
                r.stop_contain.set()
                return [{"pid": 4242, "comm": "chrome", "t": t, "cgroup": "elsewhere"}]
        r.checker = Checker()
        r.contain()
        self.assertIn("containment", r.abort)
        self.assertTrue(r.killed)
        self.assertIn("emergency", r.guards.may_start(1, r.now()))


class CriteriaTest(unittest.TestCase):
    def info(self, anon_by_burst, n=30):
        bursts = [{"burst": k, "released": True, "owned_extra_after_idle": [], "cgroup_peak_burst": 1400 * MIB,
                   "server_peak_kib": 600 << 10, "after_15s": {"smaps_kib": {"Anonymous": anon_by_burst(k)}}}
                  for k in range(1, n + 1)]
        return {"soak": SK.plan("c1"), "bursts": bursts, "final": {}, "safeguards": {}}

    def test_c1_plateau(self):
        ok = H.soak_criteria(self.info(lambda k: 400 << 10), [])
        self.assertTrue(ok["complete"])
        self.assertTrue(ok["c4_private_anon"]["pass"])
        grow = H.soak_criteria(self.info(lambda k: (400 + 4 * k) << 10), [])      # +40 MiB per 10 bursts
        self.assertTrue(grow["c4_private_anon"]["pass"])
        grow = H.soak_criteria(self.info(lambda k: (400 + 8 * k) << 10), [])      # +80 MiB per 10 bursts
        self.assertFalse(grow["c4_private_anon"]["pass"])
        short = H.soak_criteria(self.info(lambda k: 400 << 10, n=25), [])
        self.assertFalse(short["complete"])
        self.assertIsNone(short["c4_private_anon"]["pass"])

    def test_c2_from_light_records(self):
        import json
        info = self.info(lambda k: 400 << 10)
        info["soak"] = SK.plan("c2")
        lines = []
        for k in range(1, 31):
            rec = {"tag": f"b{k} idle 15 s", "allocator": {"heap_in_use": (60 + (k > 20) * 20) * MIB,
                                                           "heap_free_retained": 400 * MIB, "arenas": 41},
                   "sessions": {"ended_session_objects_alive": 8}}
            lines.append((k, "12:00:00 [0] d85 light " + json.dumps(rec)))
        lines.append((99, "12:00:00 [0] d85 light " + json.dumps({"final": "final-gc", "surviving_ended_owned": {}})))
        c = H.soak_criteria(info, lines)
        self.assertFalse(c["c4_heap_in_use"]["pass"])           # +20 MiB above the 16 MiB margin
        self.assertTrue(c["c4_ended_backlog"]["pass"])
        self.assertTrue(c["c1_zero_ended_after_gc"]["pass"])
        self.assertIsNone(c["c2_python_live_heap"]["pass"])     # not measured: never substituted


if __name__ == "__main__":
    unittest.main()
