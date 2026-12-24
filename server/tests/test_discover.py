"""The browsers installed here and what a system restriction means for them (D-263): looking only, and saying it clearly."""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from browsing import discover as D, sysbrowser, updates

SERVER = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CHROME = "/opt/google/chrome/chrome"


class System(unittest.TestCase):
    """Stand-ins for /etc/apparmor.d and /proc/sys."""

    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.d, True)
        self.armor, self.sys = os.path.join(self.d, "armor"), os.path.join(self.d, "sys")
        os.mkdir(self.armor)
        for n, v in (("APPARMOR", self.armor), ("SYSCTL", self.sys)):
            p = patch.object(D, n, v)
            p.start()
            self.addCleanup(p.stop)
        self.set("kernel.apparmor_restrict_unprivileged_userns", 1)

    def set(self, name, value):
        p = os.path.join(self.sys, *name.split("."))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w") as f:
            f.write(f"{value}\n")

    def profile(self, name, text):
        with open(os.path.join(self.armor, name), "w") as f:
            f.write("abi <abi/5.0>,\ninclude <tunables/global>\n" + text)


class Restrictions(System):
    def test_profiles(self):
        p = "/usr/lib/chromium/chromium"
        cases = [(f"profile chromium {p} flags=(unconfined) {{\n  userns,\n}}\n", True),
                 (f"{p} flags=(unconfined) {{\n  userns,\n}}\n", True),
                 ("@{chromium} = {,ungoogled-}chromium{,-browser}\nprofile chromium /usr/lib/@{chromium}/@{chromium} flags=(unconfined) {\n  userns,\n}\n", True),
                 ("profile x /usr/lib/@{multiarch}/chromium {\n  userns,\n}\n", True),
                 ("profile x /usr/** {\n  capability,\n  userns create,\n}\n", True),
                 ("profile x /usr/* {\n  userns,\n}\n", False),
                 (f"profile x {p} {{\n  network,\n}}\n", False),
                 (f"# profile x {p} {{\n#  userns,\n# }}\n", False),
                 (f"profile x {p} {{\n  # userns,\n}}\n", False),
                 (f"profile x {p}-other {{\n  userns,\n}}\n", False),
                 (f"profile x {p} {{\n  network,\n}}\nprofile y /usr/bin/y {{\n  userns,\n}}\n", False),
                 ("profile x /usr/lib/@{unknown}/chromium {\n  userns,\n}\n", False),
                 ("profile x /usr/lib/[ab]/chromium {\n  userns,\n}\n", False)]
        for text, there in cases:
            self.profile("x", text)
            with self.subTest(text):
                self.assertEqual(D.has_profile(p), there)
                self.assertEqual(D.restriction(p), "" if there else "apparmor")

    def test_settings(self):
        self.set("kernel.apparmor_restrict_unprivileged_userns", 0)
        self.assertEqual((D.restriction(CHROME), D.advice(CHROME)), ("", ""))
        self.set("user.max_user_namespaces", 62538)
        self.set("kernel.unprivileged_userns_clone", 1)
        self.assertEqual(D.restriction(CHROME), "")
        for name in ("kernel.unprivileged_userns_clone", "user.max_user_namespaces"):
            self.set(name, 0)
            text = D.advice(CHROME)
            self.assertIn(f"{name} = 0", text)
            self.assertIn("affects the whole system", text)
            self.assertNotIn("sudo", text)          # no command for a change of the whole system

    def test_no_such_kernel(self):
        shutil.rmtree(self.sys)
        self.assertEqual(D.restriction(CHROME), "")


class Advice(System):
    def advice(self, exe, found=()):
        with patch.object(D, "browsers", lambda: list(found)):
            return D.advice(exe)

    def test_everything_is_explained(self):
        exe = "/srv/x/chrome-headless-shell"
        text = self.advice(exe)
        for part in ("Splitweb changed nothing", "What stops it: AppArmor", "What it is for", "Without an administrator", "optional",
                     "It adds one file and changes no other setting", f"profile splitweb-browser {exe} flags=(unconfined)", "What it means",
                     "Check:", "Undo:", "sudo rm /etc/apparmor.d/splitweb-browser", "Do not switch the restriction off for the whole system"):
            self.assertIn(part, text)
        self.assertLess(text.index("Without an administrator"), text.index("sudo"))     # the way without comes first
        self.profile("splitweb-browser", "")
        self.assertIn("/etc/apparmor.d/splitweb-browser-2 ", self.advice(exe))           # nobody's file is written over

    def test_the_file_it_describes_works(self):
        """The text's own profile is one that this module recognises."""
        exe = "/srv/x/chrome-headless-shell"
        body = re.search(r"<<'END'\n(.*?)^END$", self.advice(exe), re.S | re.M)[1]
        with open(os.path.join(self.armor, "splitweb-browser"), "w") as f:
            f.write(body)
        self.assertTrue(D.has_profile(exe))

    def test_other_browsers_first(self):
        there = [D.Found("Google Chrome", CHROME), D.Found("Broken", "/b", problem="x"), D.Found("Also restricted", "/r", restricted="apparmor")]
        text = self.advice("/srv/x", there)
        self.assertIn(f"No administrator is needed for another browser on this computer: Google Chrome ({CHROME}).", text)
        self.assertNotIn("Broken", text)

    def test_a_path_that_could_be_misread(self):
        for exe in ("/srv/a b/chrome", "/srv/x*/chrome", "/srv/x\nEND\nrm/chrome", "/srv/{a,b}/chrome"):
            text = self.advice(exe)
            self.assertIn("cannot be written safely", text)
            self.assertNotIn("sudo", text)


