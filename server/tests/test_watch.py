"""The watch over a running browser (D-250, D-260): administrative policies and child processes."""
import os
import resource
import select
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from types import SimpleNamespace
from unittest.mock import patch

from browsing import watch
from swcore.session import Closed
from tests import BROWSER  # noqa: F401 (the package chooses the browser, also when this file runs by itself)

SLEEP = "import time; time.sleep(60)"


def wait_for(what, seconds=5.0):
    end = time.monotonic() + seconds
    while not what() and time.monotonic() < end:
        time.sleep(0.005)
    return what()


class Directories(unittest.TestCase):
    """A stand-in for /etc: nothing of the policy directory exists at first."""

    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.top = os.path.join(self.tmp, "opt", "chrome", "policies")

    def make(self, *parts):
        os.makedirs(os.path.join(self.top, *parts), exist_ok=True)
        return os.path.join(self.top, *parts)

    def put(self, *parts):
        self.make(*parts[:-1])
        with open(os.path.join(self.top, *parts), "w") as f:
            f.write("{}")


class PolicyFiles(Directories):
    def found(self):
        return watch.policy_files([os.path.join(self.tmp, "other"), self.top])

    def test_none(self):
        self.assertIsNone(self.found())
        for p in watch.PARTS:
            self.make(p, "a subdirectory")
        self.assertIsNone(self.found())

    def test_each_place(self):
        for p in ((*("managed",), "x.json"), ("recommended", "x.json"), ("enrollment", "CloudManagementEnrollmentToken"),
                  ("managed", ".hidden"), ("a file of the directory itself",)):
            with self.subTest(p):
                self.put(*p)
                self.assertEqual(self.found(), self.top)
                os.unlink(os.path.join(self.top, *p))
                self.assertIsNone(self.found())

    def test_links(self):
        real = os.path.join(self.tmp, "elsewhere")
        os.mkdir(real)
        os.makedirs(self.top)
        os.symlink(real, os.path.join(self.top, "managed"))
        self.assertIsNone(self.found())
        open(os.path.join(real, "x.json"), "w").close()
        self.assertEqual(self.found(), self.top)
        shutil.rmtree(real)                 # the link leads nowhere: what an administrator meant is unknown
        self.assertEqual(self.found(), self.top)

    @unittest.skipIf(os.geteuid() == 0, "root reads everything")
    def test_unreadable(self):
        d = self.make("managed")
        os.chmod(d, 0)
        self.addCleanup(os.chmod, d, 0o700)
        self.assertEqual(self.found(), self.top)


class Notification(Directories):
    def setUp(self):
        super().setUp()
        self.n = watch.Notify([self.top])
        self.addCleanup(self.n.close)

    def test_nothing_of_interest(self):
        open(os.path.join(self.tmp, "x"), "w").close()
        self.make("managed", "sub")
        self.assertFalse(self.n.read())
        self.assertFalse(self.n.read())

    def test_gone_again(self):
        self.make("managed")
        self.assertFalse(self.n.read())     # the directories are new: watched from here on
        self.put("managed", "x.json")
        os.unlink(os.path.join(self.top, "managed", "x.json"))
        self.assertTrue(self.n.read())
        self.assertFalse(self.n.read())

    def test_moved_in(self):
        self.make("managed")
        self.n.read()
        self.put("..", "y.json")
        os.utime(os.path.join(self.top, "..", "y.json"), (1, 1))
        os.rename(os.path.join(self.top, "..", "y.json"), os.path.join(self.top, "managed", "y.json"))
        self.assertTrue(self.n.read())

    def test_lost_events(self):
        with patch.object(watch.os, "read", side_effect=[struct.pack("iIII", -1, watch.OVERFLOW, 0, 0), BlockingIOError]):
            self.assertTrue(self.n.read())

    def test_no_watch_no_browser(self):
        with patch.object(self.n.libc, "inotify_add_watch", return_value=-1, create=True), \
                patch.object(watch.ctypes, "get_errno", return_value=28):
            self.assertRaisesRegex(watch.WatchError, "cannot be watched", self.n.arm)


