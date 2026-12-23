"""Tests of the private X server (browsing/xserver.py, D-204 follow-up).

The default tests never run bwrap, Xvfb or any X client: they use fake executables written
into a private temporary directory (a fake "bwrap" that speaks the --info-fd protocol and
listens on the bound socket path) and pure-function checks. The real-binary tests at the
end are skipped unless SPLITWEB_TEST_REAL_XVFB=1.
Run from server/: python -m unittest tests.test_xserver -v
"""
import json
import os
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import textwrap
import time
import unittest
from unittest import mock

from browsing import xserver
from browsing.xserver import XServer, XServerError
from tests import ENV

REAL_XVFB = ENV.get("SPLITWEB_TEST_REAL_XVFB") == "1"
HOST_X11 = "/tmp/.X11-unix"
PYTHON = os.path.realpath(sys.executable)
SERVER_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def pid_gone(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return True
    except PermissionError:
        return False
    try:  # a zombie still answers kill(0)
        with open("/proc/%d/stat" % pid) as f:
            return f.read().rsplit(")", 1)[1].split()[0] == "Z"
    except OSError:
        return True


def wait_for(cond, seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if cond():
            return True
        time.sleep(0.05)
    return cond()


SO_ACCEPTCON, SS_CONNECTED = 0x10000, "03"


def xvfb_sockets(xs):
    """Socket inodes held by the Xvfb of this test's sandbox (a descendant of its bwrap)."""
    kids = {}
    for d in os.listdir("/proc"):
        if d.isdigit():
            try:
                with open(f"/proc/{d}/stat") as f:
                    kids.setdefault(int(f.read().rsplit(")", 1)[1].split()[1]), []).append(int(d))
            except (OSError, IndexError, ValueError):
                pass
    inos, todo = set(), [xs.pid]
    while todo:
        p = todo.pop()
        todo += kids.get(p, [])
        try:
            if os.readlink(f"/proc/{p}/exe") != "/usr/bin/Xvfb":
                continue
            for n in os.listdir(f"/proc/{p}/fd"):
                t = os.readlink(f"/proc/{p}/fd/{n}")
                if t.startswith("socket:["):
                    inos.add(int(t[8:-1]))
        except OSError:
            pass
    return inos


def host_x11(own=frozenset(), connections=True):
    """The host's X11 state, read only (the tests never write there): the socket directory's
    listing, the lock files' names and the X11 lines of /proc/net/unix. `own`: socket inodes of
    this test's Xvfb. An entry named /tmp/.X11-unix/X1 that is one of them, connected and not
    accepting, is the server end of the test's own connection (created in the connecting
    process's namespace with the listener's name) and is left out; nothing else is.
    connections=False: listening sockets only. Every X connection on this computer is a line too: a window
    that opens on the desktop, or the headed browser of another test, changes them at any moment."""
    try:
        listing = sorted(os.listdir(HOST_X11))
    except OSError:
        listing = None
    locks = sorted(n for n in os.listdir("/tmp") if n.startswith(".X") and n.endswith("-lock"))
    lines = []
    with open("/proc/net/unix") as f:
        for l in list(f)[1:]:
            r = l.split()
            if len(r) < 8 or "X11-unix" not in r[7]:
                continue
            if (r[7] == "/tmp/.X11-unix/X1" and int(r[6]) in own and r[5] == SS_CONNECTED
                    and not int(r[3], 16) & SO_ACCEPTCON):
                continue
            if connections or int(r[3], 16) & SO_ACCEPTCON:
                lines.append(r[7])
    return listing, locks, sorted(lines)


class RootCase(unittest.TestCase):
    """A private temporary root for the X directories and one for the fake executables. The fakes
    connect to no X server, so only the host's files and listening sockets are compared for them. The tests
    of a real one also compare the connections, and need a computer where nothing else opens any."""
    CONNECTIONS = False

    def setUp(self):
        self.x11_before = host_x11(connections=self.CONNECTIONS)
        self.root = os.path.realpath(tempfile.mkdtemp(prefix="xs-r-"))
        self.fakedir = os.path.realpath(tempfile.mkdtemp(prefix="xs-f-"))
        self.addCleanup(shutil.rmtree, self.root, True)
        self.addCleanup(shutil.rmtree, self.fakedir, True)
        self.addCleanup(self.check_host_x11)

    def check_host_x11(self):
        self.assertEqual(host_x11(connections=self.CONNECTIONS), self.x11_before, "the host's X11 directory is untouched")


class PureTest(unittest.TestCase):
    def test_record_bytes(self):
        cookie = bytes(range(16))
        expected = (b"\xff\xff"            # family wild
                    b"\x00\x00"            # address length 0
                    b"\x00\x00"            # display number length 0
                    b"\x00\x12MIT-MAGIC-COOKIE-1"
                    b"\x00\x10" + cookie)
        self.assertEqual(xserver.xau_record(cookie), expected)
        self.assertEqual(len(expected), 2 + 2 + 2 + 2 + 18 + 2 + 16)

    def test_runtime_root(self):
        keys = ("RUNTIME_DIRECTORY", "XDG_RUNTIME_DIR")
        with mock.patch.dict(os.environ):
            for k in keys:
                os.environ.pop(k, None)
            os.environ["RUNTIME_DIRECTORY"] = "/run/a:/run/b"
            self.assertEqual(xserver.runtime_root(), "/run/a")
            del os.environ["RUNTIME_DIRECTORY"]
            os.environ["XDG_RUNTIME_DIR"] = "/run/user/x"
            self.assertEqual(xserver.runtime_root(), "/run/user/x")
            del os.environ["XDG_RUNTIME_DIR"]
            self.assertEqual(xserver.runtime_root(), tempfile.gettempdir())

    def test_parse_info(self):
        self.assertEqual(xserver.parse_info(b'{\n    "child-pid": 4242\n}\n'), 4242)
        for bad in (b"", b"{garbage", b"[]", b"{}", b'{"child-pid": 1}', b'{"child-pid": true}',
                    b'{"child-pid": "7"}', b'{"child-pid": 0}', b"\xff\xfe"):
            with self.assertRaises(ValueError, msg=bad):
                xserver.parse_info(bad)


class BwrapArgvTest(RootCase):
    def argv(self, host_root=None):
        if host_root is None:
            host_root = os.path.join(self.fakedir, "hostroot")
            os.makedirs(os.path.join(host_root, "usr", "bin"))
            os.symlink("usr/bin", os.path.join(host_root, "bin"))        # merged-usr link
            os.symlink("usr/sbin", os.path.join(host_root, "sbin"))
            os.mkdir(os.path.join(host_root, "lib32"))                   # a real directory
            os.symlink("usr/lib", os.path.join(host_root, "lib"))
        inner = xserver.guard_argv("1:2", xserver.xvfb_argv("/usr/bin/Xvfb", 1280, 1024))
        return xserver.bwrap_argv(inner, "/usr/bin/bwrap", "/p/splitweb-x-abc", 7, host_root), inner

    def pairs(self, argv, flag):
        return [tuple(argv[i + 1:i + 1 + n]) for i, a in enumerate(argv)
                for f, n in ((flag, 2),) if a == f]

    def test_required_flags(self):
        argv, inner = self.argv()
        for f in ("--die-with-parent", "--new-session", "--unshare-user", "--unshare-pid",
                  "--unshare-net", "--unshare-uts", "--unshare-ipc", "--unshare-cgroup-try",
                  "--clearenv"):
            self.assertIn(f, argv)
        self.assertEqual(argv[0], "/usr/bin/bwrap")
        self.assertEqual(argv[argv.index("--info-fd") + 1], "7")
        self.assertIn(("/tmp",), [tuple(argv[i + 1:i + 2]) for i, a in enumerate(argv) if a == "--tmpfs"])
        self.assertIn(("PATH", "/usr/bin:/bin"), self.pairs(argv, "--setenv"))
        self.assertEqual(argv[argv.index("--chdir") + 1], "/")
        self.assertEqual(argv[-len(inner):], inner)

    def test_filesystem_view(self):
        argv, _ = self.argv()
        ro = self.pairs(argv, "--ro-bind")
        self.assertEqual(ro[0], ("/usr", "/usr"), "/usr first: later mounts may sit on it")
        self.assertIn(("/lib32", "/lib32"), ro)
        self.assertEqual(self.pairs(argv, "--symlink"),
                         [("usr/bin", "/bin"), ("usr/sbin", "/sbin"), ("usr/lib", "/lib")])
        self.assertNotIn(("/lib64", "/lib64"), ro, "absent entries are skipped")
        self.assertEqual([p[0] for p in self.pairs(argv, "--ro-bind-try")],
                         ["/etc/ld.so.cache", "/etc/ld.so.conf", "/etc/ld.so.conf.d", "/etc/X11/xkb"])
        # The private directory and nothing else of the host is writable or secret-bearing.
        self.assertEqual(self.pairs(argv, "--bind"), [("/p/splitweb-x-abc/x11", "/tmp/.X11-unix")])
        self.assertIn(("/p/splitweb-x-abc/Xauthority", "/tmp/splitweb-auth"), ro)
        self.assertLess(argv.index("--tmpfs"), argv.index("/tmp/.X11-unix"))
        self.assertLess(argv.index("--tmpfs"), argv.index("--bind"))
        sources = [s for flag in ("--bind", "--ro-bind", "--bind-try", "--ro-bind-try")
                   for s, _ in self.pairs(argv, flag)]
        for s in sources:
            self.assertNotIn(s, ("/", "/tmp", "/run", "/home", "/var", "/sys", "/mnt", "/media",
                                 "/opt", "/srv", "/root", "/snap", "/etc"))

    def test_forbidden(self):
        argv, _ = self.argv()
        for bad in ("--share-ipc", "--unshare-all", "-displayfd", "-nolock", ":0", "--share-net"):
            self.assertNotIn(bad, argv)
        self.assertNotIn("--dev-bind", argv)

    def test_inner_command(self):
        argv, inner = self.argv()
        self.assertEqual(inner[:3], ["/bin/sh", "-c", xserver.GUARD_SCRIPT])
        self.assertEqual(inner[3:5], ["splitweb-guard", "1:2"])
        self.assertEqual(inner[5:], ["/usr/bin/Xvfb", ":1", "-auth", "/tmp/splitweb-auth",
                                     "-nolisten", "tcp", "-nolisten", "local", "-terminate", "-tst",
                                     "-extension", "MIT-SHM", "-screen", "0", "1280x1024x24"])
        # Paths reach the script as parameters, never by interpolation.
        for s in ("/p/splitweb-x-abc", "/usr/bin/Xvfb", "1:2"):
            self.assertNotIn(s, xserver.GUARD_SCRIPT)
        self.assertIn("exit 97", xserver.GUARD_SCRIPT)
        self.assertIn("exec ", xserver.GUARD_SCRIPT)

    def test_real_host_layout_resolves(self):
        """On this host the symlink-or-directory decision works (no process is run)."""
        argv, _ = self.argv(host_root="/")
        self.assertEqual(argv[argv.index("--ro-bind") + 1], "/usr")
        for name in xserver.SYSTEM_LINKS:
            p = "/" + name
            if os.path.islink(p):
                self.assertIn((os.readlink(p), p), self.pairs(argv, "--symlink"))
            elif os.path.isdir(p):
                self.assertIn((p, p), self.pairs(argv, "--ro-bind"))
            else:
                self.assertNotIn(p, argv)


class GuardScriptTest(RootCase):
    """The guard's logic, with its three fixed paths pointed at private fixtures. The host's
    /tmp/.X11-unix and /proc/net/unix are not read; only sh, stat and ls run."""

    def run_guard(self, devino=None, entries=(), unix_lines=("Num RefCount Protocol Flags Type St Inode Path",)):
        sock = os.path.join(self.fakedir, "x11")
        os.makedirs(sock, exist_ok=True)
        for e in entries:
            open(os.path.join(sock, e), "w").close()
        unix = os.path.join(self.fakedir, "unix")
        with open(unix, "w") as f:
            f.write("\n".join(unix_lines) + "\n")
        script = (xserver.GUARD_SCRIPT.replace("/proc/net/unix", unix)
                  .replace("/tmp/.X11-unix", sock))
        st = os.stat(sock)
        want = devino or "%d:%d" % (st.st_dev, st.st_ino)
        ok = os.path.join(self.fakedir, "ok")
        with open(ok, "w") as f:
            f.write("#!/bin/sh\necho started \"$@\"\n")
        os.chmod(ok, 0o755)
        return subprocess.run(["/bin/sh", "-c", script, "splitweb-guard", want, ok, ":1", "-x"],
                              capture_output=True, text=True, env={"PATH": "/usr/bin:/bin"}, timeout=20)

    def test_passes(self):
        r = self.run_guard()
        self.assertEqual((r.returncode, r.stdout.strip()), (0, "started :1 -x"), r.stderr)

    def test_wrong_directory(self):
        r = self.run_guard(devino="1:1")
        self.assertEqual(r.returncode, 97)
        self.assertIn("not the private directory", r.stderr)

    def test_not_empty(self):
        r = self.run_guard(entries=("X0",))
        self.assertEqual(r.returncode, 97)
        self.assertIn("not empty", r.stderr)

    def test_host_socket_visible(self):
        sock = os.path.join(self.fakedir, "x11")
        r = self.run_guard(unix_lines=("Num ... Path", "0000: 2 0 0 1 1 1 @%s/X0" % sock))
        self.assertEqual(r.returncode, 97)
        self.assertIn("network namespace", r.stderr)


FAKE_BWRAP = r'''#!%(interp)s
import json, os, socket, sys, time
a = sys.argv[1:]
with open(%(log)r, "w") as f:
    json.dump(a, f)
fd = int(a[a.index("--info-fd") + 1])
src = [a[i + 1] for i, x in enumerate(a) if x == "--bind" and a[i + 2] == "/tmp/.X11-unix"][0]
mode = %(mode)r
if mode == "exit97_early":
    sys.stderr.write("guard: refused early\n")
    sys.exit(97)
child = None
if mode != "silent":
    if mode != "garbage":
        child = os.fork()               # like bwrap: the namespace's init is its child
        if child == 0:
            time.sleep(60)
            os._exit(0)
    os.write(fd, b"{garbage" if mode == "garbage" else json.dumps({"child-pid": child}).encode())
    os.close(fd)
if mode == "exit97":
    sys.stderr.write("guard: /tmp/.X11-unix is not empty\n")
    os.kill(child, 9)
    os.waitpid(child, 0)
    sys.exit(97)
if mode == "regular":
    open(src + "/X1", "w").close()
elif mode == "ok":
    s = socket.socket(socket.AF_UNIX)
    s.bind(src + "/X1")
    s.listen(1)
if child:
    os.waitpid(child, 0)                # like bwrap: ends with its child
    sys.exit(0)
time.sleep(60)
'''


class FakeSandbox(RootCase):
    """A fake bwrap, run through a symlink named bwrap so its command line looks like bwrap's."""

    def setUp(self):
        super().setUp()
        os.mkdir(os.path.join(self.fakedir, "py"))
        self.interp = os.path.join(self.fakedir, "py", "bwrap")
        os.symlink(PYTHON, self.interp)
        self.xvfb = os.path.join(self.fakedir, "Xvfb")
        with open(self.xvfb, "w") as f:
            f.write("#!/bin/sh\nexit 1\n")
        os.chmod(self.xvfb, 0o755)
        self.log = os.path.join(self.fakedir, "argv.json")

    def fake(self, mode):
        path = os.path.join(self.fakedir, "fakebwrap-" + mode)
        with open(path, "w") as f:
            f.write(FAKE_BWRAP % {"interp": self.interp, "log": self.log, "mode": mode})
        os.chmod(path, 0o755)
        return path

    def server(self, mode, **kw):
        kw.setdefault("deadline_s", 60.0)       # reached only by a fault, however busy the computer
        return XServer(1280, 1024, xvfb=self.xvfb, bwrap=self.fake(mode), root=self.root, **kw)

    def failing(self, mode, reason, deadline_s=60.0):
        xs = self.server(mode, deadline_s=deadline_s)
        with self.assertRaises(XServerError) as cm:
            xs.start()
        self.assertIn(reason, str(cm.exception))
        self.assertEqual(os.listdir(self.root), [], "nothing left behind")
        self.assertIsNone(xs.dir)
        self.assertEqual(xs.stop(), [], "stop after a failure is idempotent")
        self.assertEqual(xserver.orphans(self.root), [], "the fake is gone and reaped")
        return xs

    def test_success(self):
        xs = self.server("ok").start()
        self.addCleanup(xs.stop)
        d = xs.dir
        self.assertTrue(os.path.dirname(d) == self.root and os.path.basename(d).startswith("splitweb-x-"))
        env = xs.env()
        self.assertEqual(env, {"DISPLAY": os.path.join(d, "x11", "X1"),
                               "XAUTHORITY": os.path.join(d, "Xauthority")})
        self.assertNotIn(":", env["DISPLAY"])
        self.assertLess(len(env["DISPLAY"].encode()), 108)
        self.assertEqual(os.stat(d).st_mode & 0o777, 0o700)
        self.assertEqual(os.stat(os.path.join(d, "x11")).st_mode & 0o777, 0o700)
        self.assertEqual(os.stat(d).st_uid, os.geteuid())
        self.assertEqual(os.stat(xs.xauthority).st_mode & 0o777, 0o600)
        with open(xs.xauthority, "rb") as f:
            rec = f.read()
        self.assertEqual(len(rec), 2 + 2 + 2 + 2 + 18 + 2 + 16)
        self.assertEqual(rec, xserver.xau_record(rec[-16:]))
        self.assertEqual(rec.count(rec[-16:]), 1)
        self.assertTrue(xs.alive())
        # Exactly the argv the pure builder makes, with the host-side device and inode.
        with open(self.log) as f:
            argv = json.load(f)
        st = os.stat(os.path.join(d, "x11"))
        inner = xserver.guard_argv("%d:%d" % (st.st_dev, st.st_ino),
                                   xserver.xvfb_argv(os.path.realpath(self.xvfb), 1280, 1024))
        wfd = int(argv[argv.index("--info-fd") + 1])
        self.assertEqual(argv, xserver.bwrap_argv(inner, "", d, wfd)[1:])
        self.assertIn("1280x1024x24", argv)
        pid = xs.pid
        self.assertEqual(xs.stop(), [])
        self.assertTrue(pid_gone(pid))
        self.assertFalse(xs.alive())
        self.assertFalse(os.path.exists(d))
        self.assertEqual(os.listdir(self.root), [])
        self.assertEqual(xs.stop(), [], "idempotent")
        self.assertEqual(sorted(os.listdir(self.fakedir)),
                         sorted(["py", "Xvfb", "argv.json", "fakebwrap-ok"]), "nothing else was created")

    def never_listens(self, mode):
        """The deadline ends 0.3 s after the sandbox reported, however long its start took."""
        real = XServer._wait_socket

        def wait(xs, sock, t0):
            if mode == "regular":           # the case is a file that is there, not one that comes too late
                self.assertTrue(wait_for(lambda: os.path.exists(sock), 30))
            xs.deadline_s = time.monotonic() - t0 + 0.3
            return real(xs, sock, t0)
        with mock.patch.object(XServer, "_wait_socket", wait):
            self.failing(mode, "did not listen within the deadline")

    def test_timeouts_and_failures(self):
        self.failing("silent", "did not report within the deadline", deadline_s=0.5)
        self.never_listens("nosocket")

    def test_garbage_report(self):
        self.failing("garbage", "invalid sandbox report")

    def test_guard_refusal(self):
        self.failing("exit97", "guard refused to start Xvfb: guard: /tmp/.X11-unix is not empty")
        self.failing("exit97_early", "guard refused to start Xvfb: guard: refused early")

    def test_guard_refusal_while_identified(self):
        """D-226: the guard refuses and bwrap reaps it between the pidfd and the identity check
        (made certain by a delay after pidfd_open): still refused, with the guard's own reason."""
        real = os.pidfd_open

        def slow(pid, *a):
            fd = real(pid, *a)
            time.sleep(0.3)
            return fd
        with mock.patch.object(xserver.os, "pidfd_open", slow):
            self.failing("exit97", "guard refused to start Xvfb: guard: /tmp/.X11-unix is not empty")

    def test_identity_changed_while_identified(self):
        """D-226: a sandbox still running whose init is not the process first seen (its start time
        differs at the second reading) is refused as before: fail closed, nothing left behind."""
        real, seen = xserver._proc_start, []

        def start(pid):
            v = real(pid)
            seen.append(pid)
            return v + "0" if v is not None and len(seen) == 2 else v    # the second reading only
        with mock.patch.object(xserver, "_proc_start", start):
            self.failing("ok", "the sandbox's init changed while it was being identified")

    def test_regular_file_is_not_a_socket(self):
        self.never_listens("regular")

    def test_stop_signals_the_init_by_pidfd(self):
        """stop() kills the sandbox's init through the pidfd taken when it was identified as
        bwrap's child, never by a bare pid; bwrap then ends with it."""
        xs = self.server("ok").start()
        child, bwrap = xs._child[0], xs.pid
        self.assertNotEqual(child, bwrap)
        sent, kills = [], []
        real = signal.pidfd_send_signal
        with mock.patch("signal.pidfd_send_signal", lambda fd, s: (sent.append(s), real(fd, s))[1]), \
                mock.patch("os.kill", lambda p, s: kills.append((p, s))):
            self.assertEqual(xs.stop(), [])
        self.assertEqual(sent, [signal.SIGKILL])
        self.assertEqual(kills, [])
        self.assertTrue(pid_gone(child) and pid_gone(bwrap))
        self.assertIsNone(xs._pidfd)

    def test_exited_init_is_not_signalled_by_pid(self):
        """The init has exited (its pid could be reused): nothing is signalled by pid."""
        xs = self.server("ok").start()
        child = xs._child[0]
        signal.pidfd_send_signal(xs._pidfd, signal.SIGKILL)   # through our own pidfd
        self.assertTrue(wait_for(lambda: xs._proc.poll() is not None, 30))
        kills = []
        with mock.patch("os.kill", lambda p, s: kills.append((p, s))):
            self.assertEqual(xs.stop(timeout=0.3), [])
        self.assertEqual(kills, [])
        self.assertTrue(pid_gone(child))

    def test_unusable_socket_paths(self):
        for root in (os.path.join(self.root, "a:b"), os.path.join(self.root, "x" * 100)):
            os.mkdir(root)
            xs = XServer(640, 480, xvfb=self.xvfb, bwrap=self.fake("ok"), root=root)
            with self.assertRaises(XServerError) as cm:
                xs.start()
            self.assertIn("socket path is unusable", str(cm.exception))
            self.assertEqual(os.listdir(root), [])

    def test_missing_binaries(self):
        with self.assertRaises(XServerError) as cm:
            XServer(640, 480, xvfb=self.xvfb, bwrap=os.path.join(self.fakedir, "nope"),
                    root=self.root).start()
        self.assertIn("package bubblewrap", str(cm.exception))
        with self.assertRaises(XServerError) as cm:
            XServer(640, 480, xvfb=os.path.join(self.fakedir, "nope"), bwrap=self.fake("ok"),
                    root=self.root).start()
        self.assertIn("package xvfb", str(cm.exception))
        empty = os.path.join(self.fakedir, "empty")
        os.mkdir(empty)
        with mock.patch.dict(os.environ, {"PATH": empty}):
            with self.assertRaises(XServerError) as cm:
                XServer(640, 480, root=self.root).start()
        self.assertIn("package bubblewrap", str(cm.exception))
        self.assertEqual(os.listdir(self.root), [], "nothing created")

    def test_orphans(self):
        own = self.server("ok").start()
        self.addCleanup(own.stop)
        stray = os.path.join(self.root, "splitweb-x-stray0000", "x11")
        proc = subprocess.Popen([self.interp, "-c", "import time; time.sleep(60)", stray])
        self.addCleanup(lambda: (proc.kill(), proc.wait()) if proc.poll() is None else None)
        found = wait_for(lambda: [p for p, _ in xserver.orphans(self.root)] == [proc.pid], 30)
        self.assertTrue(found, xserver.orphans(self.root))
        self.assertIn(stray, xserver.orphans(self.root)[0][1])
        self.assertEqual(xserver.orphans(os.path.join(self.root, "other")), [])
        self.assertTrue(own.alive(), "reporting does not kill")
        proc.kill()                      # by pid; our own child
        proc.wait()
        self.assertEqual(xserver.orphans(self.root), [], "own live servers are not orphans")
        own.stop()
        self.assertEqual(xserver.orphans(self.root), [])


# --- Real binaries: only with SPLITWEB_TEST_REAL_XVFB=1 (an operator decision) ---

def x11_setup(path, cookie=None):
    """Send an X11 connection setup request on a socket path; return (first reply byte, socket)."""
    s = socket.socket(socket.AF_UNIX)
    s.settimeout(5)
    s.connect(path)
    name = xserver.AUTH_NAME if cookie is not None else b""
    data = cookie or b""
    pad = lambda b: b + b"\0" * (-len(b) % 4)
    req = (b"l\0" + (11).to_bytes(2, "little") + (0).to_bytes(2, "little")
           + len(name).to_bytes(2, "little") + len(data).to_bytes(2, "little") + b"\0\0"
           + pad(name) + pad(data))
    s.sendall(req)
    first = s.recv(1)
    return (first[0] if first else None), s


def cookie_of(xs):
    with open(xs.xauthority, "rb") as f:
        return f.read()[-xserver.COOKIE_BYTES:]


@unittest.skipUnless(REAL_XVFB and shutil.which("Xvfb") and shutil.which("bwrap"),
                     "real bwrap and Xvfb tests need SPLITWEB_TEST_REAL_XVFB=1 (operator decision)")
class RealSandbox(RootCase):
    CONNECTIONS = True

    def start(self, w=640, h=480):
        xs = XServer(w, h, root=self.root).start()
        self.addCleanup(xs.stop)
        return xs

    def test_private_and_authenticated(self):
        xs = self.start()
        sock = xs.env()["DISPLAY"]
        self.assertEqual(sock, os.path.join(xs.dir, "x11", "X1"))
        self.assertTrue(xs.alive())
        ok, good = x11_setup(sock, cookie_of(xs))  # keeps -terminate from firing
        self.addCleanup(good.close)
        self.assertEqual(ok, 1, "the cookie is accepted")
        bad, s = x11_setup(sock)
        s.close()
        self.assertEqual(bad, 0, "no authorization is refused")
        wrong, s = x11_setup(sock, bytes(16))
        s.close()
        self.assertEqual(wrong, 0, "a wrong cookie is refused")
        self.assertEqual(host_x11(xvfb_sockets(xs)), self.x11_before)
        good.close()                        # the server end of that connection leaves the table
        self.assertTrue(wait_for(lambda: host_x11() == self.x11_before, 3), host_x11())
        pid = xs.pid
        self.assertEqual(xs.stop(), [])
        self.assertTrue(pid_gone(pid))
        self.assertEqual(os.listdir(self.root), [])

    def test_terminate_when_last_client_leaves(self):
        xs = self.start()
        ok, s = x11_setup(xs.env()["DISPLAY"], cookie_of(xs))
        self.assertEqual(ok, 1)
        time.sleep(0.3)
        s.close()
        self.assertTrue(wait_for(lambda: not xs.alive(), 3), "Xvfb exits by itself")
        self.assertEqual(xs.stop(), [])

    def test_two_servers_are_separate(self):
        a = self.start()
        b = self.start()
        self.assertNotEqual(a.dir, b.dir)
        ca, cb = cookie_of(a), cookie_of(b)
        self.assertNotEqual(ca, cb)
        ok, s1 = x11_setup(a.env()["DISPLAY"], ca)
        self.addCleanup(s1.close)
        self.assertEqual(ok, 1)
        bad, s2 = x11_setup(b.env()["DISPLAY"], ca)
        s2.close()
        self.assertEqual(bad, 0, "one server's cookie is refused by the other")
        self.assertEqual(xserver.orphans(self.root), [], "own servers are not orphans")


if __name__ == "__main__":
    unittest.main()
