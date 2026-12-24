"""Qualification of the system browser (D-235; browsing/qualify.py): what its key covers, when a stored
result is reused, the bounded child process, and the checks themselves in real sandboxed launches on
local pages, with the pinned shell standing for an installed browser."""
import dataclasses
import io
import json
import os
import re
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
import unittest
from contextlib import redirect_stdout
from unittest import mock

from browsing import browserconf as C, launch_policy as L, netguard, qualify as Q, sysbrowser as S, updates as U
from browsing.chromium import BackendError, Browser, SandboxError
from browsing.netguard import LocalPolicy, Policy
from tests import pinned_only

SERVER = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PINNED = L.parse_version(L.BROWSER_VERSION)          # the pinned build stands for an installed one
GOOD = [["boundary", "launch", True, ""], ["function", "page", True, ""], ["observation", "version", True, "156.0.8078.159"]]


def trusted(trust, path, st):
    """Stands for Trust.entry: this user's files count as root's."""


class Files(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.d = os.path.realpath(t.name)
        self.exe, self.lib = self.file("lib/chromium", b"\x7fELF" + bytes(60)), self.file("sys/libx.so.1", b"x")
        os.chmod(self.exe, 0o755)

    def file(self, name, data=b"1"):
        p = os.path.join(self.d, name)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f:
            f.write(data)
        return p

    def patch(self, *a, **k):
        p = mock.patch.object(*a, **k)
        self.addCleanup(p.stop)
        return p.start()


class Key(Files):
    def setUp(self):
        super().setUp()
        self.conf = C.BrowserConfig(source="system", profile="generic", executable=self.exe)
        self.profile = {"files": {"config": [os.path.join(self.d, "etc")]}}
        self.code, self.sysfile = self.file("server/a.py"), self.file("proc/osrelease")
        fonts = os.path.join(self.d, "fonts")
        os.makedirs(fonts)
        self.patch(Q, "server_code", lambda: [self.code])
        self.patch(Q, "SYSTEM_FILES", (self.sysfile,))
        self.patch(Q, "FONT_DIRS", (fonts,))
        self.site = self.file("site/playwright/a.py")
        self.patch(Q.site, "getsitepackages", lambda: [os.path.join(self.d, "site")])
        self.patch(Q, "PACKAGE_STATE", (self.file("dpkg/status"),))
        self.inst = S.Installed("shell", "generic", S.FileId.of(self.exe), (S.FileId.of(self.exe),))

    def groups(self, **inst):
        return Q.key(dataclasses.replace(self.inst, **inst), self.conf, self.profile)

    def test_every_group_is_covered(self):
        base = self.groups()
        self.assertEqual(self.groups(), base)

        def differs(*names, **inst):
            now = self.groups(**inst)
            self.assertEqual({g for g in base if base[g] != now[g]}, set(names))
        lib2 = S.FileId.of(self.lib)
        differs("browser", exe=lib2)
        differs("browser", files=(S.FileId.of(self.exe), lib2))
        differs("browser", packages=(("chromium", "1-2"),))
        differs("browser", upstream="156.0.8078.160")
        differs("display", xvfb=lib2)
        differs("display", bwrap=lib2)
        with mock.patch.dict(os.environ, {"FONTCONFIG_FILE": self.lib}):
            differs("fonts")
        self.file("site/playwright/__pycache__/a.pyc")
        differs()                                       # Python's own cache is no change
        self.file("site/playwright/a.py", b"22")
        differs("driver")
        base = self.groups()
        self.file("dpkg/status", b"22")
        differs("packages")
        base = self.groups()
        self.conf = dataclasses.replace(self.conf, max_lag_days=3)
        differs("configuration")
        self.conf = dataclasses.replace(self.conf, max_lag_days=7)
        self.file("etc/policies/managed/p.json")        # a policy appears
        differs("policies")
        base = self.groups()
        self.file("etc/policies/managed/p.json", b"22")     # and changes
        differs("policies")
        base = self.groups()
        self.file("elsewhere/p.json")                       # a linked directory
        os.symlink("../elsewhere", os.path.join(self.d, "etc", "more"))
        differs("policies")
        base = self.groups()
        self.file("elsewhere/p.json", b"333")
        differs("policies")
        base = self.groups()
        self.file("server/a.py", b"2")
        differs("server")
        base = self.groups()
        self.file("proc/osrelease", b"7.1")
        differs("system")
        base = self.groups()
        os.mkdir(os.path.join(self.d, "fonts", "new"))
        differs("fonts")

    def test_loader(self):
        real = Q._ids
        base = self.groups()
        with mock.patch.object(Q, "_ids", lambda p, **k: real([self.lib] if "/etc/ld.so.cache" in p else p, **k)):
            now = self.groups()
        self.assertEqual({g for g in base if base[g] != now[g]}, {"loader"})

    def test_the_server_code_is_complete(self):
        mock.patch.stopall()
        names = {os.path.relpath(p, SERVER) for p in REAL_SERVER_CODE()}
        for n in ("browse.py", "requirements.txt", "browsing/launch_policy.py", "browsing/netguard.py", "browsing/qualify.py",
                  "browsing/profiles/debian.toml", "swcore/session.py", "../refclient/splitweb/protocol.py"):
            self.assertIn(n, names)
        self.assertFalse([n for n in names if n.startswith("tests") or n.endswith(".pyc")])

    def test_record(self):
        state = U.private_dir(os.path.join(self.d, "state"))
        groups = self.groups()
        rec = Q.record(groups, {"checks": GOOD, "code": [list(dataclasses.astuple(S.FileId.of(self.lib)))]})
        self.assertIsNone(Q.load_record(state))
        Q.store_record(state, rec)
        got = Q.load_record(state)
        self.assertEqual(Q.changed(got, groups), [])
        self.assertEqual(Q.changed(got, {**groups, "server": "x"}), ["server"])
        self.assertEqual(Q.changed(got, {**groups, "new group": "x"}), ["new group"])
        self.assertEqual(Q.changed(None, groups), ["no earlier qualification"])
        os.rename(self.file("sys/new", b"x"), self.lib)      # a library replaced, as an update does
        self.assertEqual(Q.changed(got, groups), ["libraries"])
        os.unlink(self.lib)
        self.assertEqual(Q.changed(got, groups), ["libraries"])
        path = os.path.join(state, Q.RECORD)
        for data in (b"", b"{", b"[]", b"null", json.dumps({"schema": 9, "key": {}, "code": [[1]]}).encode(),
                     json.dumps({"schema": 1, "key": groups, "code": []}).encode(),
                     json.dumps({"schema": 1, "key": groups, "code": [["/x", 1]]}).encode()):
            with open(path, "wb") as f:
                f.write(data)
            self.assertIsNone(Q.load_record(state), data)
        Q.store_record(state, rec)
        os.chmod(path, 0o644)
        self.assertIsNone(Q.load_record(state))


REAL_SERVER_CODE = Q.server_code


class Reuse(Files):
    """SystemBrowser with a mocked child run: what runs, when, and what is refused."""

    def setUp(self):
        super().setUp()
        self.patch(S.Trust, "entry", trusted)
        self.keys = {"browser": "1"}
        self.patch(Q, "key", lambda *a: dict(self.keys))
        self.patch(Q, "running", lambda: {"server": self.keys.get("server")})
        self.runs, self.checks, self.during = [], GOOD, lambda: None
        self.patch(Q, "run", self.run_child)
        self.clock = 1000.0
        self.patch(S.time, "monotonic", lambda: self.clock)

    def run_child(self, inst, full):
        self.runs.append("full" if full else "boundary")
        self.during()
        return {"checks": self.checks, "code": [list(dataclasses.astuple(S.FileId.of(self.lib)))]}

    def server(self):
        self.log = []
        conf = C.BrowserConfig(source="system", profile="generic", executable=self.exe,
                               state_dir=os.path.join(self.d, "state"))
        with mock.patch.dict(os.environ, {"PATH": "/usr/bin"}, clear=True):
            return S.SystemBrowser(conf, self.log.append)

    def refused(self, text, fn, *a, **k):
        with self.assertRaises(S.BrowserRefused) as e:
            fn(*a, **k)
        self.assertIn(text, str(e.exception))

    def test_normal_life(self):
        m = self.server()
        self.assertIn("version 156.0.8078.159", m.startup())
        self.assertEqual(self.runs, ["full"])
        inst = m.current()
        self.assertEqual(inst.code, (S.FileId.of(self.lib),))
        self.assertEqual(self.runs, ["full"])               # sessions reuse it
        m = self.server()                                    # a restart
        m.startup()
        self.assertEqual(self.runs, ["full", "boundary"])   # the boundary checks are never reused
        m.startup(fresh=True)
        self.assertEqual(self.runs, ["full", "boundary", "full"])

    def test_a_session_without_startup_is_checked_too(self):
        self.server().current()
        self.assertEqual(self.runs, ["full"])

    def test_a_change_while_the_server_runs(self):
        m = self.server()
        m.startup()
        self.keys["policies"] = "2"
        m.current()
        os.rename(self.file("sys/new", b"y"), self.lib)
        m.current()
        self.assertEqual(self.runs, ["full"] * 3)
        self.assertTrue(any("(policies)" in x for x in self.log), self.log)
        self.assertTrue(any("(libraries)" in x for x in self.log), self.log)

    def test_a_failure_is_refused_not_stored_and_not_repeated_at_once(self):
        m = self.server()
        self.checks = GOOD + [["function", "link", False, "outcome STALE"]]
        self.refused("link: outcome STALE", m.startup)
        self.assertEqual(os.listdir(os.path.join(self.d, "state")), [])
        self.refused("link: outcome STALE", m.current)
        self.assertEqual(self.runs, ["full"])
        self.clock += S.RETRY_S
        self.checks = GOOD
        m.current()
        self.assertEqual(self.runs, ["full", "full"])

    def test_a_changed_browser_that_fails_is_not_replaced_by_the_old_result(self):
        m = self.server()
        m.startup()
        self.keys["browser"] = "2"
        self.checks = [["boundary", "network guard", False, "1 connections"]]
        self.refused("network guard", m.current)
        self.keys["browser"] = "1"                           # back again: qualified anew
        self.checks = GOOD
        m.current()
        self.assertEqual(self.runs, ["full"] * 3)

    def test_a_boundary_failure_refuses_despite_a_stored_result(self):
        self.server().startup()
        self.checks = [["boundary", "no TCP debugging port", False, "x"]]
        self.refused("debugging port", self.server().startup)

    def test_an_observation_never_refuses(self):
        self.checks = GOOD + [["observation", "codecs", False, "x"]]
        self.server().startup()

    def test_changes_during_the_run(self):
        m = self.server()
        self.patch(S, "CHANGING_S", 0)
        self.during = lambda: self.keys.update(policies=str(len(self.runs)))
        self.refused("changed during", m.current)
        self.assertEqual(len(self.runs), 1)
        self.refused("changed during", m.startup)           # three tries, at the server's start
        self.assertEqual(len(self.runs), 4)
        self.during = lambda: self.keys.update(policies="once")
        m.startup()                                          # a package operation that ended
        self.during = lambda: os.rename(self.file("lib/new", b"\x7fELF" + bytes(61)), self.exe) or os.chmod(self.exe, 0o755)
        self.refused("changed during", m.startup)
        self.during = lambda: None
        m.startup()

    def test_a_failure_caused_by_an_update_is_tried_again(self):
        """The browser is replaced while the child runs: what the child then reports says nothing about it."""
        self.patch(S, "CHANGING_S", 0)
        m = self.server()

        def replaced():
            self.checks = GOOD
            if len(self.runs) == 1:
                self.keys["browser"] = "2"
                self.checks = [["boundary", "mapped code", False, "deleted or replaced"]]
        self.during = replaced
        m.startup()
        self.assertEqual(self.runs, ["full", "full"])
        self.assertIsNone(m.failed)

        def died():
            if len(self.runs) == 3:
                self.keys["browser"] = "3"
                raise S.BrowserRefused("the check ended without a report")
        self.during = died                          # the child itself did not survive it
        m.startup(fresh=True)
        self.assertEqual(self.runs, ["full"] * 4)
        self.during = lambda: self.runs.count("full") > 4 and self.fail_run()
        self.refused("without a report", m.startup, fresh=True)     # nothing changed: a real failure, not tried again
        self.assertEqual(len(self.runs), 5)
        self.assertIsNotNone(m.failed)

    @staticmethod
    def fail_run():
        raise S.BrowserRefused("the check ended without a report")

    def test_packages_half_installed_during_the_run(self):
        """The update of the browser itself: no failure is recorded, and the earlier pass stays."""
        self.patch(S, "CHANGING_S", 0)
        self.server().startup()
        m, real, states = self.server(), S.SystemBrowser.find, []

        def find(m):
            states.append(1)
            if len(states) in (1, 3):       # at the first look, and again after the second try's run
                raise S.Changing("package chromium is not completely installed")
            return real(m)
        with mock.patch.object(S.SystemBrowser, "find", find):
            m.startup()
        self.assertEqual(self.runs, ["full", "boundary", "boundary"])
        self.assertIsNone(m.failed)

    def test_a_failed_full_run_ends_an_earlier_pass(self):
        self.server().startup()
        self.checks = GOOD + [["function", "link", False, "x"]]
        self.refused("link", lambda: self.server().startup(fresh=True))
        self.checks = GOOD
        self.server().startup()
        self.assertEqual(self.runs, ["full", "full", "full"])

    def test_files_of_the_server_changed_under_it(self):
        m = self.server()
        m.startup()
        self.keys["server"] = "new"
        self.refused("changed since it started (server): restart it", m.current)
        self.assertEqual(self.runs, ["full"])

    def test_no_result_is_a_refusal(self):
        def none(inst, full):
            raise S.BrowserRefused("the browser's qualification did not end within 60 s")
        with mock.patch.object(Q, "run", none):
            self.refused("did not end", self.server().startup)


class Runtime(Files):
    """A Python that belongs to this copy of the server is part of the key (D-263)."""

    def test_a_python_of_its_own(self):
        top = os.path.join(self.d, "copy")
        lib = os.path.join(top, "python", "lib", "__pycache__")
        os.makedirs(lib)
        with open(os.path.join(lib, "os.pyc"), "w") as f:
            f.write("1")
        self.patch(Q, "ROOT", top)
        with mock.patch.object(sys, "prefix", top + "/python"), mock.patch.object(sys, "base_prefix", top + "/python"):
            before = Q.running()
            self.assertEqual(Q.running(), before)
            with open(os.path.join(lib, "os.pyc"), "w") as f:
                f.write("22")                                    # its caches count: nothing writes there
            after = Q.running()
        self.assertNotEqual(after["driver"], before["driver"])
        self.assertEqual(after["server"], before["server"])

    def test_a_python_of_the_system(self):
        self.assertIsNone(Q.runtime())                           # a virtual environment
        with mock.patch.object(sys, "prefix", sys.base_prefix):
            self.assertIsNone(Q.runtime())

    def test_the_child_writes_no_caches_either(self):
        code = f"import sys; sys.path.insert(0, {SERVER!r}); from browsing import qualify; print('-B' in qualify.CHILD)"
        for flag, there in ((["-B"], b"True"), ([], b"False")):
            got = subprocess.run([sys.executable, "-I", *flag, "-c", code], capture_output=True, timeout=60).stdout.strip()
            self.assertEqual(got, there)


class Child(Files):
    """The bounded process, with stand-ins for the real child."""

    def run_code(self, code, limit=5, full=True):
        self.patch(Q, "CHILD", [sys.executable, "-c", code])
        self.patch(Q, "END_S", 2)
        return Q.run(S.Installed("shell", "generic", S.FileId.of(self.exe), ()), full, limit)

    def refused(self, text, *a, **k):
        with self.assertRaises(S.BrowserRefused) as e:
            self.run_code(*a, **k)
        self.assertIn(text, str(e.exception))

    def test_result(self):
        r = {"checks": GOOD, "code": [["/x", 1, 2, 3, 4, 5]]}
        self.assertEqual(self.run_code(f"print({json.dumps(r)!r})"), r)

    def test_no_usable_result(self):
        for r, rc in (({"checks": GOOD, "code": []}, 0), ({"checks": GOOD[:1], "code": [[1]]}, 0), ({"checks": [], "code": [[1]]}, 0),
                      ({"checks": [["boundary", "x", "yes", ""]], "code": [[1]]}, 0), ([], 0), ({"checks": GOOD, "code": [[1]]}, 1)):
            self.refused("without a result", f"import sys; print({json.dumps(r)!r}); sys.exit({rc})")
        self.refused("without a result: boom", "raise SystemExit('boom')")
        self.refused("without a result", "import os; os.close(0); print('x')")

    def test_time_limit_ends_the_whole_group(self):
        t0 = time.monotonic()
        note = os.path.join(self.d, "pid")
        self.refused("did not end within", "import subprocess,time; p=subprocess.Popen(['sleep','60']); "
                     f"open({note!r},'w').write(str(p.pid)); time.sleep(60)", limit=1.5)
        self.assertLess(time.monotonic() - t0, 10)
        with open(note) as f:
            self.assertTrue(S.gone(int(f.read())))

    def test_a_process_with_a_session_of_its_own_is_ended_too(self):
        """As Playwright starts the browser; it ignores the end of its parent, as a hung one does."""
        note = os.path.join(self.d, "pid")
        self.refused("did not end within", "import subprocess,tempfile,time; p=subprocess.Popen(['/bin/sh','-c',"
                     f"'sleep 60 & sleep 60'], start_new_session=True); d=tempfile.mkdtemp(); open({note!r},'w')"
                     ".write(str(p.pid)+' '+d); time.sleep(60)", limit=1.5)
        with open(note) as f:
            pid, made = f.read().split()
        self.assertTrue(S.gone(int(pid)))
        self.assertIn("splitweb-qualify-", made)
        self.assertFalse(os.path.exists(os.path.dirname(made)))

    def test_the_child_ends_with_the_server(self):
        code = (f"import sys, time; sys.path.insert(0, {SERVER!r}); from browsing import qualify; "
                "qualify.examine = lambda *a: time.sleep(60); print('up', flush=True); qualify.main()")
        p = subprocess.Popen([sys.executable, "-c", code], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        inst = S.Installed("shell", "generic", S.FileId.of(self.exe), ())
        p.stdin.write(json.dumps({"installed": dataclasses.asdict(inst), "full": True}).encode() + b"\n")
        p.stdin.flush()
        self.assertEqual(p.stdout.readline(), b"up\n")
        time.sleep(0.5)
        self.assertIsNone(p.poll())
        p.stdin.close()                                     # what the end of the server does
        self.assertEqual(p.wait(10), 3)
        p.stdout.close()

    def test_installed_survives_the_pipe(self):
        f = S.FileId.of(self.exe)
        inst = S.Installed("headed", "debian", f, (f,), (("a", "1-1"),), "1.2.3.4", "1.0.0.0", f, f, True)
        self.assertEqual(Q.installed_from(json.loads(json.dumps(dataclasses.asdict(inst)))), inst)


class Listening(unittest.TestCase):
    def test_own_socket(self):
        self.assertEqual(Q.listening([os.getpid()]), [])
        with socket.create_server(("127.0.0.1", 0)) as s:
            self.assertEqual(Q.listening([os.getpid()]), [(os.getpid(), s.getsockname()[1])])
        self.assertRaises(S.BrowserRefused, Q.listening, [1])      # another user's process


@pinned_only
class Real(unittest.TestCase):
    """Real launches: the pinned shell as an installed browser. (With the system source every run of
    the tests qualifies the real one.)"""

    @classmethod
    def setUpClass(cls):
        env = {"HOME": os.path.expanduser("~"), "PATH": "/usr/bin:/bin"}
        cls.patches = [mock.patch.dict(os.environ, env, clear=True), mock.patch.object(S.Trust, "entry", trusted),
                       mock.patch.object(L, "FLOORS", {PINNED[0]: L.Floor(PINNED)})]
        for p in cls.patches:
            p.start()
        b = Browser(Policy(), 320, 240, backend="shell")
        exe = os.readlink(f"/proc/{b.bpid}/exe")
        b.close()
        trust = S.Trust()
        cls.inst = S.Installed("shell", "generic", S.check_executable(exe, trust), S.tree_ids(os.path.dirname(exe), trust))

    @classmethod
    def tearDownClass(cls):
        for p in cls.patches:
            p.stop()

    def checks(self, full=False):
        r = Q.examine(self.inst, full)
        return {(t, n): (ok, d) for t, n, ok, d in r["checks"]}, r

    def test_everything_passes(self):
        got, r = self.checks(full=True)
        self.assertEqual(Q.failures(r), [])
        self.assertEqual(sum(t == "function" for t, _ in got), 6)
        self.assertIn(self.inst.exe.path, [c[0] for c in r["code"]])
        self.assertEqual(got["observation", "version"], (True, L.BROWSER_VERSION))

    def test_widevine(self):
        """Refused in a distribution's Chromium, reported in Google Chrome only (D-242, D-249)."""
        d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, d, True)
        path = os.path.join(d, "libwidevinecdm.so")             # its name counts here, not its contents
        with open(path, "w"):
            there = S.FileId.of(path)
        for profile in ("generic", "chrome"):
            inst = dataclasses.replace(self.inst, profile=profile, files=self.inst.files + (there,))
            with mock.patch.object(S, "check_unchanged", lambda inst: None):    # the file is not in the browser's directory
                r = Q.examine(inst, False)
            got = {(t, n): (ok, d) for t, n, ok, d in r["checks"]}
            with self.subTest(profile):
                self.assertEqual(got["boundary", "Widevine absent or reported"][0], profile == "chrome")
                self.assertEqual(("observation", "Widevine") in got, profile == "chrome")
        self.assertIn("1 files", got["observation", "Widevine"][1])

    def test_a_way_around_the_guard_is_found(self):
        real = netguard.LocalPolicy.destination

        def leaky(self, host, port, *a):                    # as if the guard let everything local through
            return ("127.0.0.1", port) if host in ("127.0.0.1", "localhost") else real(self, host, port, *a)
        with mock.patch.object(netguard.LocalPolicy, "destination", leaky):
            got, r = self.checks()
        self.assertFalse(got["boundary", "network guard"][0])
        self.assertIn("around the network guard", got["boundary", "network guard"][1])

    def test_broken_address_rules_are_found(self):
        """LocalPolicy's own refusal must not hide it."""
        with mock.patch.object(netguard, "address_allowed", lambda ip: True):
            got, r = self.checks()
        self.assertFalse(got["boundary", "network guard"][0])
        self.assertIn("admit a private destination", got["boundary", "network guard"][1])

    def test_a_browser_that_cannot_start(self):
        with mock.patch.object(L, "FLOORS", {PINNED[0]: L.Floor(PINNED[:3] + (PINNED[3] + 1,))}):
            got, r = self.checks(full=True)
        self.assertIn("below the minimum", got["boundary", "launch"][1])
        self.assertEqual(len(Q.failures(r)), 2)              # and the function checks did not run

    def test_a_hung_browser_is_ended_at_the_limit(self):
        """The real child, whose browser is stopped (SIGSTOP) before the checks go on."""
        code = (f"import sys, os, signal, time; sys.path.insert(0, {SERVER!r}); from browsing import qualify, sysbrowser, "
                "launch_policy, chromium; sysbrowser.Trust.entry = lambda *a: None; "
                f"launch_policy.FLOORS = {{{PINNED[0]}: launch_policy.Floor({PINNED})}}\n"
                "def stop(self):\n [os.kill(p, signal.SIGSTOP) for p in self.all_pids()]\n"
                "chromium.Browser.verify_boundary = stop\nsys.exit(qualify.main())")
        seen, real = [], Q.Family

        class Watched(real):
            def __init__(self, pid):
                super().__init__(pid)
                seen.append(self)
                self.made = set()

            def look(self):
                super().look()
                for p in self.known:
                    try:
                        with open(f"/proc/{p}/cmdline", "rb") as f:
                            m = re.search(rb"--user-data-dir=([^\0 ]+)", f.read())
                    except OSError:
                        continue
                    if m and os.path.isdir(m[1]):
                        self.made.add(os.fsdecode(m[1]))
        with mock.patch.object(Q, "CHILD", [sys.executable, "-I", "-c", code]), mock.patch.object(Q, "END_S", 2), \
                mock.patch.object(Q, "Family", Watched):
            self.assertRaisesRegex(S.BrowserRefused, "did not end within", Q.run, self.inst, False, 8)
        self.assertGreater(len(seen[0].known), 6)               # the child, the driver and the browser
        self.assertEqual(seen[0].alive(), [])
        self.assertEqual(len(seen[0].made), 1)
        self.assertIn("/splitweb-qualify-", *seen[0].made)
        self.assertFalse([p for p in seen[0].made if os.path.exists(os.path.dirname(p))])

    def test_session_boundary(self):
        from browsing import chromium
        b = Browser(LocalPolicy(), 320, 240, system=self.inst)
        try:
            b.verify_boundary()
            with mock.patch.object(b, "all_pids", lambda: [1]):
                self.assertRaisesRegex(BackendError, "outside the server's cgroup", b.verify_boundary)
            for state, text in ((False, "without its sandbox"), (None, "could not be verified")):
                with mock.patch.object(chromium, "renderer_sandboxed", lambda *a: state):
                    self.assertRaisesRegex(SandboxError, text, b.verify_boundary, 0.2)
            answers = [False, None]                          # a renderer that is just starting
            with mock.patch.object(b, "check_sandbox", lambda: answers.pop(0) if answers else True):
                b.verify_boundary()
            known = b.code[self.inst.exe.path]
            b.system = dataclasses.replace(self.inst, code=(known,))
            b.verify_code()
            b.system = dataclasses.replace(self.inst, code=(dataclasses.replace(known, ctime_ns=1),))
            self.assertRaisesRegex(BackendError, "changed since the browser was qualified", b.verify_code)
        finally:
            b.system = self.inst
            self.assertEqual(b.close(), [])

    def test_the_child_process(self):
        """The real child, with this class's stand-ins applied inside it."""
        code = (f"import sys; sys.path.insert(0, {SERVER!r}); from browsing import qualify, sysbrowser, launch_policy; "
                f"sysbrowser.Trust.entry = lambda *a: None; launch_policy.FLOORS = {{{PINNED[0]}: launch_policy.Floor({PINNED})}}; "
                "sys.exit(qualify.main())")
        with mock.patch.object(Q, "CHILD", [sys.executable, "-I", "-c", code]):
            r = Q.run(self.inst, full=False)
        self.assertEqual(Q.failures(r), [])
        self.assertGreater(len(r["code"]), 10)


class CommandLine(Files):
    def run_main(self, text, *args):
        import check_browser
        conf = self.file("b.toml", text.encode())
        os.chmod(conf, 0o600)
        out = io.StringIO()
        with mock.patch.object(sys, "argv", ["check_browser.py", "--browser-config", conf, *args]), redirect_stdout(out):
            rc = check_browser.main()
        return rc, out.getvalue()

    def conf(self):
        return f'[browser]\nsource="system"\nprofile="generic"\nexecutable="{self.exe}"\nstate_dir="{self.d}/state"\n'

    def test_refusals(self):
        rc, out = self.run_main("", "--json")
        self.assertEqual((rc, json.loads(out)["accepted"]), (1, False))
        with mock.patch.dict(os.environ, {"PATH": "/usr/bin"}, clear=True):
            rc, out = self.run_main(self.conf())            # owned by this user, not by root
        self.assertEqual(rc, 1)
        self.assertIn("RESULT: REFUSED: ", out)
        self.assertRegex(out, "does not belong to root|can be written by")

    def test_accepted(self):
        self.patch(S.Trust, "entry", trusted)
        self.patch(Q, "key", lambda *a: {"browser": "1"})
        self.patch(Q, "running", dict)
        self.patch(Q, "run", lambda inst, full: {"checks": GOOD, "code": [list(dataclasses.astuple(S.FileId.of(self.lib)))]})
        with mock.patch.dict(os.environ, {"PATH": "/usr/bin"}, clear=True):
            rc, out = self.run_main(self.conf())
            self.assertEqual(rc, 0, out)
            self.assertIn("RESULT: accepted", out)
            rc, out = self.run_main(self.conf(), "--json")
        d = json.loads(out)
        self.assertEqual((rc, d["accepted"], len(d["checks"]), d["browser"]["executable"]), (0, True, 3, self.exe))


if __name__ == "__main__":
    unittest.main()