class Processes(Directories):
    """A small process tree in a session of its own stands in for the browser."""

    def browser(self, *args, children=()):
        code = ("import subprocess, sys, time\n"
                f"for a in {[list(c) for c in children]!r}: subprocess.Popen(a)\nprint(flush=True)\ntime.sleep(60)")
        p = subprocess.Popen([sys.executable, "-c", code, *args], start_new_session=True, stdout=subprocess.PIPE)
        self.addCleanup(p.stdout.close)
        self.addCleanup(p.wait)
        self.addCleanup(self.kill, p.pid)
        p.stdout.readline()
        return p

    @staticmethod
    def kill(pid):
        try:
            os.killpg(pid, signal.SIGKILL)
        except OSError:
            pass

    def watch(self, p, policies=True, trusted=lambda path: False, start=True, log=None):
        from browsing.chromium import session_pids
        self.log, self.ended = [], threading.Event()
        w = watch.Watch([self.top] if policies else [], "Test Browser", log or self.log.append)
        w.ended = self.ended.set
        self.addCleanup(w.stop)
        w.attach(p.pid, lambda: session_pids(p.pid), trusted)
        if start:
            w.start()
        return w

    @staticmethod
    def child(*args):
        return [sys.executable, "-c", SLEEP, *args]


class Policies(Processes):
    def ends(self, w, p, act, seconds=5):
        t = time.monotonic()
        act()
        self.assertTrue(self.ended.wait(seconds))
        took = time.monotonic() - t
        self.assertEqual(p.wait(1), -signal.SIGKILL)
        self.assertTrue(wait_for(lambda: all(s[0] in "ZX" for s in map(watch.status, w.pids()) if s)))
        return took

    def test_there_before(self):
        self.put("managed", "x.json")
        self.assertRaisesRegex(watch.WatchError, f"Test Browser is managed by an administrator \\(files in {self.top}\\)",
                               watch.Watch, [self.top], "Test Browser")

    def test_while_the_browser_starts(self):
        """Seen between the start of the watch and the first page, also if it is gone again."""
        self.make("managed")
        w = watch.Watch([self.top], "Test Browser")
        self.addCleanup(w.stop)
        self.put("managed", "x.json")
        os.unlink(os.path.join(self.top, "managed", "x.json"))
        p = self.browser()
        self.assertRaisesRegex(watch.WatchError, "changed just now", w.attach, p.pid, lambda: [p.pid], lambda path: False)

    def test_new_file(self):
        """By notification, long before the next look, with every process of the browser."""
        self.make("managed")
        p = self.browser(children=[self.child(), self.child()])
        w = self.watch(p)
        time.sleep(0.2)
        with patch.object(watch, "EVERY_S", 60):
            self.assertLess(self.ends(w, p, lambda: self.put("managed", "x.json")), 0.5)
        self.assertIn("managed by an administrator", w.reason)
        self.assertRaises(watch.WatchError, w.check)

    def test_new_directories(self):
        p = self.browser()
        w = self.watch(p)
        self.ends(w, p, lambda: self.put("recommended", "x.json"))

    def test_without_notification(self):
        """As for a file system mounted over the directory: the look finds it."""
        self.make("managed")
        p = self.browser()
        with patch.object(watch.Notify, "read", return_value=False):
            w = self.watch(p)
            self.assertLess(self.ends(w, p, lambda: self.put("managed", "x.json")), watch.EVERY_S + 0.7)

    def test_stood_still(self):
        """A watch that did not run has seen nothing: here its lock is held, as if the server had been stopped."""
        p = self.browser()
        with patch.object(watch, "STALL_S", 0.5):
            w = self.watch(p)

            def hold():
                with w.lock:
                    time.sleep(1.8)
            self.ends(w, p, hold)
        self.assertIn("stood still", w.reason)

    def test_ordinary_end(self):
        p = self.browser(children=[self.child()])
        w = self.watch(p)
        time.sleep(1.3)
        w.stop()
        self.put("managed", "x.json")
        self.assertIsNone(w.reason)
        self.assertFalse(self.ended.is_set())
        self.assertIsNone(p.poll())
        w.stop()                            # again: nothing happens

    def test_another_process_with_that_number(self):
        """The browser has ended and its number belongs to a stranger: nobody is killed, and there is nothing left to watch."""
        p, stranger = self.browser(), self.browser()
        w = self.watch(p, start=False)      # its first look comes when all of this is true, not in the middle of it
        p.kill()
        p.wait()
        w.pids, w.bpid = (lambda: [stranger.pid]), stranger.pid
        self.put("managed", "x.json")
        w.start()
        self.assertTrue(wait_for(lambda: not w.is_alive()))
        w.kill()
        self.assertIsNone(w.reason)
        self.assertIsNone(stranger.poll())

    def test_processes_left_by_a_browser_that_ended(self):
        """Those that were seen before are ended, by number and start time."""
        p = self.browser(children=[self.child()])
        w = self.watch(p)
        kids = [k for k, _ in w.known if k != p.pid]
        p.kill()
        p.wait()
        self.assertEqual(len(kids), 1)
        w.join(watch.END_S + 3)                 # the watch itself does it, and says nothing: no reason, no session to end
        self.assertFalse(w.is_alive())
        self.assertTrue(wait_for(lambda: (watch.status(kids[0]) or "Z")[0] in "ZX"))
        self.assertEqual((w.reason, self.ended.is_set()), (None, False))

    def test_no_descriptors_left(self):
        """The browser is ended all the same; and it is not taken for a managed computer."""
        self.make("managed")
        p = self.browser()
        w = self.watch(p, start=False)
        soft, hard = resource.getrlimit(resource.RLIMIT_NOFILE)
        held = []
        try:
            resource.setrlimit(resource.RLIMIT_NOFILE, (max(map(int, os.listdir("/proc/self/fd"))) + 8, hard))
            with self.assertRaises(OSError):
                while True:
                    held.append(os.open("/dev/null", os.O_RDONLY))
            w.start()
            self.assertTrue(self.ended.wait(watch.END_S + 3))
            self.assertEqual(p.wait(1), -signal.SIGKILL)
        finally:
            for fd in held:
                os.close(fd)
            resource.setrlimit(resource.RLIMIT_NOFILE, (soft, hard))
        self.assertNotIn("administrator", w.reason + w.public)

    def test_a_log_that_nobody_reads(self):
        """The policy still ends the browser while an earlier note is stuck in the output."""
        self.make("managed")
        tool = shutil.copy2("/bin/sh", os.path.join(self.tmp, "tool"))
        stuck = threading.Event()
        self.addCleanup(stuck.set)
        p = self.browser(children=[[tool, "-c", "read x </dev/zero"]])
        w = self.watch(p, trusted=lambda path: True, log=lambda s: stuck.wait(30))
        self.assertLess(self.ends(w, p, lambda: self.put("managed", "x.json")), 1.5)

    def test_what_a_client_reads(self):
        """No path, number or name from inside the server, but the words about a managed computer."""
        p = self.browser(children=[self.child("--type=utility", "--no-sandbox")])
        with self.assertRaises(watch.WatchError) as e:
            self.watch(p, policies=False)
        self.assertIn("--no-sandbox", str(e.exception))
        self.assertEqual(e.exception.public, watch.PUBLIC)
        self.assertNotRegex(watch.PUBLIC, r"[/\d]")
        p = self.browser()
        w = self.watch(p)
        self.ends(w, p, lambda: self.put("managed", "x.json"))
        self.assertEqual(w.public, w.reason)


