"""What the server needs from the computer and what it leaves there (D-264): a copy of the server in a directory of its own,
started by an ordinary user whose home already holds personal browser profiles.

Not shown here, because it needs a whole system: that nothing outside these directories changes, a start without a network
(both in a virtual machine), and the portable edition's own launcher."""
import functools
import glob
import hashlib
import http.server
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from types import SimpleNamespace
from unittest.mock import patch

from browsing import browserconf, sysbrowser
from tests import BROWSER, CONFIG, RECORD, SERVER, SOURCE
from tests.test_browse import Quiet, free_port

ROOT = os.path.dirname(SERVER)
# As browsers and other programs would find it; the contents only have to stay as they are
PERSONAL = (".config/google-chrome/Default/Preferences", ".config/google-chrome/Local State", ".config/chromium/Default/Cookies",
            ".config/chromium/Default/Login Data", ".cache/google-chrome/Default/Cache/x", ".mozilla/firefox/profiles.ini",
            ".local/share/applications/other.desktop", ".pki/nssdb/cert9.db")


def files(top):
    """{relative path: (mode, time of change, contents or target)} of everything below, without following links."""
    out = {}
    for d, dirs, names in os.walk(top):
        for n in dirs + names:
            p = os.path.join(d, n)
            st = os.lstat(p)
            what = os.readlink(p) if os.path.islink(p) else None
            if what is None and os.path.isfile(p):
                with open(p, "rb") as f:
                    what = hashlib.sha256(f.read()).hexdigest()
            out[os.path.relpath(p, top)] = (st.st_mode, st.st_mtime_ns if what else None, what)
    return out


def descendants(pid):
    parents = {}
    for n in filter(str.isdigit, os.listdir("/proc")):
        try:
            with open(f"/proc/{n}/stat", "rb") as f:
                parents.setdefault(int(f.read().rpartition(b")")[2].split()[1]), []).append(int(n))
        except OSError:
            continue
    out, todo = set(), [pid]
    while todo:
        new = [c for c in parents.get(todo.pop(), ()) if c not in out]
        out.update(new)
        todo += new
    return out


