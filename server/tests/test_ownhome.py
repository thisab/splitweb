"""The tests' own home (D-256; tests/ownhome.py): what it refuses, and that a run which changes the real home fails."""
import os
import subprocess
import sys
import tempfile
import unittest

from tests import HOME, SERVER, ownhome as O


class Rules(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.top = os.path.realpath(t.name)
        self.real = os.path.join(self.top, "real")
        self.own = os.path.join(self.top, "own")
        for d in O.XDG.values():
            os.makedirs(os.path.join(self.real, d))
            os.makedirs(os.path.join(self.own, d))

    def env(self, home, **more):
        return {"HOME": home, **{k: os.path.join(home, d) for k, d in O.XDG.items()}, **more}

    def test_own_home(self):
        self.assertIsNone(O.problem(self.env(self.own), self.real))
        cleaned = {"HOME": self.own, "XDG_STATE_HOME": os.path.join(self.own, ".local/state")}      # as the system source leaves it
        self.assertIsNone(O.problem(cleaned, self.real))
        inner = os.path.join(self.real, "work", "tests-home")      # a directory below the real home is apart from its own
        self.assertIsNone(O.problem(self.env(inner), self.real))

    def test_refused(self):
        other = os.path.join(self.top, "other")
        os.makedirs(os.path.join(other, ".local/state"))
        os.symlink(os.path.join(self.real, ".config"), os.path.join(other, ".config"))
        link, bound = os.path.join(self.top, "link"), os.path.join(self.own, "state-link")
        os.symlink(self.real, link)
        os.symlink(os.path.join(self.real, ".local/state"), bound)
        for name, env in {"the real home": self.env(self.real), "through a link": self.env(link),
                          "through dots": self.env(os.path.join(self.own, "..", "real")),
                          "above the real home": self.env(self.top),
                          "state in the real home": self.env(self.own, XDG_STATE_HOME=os.path.join(self.real, ".local/state")),
                          "state by a link": self.env(self.own, XDG_STATE_HOME=bound),
                          "state below the real one": self.env(self.own, XDG_STATE_HOME=os.path.join(self.real, ".local/state/x")),
                          "state elsewhere": self.env(self.own, XDG_STATE_HOME=self.top),
                          "home below the real state": self.env(os.path.join(self.real, ".local/state/x")),
                          "a service's directory": self.env(self.own, STATE_DIRECTORY="/var/lib/x"),
                          "relative": self.env(self.own, HOME="own"), "none": {}, "no state": {"HOME": self.own},
                          "a default place by a link": {"HOME": other, "XDG_STATE_HOME": os.path.join(other, ".local/state")}}.items():
            with self.subTest(name):
                self.assertIsNotNone(O.problem(env, self.real))

    def test_this_run(self):
        self.assertEqual(os.environ["HOME"], HOME)
        self.assertNotEqual(os.path.realpath(HOME), O.real_home())
        O.check()
        from browsing import browserconf, sysbrowser
        self.assertTrue(O.inside(sysbrowser.state_dir(browserconf.BrowserConfig()), HOME))


class WholeRun(unittest.TestCase):
    """Another Python with a made-up real home."""

    def run_with(self, code):
        with tempfile.TemporaryDirectory() as real:
            os.makedirs(os.path.join(real, ".local/state/splitweb"))
            head = (f"import os, sys, pwd; sys.path.insert(0, {os.path.join(SERVER, 'tests')!r}); import ownhome\n"
                    f"real = {real!r}; ownhome.real_home = lambda: real\nos.environ['HOME'] = real\nhome = ownhome.enter()\n")
            r = subprocess.run([sys.executable, "-c", head + code], capture_output=True, text=True, timeout=30, env={"PATH": "/usr/bin:/bin"})
        return r.returncode, r.stdout + r.stderr

    def test_a_clean_run(self):
        rc, out = self.run_with("open(os.path.expanduser('~/.local/state/x'), 'w').write('1'); print(home)")
        self.assertEqual(rc, 0, out)
        self.assertFalse(os.path.exists(out.strip()))       # and nothing stays

    def test_a_write_to_the_real_home_fails_the_run(self):
        for where in ("/.local/state/splitweb/browser.toml", "/.local/share/applications/splitweb.desktop", "/.config/splitweb.toml", "/splitweb-x"):
            with self.subTest(where):
                rc, out = self.run_with(f"p = real + {where!r}; os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'w').write('x')")
                self.assertEqual(rc, 1, out)
                self.assertIn("the account's own home changed", out)

    def test_a_server_with_the_real_home_does_not_start(self):
        env = {"PATH": "/usr/bin:/bin", "HOME": O.real_home()}
        r = subprocess.run([sys.executable, os.path.join(SERVER, "tests", "browse_checked.py"), "--test-record", os.devnull, "--browser", "shell",
                            "--plaintext"], capture_output=True, text=True, timeout=60, env=env)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("refused. The tests never use the account's own home", r.stdout + r.stderr)
