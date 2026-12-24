"""The system browser (D-235, docs/d/SYSTEM-BROWSER.md): configuration, versions, ownership, packages,
update refusal and executable mappings, with temporary files and mocks; then real sandboxed
launches on local pages: the pinned shell treated as an installed browser, and the distribution's own
Chromium where there is one. Nothing is installed and no public address is opened."""
import calendar
import mmap
import os
import re
import shutil
import socket
import stat
import tempfile
import time
import unittest
from contextlib import contextmanager
from types import SimpleNamespace
from unittest import mock

from browsing import browserconf as C, landlock, launch_policy as L, sysbrowser as S, updates as U, watch
from browsing.chromium import OWN_ENV, BackendError, Browser
from browsing.netguard import LocalPolicy, Policy, Refused, address_allowed
from tests import pagesrv, pinned_only

ME = os.geteuid()
ELF = b"\x7fELF" + bytes(60)


class Config(unittest.TestCase):
    def test_accepted(self):
        c = C.parse('[browser]\nsource="system"\nbackend="headed"\nprofile="debian"\nminimum_version="156.0.8078.160"\n'
                    '[updates]\nmax_lag_days=3\nreplace_within_hours=12.5\n')
        self.assertEqual((c.source, c.backend, c.profile, c.max_lag_days, c.replace_within_hours),
                         ("system", "headed", "debian", 3, 12.5))
        self.assertEqual(C.parse(""), C.BrowserConfig())

    def test_mode(self):
        head = '[browser]\nsource="system"\nprofile="debian"\n'
        self.assertEqual(C.parse(head).mode, "managed")         # the stricter one, unless the file says otherwise
        self.assertEqual(C.parse(head + 'mode="personal"\n').mode, "personal")
        self.assertRaises(C.ConfigError, C.parse, head + 'mode="Personal"\n')
        self.assertRaises(C.ConfigError, C.parse, '[browser]\nmode="personal"\n')      # says nothing about the pinned source

    def test_refused(self):
        for text in ('x', '[other]\n', '[browser]\nsandbox=false\n', '[browser]\nsource="auto"\n',
                     '[browser]\nsource="system"\n', '[browser]\nsource="system"\nprofile="generic"\n',
                     '[browser]\nsource="system"\nprofile="debian"\nexecutable="chromium"\n',
                     '[browser]\nminimum_version="156"\n', '[browser]\nsource="pinned"\nexecutable="/usr/bin/x"\n',
                     '[updates]\nmax_lag_days=8\n', '[updates]\nmax_lag_days=-1\n', '[updates]\nmax_lag_days=true\n',
                     '[updates]\nmax_lag_days=nan\n', '[updates]\nreplace_within_hours=25\n', 'browser="system"\n'):
            with self.subTest(text=text):
                self.assertRaises(C.ConfigError, C.parse, text)

    def test_file(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "b.toml")
            with open(p, "w") as f:
                f.write('[browser]\nbackend="headed"\n')
            os.chmod(p, 0o644)
            self.assertEqual(C.load(p).backend, "headed")
            os.chmod(p, 0o664)
            self.assertRaises(C.ConfigError, C.load, p)
            os.chmod(p, 0o600)
            os.symlink(p, p + "l")
            for q in (p + "l", d, p + "none"):
                self.assertRaises(C.ConfigError, C.load, q)


class Versions(unittest.TestCase):
    def test_floors_belong_to_a_major(self):
        for v in ("156.0.8078.159", "156.0.8078.200", "159.0.8154.112", "160.0.0.1", "999.0.0.0"):
            self.assertEqual(L.system_state(v), "new", v)
        for v in ("156.0.8078.158", "155.0.9999.999", "157.0.8103.38", "158.0.8127.107", "159.0.8154.6", "156",
                  "156.0.8078.159-1", "", None):
            with self.subTest(v=v):
                self.assertRaises(L.PolicyError, L.system_state, v)

    def test_minimum_only_raises(self):
        self.assertRaises(L.PolicyError, L.system_state, "156.0.8078.159", "156.0.8078.160")
        self.assertRaises(L.PolicyError, L.system_state, "156.0.8078.158", "100.0.0.0")

    def test_qualified_major(self):
        with mock.patch.dict(L.QUALIFIED_MAJORS, {L.PLAYWRIGHT_VERSION: frozenset({156})}):
            self.assertEqual(L.system_state("156.0.8078.159"), "qualified")
            self.assertEqual(L.system_state("159.0.8154.112"), "new")

    def test_the_table(self):
        """Its form: every floor has a date and a reason, and the recommended one is not below the security floor."""
        for major, f in L.FLOORS.items():
            with self.subTest(major):
                self.assertEqual((f.security[0], len(f.security)), (major, 4))
                self.assertTrue(f.reason and time.strptime(f.date, "%Y-%m-%d"))
                if f.recommended is not None:
                    self.assertGreaterEqual(f.recommended, f.security)
                    self.assertTrue(f.recommended[0] == major and f.recommended_reason and time.strptime(f.recommended_date, "%Y-%m-%d"))
        self.assertTrue(all(len(v) == 4 and why for v, why in L.REJECTED.items()))

    def test_rejected_versions(self):
        with mock.patch.dict(L.REJECTED, {(159, 0, 8154, 120): "breaks the sandbox"}):
            self.assertRaisesRegex(L.PolicyError, "is rejected: breaks the sandbox", L.system_state, "159.0.8154.120")
            L.system_state("159.0.8154.121")

    def test_package_version_is_not_the_browser_version(self):
        for pv, up in (("156.0.8078.159-1~deb13u1", "156.0.8078.159"), ("2:156.0.8078.159-1xtra1.2604.1", "156.0.8078.159"),
                       ("156.0.8078.159", "156.0.8078.159")):
            self.assertEqual(S.upstream_version(pv), up)
        for pv in ("2:1snap1-0ubuntu4", "156.0.8078.159+dfsg-1", "-1", ""):
            self.assertRaises(S.BrowserRefused, S.upstream_version, pv)
        inst = SimpleNamespace(minimum=None, upstream="156.0.8078.159")
        L.check_version("156.0.8078.159", inst)
        self.assertRaises(L.PolicyError, L.check_version, "156.0.8078.160", inst)
        self.assertRaises(L.PolicyError, L.check_version, "156.0.8078.160", None)      # the pinned rule


