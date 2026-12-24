"""The browser that the tests ask for is the one that runs (D-238; tests/__init__.py): settings that are wrong
or incomplete end the run, a refused system browser too, and a launch of anything else is an error."""
import glob
import json
import os
import re
import socket
import subprocess
import sys
import tempfile
import unittest
from types import SimpleNamespace

from browsing.chromium import Browser
from browsing.netguard import LocalPolicy, Policy
from tests import BROWSE, BROWSER, BROWSER_ARGS, RECORD, SERVER, SOURCE, browsersource, pagesrv

ROOT = os.path.dirname(SERVER)


def launches():
    with open(RECORD, encoding="utf-8") as f:
        return [json.loads(line) for line in f]


class Settings(unittest.TestCase):
    def run_with(self, code="", **env):
        """Exit status and output of a Python that imports the package with these settings."""
        base = {"PATH": "/usr/bin:/bin", "HOME": os.path.expanduser("~")}
        r = subprocess.run([sys.executable, "-c", "import tests; print('THE TESTS RAN')\n" + code], cwd=SERVER,
                           capture_output=True, text=True, timeout=60,
                           env={**base, **{"SPLITWEB_TEST_" + k: v for k, v in env.items()}})
        return r.returncode, r.stdout + r.stderr

    def ends(self, text, **env):
        rc, out = self.run_with(**env)
        self.assertNotEqual(rc, 0, out)
        self.assertNotIn("THE TESTS RAN", out)
        self.assertIn(text, out)

    def config(self, text, mode=0o600):
        f = tempfile.NamedTemporaryFile("w", suffix=".toml", delete=False)
        self.addCleanup(os.unlink, f.name)
        with f:
            f.write(text)
        os.chmod(f.name, mode)
        return f.name

    def test_default(self):
        rc, out = self.run_with()
        self.assertEqual(rc, 0, out)
        self.assertIn("test browser: pinned source, shell backend: 0 launched", out)

    def test_a_kept_record_is_not_counted_again(self):
        row = json.dumps({"requested": True, "source": "system", "backend": "headed", "exe": "/old", "version": "1.2.3.4"}) + "\n"
        rec = self.config(row)
        rc, out = self.run_with(RECORD=rec)
        self.assertEqual(rc, 0, out)
        self.assertIn(": 0 launched", out)
        rc, out = self.run_with(code=f"open(tests.RECORD, 'a').write({row!r})", RECORD=rec)
        self.assertIn(": 1 launched", out)
        self.assertIn("  1 x system source, headed backend: /old 1.2.3.4", out)     # said as it was

    def test_wrong_or_incomplete_settings(self):
        self.ends("must be pinned or system", SOURCE="System")
        self.ends("must be pinned or system", SOURCE="")
        self.ends("must be shell, headed or headless", BROWSER="chromium")
        self.ends("unknown test setting SPLITWEB_TEST_SORUCE", SORUCE="system")
        self.ends("BROWSER_CONFIG is needed", SOURCE="system")
        self.ends("BROWSER_CONFIG is needed", BROWSER_CONFIG="/x")          # the system source was meant

    def test_a_system_browser_that_cannot_run_ends_the_run(self):
        def ends(text, conf, mode=0o600):
            self.ends(text, SOURCE="system", BROWSER_CONFIG=self.config(conf, mode))
        with tempfile.TemporaryDirectory() as d:
            head = f'[browser]\nsource = "system"\nstate_dir = "{d}/state"\n'
            ends("does not select the system browser", '[browser]\nsource = "pinned"\n')
            ends("writable by its owner only", head + 'profile = "debian"\n', 0o666)
            ends("the system browser is refused", head + 'profile = "generic"\nexecutable = "/nonexistent/chromium"\n')
            ends("is not an ELF program", head + 'profile = "generic"\nexecutable = "/usr/bin/ldd"\n')


