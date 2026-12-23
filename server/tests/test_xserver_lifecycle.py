"""Lifecycle of the private X directories (browsing/xserver.py) and of the server (browse.py).

The unit tests use a temporary root and fake owner records; they never run bwrap or Xvfb.
The end-to-end tests at the bottom start browse.py with the headed backend and need
SPLITWEB_TEST_REAL_XVFB=1 (an operator decision): live Xvfb only through XServer.
Run from server/: python -m unittest tests.test_xserver_lifecycle -v
"""
import functools
import http.server
import json
import os
import shutil
import signal
import socket
import stat
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import uuid
from unittest import mock

from browsing import xserver
from browsing.xserver import DIR_PREFIX
from tests import BROWSE, browser_args
from tests.test_xserver import REAL_XVFB, host_x11, pid_gone, wait_for

HERE = os.path.dirname(os.path.abspath(__file__))
SERVER_DIR = os.path.dirname(HERE)
PROJ = os.path.dirname(SERVER_DIR)
PYTHON = sys.executable        # the venv's interpreter: not resolved, or its packages are lost


def own_start():
    return int(xserver._proc_start(os.getpid()))


def make_dir(root, name="a", owner=None, mode=0o700, files=("Xauthority", "sandbox.err"), sock=True,
             extra=None, raw_owner=None):
    """A private directory like XServer leaves one; owner is a dict, or None for no record."""
    d = os.path.join(root, DIR_PREFIX + name)
    os.mkdir(d, 0o700)
    os.mkdir(os.path.join(d, "x11"), 0o700)
    for f in files:
        with open(os.path.join(d, f), "wb") as fh:
            fh.write(b"x")
    if sock:
        s = socket.socket(socket.AF_UNIX)
        try:
            s.bind(os.path.join(d, "x11", "X1"))
        finally:
            s.close()
    if raw_owner is not None:
        with open(os.path.join(d, "owner"), "wb") as fh:
            fh.write(raw_owner)
    elif owner is not None:
        with open(os.path.join(d, "owner"), "w") as fh:
            json.dump(owner, fh)
    if extra:
        with open(os.path.join(d, extra), "wb") as fh:
            fh.write(b"?")
    os.chmod(d, mode)
    return d


def dead_owner():
    return {"uid": os.geteuid(), "pid": os.getpid(), "start": own_start() + 1,
            "boot_id": xserver._boot_id()}