class Owned(unittest.TestCase):
    """Files of this user stand for root's: SYSTEM_UID is this user, and the server's account is
    taken as unable to write unless a test says otherwise."""

    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.d = os.path.join(os.path.realpath(t.name), "lib")
        os.mkdir(self.d, 0o755)
        self.exe = os.path.join(self.d, "chromium")
        with open(self.exe, "wb") as f:
            f.write(ELF)
        os.chmod(self.exe, 0o755)
        self.writable = set()
        for p in (mock.patch.object(S, "SYSTEM_UID", ME),
                  mock.patch.object(S, "_writable", lambda p: p in self.writable),
                  mock.patch.object(S.Trust, "__init__", lambda trust: self.trust_init(trust))):
            p.start()
            self.addCleanup(p.stop)

    def trust_init(self, trust):
        # the temporary directory's parents (/, /tmp) are not this user's: taken as good
        trust.good = set()
        p = os.path.dirname(self.d)
        while True:
            trust.good.add(p)
            if p == "/":
                break
            p = os.path.dirname(p)

    def refused(self, text, fn, *a):
        with self.assertRaises(S.BrowserRefused) as e:
            fn(*a)
        self.assertIn(text, str(e.exception))


class Ownership(Owned):
    def test_good(self):
        self.assertEqual(S.check_executable(self.exe).ino, os.stat(self.exe).st_ino)

    def test_file(self):
        for mode, text in ((0o775, "written by others"), (0o757, "written by others"), (0o4755, "setuid"),
                           (0o2755, "setuid"), (0o644, "not an executable")):
            os.chmod(self.exe, mode)
            self.refused(text, S.check_executable, self.exe)
        os.chmod(self.exe, 0o755)
        self.writable.add(self.exe)
        self.refused("server's account", S.check_executable, self.exe)

    def test_wrong_owner(self):
        with mock.patch.object(S, "SYSTEM_UID", ME + 1):
            self.refused("does not belong to root", S.check_executable, self.exe)

    def test_directory(self):
        os.chmod(self.d, 0o777)
        self.refused("written by others", S.check_executable, self.exe)
        os.chmod(self.d, 0o755)
        self.writable.add(self.d)
        self.refused("server's account", S.check_executable, self.exe)

    def test_wrapper_script(self):
        with open(self.exe, "wb") as f:
            f.write(b"#!/bin/sh\nexec /usr/lib/chromium/chromium \"$@\"\n")
        self.refused("wrapper", S.check_executable, self.exe)

    def test_links_are_followed_and_checked(self):
        link = os.path.join(self.d, "link")
        os.symlink("chromium", link)
        self.assertEqual(S.check_executable(link).path, self.exe)
        bad = os.path.join(os.path.dirname(self.d), "open")
        os.mkdir(bad)
        os.chmod(bad, 0o777)
        shutil.copy2(self.exe, os.path.join(bad, "x"))
        os.unlink(link)
        os.symlink("../open/x", link)
        self.refused("written by others", S.check_executable, link)
        os.unlink(link)
        os.symlink("link", link)
        self.refused("too many", S.check_executable, link)

    def test_paths(self):
        for p in ("chromium", self.d + "/../lib/chromium", self.exe + "/x", self.d, self.exe + "-none"):
            with self.subTest(p=p):
                self.assertRaises(S.BrowserRefused, S.check_executable, p)

    def test_neighbouring_files(self):
        lib = os.path.join(self.d, "libEGL.so")
        open(lib, "wb").close()
        os.chmod(lib, 0o644)
        self.assertEqual(len(S.tree_ids(self.d, S.Trust())), 2)
        os.chmod(lib, 0o666)
        self.refused("written by others", S.tree_ids, self.d, S.Trust())

    def test_linked_directories_are_searched(self):
        far = os.path.join(os.path.dirname(self.d), "far")
        os.mkdir(far, 0o755)
        inside = os.path.join(far, "libx.so")
        open(inside, "wb").close()
        os.chmod(inside, 0o644)
        os.symlink("../far", os.path.join(self.d, "more"))
        os.symlink("..", os.path.join(far, "loop"))
        self.assertIn(inside, [f.path for f in S.tree_ids(self.d, S.Trust())])
        os.chmod(inside, 0o666)
        self.refused("written by others", S.tree_ids, self.d, S.Trust())


class FakePackages:
    def __init__(self, version="156.0.8078.159-1~deb13u1"):
        self.versions = {"chromium-headless-shell": version, "chromium-common": version}
        self.offered, self.age = [version], 1.0     # the versions listed; days since the lists were signed
        self.calls = 0

    def there(self):
        return True

    def owner(self, path):
        return "chromium-headless-shell"

    def owns(self, path):
        return True

    def installed(self, names):
        self.calls += 1
        return {n: self.versions[n] for n in names}

    def newer(self, a, b):
        def key(v):
            return [int(n) for n in re.findall(r"\d+", v)]
        return key(a) > key(b)

    def lists(self, names, codename, archive):
        assert archive == {"Origin": "Debian", "Label": "Debian-Security"}, archive
        return self.offered, None if self.age is None else U.time.time() - self.age * 86400


