"""Known updates that are not installed (D-235): the deadline runs from the oldest one, across
restarts, superseding releases, stale lists, reboots and changes of the clock. Files only; no package manager."""
import json
import os
import tempfile
import unittest
from unittest import mock

from browsing import updates as U

DAY = 86400.0
T0 = 1.8e9


def newer(a, b):
    return tuple(map(int, a.split("."))) > tuple(map(int, b.split(".")))


class Updates(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.d = U.private_dir(os.path.join(t.name, "state"))
        self.file = os.path.join(self.d, "updates.json")

    def see(self, installed, available, day, key="debian/chromium", wall=None, boot="b1"):
        """day: real time since the start (the boot clock); wall: what the wall clock says instead."""
        with mock.patch.object(U, "boot_clock", lambda: (boot, 1000 + day * DAY)), \
                mock.patch.object(U.time, "time", lambda: T0 + (day if wall is None else wall) * DAY):
            return U.observe(self.d, key, installed, available, newer)

    def test_nothing_outstanding(self):
        st = self.see("1.0", ["1.0", "0.9"], 0)
        self.assertEqual((st.outstanding, st.age_days()), ((), 0.0))

    def test_superseding_release_keeps_the_deadline(self):
        self.see("1.0", ["1.1"], 0)
        st = self.see("1.0", ["1.2"], 5)            # 1.1 is no longer offered
        self.assertEqual([v for v, _ in st.outstanding], ["1.1", "1.2"])
        self.assertAlmostEqual(st.age_days(), 5)
        self.assertAlmostEqual(self.see("1.0", ["1.3"], 8).age_days(), 8)

    def test_missing_stale_or_older_lists_remove_nothing(self):
        self.see("1.0", ["1.1"], 0)
        for day, lists in ((1, None), (2, []), (3, ["1.0"]), (4, ["0.9"])):
            st = self.see("1.0", lists, day)
            self.assertEqual([v for v, _ in st.outstanding], ["1.1"], lists)
            self.assertAlmostEqual(st.age_days(), day)

    def test_only_installation_ends_a_record(self):
        self.see("1.0", ["1.1"], 0)
        self.see("1.0", ["1.2"], 3)
        st = self.see("1.1", ["1.2"], 6)            # the first one installed: the second still counts from day 3
        self.assertEqual([v for v, _ in st.outstanding], ["1.2"])
        self.assertAlmostEqual(st.age_days(), 3)
        self.assertEqual(self.see("1.2", None, 7).outstanding, ())

    def test_newer_than_every_known_version(self):
        self.see("1.0", ["1.1"], 0)
        self.assertEqual(self.see("1.5", None, 1).outstanding, ())

    def test_going_back_to_an_older_browser_keeps_the_age(self):
        self.see("1.0", ["1.1"], 0)
        self.assertEqual(self.see("1.1", ["1.1"], 2).outstanding, ())
        self.assertAlmostEqual(self.see("1.0", None, 5).age_days(), 5)

    def test_clock_set_back(self):
        self.see("1.0", ["1.1"], 0)
        self.see("1.0", None, 6)
        st = self.see("1.0", None, 6.5, wall=-24)
        self.assertTrue(st.clock_back)
        self.assertAlmostEqual(st.age_days(), 6.5)
        st = self.see("1.0", None, 8, wall=-22.5)       # and time goes on
        self.assertFalse(st.clock_back)
        self.assertAlmostEqual(st.age_days(), 8)

    def test_clock_once_ahead_then_corrected(self):
        self.see("1.0", None, 0, wall=400)
        self.see("1.0", ["1.1"], 1)
        self.assertAlmostEqual(self.see("1.0", None, 9).age_days(), 8)

    def test_clock_jumps_ahead(self):
        self.see("1.0", ["1.1"], 0)
        self.assertAlmostEqual(self.see("1.0", None, 0.1, wall=9).age_days(), 9)     # a paused machine, or a wrong clock

    def test_after_a_reboot(self):
        self.see("1.0", ["1.1"], 100)
        self.assertAlmostEqual(self.see("1.0", None, 0, wall=104, boot="b2").age_days(), 4)
        with open(self.file, "rb") as f:
            before = f.read()
        with self.assertRaisesRegex(U.StateError, "clock is 30.0 days behind"):
            self.see("1.0", None, 0, wall=74, boot="b3")
        with open(self.file, "rb") as f:
            self.assertEqual(f.read(), before)
        self.assertAlmostEqual(self.see("1.0", None, 1, wall=105, boot="b3").age_days(), 5)

    def test_a_wrong_recorded_time_can_be_corrected(self):
        self.see("1.0", ["1.1"], 0)
        self.see("1.0", None, 2, wall=400)                  # the clock was wrong, and the machine is restarted
        with self.assertRaisesRegex(U.StateError, "--accept-clock"):
            self.see("1.0", None, 0, wall=2, boot="b2")
        with mock.patch.object(U, "boot_clock", lambda: ("b2", 1000)), mock.patch.object(U.time, "time", lambda: T0 + 2 * DAY):
            U.accept_clock(self.d)
        self.assertAlmostEqual(self.see("1.0", None, 1, wall=3, boot="b2").age_days(), 401)     # the ages are kept

    def test_old_versions_are_dropped(self):
        for n in range(U.KEEP_OLD + 20):
            self.see(f"1.{n}", ["2.0"], n)
        with open(self.file) as f:
            seen = json.load(f)["browsers"]["debian/chromium"]
        self.assertEqual(len(seen), U.KEEP_OLD + 2)
        self.assertIn(f"1.{n - 1}", seen)
        self.assertAlmostEqual(seen["2.0"], n * DAY)

    def test_real_boot_clock(self):
        boot, up = U.boot_clock()
        self.assertEqual(len(boot), 36)
        self.assertGreater(up, 0)

    def test_browsers_are_separate(self):
        self.see("1.0", ["1.1"], 0)
        self.assertEqual(self.see("1.0", ["1.0"], 1, key="other/x").outstanding, ())
        self.assertEqual(len(self.see("1.0", None, 1).outstanding), 1)

    def test_damaged_record_is_refused_and_kept(self):
        self.see("1.0", ["1.1"], 0)
        with open(self.file) as f:
            good = json.load(f)
        key = "debian/chromium"
        bad = [b"", b"{", b"[]", b"\xff"] + [json.dumps({**good, **d}).encode() for d in (
            {"schema": 1}, {"wall": -1}, {"wall": float("nan")}, {"uptime": "1"}, {"boot": 1}, {"browsers": []},
            {"browsers": {key: ["1.1"]}}, {"browsers": {key: {"1.1": "x"}}}, {"browsers": {key: {"1.1": -5}}}, {"extra": 1})]
        for data in bad:
            with self.subTest(data=data[:40]):
                with open(self.file, "wb") as f:
                    f.write(data)
                self.assertRaises(U.StateError, self.see, "1.0", None, 1)
                with open(self.file, "rb") as f:
                    self.assertEqual(f.read(), data)

    def test_private_files_only(self):
        self.see("1.0", ["1.1"], 0)
        self.assertEqual(os.stat(self.file).st_mode & 0o777, 0o600)
        self.assertEqual(sorted(os.listdir(self.d)), ["lock", "updates.json"])
        os.chmod(self.file, 0o644)
        self.assertRaises(U.StateError, self.see, "1.0", None, 1)
        os.unlink(self.file)
        os.symlink("/dev/null", self.file)
        self.assertRaises(U.StateError, self.see, "1.0", None, 1)
        os.unlink(self.file)
        os.mkdir(self.file)
        self.assertRaises(U.StateError, self.see, "1.0", None, 1)

    def test_directory(self):
        os.chmod(self.d, 0o755)
        self.assertRaises(U.StateError, U.private_dir, self.d)
        os.chmod(self.d, 0o700)
        link = self.d + "-link"
        os.symlink(self.d, link)
        self.assertRaises(U.StateError, U.private_dir, link)

    def test_unwritable_directory_is_refused(self):
        self.see("1.0", None, 0)
        os.chmod(self.d, 0o500)
        self.addCleanup(os.chmod, self.d, 0o700)
        self.assertRaises(U.StateError, self.see, "1.0", ["1.1"], 1)


if __name__ == "__main__":
    unittest.main()