class AbandonedTest(unittest.TestCase):
    def setUp(self):
        self.base = os.path.realpath(tempfile.mkdtemp(prefix="xs-l-"))
        self.addCleanup(shutil.rmtree, self.base, True)
        self.root = os.path.join(self.base, "root")
        os.mkdir(self.root)
        self.outside = os.path.join(self.base, "outside")
        os.mkdir(self.outside)
        with open(os.path.join(self.outside, "keep"), "w") as f:
            f.write("keep")

    def result(self):
        return {n: (r, why) for n, r, why in xserver.abandoned(self.root)}

    def assertOutsideIntact(self):
        self.assertEqual(os.listdir(self.outside), ["keep"])

    def test_owner_record_roundtrip(self):
        d = os.path.join(self.root, "d")
        os.mkdir(d, 0o700)
        xserver.write_owner(d)
        p = os.path.join(d, "owner")
        self.assertEqual(stat.S_IMODE(os.lstat(p).st_mode), 0o600)
        with open(p) as f:
            rec = json.load(f)
        self.assertEqual(rec, {"uid": os.geteuid(), "pid": os.getpid(), "start": own_start(),
                               "boot_id": xserver._boot_id()})
        with self.assertRaises(FileExistsError):
            xserver.write_owner(d)          # O_EXCL

    def test_dead_owner_removed_completely(self):
        make_dir(self.root, owner=dead_owner())
        self.assertEqual(self.result(), {DIR_PREFIX + "a": (True, "owner gone")})
        self.assertEqual(os.listdir(self.root), [])
        self.assertOutsideIntact()

    def test_dead_pid_removed(self):
        p = subprocess.Popen([PYTHON, "-c", "pass"])
        p.wait()
        rec = {"uid": os.geteuid(), "pid": p.pid, "start": 1, "boot_id": xserver._boot_id()}
        make_dir(self.root, owner=rec, sock=False, files=("Xauthority",))
        self.assertTrue(self.result()[DIR_PREFIX + "a"][0])
        self.assertEqual(os.listdir(self.root), [])

    def test_other_boot_removed_even_if_pid_matches(self):
        rec = {"uid": os.geteuid(), "pid": os.getpid(), "start": own_start(), "boot_id": "other-boot"}
        make_dir(self.root, owner=rec)
        self.assertTrue(self.result()[DIR_PREFIX + "a"][0])
        self.assertEqual(os.listdir(self.root), [])

    def test_live_owner_kept(self):
        rec = {"uid": os.geteuid(), "pid": os.getpid(), "start": own_start(),
               "boot_id": xserver._boot_id()}
        d = make_dir(self.root, owner=rec)
        r = self.result()[DIR_PREFIX + "a"]
        self.assertFalse(r[0])
        self.assertIn("running", r[1])
        self.assertTrue(os.path.exists(os.path.join(d, "owner")))

    def test_no_owner_record_kept(self):
        d = make_dir(self.root)
        r = self.result()[DIR_PREFIX + "a"]
        self.assertFalse(r[0])
        self.assertTrue(os.path.isdir(d))
        self.assertTrue(os.path.exists(os.path.join(d, "Xauthority")))

    def test_unparseable_owner_kept(self):
        for i, raw in enumerate((b"not json", b"[]", b'{"uid": 1}', b"\xff\xfe",
                                 json.dumps(dict(dead_owner(), pid=True)).encode(),
                                 json.dumps(dict(dead_owner(), extra=1)).encode(),
                                 json.dumps(dict(dead_owner(), start="5")).encode(),
                                 b"x" * 5000)):
            make_dir(self.root, name="p%d" % i, raw_owner=raw)
        res = self.result()
        self.assertEqual(len(res), 8)
        for name, (removed, why) in res.items():
            self.assertFalse(removed, name)
        self.assertEqual(len(os.listdir(self.root)), 8)

    def test_owner_of_another_user_kept(self):
        make_dir(self.root, owner=dict(dead_owner(), uid=os.geteuid() + 1))
        self.assertFalse(self.result()[DIR_PREFIX + "a"][0])

    def test_wrong_mode_kept(self):
        d = make_dir(self.root, owner=dead_owner(), mode=0o750)
        self.assertFalse(self.result()[DIR_PREFIX + "a"][0])
        self.assertTrue(os.path.isdir(d))

    def test_symlink_not_followed(self):
        target = os.path.join(self.outside, "target")
        os.mkdir(target, 0o700)
        with open(os.path.join(target, "owner"), "w") as f:
            json.dump(dead_owner(), f)
        os.symlink(target, os.path.join(self.root, DIR_PREFIX + "link"))
        r = self.result()[DIR_PREFIX + "link"]
        self.assertFalse(r[0])
        self.assertIn("symbolic link", r[1])
        self.assertTrue(os.path.exists(os.path.join(target, "owner")))
        self.assertEqual(sorted(os.listdir(self.outside)), ["keep", "target"])

    def test_owner_symlink_not_followed(self):
        d = make_dir(self.root)
        real = os.path.join(self.outside, "o")
        with open(real, "w") as f:
            json.dump(dead_owner(), f)
        os.symlink(real, os.path.join(d, "owner"))
        self.assertFalse(self.result()[DIR_PREFIX + "a"][0])
        self.assertTrue(os.path.exists(real))

    def test_inner_symlink_kept_and_nothing_deleted(self):
        d = make_dir(self.root, owner=dead_owner())
        os.unlink(os.path.join(d, "Xauthority"))
        os.symlink(os.path.join(self.outside, "keep"), os.path.join(d, "Xauthority"))
        self.assertFalse(self.result()[DIR_PREFIX + "a"][0])
        self.assertTrue(os.path.exists(os.path.join(d, "owner")))
        self.assertTrue(os.path.exists(os.path.join(d, "x11", "X1")))
        self.assertOutsideIntact()

    def test_x11_symlink_kept(self):
        d = make_dir(self.root, owner=dead_owner(), sock=False)
        os.rmdir(os.path.join(d, "x11"))
        os.symlink(self.outside, os.path.join(d, "x11"))
        self.assertFalse(self.result()[DIR_PREFIX + "a"][0])
        self.assertOutsideIntact()

    def test_extra_file_keeps_everything(self):
        d = make_dir(self.root, owner=dead_owner(), extra="surprise")
        r = self.result()[DIR_PREFIX + "a"]
        self.assertFalse(r[0])
        self.assertIn("unexpected", r[1])
        self.assertEqual(sorted(os.listdir(d)), ["Xauthority", "owner", "sandbox.err", "surprise", "x11"])
        self.assertTrue(os.path.exists(os.path.join(d, "x11", "X1")))

    def test_extra_in_x11_keeps_everything(self):
        d = make_dir(self.root, owner=dead_owner())
        with open(os.path.join(d, "x11", "other"), "w") as f:
            f.write("?")
        self.assertFalse(self.result()[DIR_PREFIX + "a"][0])
        self.assertTrue(os.path.exists(os.path.join(d, "owner")))

    def test_x11_entry_not_a_socket_kept(self):
        d = make_dir(self.root, owner=dead_owner(), sock=False)
        with open(os.path.join(d, "x11", "X1"), "w") as f:
            f.write("?")
        self.assertFalse(self.result()[DIR_PREFIX + "a"][0])

    def test_live_dir_of_this_process_kept(self):
        d = make_dir(self.root, owner=dead_owner())
        with xserver._live_lock:
            xserver._live_dirs.add(d)
        try:
            r = self.result()[DIR_PREFIX + "a"]
        finally:
            with xserver._live_lock:
                xserver._live_dirs.discard(d)
        self.assertFalse(r[0])
        self.assertIn("in use", r[1])
        self.assertTrue(os.path.isdir(d))

    def test_dir_named_by_live_sandbox_kept(self):
        d = make_dir(self.root, owner=dead_owner())
        with mock.patch.object(xserver, "_bwrap_dirs", return_value={d: [(4242, "bwrap ...")]}):
            r = self.result()[DIR_PREFIX + "a"]
        self.assertFalse(r[0])
        self.assertIn("4242", r[1])
        self.assertTrue(os.path.isdir(d))

    def test_other_names_and_files_ignored(self):
        os.mkdir(os.path.join(self.root, "other-dir"), 0o700)
        with open(os.path.join(self.root, "plain"), "w") as f:
            f.write("x")
        with open(os.path.join(self.root, DIR_PREFIX + "file"), "w") as f:
            f.write("x")
        res = self.result()
        self.assertEqual(list(res), [DIR_PREFIX + "file"])
        self.assertFalse(res[DIR_PREFIX + "file"][0])
        self.assertEqual(sorted(os.listdir(self.root)), ["other-dir", "plain", DIR_PREFIX + "file"])

    def test_mixed_batch(self):
        make_dir(self.root, name="dead", owner=dead_owner())
        make_dir(self.root, name="noowner")
        res = self.result()
        self.assertTrue(res[DIR_PREFIX + "dead"][0])
        self.assertFalse(res[DIR_PREFIX + "noowner"][0])
        self.assertEqual(os.listdir(self.root), [DIR_PREFIX + "noowner"])

    def test_missing_root(self):
        self.assertEqual(xserver.abandoned(os.path.join(self.base, "nope")), [])