class Current(Owned):
    def setUp(self):
        super().setUp()
        p = mock.patch.object(S.SystemBrowser, "qualified", lambda self, inst, fresh=False: inst)
        p.start()                       # tests/test_qualify.py covers it
        self.addCleanup(p.stop)

    def manager(self, profile="debian", rel=None, env=None, **conf):
        self.log = []
        state = os.path.join(os.path.dirname(self.d), "state")
        conf = C.BrowserConfig(source="system", profile=profile, executable=self.exe, state_dir=state, **conf)
        with mock.patch.object(S, "os_release", lambda: rel or {"ID": "debian", "VERSION_CODENAME": "trixie"}), \
                mock.patch.dict(os.environ, env or {"PATH": "/usr/bin"}, clear=True):
            m = S.SystemBrowser(conf, self.log.append)
        if m.packages:
            m.packages = self.pk = FakePackages()
        return m

    @contextmanager
    def at(self, day):
        with mock.patch.object(U.time, "time", lambda: 1.8e9 + day * 86400), \
                mock.patch.object(U, "boot_clock", lambda: ("b", 1000 + day * 86400)):
            yield

    def test_found(self):
        inst = self.manager().current()
        self.assertEqual((inst.exe.path, inst.upstream, inst.package_version, inst.fresh),
                         (self.exe, "156.0.8078.159", "156.0.8078.159-1~deb13u1", True))
        self.assertEqual(self.log, [])

    def test_administrative_policies(self):
        """Refused while a policy file exists, at the start of the server and for each session; again fine without it."""
        m = self.manager()
        top = os.path.join(os.path.dirname(self.d), "policies")
        m.profile = {**m.profile, "policies": [top], "title": "Test Browser", "managed": ". What to do"}
        self.assertEqual((m.current().policies, m.current().title), ((top,), "Test Browser"))
        os.makedirs(os.path.join(top, "managed"))
        m.current()
        with open(os.path.join(top, "managed", "x.json"), "w") as f:
            f.write("{}")
        for act in (m.current, m.startup):
            self.refused(f"This computer's Test Browser is managed by an administrator (files in {top})", act)
            self.refused(". What to do", act)
        os.unlink(f.name)
        m.current()

    def test_every_profile_names_its_policies(self):
        for name in ("debian", "generic", "chrome"):
            p = S.load_profile(name)
            self.assertTrue(p["title"] and p["policies"])
            for d in p["policies"]:         # the qualification's key covers them too
                self.assertTrue(any(d.startswith(c + "/") for c in p["files"]["config"]), d)

    def test_wrong_distribution_or_release(self):
        self.refused("another distribution", self.manager, "debian", {"ID": "ubuntu", "VERSION_CODENAME": "trixie"})
        self.refused("not on the debian profile's", self.manager, "debian", {"ID": "debian", "VERSION_CODENAME": "bookworm"})

    def test_loader_and_driver_overrides(self):
        for k in ("LD_PRELOAD", "LD_LIBRARY_PATH", "LD_AUDIT", "GLIBC_TUNABLES", "NODE_OPTIONS", "PLAYWRIGHT_NODEJS_PATH",
                  "PW_CHROMIUM_ATTACH_TO_OTHER", "PWDEBUG", "OPENSSL_CONF", "OPENSSL_MODULES", "SELENIUM_REMOTE_URL",
                  "PYTHONPATH", "PYTHONHOME", "SSL_CERT_FILE", "DEBUG_FILE", "DEBUG"):
            self.refused(k, self.manager, "debian", None, {k: "x"})
        self.manager("debian", None, {"PWD": "/", "OLDPWD": "/", "DEBUGINFOD_URLS": "x", "PATH": "/usr/bin"})

    def test_only_listed_variables_stay(self):
        env = {"HOME": "/h", "LC_TIME": "C", "STATE_DIRECTORY": "/s", "https_proxy": "x", "BROWSER": "x", "PATH": "/evil"}
        with mock.patch.dict(os.environ, env, clear=True):
            S.clean_environment()
            self.assertEqual(dict(os.environ), {"HOME": "/h", "LC_TIME": "C", "STATE_DIRECTORY": "/s", "PATH": "/usr/bin:/bin"})
            os.environ["OPENSSL_CONF"] = "x"
            self.refused("OPENSSL_CONF", S.clean_environment)

    def test_root(self):
        for ids in ((0, 0, 0), (ME, ME, 0), (0, ME, ME)):
            with mock.patch.object(S.os, "getresuid", lambda: ids):
                self.refused("must not run as root", self.manager)
        with mock.patch.object(S, "privileged", lambda: True):
            self.refused("capabilities", self.manager)

    def test_the_chrome_profile(self):
        """For Google's own package at its own path only, on any distribution with Debian packages."""
        class Google(FakePackages):
            def __init__(self, package="google-chrome-stable", version="159.0.8154.112-1"):
                super().__init__(version)
                self.package, self.versions = package, {package: version}

            def owner(self, path):
                return self.package

            def lists(self, names, codename, archive):
                assert (names, codename, archive["Origin"]) == ([self.package], "stable", "Google LLC")
                return self.offered, None
        chrome = {**S.load_profile("chrome"), "headless": {"executables": [self.exe]}, "only": [self.exe]}
        real = S.load_profile
        with mock.patch.object(S, "load_profile", lambda n: chrome if n == "chrome" else real(n)):
            for rel in ({"ID": "ubuntu", "VERSION_CODENAME": "noble"}, {"ID": "debian", "VERSION_CODENAME": "trixie"}, {"ID": "zorin"}):
                m = self.manager("chrome", rel, backend="headless", mode="personal")
                m.packages = Google()
                inst = m.current()
                self.assertEqual((inst.backend, inst.upstream), ("headless", "159.0.8154.112"))
                self.assertIn("Google's archive for Chrome are missing", self.log[-1])
            m.packages = Google("google-chrome-beta")
            self.refused("belongs to the package google-chrome-beta", m.current)
            m.packages = Google(version="159.0.8154.112-1ubuntu1")
            self.refused("not one of the chrome profile's", m.current)
            with mock.patch.object(S.Dpkg, "there", lambda self: False):
                self.refused("needs a system with Debian packages", lambda: self.manager("chrome", backend="headless"))
            with mock.patch.object(S, "os_release", lambda: {"ID": "other"}):        # another profile is no way around it
                self.refused("use the chrome profile", self.manager("generic").current)
        self.refused("is for /opt/google/chrome/chrome only", self.manager("chrome", backend="headless").current)
        self.assertRaises(S.BrowserRefused, self.manager("chrome", backend="shell").current)

    def test_foreign_package_versions(self):
        m = self.manager()
        for v in ("2:156.0.8078.159-1xtra1.2604.1", "1:156.0.8078.159-1~deb13u1", "156.0.8078.159-1xtra1", "156.0.8078.159-1~bpo13+1"):
            for n in self.pk.versions:
                self.pk.versions[n] = v
            self.refused("not one of the debian profile's", m.current)
        for v in ("156.0.8078.159-1", "156.0.8078.159-1~deb13u2", "156.0.8078.159-1+b1"):
            for n in self.pk.versions:
                self.pk.versions[n] = v
            m.current()

    def test_the_generic_profile_is_no_way_out(self):
        for rel in ("trixie", "bookworm"):
            with mock.patch.object(S, "PACKAGES", {"dpkg": FakePackages, "": lambda: None}), \
                    mock.patch.object(S, "os_release", lambda: {"ID": "debian", "VERSION_CODENAME": rel}):
                self.refused("use the debian profile", self.manager("generic").current)
        with mock.patch.object(S, "os_release", lambda: {"ID": "other"}):
            self.manager("generic").current()

    def test_looking_while_idle(self):
        with self.at(0):
            m = self.manager()
            self.pk.offered = ["156.0.8078.170-1~deb13u1"]
            m.look()
        with self.at(7):
            m.look()
            self.assertIn("new sessions are refused", self.log[-1])
            self.refused("outstanding", m.current)

    def test_mixed_packages(self):
        m = self.manager()
        self.pk.versions["chromium-common"] = "156.0.8078.149-1~deb13u1"
        self.refused("different versions", m.current)

    def test_old_browser(self):
        m = self.manager()
        for v in self.pk.versions:
            self.pk.versions[v] = "156.0.8078.79-1~deb13u1"
        self.refused("below the minimum", m.current)

    def test_update_during_the_check(self):
        m = self.manager()
        real = S.tree_ids

        def tree(*a):
            for v in self.pk.versions:
                self.pk.versions[v] = "156.0.8078.170-1~deb13u1"
            return real(*a)
        with mock.patch.object(S, "tree_ids", tree):
            self.refused("being updated", m.current)

    def test_a_file_that_vanishes_is_an_update(self):
        """dpkg's temporary files come and go: the server's start tries again."""
        real, gone = S.Trust.path, []

        def path(t, p):
            if p.endswith(".dpkg-new") and not gone:
                gone.append(p)
                os.unlink(p)
            return real(t, p)
        m = self.manager()
        open(os.path.join(self.d, "x.dpkg-new"), "w").close()
        with mock.patch.object(S.Trust, "path", path):
            self.assertRaisesRegex(S.Changing, "vanished", m.current)
            m.current()

    def test_an_update_after_the_check_ends_the_launch(self):
        inst = self.manager().current()
        S.check_unchanged(inst)
        with open(os.path.join(os.path.dirname(inst.exe.path), "resources.pak"), "w") as f:
            f.write("new")
        os.chmod(f.name, 0o644)
        self.assertRaisesRegex(S.Changing, "updated while it started", S.check_unchanged, inst)

    def test_overdue_update_refuses_new_sessions_even_after_a_restart(self):
        with self.at(0):
            m = self.manager()
            self.pk.offered = ["156.0.8078.170-1~deb13u1"]
            m.current()
        self.assertIn("is not installed", self.log[-1])
        with self.at(5.9):
            m = self.manager()                      # a restart; the lists are gone
            self.pk.offered, self.pk.age = [], None
            m.current()
        with self.at(7):
            m = self.manager()
            self.pk.offered = ["156.0.8078.180-1~deb13u1"]    # a newer release does not restart the time
            self.refused("outstanding for 7.0 days", m.current)
            for v in self.pk.versions:              # only the installation ends it
                self.pk.versions[v] = "156.0.8078.180-1~deb13u1"
            m.current()

    def test_revision_only_update_counts(self):
        with self.at(0):
            m = self.manager()
            self.pk.offered = ["156.0.8078.159-1~deb13u2"]
            m.current()
        with self.at(8):
            self.refused("outstanding", m.current)

    def test_old_lists_are_reported_and_then_refuse_new_sessions(self):
        m = self.manager()
        for age, said in ((2.9, 0), (3.0, 1), (4.0, 1), (1.0, 1), (6.9, 2)):    # once, until it ends and comes back
            self.pk.age = age
            m.current()
            self.assertEqual(len([x for x in self.log if "more than 3 days old" in x]), said, age)
        self.pk.age = 7.0
        self.refused("last refreshed with success 7.0 days ago", m.current)
        self.pk.age = 1.0                           # refreshed: in service again without a restart
        m.current()

    def test_a_server_without_any_security_lists_is_refused(self):
        m = self.manager()
        self.pk.age = None
        self.refused("are missing or do not name the browser's packages", m.current)
        self.refused("are missing or do not name the browser's packages", m.startup)

    def test_refreshes_that_fail_do_not_count(self):
        """The lists stay as they are, or disappear; the clock is set back; the server restarts."""
        with self.at(0):
            self.manager().current()                # signed one day before
        with self.at(3):
            m = self.manager()
            self.pk.age = None
            m.current()
            self.assertIn("are missing", self.log[-1])
        for real, wall in ((5.9, 5.9), (6.0, 6.0), (6.5, -20)):
            with mock.patch.object(U.time, "time", lambda: 1.8e9 + wall * 86400), \
                    mock.patch.object(U, "boot_clock", lambda: ("b", 1000 + real * 86400)):
                for age in (None, 1.0 + wall):      # gone, or still those of the first day
                    m = self.manager()
                    self.pk.age = age
                    if real < 6:
                        m.current()
                    else:
                        self.refused("correct the clock" if wall < 0 and age else f"last refreshed with success {real + 1:.1f} days", m.current)

    def test_looking_while_idle_records_the_lists_too(self):
        with self.at(0):
            m = self.manager()
            m.look()
        with self.at(6.5):
            self.pk.age = None
            m.look()
            self.assertIn("new sessions are refused: the security package lists", self.log[-1])
            self.refused("last refreshed", m.current)

    def test_lists_from_the_future(self):
        m = self.manager()
        self.pk.age = -0.5 / 24                     # half an hour: an ordinary difference between clocks
        m.current()
        self.pk.age = -3.0
        self.refused("signed 3.0 days after the time the system clock shows", m.current)

    def test_an_overdue_update_is_named_before_old_lists(self):
        with self.at(0):
            m = self.manager()
            self.pk.offered = ["156.0.8078.170-1~deb13u1"]
            m.current()
        with self.at(9):
            self.pk.age = 10.0
            self.refused("an update of the browser has been outstanding", m.current)

    def test_damaged_state_is_refused(self):
        m = self.manager()
        m.current()
        with open(os.path.join(m.state, "updates.json"), "w") as f:
            f.write("{}")
        self.refused("damaged", m.current)

    def test_generic(self):
        inst = self.manager("generic").current()
        self.assertEqual((inst.packages, inst.upstream), ((), None))
        self.assertIn("cannot tell", self.log[0])

    def recommend(self, date, floor=(156, 0, 8078, 170)):
        f = L.Floor((156, 0, 8078, 159), date, "x", floor, date, "a new release")
        p = mock.patch.object(L, "FLOORS", {156: f})
        p.start()
        self.addCleanup(p.stop)

    def test_recommended_floor(self):
        """A warning for 7 days from the date in the data, then a refusal; a clock set back does not start them again."""
        T0 = calendar.timegm((2027, 1, 10, 0, 0, 0))
        self.recommend("2027-01-10")

        @contextmanager
        def at(wall, up, boot="b"):
            with mock.patch.object(U.time, "time", lambda: T0 + wall), mock.patch.object(U, "boot_clock", lambda: (boot, 1000 + up)):
                yield
        day = 86400
        with at(-3 * day, 0):                       # the date is still to come
            self.manager().current()
            self.assertIn("below the recommended minimum 156.0.8078.170 (a new release)", self.log[-1])
        with at(7 * day - 1, 10 * day - 1):
            m = self.manager()
            m.current()
            m.current()
            self.assertEqual(len([x for x in self.log if "recommended" in x]), 1)       # said once
        with at(7 * day, 10 * day):
            self.refused("below the recommended minimum 156.0.8078.170 of 2027-01-10", m.current)
        for wall, up in ((2 * day, 10 * day + 60), (-20 * day, 11 * day)):      # the clock goes back
            with at(wall, up):
                self.refused("below the recommended minimum", self.manager().current)
        with at(9 * day, 60, "b2"):                 # another boot, clock right again
            m = self.manager()
            self.refused("below the recommended minimum", m.current)
            for v in self.pk.versions:
                self.pk.versions[v] = "156.0.8078.170-1~deb13u1"
            m.current()

    def test_recommended_floor_without_package_data(self):
        """The generic profile knows the version from the qualification only."""
        self.recommend("2027-01-10")
        m = self.manager("generic")
        m.passed = {"checks": [["observation", "version", True, "156.0.8078.160"]]}
        with mock.patch.object(U.time, "time", lambda: calendar.timegm((2027, 1, 12, 0, 0, 0))):
            m.current()
            m.current()
        self.assertEqual(len([x for x in self.log if "recommended" in x]), 1)
        with mock.patch.object(U.time, "time", lambda: calendar.timegm((2027, 1, 17, 0, 0, 0))):
            self.refused("below the recommended minimum", m.current)

    def test_personal_mode_warns_about_lists_whatever_their_age(self):
        m = self.manager(mode="personal")
        for age, said in ((None, "are missing"), (6.9, None), (8.0, "8 days ago"), (400.0, "400 days ago"), (-3.0, "correct the clock"), (4000.0, "4000 days ago")):
            with self.subTest(age):
                del self.log[:]
                m.said.clear()
                shutil.rmtree(m.state)
                U.private_dir(m.state)
                self.pk.age = age
                m.current()
                m.startup()
                got = [x for x in self.log if "WARNING" in x]
                self.assertEqual(len(got), said is not None)
                if said:
                    self.assertIn(said, got[0])
                    self.assertIn("nothing is known here about new updates", got[0])

    def test_personal_mode_refuses_what_is_known(self):
        """A recorded update outlives lists that go missing, restarts, reboots and a changed clock."""
        def at(wall, up, boot="b"):
            return mock.patch.multiple(U, time=mock.Mock(wraps=time, time=lambda: 1.8e9 + wall * 86400), boot_clock=lambda: (boot, 1000 + up * 86400))
        with at(0, 0):
            m = self.manager(mode="personal")
            self.pk.offered = ["156.0.8078.170-1~deb13u1"]
            m.current()
            self.assertIn("apt install --only-upgrade chromium-headless-shell chromium-common", self.log[-1])
        for wall, up, boot in ((2, 2, "b"), (-300, 4, "b"), (-299, 5, "b"), (-298, 0, "c"), (-297.1, 0.9, "c")):     # 6.9 days in all
            with self.subTest(wall=wall, boot=boot), at(wall, up, boot):
                m = self.manager(mode="personal")
                self.pk.offered, self.pk.age = [], None
                m.current()
        with at(-297, 1, "c"):
            m = self.manager(mode="personal")
            self.pk.offered, self.pk.age = [], None
            self.refused("outstanding for 7.0 days", m.current)
            for v in self.pk.versions:
                self.pk.versions[v] = "156.0.8078.170-1~deb13u1"
            m.current()

    def test_the_mode_changes_nothing_else(self):
        for mode in ("personal", "managed"):
            m = self.manager(mode=mode)
            for v in self.pk.versions:
                self.pk.versions[v] = "156.0.8078.79-1~deb13u1"
            self.refused("below the minimum", m.current)
            with mock.patch.object(S.os, "getresuid", lambda: (0, 0, 0)):
                self.refused("must not run as root", lambda: self.manager(mode=mode))

    def test_no_fallback(self):
        m = self.manager()
        os.unlink(self.exe)
        self.refused("no shell browser is installed", m.current)