class Deployment(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.web = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Quiet, directory=os.path.join(SERVER, "tests", "pages")))
        threading.Thread(target=cls.web.serve_forever, daemon=True).start()
        cls.addClassCleanup(cls.web.server_close)
        cls.addClassCleanup(cls.web.shutdown)

    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.d, True)
        self.top = os.path.join(self.d, "Split web (é)")         # a name with a space, as a user may give it
        for n in ("server", "refclient"):
            shutil.copytree(os.path.join(ROOT, n), os.path.join(self.top, n), ignore=shutil.ignore_patterns("__pycache__"))
        self.home, self.tmp, self.run = (os.path.join(self.d, n) for n in ("home", "tmp", "run"))
        for p in PERSONAL:
            p = os.path.join(self.home, p)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "w") as f:
                f.write("personal")
        for d in (self.tmp, self.run):
            os.mkdir(d, 0o700)
        self.env = {"HOME": self.home, "PATH": "/usr/bin:/bin", "TMPDIR": self.tmp, "XDG_RUNTIME_DIR": self.run, "LANG": "C.UTF-8",
                    "XDG_CONFIG_HOME": self.home + "/.config", "XDG_CACHE_HOME": self.home + "/.cache",
                    "XDG_DATA_HOME": self.home + "/.local/share", "XDG_STATE_HOME": self.home + "/.local/state"}
        if SOURCE == "pinned" and os.environ.get("PLAYWRIGHT_BROWSERS_PATH"):
            self.env["PLAYWRIGHT_BROWSERS_PATH"] = os.environ["PLAYWRIGHT_BROWSERS_PATH"]

    def config(self):
        """The tested configuration, with the state in the copy's own directory."""
        if not CONFIG:
            return []
        path = os.path.join(self.top, "browser.toml")
        with open(CONFIG, encoding="utf-8") as f:
            lines = [n for n in f.read().splitlines() if not n.startswith("state_dir")]
        lines.insert(lines.index("[browser]") + 1, 'state_dir = "./state"')
        with open(path, "w", encoding="utf-8") as f:
            f.write("\n".join(lines) + "\n")
        os.chmod(path, 0o600)
        return ["--browser-config", path]

    def session(self, look=None):
        """One session of a client with one page; look(server's pid) runs while it is open. The server's log."""
        wp, sp = self.web.server_address[1], free_port()
        args = [sys.executable, "-B", os.path.join(self.top, "server", "tests", "browse_checked.py"), "--test-record", RECORD, "--browser", BROWSER,
                *self.config(), "--plaintext", "--port", str(sp), "--allow-test-origin", f"127.0.0.1:{wp}"]
        srv = subprocess.Popen(args, env=self.env, cwd="/", stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        try:
            start = ""
            while "listening" not in start:
                line = srv.stdout.readline()
                start += line
                if not line:
                    self.fail("the server ended before listening:\n" + start)
            c = subprocess.Popen([sys.executable, "-B", os.path.join(ROOT, "tools", "synthetic", "check.py"), "--port", str(sp),
                                  f"go:http://127.0.0.1:{wp}/text.html", "wait:3"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            if look:
                time.sleep(1)
                while c.poll() is None:
                    look(srv.pid)
                    time.sleep(0.2)
            out = c.communicate(timeout=60)[0]
            self.assertEqual(c.returncode, 0, out[-2000:])
            self.assertIn(" 0 problems", out)
        finally:
            srv.terminate()
            log = start + srv.communicate(timeout=60)[0]
        self.assertNotIn("internal error", log)
        self.assertNotIn("processes still alive", log)
        return log

    def test_an_ordinary_user_and_nothing_left(self):
        """Ordinary privileges in every process; personal profiles neither opened nor changed; every file is in the copy's
        directory; a removed copy leaves nothing."""
        self.assertFalse(sysbrowser.privileged(), "run the tests as an ordinary user")
        home, copy, seen = files(self.home), files(self.top), set()

        def look(server):
            for pid in {server, *descendants(server)}:
                try:
                    with open(f"/proc/{pid}/status") as f:
                        uid = next(n for n in f if n.startswith("Uid:")).split()[1:]
                    with open(f"/proc/{pid}/cmdline", "rb") as f:
                        line = f.read()                          # Chromium's children separate their arguments with spaces
                    held = [os.readlink(p) for p in glob.glob(f"/proc/{pid}/fd/*")]
                except (OSError, StopIteration):
                    continue                                     # it ended meanwhile
                self.assertEqual(uid, [str(os.getuid())] * 4, line[:99])
                self.assertEqual([p for p in held if p.startswith(self.home + os.sep)], [], line[:99])
                for profile in re.findall(rb"--user-data-dir=([^\0 ]+)", line):
                    self.assertTrue(os.fsdecode(profile).startswith((self.tmp + os.sep, self.run + os.sep)), profile)
                    seen.add(pid)
        self.session(look)
        self.assertTrue(seen, "no browser was seen")
        self.assertEqual(files(self.home), home)
        self.assertEqual((os.listdir(self.tmp), os.listdir(self.run)), ([], []))
        after = files(self.top)
        self.assertEqual({k: v for k, v in after.items() if k in copy}, copy)
        new = {k.split(os.sep)[0] for k in after if k not in copy}
        self.assertEqual(new, {"browser.toml", "state"} if CONFIG else set())
        shutil.rmtree(self.top)                                  # what the documentation says about removing
        self.assertEqual(sorted(os.listdir(self.d)), ["home", "run", "tmp"])

    def test_moved(self):
        """The directory may be renamed between two starts; what the server knows about updates moves with it."""
        self.session()
        state = os.path.join(self.top, "state")
        before = files(state)
        old, self.top = self.top, os.path.join(self.d, "elsewhere", "splitweb")
        os.makedirs(os.path.dirname(self.top))
        os.rename(old, self.top)
        log = self.session()
        self.assertFalse(os.path.exists(old))
        self.assertNotIn(old, log)
        if CONFIG:
            self.assertEqual(files(os.path.join(self.top, "state")).keys(), before.keys())
            self.assertIn("updates.json", before)


class Rules(unittest.TestCase):
    def test_root_is_refused(self):
        """Before the browser, the fonts or the network are touched, with either source of the browser."""
        import browse
        for ids in ((0, 0, 0), (1000, 0, 1000), (1000, 1000, 0)):
            with patch.object(os, "getresuid", lambda: ids), patch.object(sys, "argv", ["browse.py", "--plaintext"]), \
                    patch("browsing.chromium.preflight", side_effect=AssertionError("started")), \
                    self.assertRaisesRegex(SystemExit, "does not run as root.*ordinary user"):
                browse.main()

    def test_a_port_that_cannot_be_used(self):
        """A clear message instead of a traceback."""
        from swcore.session import serve
        with socket.create_server(("127.0.0.1", 0)) as used:
            for host, port, text in (("127.0.0.1", used.getsockname()[1], "another program uses this port"), ("192.0.2.1", 8096, "no such address"),
                                     ("127.0.0.1", 70000, "cannot listen"), ("no such name", 8096, "cannot listen")):
                with self.subTest(text), self.assertRaisesRegex(SystemExit, text):
                    serve(SimpleNamespace(plaintext=True, host=host, port=port), None, "x")

    def test_state_beside_the_configuration(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "browser.toml")
            for value, want in (("./state", d + "/state"), ("./a/b", d + "/a/b"), ("/var/x", "/var/x"), ("state", None), ("./../x", None),
                                ("./a/../../x", None), ("", None), ("~/x", None)):
                with open(path, "w") as f:
                    f.write(f'[browser]\nsource = "system"\nprofile = "chrome"\nstate_dir = "{value}"\n')
                os.chmod(path, 0o600)
                with self.subTest(value):
                    if want:
                        self.assertEqual(browserconf.load(path).state_dir, want)
                    else:
                        self.assertRaisesRegex(browserconf.ConfigError, "state_dir must be", browserconf.load, path)


if __name__ == "__main__":
    unittest.main()