# --- end to end with the headed backend: SPLITWEB_TEST_REAL_XVFB=1 (operator decision) ---

CGROUP = "/sys/fs/cgroup"


def cgroup_dir_of(pid):
    with open("/proc/%d/cgroup" % pid) as f:
        for line in f:
            if line.startswith("0::"):
                return CGROUP + line.strip().split("::", 1)[1]
    raise RuntimeError("no cgroup v2 entry")


def cgroup_procs(path):
    """Pids in a cgroup and every cgroup below it, [] when it no longer exists."""
    out = []
    for dp, _, fns in os.walk(path):
        if "cgroup.procs" in fns:
            try:
                with open(os.path.join(dp, "cgroup.procs")) as f:
                    out += [int(x) for x in f.read().split()]
            except OSError:
                pass
    return out


def comm(pid):
    try:
        with open("/proc/%d/comm" % pid) as f:
            return f.read().strip()
    except OSError:
        return "?"


def free_port():
    for port in (8094, 8095, 8096):
        with socket.socket() as s:
            s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)    # as the server does
            try:
                s.bind(("127.0.0.1", port))
            except OSError:
                continue
            return port
    raise RuntimeError("ports 8094-8096 are all busy")


class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *a):
        pass


@unittest.skipUnless(REAL_XVFB and shutil.which("Xvfb") and shutil.which("bwrap")
                     and shutil.which("systemd-run"),
                     "end-to-end headed tests need SPLITWEB_TEST_REAL_XVFB=1 (operator decision)")