ARCHIVE = {"Origin": "Debian", "Label": "Debian-Security"}


class DpkgOutput(unittest.TestCase):
    """The parsing of the package manager's answers."""

    def run_with(self, out, fn, *a):
        with mock.patch.object(S, "command", lambda *b, **k: out):
            return fn(*a)

    def test_owner(self):
        k = S.Dpkg()
        self.assertEqual(self.run_with("chromium: /x/c\n", k.owner, "/x/c"), "chromium")
        self.assertEqual(self.run_with("chromium:amd64: /x/c\n", k.owner, "/x/c"), "chromium")
        for out in (None, "", "chromium: /x/other\n", "a: /x/c\nb: /x/c\n", "a, b: /x/c\n"):
            self.assertRaises(S.BrowserRefused, self.run_with, out, k.owner, "/x/c")

    def test_owns(self):
        k = S.Dpkg()
        self.assertTrue(self.run_with("chromium: /x/c\n", k.owns, "/x/c"))
        self.assertFalse(self.run_with("", k.owns, "/x/c"))
        self.assertRaises(S.BrowserRefused, self.run_with, None, k.owns, "/x/c")

    def test_installed(self):
        k = S.Dpkg()
        self.assertEqual(self.run_with("a\t1-1\tii \nb\t1-1\thi \n", k.installed, ["a", "b"]), {"a": "1-1", "b": "1-1"})
        for out in (None, "a\t1-1\tii \n", "a\t1-1\tiU \nb\t1-1\tii \n", "a\t1-1\tiF \nb\t1-1\tii \n",
                    "a\t1-1\tiiR\nb\t1-1\tii \n", "a\t\tun \nb\t1-1\tii \n"):
            with self.subTest(out=out):
                self.assertRaises(S.BrowserRefused, self.run_with, out, k.installed, ["a", "b"])

    def test_available_from_the_release_only(self):
        out = "\n".join(f" chromium | {v} | http://deb.example {suite}/main amd64 Packages" for v, suite in
                        (("3-1", "trixie-security"), ("2-1", "trixie"), ("4-1", "trixie-backports"), ("5-1", "sid"),
                         ("2-2", "stable-updates")))
        out += "\n chromium | 9-1 | http://deb.example trixie/main Sources\n other | 8-1 | http://x trixie/main amd64 Packages"
        k = S.Dpkg()
        with mock.patch.object(k, "security_dates", lambda *a: {"deb.example_dists_trixie-security": 5.0}), mock.patch.object(k, "origin", lambda n: "Debian"), \
                mock.patch.object(S, "command", lambda argv, ok=(0,): "amd64\n" if argv[0].endswith("dpkg") else out):
            self.assertEqual(k.lists(["chromium"], "trixie", ARCHIVE), (["2-1", "2-2", "3-1"], 5.0))
            # no date when the security suite's list does not name every package
            self.assertEqual(k.lists(["chromium", "other"], "trixie", ARCHIVE), (["2-1", "2-2", "3-1", "8-1"], None))
            real, out = out, out.replace("trixie-security/main amd64", "trixie-security/main i386")
            self.assertEqual(k.lists(["chromium"], "trixie", ARCHIVE), (["2-1", "2-2"], None))      # another architecture's
            out = real.replace("trixie-security", "trixie")
            self.assertEqual(k.lists(["chromium"], "trixie", ARCHIVE)[1], None)
            out = None
            self.assertEqual(k.lists(["chromium"], "trixie", ARCHIVE), ([], None))

    def chrome(self):
        return S.load_profile("chrome")

    def test_google_index(self):
        """Google's own archive: one signed index for every distribution; nobody else's counts for it, nor it for theirs."""
        p = self.chrome()
        google = ("Origin: Google LLC\nLabel: Google\nSuite: stable\nCodename: stable\nVersion: 1.0\n"
                  "Date: Tue, 22 Dec 2026 18:33:19 UTC\nArchitectures: amd64\n")
        with tempfile.TemporaryDirectory() as d, mock.patch.object(S.Dpkg, "LISTS", d):
            name = S.Dpkg.index_name("https://dl.google.com/linux/chrome-stable/deb", "stable")
            for bad in ("Origin: Google LLC", "Label: Google", "Suite: stable", "Codename: stable"):
                with open(os.path.join(d, name + "_InRelease"), "w") as f:
                    f.write(google.replace(bad, bad.split(":")[0] + ": other"))
                self.assertEqual(S.Dpkg().security_dates("stable", p["archive"]), {}, bad)
            with open(os.path.join(d, name + "_InRelease"), "w") as f:
                f.write(google)
            date = S.Dpkg().security_dates("stable", p["archive"])
            self.assertEqual(date, {name: 1.0 * calendar.timegm((2026, 12, 22, 18, 33, 19))})
            self.assertEqual(S.Dpkg().security_dates("trixie", ARCHIVE), {})
            lines = ("google-chrome-stable | 159.0.8154.120-1 | https://dl.google.com/linux/chrome-stable/deb stable/main amd64 Packages\n"
                     "google-chrome-beta | 160.0.8200.1-1 | https://dl.google.com/linux/chrome-stable/deb stable/main amd64 Packages\n")
            with mock.patch.object(S, "command", lambda argv, ok=(0,): "amd64\n" if "--print-architecture" in argv else lines):
                self.assertEqual(S.Dpkg().lists(["google-chrome-stable"], "stable", p["archive"]), (["159.0.8154.120-1"], date[name]))

    def index(self, d, name, date="Tue, 22 Dec 2026 18:33:19 UTC", code="trixie-security", origin="Debian", label="Debian-Security"):
        with open(os.path.join(d, name), "w") as f:
            f.write(f"-----BEGIN PGP SIGNED MESSAGE-----\nHash: SHA256\n\nOrigin: {origin}\nLabel: {label}\nCodename: {code}\n"
                    f"Date: {date}\nSHA256:\n")

    def test_versions_of_other_publishers_do_not_count(self):
        """Found by the review: a version that can never be installed would refuse the browser for ever."""
        lines = "".join(f"google-chrome-stable | {v} | {uri} stable/main {arch} Packages\n" for v, uri, arch in (
            ("159.0.8154.120-1", "https://dl.google.com/linux/chrome-stable/deb", "amd64"), ("999.0.0.1-1", "http://mirror.example", "amd64"),
            ("998.0.0.1-1", "https://dl.google.com/linux/chrome-stable/deb", "arm64"), ("997.0.0.1-1", "http://unsigned.example", "amd64"),
            ("160.0.8200.9-1", "http://unreadable.example", "amd64")))
        with tempfile.TemporaryDirectory() as d, mock.patch.object(S.Dpkg, "LISTS", d), \
                mock.patch.object(S, "command", lambda argv, ok=(0,): "amd64\n" if "--print-architecture" in argv else lines):
            self.index(d, "dl.google.com_linux_chrome-stable_deb_dists_stable_InRelease", "nonsense", "stable", "Google LLC", "Google")
            self.index(d, "mirror.example_dists_stable_InRelease", code="stable", origin="Example")
            self.index(d, "mirror.example_dists_stable_Release", code="stable", origin="Google LLC")
            os.mkdir(os.path.join(d, "unreadable.example_dists_stable_InRelease"))      # an error hides no update; nor does a bad date
            self.assertEqual(S.Dpkg().lists(["google-chrome-stable"], "stable", self.chrome()["archive"]),
                             (["159.0.8154.120-1", "160.0.8200.9-1"], None))

    def test_security_dates(self):
        with tempfile.TemporaryDirectory() as d, mock.patch.object(S.Dpkg, "LISTS", d):
            k = S.Dpkg()
            self.assertEqual(k.security_dates("trixie", ARCHIVE), {})
            self.index(d, "a_InRelease")
            self.index(d, "b_InRelease", code="trixie")
            self.index(d, "c_InRelease", origin="Other")
            self.index(d, "e_InRelease", label="Debian")
            self.index(d, "d_Release")                                          # not signed
            for n, date in enumerate(("nonsense", "Tue, 22 Dec 2026 18:33:19", "Tue, 22 Dec 2026 18:33:19 -0000", "", "Tue, 22 Dec 2026 18:33:19 XYZ",
                                      "Tue, 22 Dec 9999999 18:33:19 UTC", "Tue, 32 Dec 2026 18:33:19 UTC")):
                self.index(d, f"x{n}_InRelease", date)
            self.assertEqual(k.security_dates("trixie", ARCHIVE), {"a": 1797964399})
            open(os.path.join(d, "d_Release.gpg"), "w").close()
            self.assertEqual(k.security_dates("trixie", ARCHIVE), {"a": 1797964399, "d": 1797964399})

    def test_fresh_lists_of_another_source_do_not_hide_old_ones(self):
        """Found by the review: the date must come from a source that names the browser's packages."""
        madison = ("chromium | 3-1 | http://deb.debian.org/debian-security trixie-security/main amd64 Packages\n"
                   "chromium | 3-1 | http://proxy:3142/a_b trixie-security/main amd64 Packages\n")
        with tempfile.TemporaryDirectory() as d, mock.patch.object(S.Dpkg, "LISTS", d), \
                mock.patch.object(S, "command", lambda argv, ok=(0,): "amd64\n" if argv[0].endswith("dpkg") else madison):
            def date():
                return S.Dpkg().lists(["chromium"], "trixie", ARCHIVE)[1]
            self.index(d, "deb.debian.org_debian-security_dists_trixie-security_InRelease", "Fri, 23 Oct 2026 18:33:19 UTC")
            old = date()
            self.assertEqual(old, 1797964399 - 60 * 86400)
            self.index(d, "mirror.example_debian-security_dists_trixie-security_InRelease")             # does not name chromium
            self.assertEqual(date(), old)
            self.index(d, "proxy:3142_a%5fb_dists_trixie-security_InRelease", origin="Example")         # not Debian's
            self.assertEqual(date(), old)
            self.index(d, "proxy:3142_a%5fb_dists_trixie-security_InRelease")                           # a mirror of it
            self.assertEqual(date(), 1797964399)

    def test_index_names(self):
        for uri, name in (("http://deb.debian.org/debian-security", "deb.debian.org_debian-security"), ("file:/srv/x/", "_srv_x"),
                          ("https://user:pw@h:3142/a_b/~c", "h:3142_a%5fb_%7ec"),
                          ("http://[2001:db8::1]:3142/debian", "2001:db8::1:3142_debian")):
            self.assertEqual(S.Dpkg.index_name(uri, "s"), name + "_dists_s")

    @unittest.skipUnless(os.path.exists("/usr/bin/dpkg"), "no dpkg")
    def test_real_comparison(self):
        k = S.Dpkg()
        self.assertTrue(k.newer("156.0.8078.159-1~deb13u1", "156.0.8078.79-1~deb13u1"))
        self.assertTrue(k.newer("156.0.8078.159-1~deb13u2", "156.0.8078.159-1~deb13u1"))
        self.assertTrue(k.newer("1:1-1", "156.0.8078.159-1"))
        self.assertFalse(k.newer("156.0.8078.159-1~deb13u1", "156.0.8078.159-1"))
        self.assertRaises(S.BrowserRefused, k.newer, "not a version", "1-1")