class Browsers(System):
    def look(self, paths, problems=(), restricted=()):
        def examine(title, path, backend, profile):
            return D.Found(title, path, backend, profile, "1.2.3.4", "bad" if path in problems else "", "apparmor" if path in restricted else "")
        with patch.object(D, "examine", examine), patch.object(D.os.path, "exists", lambda p: p in paths), \
                patch.object(sysbrowser, "os_release", lambda: self.rel):
            return D.browsers()

    def test_order(self):
        """Chromium headless, its shell, Google Chrome; those that need an administrator later, those that cannot be used last."""
        self.rel = {"ID": "debian", "VERSION_CODENAME": "trixie"}
        c, s = "/usr/lib/chromium/chromium", "/usr/lib/chromium/chromium-headless-shell"
        got = self.look({CHROME, s, c, "/snap/chromium/current"})
        self.assertEqual([(f.where, f.backend, f.profile) for f in got[:3]], [(c, "headless", "debian"), (s, "shell", "debian"), (CHROME, "headless", "chrome")])
        self.assertIn("Snap", got[3].problem)
        self.assertEqual([f.where for f in self.look({CHROME, s, c}, restricted={c, s})], [CHROME, c, s])
        self.assertEqual([f.where for f in self.look({CHROME, s, c}, problems={c})], [s, CHROME, c])
        self.rel = {"ID": "ubuntu", "VERSION_CODENAME": "noble"}
        self.assertEqual(self.look({c})[0].profile, "generic")
        self.assertEqual(self.look(set()), [])

    def test_settings_are_accepted(self):
        from browsing import browserconf
        for f in (D.Found("a", CHROME, "headless", "chrome"), D.Found("b", "/usr/lib/chromium/chromium", "headless", "generic")):
            path = os.path.join(self.d, "conf")
            with open(path, "w") as out:
                out.write(f.settings())
            os.chmod(path, 0o600)
            conf = browserconf.load(path)
            self.assertEqual((conf.source, conf.mode, conf.profile, conf.backend), ("system", "personal", f.profile, f.backend))
            self.assertEqual(conf.executable, f.where if f.profile == "generic" else None)


class AfterFailure(System):
    def test_only_when_the_browser_did_not_start(self):
        """An outstanding update or a failed function says nothing about the sandbox (found by the review)."""
        from types import SimpleNamespace as N
        inst = N(exe=N(path="/srv/x/chrome"))
        with patch.object(D, "browsers", lambda: []):
            for checks, there in ((None, False), ([["boundary", "launch", False, "x"]], True), ([["boundary", "launch", True, ""]], False),
                                  ([["boundary", "launch", True, ""], ["function", "link", False, "x"]], False)):
                m = N(inst=inst, report=checks and {"checks": checks})
                self.assertEqual("sudo" in D.after_failure(m), there, checks)
        self.assertEqual((D.after_failure(None), D.after_failure(N(inst=None, report=None))), ("", ""))


class Program(unittest.TestCase):
    def test_list(self):
        """As a user calls it; it leaves nothing behind."""
        with tempfile.TemporaryDirectory() as home:
            env = {"HOME": home, "XDG_STATE_HOME": home + "/state", "TMPDIR": home, "PATH": "/usr/bin:/bin"}
            for more in ([], ["--json"]):
                r = subprocess.run([sys.executable, "-B", os.path.join(SERVER, "check_browser.py"), "--list", *more], env=env,
                                   capture_output=True, text=True, timeout=60)
                self.assertEqual((r.returncode, r.stderr), (0, ""))
            self.assertIsInstance(json.loads(r.stdout), list)
            r = subprocess.run([sys.executable, "-B", os.path.join(SERVER, "check_browser.py"), "--list"], env={**env, "LD_PRELOAD": ""},
                               capture_output=True, text=True, timeout=60)
            self.assertEqual((r.returncode, r.stdout), (1, ""))
            self.assertIn("LD_PRELOAD: remove them", r.stderr)
            self.assertNotIn("Traceback", r.stderr)
            self.assertEqual(os.listdir(home), [])

    def test_no_command_for_an_administrator_is_run(self):
        """The server's sources name such programs in texts for people only."""
        for d, _, names in os.walk(SERVER):
            if os.path.basename(d) == "tests" or f"{os.sep}tests{os.sep}" in d:
                continue
            for n in names:
                if n.endswith((".py", ".sh")):
                    with open(os.path.join(d, n), encoding="utf-8") as f:
                        text = f.read()
                    self.assertIsNone(re.search(r"""["'/](sudo|pkexec|su|doas|apparmor_parser|sysctl|systemctl|ufw|iptables|nft)["']""", text), n)
                    if n == "discover.py":
                        self.assertNotRegex(text, r"subprocess|os\.(system|exec|spawn|popen)")


class ReleaseAge(unittest.TestCase):
    def test_age(self):
        day = 1798761600                    # 2027-01-01
        self.assertIsNone(updates.release_note(day))        # the source tree has no release date
        with patch.object(updates, "RELEASE", ("9.9", "2027-01-01")):
            for days, months in ((-400, None), (0, None), (182, None), (183, 6), (3653, 120)):
                note = updates.release_note(day + days * updates.DAY)
                with self.subTest(days):
                    self.assertEqual(note is None, months is None)
                    if note:
                        self.assertIn(f"(9.9) is {months} months old", note)


if __name__ == "__main__":
    unittest.main()