class Children(Processes):
    def test_judgement(self):
        old = shutil.copy2("/bin/sh", os.path.join(self.tmp, "tool"))
        p = self.browser()
        cases = {      # arguments: (problem, may pass, note)
            ("--type=zygote",): (None, None),
            ("--type=zygote", "--no-zygote-sandbox"): (None, None),
            ("--type=renderer", "--no-sandbox"): ("--no-sandbox", None),
            ("--type=gpu-process", "--disable-gpu-sandbox"): ("--disable-gpu-sandbox", None),
            ("--type=renderer",): ("a renderer process without its sandbox", None),
            ("--type=gpu-process",): ("a gpu-process process without its sandbox", None),
            ("--type=utility", "--utility-sub-type=media.mojom.CdmServiceBroker", "--service-sandbox-type=cdm"):
                ("a utility process without its sandbox", None),
            ("--type=utility", "--utility-sub-type=network.mojom.NetworkService", "--service-sandbox-type=none"): (None, None),
            ("--type=utility", "--utility-sub-type=x.mojom.New", "--service-sandbox-type=none"):
                (None, "x.mojom.New without a sandbox")}
        for args, (problem, note) in cases.items():
            c = subprocess.Popen(self.child(*args))
            try:
                time.sleep(0.05)
                got = watch.judge(c.pid, p.pid, lambda path: False)
                with self.subTest(args):
                    self.assertIn(problem or "None", str(got[0]))
                    self.assertEqual(got[0] is None, problem is None)
                    self.assertEqual(got[1], "without its sandbox" in (problem or ""))
                    self.assertIn(note or "None", str(got[2]))
            finally:
                c.kill()
                c.wait()
        for trusted in (True, False):
            c = subprocess.Popen([old, "-c", "read x"], stdin=subprocess.PIPE)
            try:
                time.sleep(0.05)
                got = watch.judge(c.pid, p.pid, lambda path: trusted)
                self.assertEqual(got, (None, False, f"the browser started {old}") if trusted
                                 else (f"the unknown program {old}", False, None))
            finally:
                c.kill()
                c.communicate()

    def test_a_program_replaced_by_an_update(self):
        """A helper of the browser that was right before and whose file a package update has replaced since."""
        tool = shutil.copy2("/bin/sh", os.path.join(self.tmp, "tool"))
        p, accepted = self.browser(), set()
        c = subprocess.Popen([tool, "-c", "read x"], stdin=subprocess.PIPE)
        try:
            time.sleep(0.05)
            first = watch.judge(c.pid, p.pid, lambda path: path == tool, accepted)
            os.unlink(tool)
            self.assertEqual(watch.judge(c.pid, p.pid, lambda path: path == tool, accepted), first)
            self.assertIsNone(first[0])
            self.assertIn("unknown program", watch.judge(c.pid, p.pid, lambda path: path == tool)[0])
        finally:
            c.kill()
            c.communicate()

    def test_a_filter_from_the_server_proves_nothing(self):
        """In a container or a service every process has a system-call filter: the browser's own must come on top."""
        st = {"Seccomp": "2", "NoNewPrivs": "1", "Seccomp_filters": "1"}
        for mine, browsers, want in ((st, {"Seccomp": "0", "Seccomp_filters": "0"}, True), (st, st, False),
                                     ({**st, "Seccomp_filters": "2"}, st, True), ({**st, "NoNewPrivs": "0"}, {"Seccomp_filters": "0"}, False),
                                     ({"Seccomp": "2", "NoNewPrivs": "1"}, {"Seccomp": "0"}, True), ({"Seccomp": "2", "NoNewPrivs": "1"}, {"Seccomp": "2"}, None)):
            with self.subTest(mine), patch.object(watch, "fields", {1: mine, 2: browsers}.__getitem__):
                self.assertIs(watch.confined(1, 2, namespaces=False), want)

    def test_forbidden_switch(self):
        p = self.browser(children=[self.child("--type=utility", "--no-sandbox")])
        self.assertRaisesRegex(watch.WatchError, "--no-sandbox", self.watch, p, policies=False)
        self.assertEqual(p.wait(1), -signal.SIGKILL)

    def test_sandbox_after_a_moment(self):
        """A process that has just started gets time; one that stays without its sandbox ends the browser."""
        p = self.browser(children=[self.child("--type=renderer")])
        t = time.monotonic()
        with self.assertRaisesRegex(watch.WatchError, "a renderer process without its sandbox"):
            self.watch(p, policies=False)
        self.assertGreater(time.monotonic() - t, watch.GRACE_S)
        self.assertEqual(p.wait(1), -signal.SIGKILL)
        p = self.browser(children=[self.child("--type=renderer")])
        with patch.object(watch, "confined", side_effect=[False] + [True] * 99) as c:
            t = time.monotonic()
            w = self.watch(p, policies=False)
            self.assertEqual(c.call_count, 2)
            self.assertLess(time.monotonic() - t, 1)
            time.sleep(1.2)
            self.assertIsNone(w.reason)
            c.side_effect = lambda *a: False        # one that loses it later
            self.assertTrue(self.ended.wait(watch.GRACE_S + 3))
        self.assertIn("a renderer process without its sandbox", w.reason)

    def test_a_failure_of_the_watch_ends_the_browser(self):
        p = self.browser()
        w = self.watch(p, policies=False)
        with patch.object(watch, "judge", side_effect=ValueError("x")):
            self.assertTrue(self.ended.wait(3))
        self.assertIn("the watch over the browser failed", w.reason)
        self.assertEqual(p.wait(1), -signal.SIGKILL)