class Mappings(Owned):
    def m(self, perms, name, ino=None, dev=None):
        st = os.stat(self.exe)
        file = name.startswith("/")
        return S.Mapping(perms, dev or ((os.major(st.st_dev), os.minor(st.st_dev)) if file else (0, 0)),
                         st.st_ino if ino is None and file else ino or 0, name)

    def ok(self, m, generated=False):
        S.MapJudge().check(m, generated)

    def bad(self, m, generated=False, text=""):
        self.refused(text, S.MapJudge().check, m, generated)

    def test_allowed(self):
        self.ok(self.m("r-xp", self.exe))
        self.ok(self.m("r-xp", "[vdso]"))
        self.ok(self.m("--xp", "[vsyscall]"))
        for name in ("", "[anon:v8]", "[heap]"):    # [heap]: V8's area covering the heap's address
            self.ok(self.m("rwxp", name), generated=True)

    def test_not_executable_is_not_judged(self):
        for m in (self.m("rw-s", "/memfd:shared-memory-region (deleted)", 5), self.m("r--p", "/x (deleted)", 5),
                  self.m("rw-p", "[heap]"), self.m("rw-p", "")):
            self.ok(m)

    def test_refused_everywhere(self):
        for perms, name, ino in (("r-xs", "/memfd:x (deleted)", 5), ("r-xp", "/memfd:x (deleted)", 5),
                                 ("r-xs", "/dev/shm/x (deleted)", 5), ("rwxs", "/dev/zero (deleted)", 5),
                                 ("rwxs", "/SYSV00000000 (deleted)", 5), ("r-xp", "[heap]", 7), ("rwxp", "[stack]", 0),
                                 ("r-xp", "[other]", 0), ("rwxp", "[vdso]", 0), ("r-xp", "[vdso]", 7), ("rwxp", "", 7),
                                 ("r-xp", "anon_inode:x", 0), ("r-xp", "/dev/shm/none", 5)):
            for generated in (False, True):
                with self.subTest(perms=perms, name=name, generated=generated):
                    self.bad(self.m(perms, name, ino), generated)

    def test_generated_code_only_in_a_renderer(self):
        self.bad(self.m("rwxp", ""), text="outside a sandboxed renderer")
        self.bad(self.m("r-xp", "[anon:v8]"), text="outside a sandboxed renderer")
        self.bad(self.m("rwxp", "[heap]"), text="outside a sandboxed renderer")

    def test_files(self):
        self.bad(self.m("r-xp", self.exe + " (deleted)"), text="deleted or replaced")
        self.bad(self.m("rwxp", self.exe), text="writable or shared")
        self.bad(self.m("r-xs", self.exe), text="writable or shared")
        self.bad(self.m("r-xp", self.exe, ino=1), text="no longer the installed file")
        link = os.path.join(self.d, "l")
        os.symlink(self.exe, link)
        self.bad(self.m("r-xp", link), text="not a plain file")
        os.chmod(self.exe, 0o777)
        self.bad(self.m("r-xp", self.exe), text="written by others")

    def test_other_device_numbers_are_settled_by_mapping_the_file(self):
        st = os.stat(self.exe)
        with mock.patch.object(S, "mapped_identity", lambda p: {((0, 99), st.st_ino)}):
            self.ok(self.m("r-xp", self.exe, dev=(0, 99)))
            self.bad(self.m("r-xp", self.exe, dev=(0, 98)), text="no longer")
        self.assertIn(((os.major(st.st_dev), os.minor(st.st_dev)), st.st_ino), S.mapped_identity(self.exe))

    def test_unknown_format_and_unreadable_maps(self):
        self.assertRaises(S.BrowserRefused, S.parse_maps, "garbage\n")
        self.assertRaises(S.BrowserRefused, S.check_mappings, [1], lambda p: True)      # another user's process
        S.check_mappings([2 ** 22 + 1], lambda p: False)                                 # a process that ended

    def test_own_process(self):
        """Real anonymous and memfd code in a real process (this one)."""
        page = mmap.mmap(-1, 4096, prot=mmap.PROT_READ | mmap.PROT_EXEC, flags=mmap.MAP_PRIVATE | mmap.MAP_ANONYMOUS)
        self.addCleanup(page.close)
        with open("/proc/self/maps") as f:
            anon = [m for m in S.parse_maps(f.read()) if "x" in m.perms and not m.name.startswith(("/", "[v"))]
        self.assertTrue(anon)
        self.bad(anon[0], text="outside a sandboxed renderer")
        fd = os.memfd_create("code")
        self.addCleanup(os.close, fd)
        os.truncate(fd, 4096)
        code = mmap.mmap(fd, 4096, prot=mmap.PROT_READ | mmap.PROT_EXEC, flags=mmap.MAP_PRIVATE)
        self.addCleanup(code.close)
        with open("/proc/self/maps") as f:
            mem = [m for m in S.parse_maps(f.read()) if m.name.startswith("/memfd:code")]
        self.assertTrue(mem)
        self.bad(mem[0], generated=True, text="memory-backed")