class HeadedLifecycle(unittest.TestCase):
    """browse.py --browser headed in its own systemd scope, one session open, then ended."""

    BOUND_S = 20.0

    def setUp(self):
        self.x11_before = host_x11()
        self.runtime = os.path.realpath(tempfile.mkdtemp(prefix="xs-e-"))
        self.addCleanup(shutil.rmtree, self.runtime, True)
        web = http.server.ThreadingHTTPServer(
            ("127.0.0.1", 0), functools.partial(Quiet, directory=os.path.join(HERE, "pages")))
        threading.Thread(target=web.serve_forever, daemon=True).start()
        self.addCleanup(web.shutdown)
        self.wp = web.server_address[1]
        self.started = []           # pids this test started, for cleanup (never anything else)
        self.addCleanup(self.cleanup_started)
        self.scope = "splitweb-test-%s" % uuid.uuid4().hex[:8]
        self.out = []

    def cleanup_started(self):
        for pid in list(getattr(self, "procs", {})):    # leftovers this test saw in its own scope
            if pid in cgroup_procs(getattr(self, "cg", "/nonexistent")):
                try:
                    os.kill(pid, signal.SIGKILL)
                except OSError:
                    pass
        for p in self.started:
            if p.poll() is None:
                p.kill()
            try:
                p.wait(10)
            except subprocess.TimeoutExpired:
                pass

    def start_server(self):
        self.port = free_port()
        env = dict(os.environ, RUNTIME_DIRECTORY=self.runtime)
        argv = ["systemd-run", "--user", "--scope", "-q", "--collect", "--unit", self.scope,
                "-p", "MemoryMax=2G", "-p", "MemorySwapMax=0", PYTHON,
                BROWSE, "--plaintext", *browser_args("headed"),
                "--port", str(self.port), "--allow-test-origin", "127.0.0.1:%d" % self.wp]
        self.srv = subprocess.Popen(argv, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                    text=True)
        self.started.append(self.srv)
        threading.Thread(target=self.pump, daemon=True).start()
        self.assertTrue(wait_for(lambda: any("listening" in l for l in self.out)
                                 or self.srv.poll() is not None, 60)
                        and any("listening" in l for l in self.out),
                        "the server did not start: " + "".join(self.out)[-1500:])
        self.cg = cgroup_dir_of(self.srv.pid)

    def pump(self):
        for line in self.srv.stdout:
            self.out.append(line)

    def open_session(self):
        """A client that loads a page and stays connected (check.py ends with a long wait)."""
        self.client = subprocess.Popen(
            [PYTHON, os.path.join(PROJ, "tools", "synthetic", "check.py"), "--port", str(self.port),
             "go:http://127.0.0.1:%d/text.html" % self.wp, "wait:120"],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        self.started.append(self.client)
        self.assertTrue(wait_for(lambda: any("Chromium started" in l for l in self.out), 60),
                        "no session started: " + "".join(self.out)[-1500:])
        time.sleep(4)               # the page loads
        xdirs = [n for n in os.listdir(self.runtime) if n.startswith(DIR_PREFIX)]
        self.assertEqual(len(xdirs), 1, xdirs)
        self.xdir = os.path.join(self.runtime, xdirs[0])
        self.procs = {p: comm(p) for p in cgroup_procs(self.cg)}
        try:
            with open(os.path.join(self.cg, "memory.peak")) as f:
                print("\nscope memory.peak with one session open: %.0f MiB" % (int(f.read()) / 1048576))
        except OSError:
            pass
        names = sorted(self.procs.values())
        self.assertIn("Xvfb", names, names)
        self.assertTrue(any(n.startswith("chrom") for n in names), names)
        self.assertTrue(os.path.isfile(os.path.join(self.xdir, "owner")))

    def wait_empty(self, bound):
        t0 = time.monotonic()
        ok = wait_for(lambda: not cgroup_procs(self.cg), bound)
        return ok, time.monotonic() - t0

    def test_sigterm_is_an_orderly_shutdown(self):
        self.start_server()
        self.open_session()
        pid = self.srv.pid
        t0 = time.monotonic()
        os.kill(pid, signal.SIGTERM)
        try:
            self.srv.wait(self.BOUND_S)
        except subprocess.TimeoutExpired:
            self.fail("the server did not exit within %d s" % self.BOUND_S)
        exit_s = time.monotonic() - t0
        ok, gone_s = self.wait_empty(self.BOUND_S)
        left = {p: comm(p) for p in cgroup_procs(self.cg)}
        print("\nSIGTERM: server exit %.1f s, cgroup empty after %.1f s, survivors %s; processes had: %s"
              % (exit_s, gone_s, left, sorted(self.procs.values())))
        time.sleep(0.2)
        log = "".join(self.out)
        self.assertTrue(ok, "processes left in the scope: %s" % left)
        self.assertIn("Chromium closed", log)
        self.assertNotIn("processes still alive", log)
        self.assertEqual([n for n in os.listdir(self.runtime) if n.startswith(DIR_PREFIX)], [],
                         "the private directory was removed")
        self.assertEqual(host_x11(), self.x11_before)
        self.assertTrue(all(pid_gone(p) for p in self.procs))

    def test_sigkill_leaves_a_directory_that_the_next_start_removes(self):
        self.start_server()
        self.open_session()
        os.kill(self.srv.pid, signal.SIGKILL)
        self.srv.wait(10)
        t0 = time.monotonic()
        ok, gone_s = self.wait_empty(self.BOUND_S)
        left = {p: comm(p) for p in cgroup_procs(self.cg)}
        print("\nSIGKILL: cgroup empty=%s after %.1f s; survivors %s; processes had: %s"
              % (ok, gone_s, left, sorted(self.procs.values())))
        survivors = sorted(left)
        try:
            self.assertTrue(ok, "processes survived the server: %s" % left)
        finally:
            for p in survivors:     # only pids this test saw in its own scope
                if p in self.procs:
                    try:
                        os.kill(p, signal.SIGKILL)
                    except OSError:
                        pass
        remaining = [n for n in os.listdir(self.runtime) if n.startswith(DIR_PREFIX)]
        self.assertEqual(len(remaining), 1, "the private directory stays after SIGKILL")
        found = xserver.abandoned(self.runtime)
        self.assertEqual(found, [(remaining[0], True, "owner gone")], found)
        self.assertEqual(os.listdir(self.runtime), [])
        self.assertEqual(host_x11(), self.x11_before)

    def test_startup_reports_and_removes_abandoned(self):
        make_dir(self.runtime, name="old", owner=dead_owner())
        make_dir(self.runtime, name="unsure")
        self.start_server()
        time.sleep(0.5)
        log = "".join(self.out)
        self.assertIn("removed an abandoned private X directory (%sold)" % DIR_PREFIX, log)
        self.assertIn("%sunsure not removed" % DIR_PREFIX, log)
        self.assertEqual(sorted(os.listdir(self.runtime)), [DIR_PREFIX + "unsure"])
        os.kill(self.srv.pid, signal.SIGTERM)
        self.srv.wait(self.BOUND_S)


if __name__ == "__main__":
    unittest.main()