class Session(unittest.TestCase):
    """What the client learns."""

    def session(self):
        from browse import BrowseSession
        mine, self.client = socket.socketpair()
        self.addCleanup(mine.close)
        self.addCleanup(self.client.close)
        self.client.settimeout(5)
        s = BrowseSession(mine, 1, SimpleNamespace(policy=None, write_chunk=0, write_delay=0))
        s.vw, s.vh, s.features = 640, 480, []
        s.fonts_db = lambda: None
        s.face_info = s.policy = s.limits = s.strategy = None
        return s

    def error(self):
        from swcore.ref04 import P
        msg, problems = P.decode_payload(P.ERROR, self.client.recv(4096)[P.HEADER_SIZE:])
        self.assertFalse(problems)
        return msg["code"], msg["fatal"], bytes(msg["message"]).decode()

    def test_refused_at_the_start(self):
        from browsing.chromium import BackendError
        from browsing.sysbrowser import BrowserRefused, Told
        policy = BackendError("the policy")
        policy.__cause__ = watch.WatchError("/some/path", "the policy")
        for e, text in ((Told("the reason"), "the reason"), (policy, "the policy"), (BrowserRefused("/some/path"), "The server's log says why"),
                        (BackendError("/some/path"), "The server's log says why")):
            s = self.session()
            with patch("browsing.chromium.Browser", side_effect=e), patch("browse.log"), patch("swcore.session.log"):
                self.assertRaises(Closed, s.after_hello)
            code, fatal, got = self.error()
            self.assertEqual((code, fatal), (6, 1))
            self.assertIn(text, got)
            self.assertNotIn("/some/path", got)
            s.close()

    def test_ended_by_the_watch(self):
        s = self.session()
        s.worker = SimpleNamespace(browser_end="The reason", wake_r=0, take=lambda: self.fail("results are not waited for"))
        with patch("swcore.session.log"):
            self.assertRaises(Closed, s.tick)
        self.assertEqual(self.error(), (6, 1, "The reason. Text typed in a page and not sent is lost"))