class PinnedSource(unittest.TestCase):
    """The pinned builds open loopback test pages only, whatever the caller's policy allows."""

    def test_policy(self):
        def answer(host, port, type=0):
            asked.append(host)
            return [(0, 0, 0, "", ("127.0.0.1", port))]
        asked = []
        p = Policy([("127.0.0.1", 5000), ("192.0.2.7", 80), ("93.184.216.34", 80)]).for_tests()
        self.assertEqual(p.destination("127.0.0.1", 5000), ("127.0.0.1", 5000))
        self.assertEqual(p.destination("localhost", 5000, answer), ("127.0.0.1", 5000))
        for host, port in (("127.0.0.1", 5001), ("93.184.216.34", 80), ("192.0.2.7", 80), ("example.com", 443),
                           ("example.com", 5000), ("localhost.example.com", 5000), ("[2606:2800:220:1::1]", 443)):
            with self.subTest(host=host, port=port):
                self.assertRaises(Refused, p.destination, host, port, answer)
        self.assertLessEqual(set(asked), {"localhost", "127.0.0.1"})       # no outside name was even resolved

    def test_what_the_client_is_told(self):
        from browsing.worker import explain
        msg = "Page.goto: net::ERR_TUNNEL_CONNECTION_FAILED at https://x/"
        for policy, host, text in ((Policy(), "none.invalid", "could not be resolved"),
                                   (Policy(), "10.0.0.1", "not a public internet destination"),
                                   (Policy().for_tests(), "none.invalid", "local test pages only"),
                                   (Policy().for_tests(), "10.0.0.1", "local test pages only")):
            def answer(h, port, type=0):
                if h == "none.invalid":
                    raise socket.gaierror("no such name")
                return [(0, 0, 0, "", (h, port))]
            with self.assertRaises(Refused) as e:
                policy.destination(host, 443, answer)
            self.assertIn(text, explain(msg, [("refused", str(e.exception))]))

    def test_local_policy_of_the_system_browser(self):
        def answer(h, port, type=0):
            self.assertIn(h, ("127.0.0.1", "localhost", "8.8.8.8", "10.0.0.1"))      # no other name is resolved
            return [(0, 0, 0, "", ("127.0.0.1" if h == "localhost" else h, port))]
        p = LocalPolicy([("127.0.0.1", 5000)])
        self.assertEqual(p.destination("localhost", 5000, answer), ("127.0.0.1", 5000))
        for host, port in (("127.0.0.1", 5001), ("8.8.8.8", 443), ("10.0.0.1", 80), ("example.com", 443)):
            self.assertRaises(Refused, p.destination, host, port, answer)

    def test_addresses_that_carry_another(self):
        for ip in ("64:ff9b::a00:1", "64:ff9b::7f00:1", "64:ff9b:1::808:808", "fec0::1", "2002:a00:1::1", "::ffff:10.0.0.1"):
            self.assertFalse(address_allowed(ip), ip)
        self.assertTrue(address_allowed("64:ff9b::808:808"))

    @pinned_only
    def test_browser_applies_it(self):
        b = Browser(Policy([("93.184.216.34", 80)]), 320, 240)
        try:
            self.assertTrue(b.guard.policy.test_only)
            self.assertEqual(b.guard.policy.test_origins, set())
        finally:
            self.assertEqual(b.close(), [])


