"""The optional extra layer around the system browser (D-254, D-261)."""
import errno
import json
import os
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from browsing import landlock

# Stands in for the browser: tells what it was given and what it can still do.
PROBE = """import json, os, signal, socket, sys
def tcp(port, kind=socket.SOCK_STREAM):
    with socket.socket(socket.AF_INET, kind) as s:
        s.settimeout(3)
        return s.connect_ex(("127.0.0.1", port))
def attempt(f):
    try:
        f()
        return 0
    except OSError as e:
        return e.errno
def bind():
    with socket.socket() as s: s.bind(("127.0.0.1", 0))
def abstract():
    with socket.socket(socket.AF_UNIX) as s: s.connect("\\0" + sys.argv[4])
guard, other = int(sys.argv[2]), int(sys.argv[3])
r = {"args": sys.argv[1:], "env": sorted(os.environ), "pid": os.getpid(), "guard": tcp(guard), "other": tcp(other), "udp": tcp(other, socket.SOCK_DGRAM),
     "bind": attempt(bind), "abstract": attempt(abstract), "signal": attempt(lambda: os.kill(int(sys.argv[5]), 0)), "pipe": os.read(3, 9).decode()}
os.write(4, json.dumps(r).encode())
"""


class Starter(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.d, True)
        self.exe = os.path.join(self.d, "browser")
        with open(self.exe, "w") as f:
            f.write(f"#!{os.path.realpath(sys.executable)} -I\n{PROBE}")
        os.chmod(self.exe, 0o755)

    def listen(self, name=None):
        s = socket.socket(socket.AF_UNIX if name else socket.AF_INET)
        self.addCleanup(s.close)
        s.bind("\0" + name if name else ("127.0.0.1", 0))
        s.listen()
        return s.getsockname()[1] if not name else name

    def start(self, at_most=None, **change):
        """Through the starter as the driver does it, with the pipes 3 and 4. Returns the probe's answer and the report."""
        guard, other, name = self.listen(), self.listen(), self.listen(f"splitweb-{os.path.basename(self.d)}-{at_most}")
        report = os.path.join(self.d, f"report-{at_most}")
        with patch.object(landlock, "AT_MOST", at_most):
            program, extra = landlock.command(self.exe, guard, report, ["HOME", "PATH"])
        self.assertEqual(program, landlock.STARTER)
        r, w = os.pipe(), os.pipe()
        os.write(r[1], b"hello")
        args = ["two words", str(guard), str(other), name, str(os.getpid())]
        pid = os.posix_spawn(program, [program, *args], {"HOME": "/h", "PATH": "/usr/bin:/bin", **extra, **change}, setsid=False, file_actions=[
            (os.POSIX_SPAWN_DUP2, r[0], 103), (os.POSIX_SPAWN_DUP2, w[1], 104), (os.POSIX_SPAWN_DUP2, 103, 3), (os.POSIX_SPAWN_DUP2, 104, 4)])
        for fd in (r[0], r[1], w[1]):
            os.close(fd)
        with os.fdopen(w[0], "rb") as f:
            got = json.loads(f.read())
        self.assertEqual(os.waitpid(pid, 0)[1], 0)
        self.assertEqual((got["pid"], got["args"], got["pipe"]), (pid, args, "hello"))
        self.assertLessEqual({"HOME", "PATH"}, set(got["env"]))
        self.assertLessEqual(set(got["env"]), {"HOME", "PATH", "LC_CTYPE"})     # Python itself adds the last one in the probe
        return got, landlock.describe(report)

    def results(self, got):
        return tuple(got[k] for k in ("guard", "other", "bind", "abstract", "signal", "udp"))

    @unittest.skipUnless(landlock.version() >= 6, "this kernel's Landlock is older")
    def test_all_rules(self):
        got, text = self.start()
        self.assertEqual(self.results(got), (0, errno.EACCES, errno.EACCES, errno.EPERM, errno.EPERM, 0))    # UDP is not covered
        self.assertIn(f"Landlock (version {landlock.version()}): TCP connections only to the network guard's port", text)
        self.assertIn("no abstract Unix sockets", text)

    @unittest.skipUnless(landlock.version() >= 4, "this kernel's Landlock is older")
    def test_network_rules_only(self):
        for old in (4, 5):
            got, text = self.start(old)
            self.assertEqual(self.results(got), (0, errno.EACCES, errno.EACCES, 0, 0, 0))
            self.assertNotIn("abstract", text)

    def test_older_or_none(self):
        for old, why in ((3, "version 3 has no network rules"), (0, "the kernel does not offer it")):
            got, text = self.start(old)
            self.assertEqual(self.results(got), (0,) * 6)
            self.assertIn("Landlock: not used", text)
            self.assertTrue(landlock.version() < 4 or why in text, text)

    def test_rules_that_fail(self):
        """Another value of the port than a port: the rules are refused by the kernel, the browser starts all the same."""
        guard = self.listen()
        spec = {"exe": self.exe, "port": 70000, "report": os.path.join(self.d, "r"), "at_most": None, "keep": ["HOME", "PATH"]}
        got, _ = self.start(SPLITWEB_START=json.dumps(spec))
        self.assertEqual(got["other"], 0)
        self.assertIn("Landlock: not used (", landlock.describe(spec["report"]))
        self.assertTrue(guard)

    def test_no_effect_is_not_reported_as_protection(self):
        code = ("import sys; sys.path.insert(0, sys.argv[1]); from browsing import landlock as l; real = l.call\n"
                "l.call = lambda n, *a: 0 if n == l.RESTRICT else real(n, *a)\n"
                "try: print(l.restrict(9, 6))\nexcept OSError as e: print(e)")
        if landlock.version() >= 6:
            r = subprocess.run([sys.executable, "-I", "-c", code, os.path.dirname(os.path.dirname(landlock.PROGRAM))], capture_output=True, text=True)
            self.assertIn("the rules have no effect", r.stdout)

    def test_no_signal_stays_ignored(self):
        """Python ignores SIGPIPE and SIGXFSZ for itself; the browser gets the ordinary behaviour."""
        report = os.path.join(self.d, "report")
        program, extra = landlock.command("/usr/bin/grep", self.listen(), report, ["PATH"])
        out = subprocess.run([program, "SigIgn", "/proc/self/status"], env={"PATH": "/usr/bin:/bin", **extra}, capture_output=True, text=True).stdout
        self.assertEqual(int(out.split()[1], 16) & (1 << signal.SIGPIPE - 1 | 1 << signal.SIGXFSZ - 1), 0, out)

    def test_starter_that_cannot_run(self):
        with patch.object(landlock, "STARTER", os.path.join(self.d, "none")):
            self.assertEqual(landlock.command("/x", 1, "r"), ("/x", {}))
        self.assertIn("not used", landlock.describe(os.path.join(self.d, "none")))


if __name__ == "__main__":
    unittest.main()