class Real(Directories):
    def test_a_browser_that_does_not_answer(self):
        """Neither its start nor its end waits for ever, nothing stays behind, and the watch is not needed for it."""
        from browsing import chromium
        from browsing.netguard import Policy
        b = chromium.Browser(Policy(), 640, 480)
        os.kill(b.bpid, signal.SIGSTOP)
        pids, home, t = b.own_pids(), b.home, time.monotonic()
        with patch.object(chromium, "CLOSE_S", 1.5):
            self.assertEqual(b.close(), [])
        self.assertLess(time.monotonic() - t, 8)
        self.assertGreater(len(pids), 3)
        self.assertEqual([p for p in pids if (watch.status(p) or "Z")[0] not in "ZX"], [])
        self.assertFalse(home and os.path.exists(home))
        real, seen = chromium.Browser.watch, []

        def stop(self, page):
            seen.extend(self.own_pids())            # before its number is known
            for p in seen:
                os.kill(p, signal.SIGSTOP)
            return real(self, page)
        t = time.monotonic()
        with patch.object(chromium.Browser, "watch", stop), patch.object(chromium, "START_S", 4), patch.object(chromium, "CLOSE_S", 1.5):
            self.assertRaises(Exception, chromium.Browser, Policy(), 640, 480)
        self.assertLess(time.monotonic() - t, 14)
        self.assertGreaterEqual(len(seen), 1)
        self.assertTrue(wait_for(lambda: all((watch.status(p) or "Z")[0] in "ZX" for p in seen)))

    def test_what_does_not_end_by_itself(self):
        """A process that ignores the ordinary end is ended, and named to the caller; the checks at the start see every process."""
        from browsing import chromium
        from browsing.netguard import Policy
        real, seen = chromium.Browser.verify_executable, []

        def look(self):
            seen.append(self.folder)
            return real(self)
        with patch.object(chromium.Browser, "verify_executable", look):
            b = chromium.Browser(Policy(), 640, 480)
        self.assertEqual(seen, [os.path.dirname(os.readlink(f"/proc/{b.bpid}/exe"))])
        c = subprocess.Popen([sys.executable, "-c", "import signal, time; signal.signal(signal.SIGTERM, signal.SIG_IGN); time.sleep(60)"])
        self.addCleanup(c.wait)
        self.addCleanup(c.kill)
        found = chromium.session_pids
        with patch.object(chromium, "session_pids", lambda sid: found(sid) + [c.pid]):      # as if it were in the browser's session
            self.assertEqual(b.close(), [c.pid])
        self.assertEqual(c.wait(3), -signal.SIGKILL)

    def test_no_thread_for_the_limit(self):
        """Closing works without one, and a start without one is given up with nothing left behind."""
        from browsing import chromium
        from browsing.netguard import Policy
        none = patch.object(chromium.Browser, "end_after", side_effect=RuntimeError("can't start new thread"))
        b = chromium.Browser(Policy(), 640, 480)
        pids = b.own_pids()
        with none:
            b.close()
            self.assertRaises(RuntimeError, chromium.Browser, Policy(), 640, 480)
        self.assertTrue(wait_for(lambda: all((watch.status(p) or "Z")[0] in "ZX" for p in pids)))

    def test_a_stranger_that_names_the_private_home(self):
        """Another program with the directory on its command line is neither judged nor ended with the browser."""
        from browsing import chromium
        from browsing.netguard import Policy
        b = chromium.Browser(Policy(), 640, 480)
        c = subprocess.Popen([sys.executable, "-c", SLEEP, f"{b.home}/x"])
        try:
            time.sleep(1.5)
            self.assertNotIn(c.pid, b.own_pids())
            self.assertIsNone(b.watcher.reason)
            self.assertEqual(b.close(), [])
            self.assertIsNone(c.poll())
        finally:
            c.kill()
            c.wait()

    def test_a_page_that_never_yields(self):
        """The worker is blocked in a page; the policy appears; the session knows at once and closing is quick."""
        from browsing.netguard import Policy
        from browsing.worker import Worker
        self.make("managed")
        real = watch.Watch
        args = SimpleNamespace(policy=Policy())
        w = Worker(1, args, lambda: (640, 480), None, lambda: 1, lambda s: None)
        with patch("browsing.chromium.watch.Watch", lambda *a, **k: real([self.top], "Test Browser", k.get("log"))):
            w.start()
            self.assertTrue(w.ready.wait(60))
        self.assertIsNone(w.start_error)
        b = w.browser
        time.sleep(3.2)                     # several looks at a real browser's processes
        self.assertIsNone(b.watcher.reason)
        with patch.object(w, "handle", lambda job: b.page.evaluate("()=>{for(;;);}")):
            w.submit({"gen": 1, "url": "x"})
            time.sleep(0.5)
            t = time.monotonic()
            self.put("managed", "x.json")
            self.assertTrue(select.select([w.wake_r], [], [], 5)[0])
            self.assertLess(time.monotonic() - t, 1)
            self.assertIn("Test Browser is managed", w.browser_end)
            self.assertEqual([p for p in b.own_pids() if (watch.status(p) or "Z")[0] not in "ZX"], [])
            self.assertEqual(w.stop(), [])
            self.assertLess(time.monotonic() - t, 5)


if __name__ == "__main__":
    unittest.main()