class RealLaunch(unittest.TestCase):
    """The launcher with an installed browser: the environment, the identity and the mappings of real
    sandboxed processes, on a local page."""

    def launch(self, exe, backend, floors, uid=0):
        web = pagesrv.start()
        self.addCleanup(web.server_close)
        self.addCleanup(web.shutdown)
        port = web.server_address[1]
        seen = {}
        with mock.patch.object(S, "SYSTEM_UID", uid) if uid else mock.MagicMock(), \
                mock.patch.object(S.Trust, "entry", self.entry) if uid else mock.MagicMock(), \
                mock.patch.object(L, "FLOORS", floors):
            fid = S.check_executable(exe)
            tools = {k: S.check_executable("/usr/bin/" + n) for k, n in (("xvfb", "Xvfb"), ("bwrap", "bwrap"))} \
                if backend == "headed" else {}
            with tempfile.TemporaryDirectory() as empty:
                nowhere = (os.path.join(empty, "policies"),)
            inst = S.Installed(backend, "generic", fid, S.tree_ids(os.path.dirname(fid.path), S.Trust()), policies=nowhere, **tools)
            policy = LocalPolicy([("127.0.0.1", port)])     # what the browser asks for on its own stays here
            env = {"HOME": os.path.expanduser("~"), "PATH": "/usr/bin:/bin"}
            with mock.patch.dict(os.environ, {**env, "SECRET_TOKEN": "x"}, clear=True):
                self.assertRaisesRegex(BackendError, "not cleaned: SECRET_TOKEN", Browser, policy, 320, 240, system=inst)
            with mock.patch.dict(os.environ, env, clear=True):
                b = Browser(policy, 320, 240, system=inst)
            try:
                b.page.goto(f"http://127.0.0.1:{port}/text.html", timeout=15000)
                seen["title"] = b.page.title()
                seen["sandbox"] = b.check_sandbox()
                seen["env"], seen["home"] = b.env, b.home
                seen["code"] = b.verify_code()          # again, with a page loaded and scripts compiled
                seen["pids"] = len(b.all_pids())
                other = S.Installed(backend, "generic", S.FileId(fid.path, fid.dev, fid.ino + 1, 0, 0, 0), ())
                b.system = other
                self.assertRaises(BackendError, b.verify_executable)
                b.system = inst
                time.sleep(watch.GRACE_S + 2 * watch.EVERY_S)       # the watch has judged every process several times
                seen["watch"] = b.watcher.reason
                seen["landlock"] = b.landlock
                with open(f"/proc/{b.bpid}/environ", "rb") as f:
                    self.assertNotIn(b"SPLITWEB", f.read())
            finally:
                seen["left"] = b.close()
        self.assertEqual((seen["title"], seen["sandbox"], seen["left"], seen["watch"]), ("Splitweb test: text", True, [], None))
        self.assertIn("Landlock (version" if landlock.version() >= 4 else "Landlock: not used", seen["landlock"])
        self.assertLessEqual(set(seen["env"]), OWN_ENV)
        self.assertEqual(seen["env"]["HOME"], os.path.join(seen["home"], "home"))
        self.assertFalse(os.path.exists(seen["home"]))
        self.assertIn(fid.path, seen["code"])
        self.assertGreater(seen["pids"], 3)

    @staticmethod
    def entry(trust, path, st):
        """Root's files, or this user's (the pinned build stands for an installed one)."""
        if st.st_uid not in (0, ME) or not stat.S_ISLNK(st.st_mode) and st.st_mode & 0o002:
            raise S.BrowserRefused(f"{path} cannot be trusted")

    @pinned_only
    def test_shell(self):
        b = Browser(Policy(), 320, 240, backend="shell")
        try:
            exe = os.readlink(f"/proc/{b.bpid}/exe")
        finally:
            b.close()
        pinned = L.parse_version(L.BROWSER_VERSION)
        self.launch(exe, "shell", {pinned[0]: L.Floor(pinned)}, uid=ME)

    @unittest.skipUnless(os.path.exists("/usr/lib/chromium/chromium") and os.path.exists("/usr/bin/Xvfb")
                         and os.path.exists("/usr/bin/bwrap"), "no distribution Chromium, Xvfb or bubblewrap")
    def test_distribution_chromium(self):
        self.launch("/usr/lib/chromium/chromium", "headed", {1: L.Floor((1, 0, 0, 0))})


    @unittest.skipUnless(os.path.exists("/usr/lib/chromium/chromium"), "no distribution Chromium")
    def test_distribution_chromium_headless(self):
        self.launch("/usr/lib/chromium/chromium", "headless", {1: L.Floor((1, 0, 0, 0))})


class Homes(unittest.TestCase):
    def test_abandoned(self):
        with tempfile.TemporaryDirectory() as root:
            live, dead = S.make_home(root), S.make_home(root)
            odd = os.path.join(root, S.HOME_PREFIX + "odd")
            os.mkdir(odd, 0o700)
            rec = os.path.join(dead, "owner")
            with open(rec) as f:
                text = f.read()
            with open(rec, "w") as f:
                f.write(text.replace(f'"pid": {os.getpid()}', f'"pid": {2 ** 22 + 1}'))
            os.symlink(root, os.path.join(dead, "home", "up"))
            got = {n: r for n, r, _ in S.abandoned_homes(root)}
            self.assertEqual(got, {os.path.basename(live): False, os.path.basename(dead): True,
                                   os.path.basename(odd): False})
            self.assertEqual(sorted(os.listdir(root)), sorted([os.path.basename(live), os.path.basename(odd)]))


if __name__ == "__main__":
    unittest.main()