class Comparison(unittest.TestCase):
    def test_every_difference_is_an_error(self):
        inst = SimpleNamespace(exe=SimpleNamespace(path="/usr/lib/x/browser"))
        guards = {"system": LocalPolicy(), "pinned": Policy().for_tests()}
        self.assertEqual(LocalPolicy([("192.168.1.1", 80), ("93.184.216.34", 80), ("127.0.0.1", 80)]).test_origins, {("127.0.0.1", 80)})
        lan = LocalPolicy()
        lan.test_origins = {("192.168.1.1", 80)}

        def check(source, backend, exe, pinned, headless, runs=None, system=None, policy=None):
            b = SimpleNamespace(system=system, backend=runs or backend, guard=SimpleNamespace(policy=policy or guards[source]))
            browsersource.compare(source, backend, b, exe, pinned, headless)
        check("pinned", "shell", "/p/shell", True, True)
        check("pinned", "headed", "/p/chrome", True, False)
        check("pinned", "headless", "/p/chrome", True, True)
        check("system", "shell", "/usr/lib/x/browser", False, True, system=inst)
        for text, args, kw in (
                ("asked for the system browser", ("system", "shell", "/p/shell", True, True), {}),
                ("asked for the system browser", ("system", "shell", "/p/shell", True, True), {"system": inst}),
                ("asked for the system browser", ("system", "shell", "/usr/lib/x/browser", False, True), {}),
                ("asked for the pinned browser", ("pinned", "shell", "/usr/lib/x/browser", False, True), {"system": inst}),
                ("not the installed", ("system", "shell", "/usr/lib/y/browser", False, True), {"system": inst}),
                ("asked for the headed backend", ("pinned", "headed", "/p/shell", True, True), {}),
                ("asked for the headed backend", ("pinned", "headed", "/p/chrome", True, False), {"runs": "shell"}),
                ("asked for the shell backend", ("pinned", "shell", "/p/chrome", True, False), {}),
                ("asked for the shell backend", ("pinned", "shell", "/p/chrome", True, True), {}),
                ("asked for the headless backend", ("pinned", "headless", "/p/shell", True, True), {}),
                ("asked for the headless backend", ("pinned", "headless", "/p/chrome", True, False), {}),
                ("not limited to local pages", ("system", "shell", "/usr/lib/x/browser", False, True),
                 {"system": inst, "policy": Policy()}),
                ("not limited to local pages", ("system", "shell", "/usr/lib/x/browser", False, True),
                 {"system": inst, "policy": lan}),
                ("not limited to local pages", ("pinned", "shell", "/p/shell", True, True), {"policy": Policy()})):
            with self.subTest(text=text, args=args):
                self.assertRaisesRegex(browsersource.WrongBrowser, text, check, *args, **kw)

    def test_no_test_starts_a_browser_another_way(self):
        """Only these two choose a browser themselves, and only BROWSE starts a server."""
        for p in sorted(glob.glob(os.path.join(SERVER, "tests", "test_*.py"))):
            name = os.path.basename(p)
            if name == os.path.basename(__file__):
                continue
            with open(p, encoding="utf-8") as f:
                text = f.read()
            with self.subTest(module=name):
                self.assertNotRegex(text, r"sync_playwright|chromium\.launch|DEFAULT_BACKEND")
                if re.search(r"\b(Browser|Worker)\(|\.worker import|\.chromium import", text):
                    # also when the file is run by itself, without the package
                    self.assertTrue(re.search(r"(?m)^(from tests(\.\w+)? import|import tests\b)", text), "does not import the package")
                if name not in ("test_sysbrowser.py", "test_qualify.py"):
                    self.assertNotRegex(text, r"Browser\([^\n]*(backend|system)=")
                self.assertEqual(re.findall(r'"browse\.py"\)', text), ['"browse.py")'] if name == "test_refresh_images.py" else [])


class Launches(unittest.TestCase):
    def requested(self, rows):
        self.assertTrue(rows)
        for r in rows:
            self.assertEqual((r["requested"], r["source"], r["backend"]), (True, SOURCE, BROWSER), r)
            self.assertEqual("headless" in os.path.basename(r["exe"]), BROWSER == "shell", r)

    def test_in_this_process(self):
        n = len(launches())
        b = Browser(Policy(), 320, 240)
        try:
            self.assertEqual((b.system is not None, b.backend), (SOURCE == "system", BROWSER))
            exe = os.readlink(f"/proc/{b.bpid}/exe")
        finally:
            self.assertEqual(b.close(), [])
        rows = launches()[n:]
        self.requested(rows)
        self.assertEqual([r["exe"] for r in rows], [exe])

    def test_in_a_server(self):
        web = pagesrv.start()
        self.addCleanup(web.server_close)
        self.addCleanup(web.shutdown)
        with socket.socket() as s:
            s.bind(("127.0.0.1", 0))
            port = s.getsockname()[1]
        n = len(launches())
        srv = subprocess.Popen([sys.executable, BROWSE, "--plaintext", *BROWSER_ARGS, "--port", str(port),
                                "--allow-test-origin", f"127.0.0.1:{web.server_address[1]}"],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        try:
            out = ""
            while "listening" not in out:
                line = srv.stdout.readline()
                self.assertTrue(line, out)
                out += line
            before = len(launches())
            r = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "synthetic", "check.py"), "--port", str(port),
                                f"go:http://127.0.0.1:{web.server_address[1]}/text.html"], capture_output=True, text=True, timeout=120)
            self.assertIn(" 0 problems", r.stdout + r.stderr)
            self.assertGreater(len(launches()), before, "the session's browser was not recorded")
        finally:
            srv.terminate()
            srv.communicate(timeout=60)
        self.requested(launches()[n:])


if __name__ == "__main__":
    unittest.main()
