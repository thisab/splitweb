"""The system browser (D-235; docs/d/SYSTEM-BROWSER.md): a Chromium that the operating system
installs and updates. This module finds it, checks that only root can change it, identifies it, and
judges what its processes have mapped as code. It never installs, holds or downgrades anything, and
nothing here falls back to another browser: every doubt is a BrowserRefused.

Distribution knowledge is data (profiles/*.toml) plus one package-manager class; the generic profile
uses neither."""
import email.utils
import mmap
import os
import re
import shutil
import stat
import subprocess
import tempfile
import threading
import time
import tomllib
from dataclasses import dataclass

from . import launch_policy, updates
from .xserver import _boot_id, _parse_owner, _proc_start, runtime_root, write_owner

SYSTEM_UID = 0              # who may own the browser; a module variable only for the tests
MAX_FILES = 20000
MAX_LINKS = 40
LISTS_MAX_AGE_DAYS = 7
OLD_BINARY_DAYS = 35
COMMAND_ENV = {"PATH": "/usr/bin:/bin", "LC_ALL": "C"}
# Variables that change the dynamic loader, Node.js or Playwright: the driver, which holds the
# browser's control pipe, inherits the server's environment.
OVERRIDES = re.compile(r"LD_.*|GLIBC_TUNABLES|GCONV_PATH|NODE_.*|PLAYWRIGHT_.*|PW_.*|PWDEBUG.*|PWTEST.*")
HOME_PREFIX = "splitweb-home-"


class BrowserRefused(Exception):
    """The system browser may not be used; the message names the cause."""


# ------------------------------------------------------------------ files only root can change

@dataclass(frozen=True)
class FileId:
    path: str
    dev: int
    ino: int
    size: int
    mtime_ns: int
    ctime_ns: int

    @classmethod
    def of(cls, path, st=None):
        st = os.stat(path) if st is None else st
        return cls(path, st.st_dev, st.st_ino, st.st_size, st.st_mtime_ns, st.st_ctime_ns)


def _writable(path):
    return os.access(path, os.W_OK, effective_ids=True)


class Trust:
    """Checks paths component by component. Directories found good are remembered for the life of
    the object, which is one check."""

    def __init__(self):
        self.good = set()

    def entry(self, path, st):
        if st.st_uid != SYSTEM_UID:
            raise BrowserRefused(f"{path} does not belong to root")
        if stat.S_ISLNK(st.st_mode):
            return                      # its mode means nothing; its directory is checked
        # with an ACL the group bits show the ACL's mask, so a write granted to anyone appears here
        if st.st_mode & 0o022:
            raise BrowserRefused(f"{path} can be written by others than root")
        if _writable(path):
            raise BrowserRefused(f"{path} can be written by the server's account")

    def path(self, path):
        """(real path, its lstat) after checking every component and every link on the way."""
        if not os.path.isabs(path) or "\0" in path or ".." in path.split("/"):
            raise BrowserRefused(f"{path!r} is not a plain absolute path")
        todo, cur, links = [c for c in path.split("/") if c and c != "."], "/", 0
        try:
            st = os.lstat("/")
            if "/" not in self.good:
                self.entry("/", st)
                self.good.add("/")
            while todo:
                c = todo.pop(0)
                if c == "..":           # only from a link's target
                    cur = os.path.dirname(cur)
                    st = os.lstat(cur)
                    continue
                p = os.path.join(cur, c)
                st = os.lstat(p)
                if stat.S_ISLNK(st.st_mode):
                    self.entry(p, st)
                    links += 1
                    if links > MAX_LINKS:
                        raise BrowserRefused(f"{path} has too many symbolic links")
                    target = os.readlink(p)
                    if os.path.isabs(target):
                        cur, st = "/", os.lstat("/")
                    todo = [t for t in target.split("/") if t and t != "."] + todo
                    continue
                if p not in self.good:
                    self.entry(p, st)
                    if stat.S_ISDIR(st.st_mode):
                        self.good.add(p)
                if todo and not stat.S_ISDIR(st.st_mode):
                    raise BrowserRefused(f"{p} is not a directory")
                cur = p
        except OSError as e:
            raise BrowserRefused(f"{path} cannot be examined: {e.strerror}") from e
        return cur, st


def check_executable(path, trust=None):
    """FileId of an ELF program that only root can change; never a script or a privileged file."""
    real, st = (trust or Trust()).path(path)
    if not stat.S_ISREG(st.st_mode) or not st.st_mode & 0o111:
        raise BrowserRefused(f"{path} is not an executable file")
    if st.st_mode & (stat.S_ISUID | stat.S_ISGID):
        raise BrowserRefused(f"{path} is setuid or setgid")
    try:
        if "security.capability" in os.listxattr(real):
            raise BrowserRefused(f"{path} has file capabilities")
        with open(real, "rb") as f:
            head = f.read(20)
            fst = os.fstat(f.fileno())
    except OSError as e:
        raise BrowserRefused(f"{path} cannot be read: {e.strerror}") from e
    if head[:4] != b"\x7fELF":
        raise BrowserRefused(f"{path} is not an ELF program (a wrapper script is not accepted: name the "
                             f"browser's own executable)")
    if FileId.of(real, fst) != FileId.of(real, st):
        raise BrowserRefused(f"{path} changed while being examined")
    return FileId.of(real, st)


def tree_ids(directory, trust):
    """FileIds of everything below the browser's directory, each checked as the executable's path."""
    out, todo = [], [directory]
    while todo:
        d = todo.pop()
        try:
            entries = list(os.scandir(d))
        except OSError as e:
            raise BrowserRefused(f"{d} cannot be listed: {e.strerror}") from e
        for e in entries:
            real, st = trust.path(e.path)
            if stat.S_ISDIR(st.st_mode) and not e.is_symlink():
                todo.append(e.path)
            out.append(FileId.of(e.path, st))
            if len(out) > MAX_FILES:
                raise BrowserRefused(f"{directory} holds too many files")
    return tuple(sorted(out, key=lambda f: f.path))


# ------------------------------------------------------------------ packages

def command(argv, ok=(0,)):
    """Standard output of a system program, or None if it fails."""
    try:
        r = subprocess.run(argv, capture_output=True, text=True, timeout=30, env=COMMAND_ENV,
                           stdin=subprocess.DEVNULL, cwd="/")
    except (OSError, subprocess.SubprocessError, UnicodeDecodeError):
        return None
    return r.stdout if r.returncode in ok else None


def upstream_version(package_version):
    """The browser's own version in a Debian package version: [epoch:]upstream[-revision]."""
    v = re.sub(r"^\d+:", "", package_version)
    v = v.rpartition("-")[0] or v
    if not re.fullmatch(r"\d+(\.\d+){3}", v, re.A):
        raise BrowserRefused(f"package version {package_version} does not name a browser version")
    return v


class Dpkg:
    LISTS = "/var/lib/apt/lists"

    def owner(self, path):
        out = command(["/usr/bin/dpkg-query", "-S", path])
        names = {m[1] for m in re.finditer(r"^([a-z0-9][a-z0-9+.-]*)(?::[a-z0-9-]+)?: (.*)$", out or "", re.M)
                 if m[2] == path}
        if len(names) != 1:
            raise BrowserRefused(f"no single installed package owns {path}")
        return names.pop()

    def installed(self, names):
        """{package: version}, each completely installed."""
        out = command(["/usr/bin/dpkg-query", "-W", "-f=${Package}\\t${Version}\\t${db:Status-Abbrev}\\n", *names])
        got = {}
        for line in (out or "").splitlines():
            name, version, state = (line.split("\t") + ["", ""])[:3]
            if state[1:3].strip() != "i":
                raise BrowserRefused(f"package {name} is not completely installed (an update may be in progress)")
            got[name] = version
        if set(got) != set(names):
            raise BrowserRefused(f"packages not installed: {', '.join(sorted(set(names) - set(got))) or 'unknown'}")
        return got

    def newer(self, a, b):
        try:
            r = subprocess.run(["/usr/bin/dpkg", "--compare-versions", a, "gt", b], timeout=30, env=COMMAND_ENV,
                               stdin=subprocess.DEVNULL, capture_output=True)
        except (OSError, subprocess.SubprocessError) as e:
            raise BrowserRefused("package versions cannot be compared") from e
        if r.returncode not in (0, 1) or r.stderr:
            raise BrowserRefused(f"package versions cannot be compared: {a}, {b}")
        return r.returncode == 0

    def available(self, names, codename):
        """Every version of the packages in the lists of the release's own suites, whatever a pin
        or a hold says; None if the lists cannot be read."""
        out = command(["/usr/bin/apt-cache", "madison", *names])
        if out is None:
            return None
        suites = {b + s for b in (codename, "stable") for s in ("", "-security", "-updates")}
        found = set()
        for line in out.splitlines():
            f = [x.strip() for x in line.split("|")]
            where = f[2].split() if len(f) == 3 else []
            if len(where) >= 2 and f[0] in names and where[-1] == "Packages" and where[1].split("/")[0] in suites:
                found.add(f[1])
        return sorted(found)

    def lists_age_days(self, codename, now=None):
        """Age of the security suite's signed index, by its own Date; None if unknown."""
        newest = None
        try:
            names = [n for n in os.listdir(self.LISTS) if n.endswith(("_InRelease", "_Release"))]
        except OSError:
            return None
        for n in names:
            try:
                with open(os.path.join(self.LISTS, n), encoding="utf-8", errors="replace") as f:
                    head = f.read(65536)
            except OSError:
                continue
            if not re.search(rf"^Codename: {re.escape(codename)}-security$", head, re.M):
                continue
            m = re.search(r"^Date: (.+)$", head, re.M)
            try:
                t = email.utils.parsedate_to_datetime(m[1].replace(" UTC", " +0000")).timestamp()
            except (TypeError, ValueError):
                continue
            newest = t if newest is None else max(newest, t)
        return None if newest is None else ((time.time() if now is None else now) - newest) / updates.DAY


PACKAGES = {"dpkg": Dpkg, "": lambda: None}


def load_profile(name):
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "profiles", name + ".toml")
    with open(path, "rb") as f:
        return tomllib.load(f)


def os_release(path="/etc/os-release"):
    out = {}
    try:
        with open(path, encoding="utf-8") as f:
            for line in f:
                k, sep, v = line.strip().partition("=")
                if sep:
                    out[k] = v.strip("\"'")
    except OSError:
        pass
    return out


# ------------------------------------------------------------------ the installed browser

@dataclass(frozen=True)
class Installed:
    """The browser found and checked: what a launch must run."""
    backend: str
    profile: str
    exe: FileId
    files: tuple                # FileIds of the browser's directory
    packages: tuple = ()        # ((name, package version), ...), empty with the generic profile
    upstream: str | None = None     # from the package version; compared with what CDP reports
    minimum: str | None = None
    xvfb: FileId | None = None
    bwrap: FileId | None = None
    fresh: bool = False         # the version is not on the driver's qualified list

    @property
    def package_version(self):
        return self.packages[0][1] if self.packages else None


class SystemBrowser:
    """The configured system browser of one server. current() is called for every session."""

    def __init__(self, conf, log=None):
        self.conf, self.log = conf, log or (lambda s: None)
        self.lock = threading.Lock()
        self.said = set()
        if os.geteuid() == 0:
            raise BrowserRefused("the server must not run as root")
        bad = sorted(k for k in os.environ if OVERRIDES.fullmatch(k))
        if bad:
            raise BrowserRefused(f"the server's environment sets {', '.join(bad)}: remove them")
        self.profile = load_profile(conf.profile)
        self.packages = PACKAGES[self.profile["packages"]]()
        try:
            self.state = updates.private_dir(state_dir(conf))
        except updates.StateError as e:
            raise BrowserRefused(str(e)) from e
        self.codename = None
        if self.packages:
            rel = os_release()
            self.codename = rel.get("VERSION_CODENAME", "")
            if rel.get("ID") != self.profile["os_id"]:
                raise BrowserRefused(f"the {conf.profile} profile is for another distribution; use the generic one")
            if self.codename not in self.profile["releases"]:
                raise BrowserRefused(f"release {self.codename or 'unknown'} is not on the {conf.profile} profile's "
                                     f"list of releases with a supported browser")

    def say(self, text):
        """Logs a condition once, until it changes."""
        if text not in self.said:
            self.said.add(text)
            self.log(text)

    def find(self):
        """The Installed browser, from the files and packages as they are now."""
        side, trust = self.profile[self.conf.backend], Trust()
        paths = [self.conf.executable] if self.conf.executable else side["executables"]
        path = next((p for p in paths if os.path.lexists(p)), None)
        if path is None:
            raise BrowserRefused(f"no {self.conf.backend} browser is installed at {', '.join(paths) or 'any known path'}")
        pk = self.packages_of(path, trust)
        exe = check_executable(path, trust)
        files = tree_ids(os.path.dirname(exe.path), trust)
        extra = {}
        if self.conf.backend == "headed":
            extra = {k: check_executable(side[k], trust) for k in ("xvfb", "bwrap")}
        if pk != self.packages_of(path, trust) or check_executable(path) != exe:
            raise BrowserRefused("the browser is being updated")
        up = upstream_version(pk[0][1]) if pk else None
        fresh = False
        if up:
            try:
                fresh = launch_policy.system_state(up, self.conf.minimum_version) == "new"
            except launch_policy.PolicyError as e:
                raise BrowserRefused(str(e)) from e
        return Installed(self.conf.backend, self.conf.profile, exe, files, pk, up, self.conf.minimum_version,
                         fresh=fresh, **extra)

    def packages_of(self, path, trust):
        if not self.packages:
            return ()
        name = self.packages.owner(trust.path(path)[0])
        names = [name] + [c for c in self.profile["companions"] if c != name]
        got = self.packages.installed(names)
        if len(set(got.values())) != 1:
            raise BrowserRefused("the browser's packages have different versions: "
                                 + ", ".join(f"{k} {v}" for k, v in sorted(got.items())))
        return tuple((n, got[n]) for n in names)

    def check_updates(self, inst):
        """Refuses a browser with a known update outstanding for too long; warns otherwise."""
        if not self.packages:
            age = (time.time() - inst.exe.mtime_ns / 1e9) / updates.DAY
            self.say("system browser: the generic profile cannot tell whether an update is pending"
                     + (f"; the executable is {int(age)} days old" if age > OLD_BINARY_DAYS else ""))
            return
        names = [n for n, _ in inst.packages]
        lists = self.packages.available(names, self.codename)
        try:
            st = updates.observe(self.state, f"{inst.profile}/{self.profile['source']}", inst.package_version,
                                 lists, self.packages.newer)
        except updates.StateError as e:
            raise BrowserRefused(str(e)) from e
        if st.clock_back:
            self.say("system browser: the clock is behind the latest time recorded; the recorded time is used")
        age = self.packages.lists_age_days(self.codename)
        if not lists or age is None or age > LISTS_MAX_AGE_DAYS:
            self.say("system browser: the package lists are missing or older than "
                     f"{LISTS_MAX_AGE_DAYS} days: update state unknown")
        if st.outstanding:
            newest = st.outstanding[-1][0]
            if st.age_days() >= self.conf.max_lag_days:
                raise BrowserRefused(f"an update of the browser has been outstanding for {st.age_days():.1f} days "
                                     f"(limit {self.conf.max_lag_days:g}): installed {inst.package_version}, "
                                     f"known {newest}. Install it")
            self.say(f"system browser: update {newest} is not installed (installed {inst.package_version}); "
                     f"new sessions are refused {self.conf.max_lag_days:g} days after the first one was seen")

    def current(self):
        """The browser a new session may start now, or BrowserRefused."""
        with self.lock:
            inst = self.find()
            self.check_updates(inst)
            return inst


def state_dir(conf):
    if conf.state_dir:
        return conf.state_dir
    d = os.environ.get("STATE_DIRECTORY", "").split(":")[0]
    if d:
        return d
    base = os.environ.get("XDG_STATE_HOME") or os.path.join(os.path.expanduser("~"), ".local", "state")
    return os.path.join(base, "splitweb")


# ------------------------------------------------------------------ the browser's private home

def make_home(root=None):
    """A private directory with an owner record; its "home" subdirectory is the browser's HOME."""
    d = tempfile.mkdtemp(prefix=HOME_PREFIX, dir=os.path.realpath(root or runtime_root()))
    try:
        write_owner(d)
        os.mkdir(os.path.join(d, "home"), 0o700)
    except BaseException:
        shutil.rmtree(d, ignore_errors=True)
        raise
    return d


def abandoned_homes(root=None):
    """Removes private homes whose server is provably gone (as xserver.abandoned()). Returns their
    names and those left alone, with the reason."""
    root = os.path.realpath(root or runtime_root())
    out = []
    try:
        names = sorted(n for n in os.listdir(root) if n.startswith(HOME_PREFIX))
        boot = _boot_id()
    except OSError:
        return out
    for n in names:
        p = os.path.join(root, n)
        try:
            st = os.lstat(p)
            if not stat.S_ISDIR(st.st_mode) or st.st_uid != os.geteuid() or stat.S_IMODE(st.st_mode) != 0o700:
                raise ValueError("not a private directory of this user")
            rec = _parse_owner(updates.read_private(os.path.join(p, "owner"), 1024) or b"")
            if rec["uid"] != os.geteuid() or rec["boot_id"] == boot and _proc_start(rec["pid"]) == str(rec["start"]):
                out.append((n, False, "its server is running"))
                continue
        except (OSError, ValueError, updates.StateError) as e:
            out.append((n, False, str(e)))
            continue
        shutil.rmtree(p, ignore_errors=True)    # never follows symbolic links
        out.append((n, not os.path.lexists(p), "owner gone"))
    return out


# ------------------------------------------------------------------ executable mappings (3.1)

@dataclass(frozen=True)
class Mapping:
    perms: str
    dev: tuple
    ino: int
    name: str


def parse_maps(text):
    out = []
    for line in text.splitlines():
        f = line.split(None, 5)
        try:
            major, minor = f[3].split(":")
            out.append(Mapping(f[1], (int(major, 16), int(minor, 16)), int(f[4]), f[5] if len(f) > 5 else ""))
        except (IndexError, ValueError) as e:
            raise BrowserRefused("a process's memory map has an unknown format") from e
    return out


def mapped_identity(path):
    """How the kernel shows this file in a memory map. Some filesystems (btrfs, overlayfs) report other
    device numbers there than in stat, so the file is mapped here and the map read."""
    with open(path, "rb") as f, mmap.mmap(f.fileno(), 1, prot=mmap.PROT_READ, flags=mmap.MAP_PRIVATE):
        with open("/proc/self/maps") as m:
            return {(x.dev, x.ino) for x in parse_maps(m.read()) if x.name == path}


class MapJudge:
    """Judges executable mappings. files collects the FileIds of the code seen (the qualification's
    key uses them)."""

    def __init__(self):
        self.trust = Trust()
        self.files = {}

    def file(self, m):
        if m.name not in self.files:
            real, st = self.trust.path(m.name)
            if real != m.name or not stat.S_ISREG(st.st_mode):
                raise BrowserRefused(f"mapped code {m.name} is not a plain file at that path")
            self.files[m.name] = FileId.of(real, st)
        fid = self.files[m.name]
        if (m.dev, m.ino) != ((os.major(fid.dev), os.minor(fid.dev)), fid.ino):
            try:
                same = (m.dev, m.ino) in mapped_identity(m.name)
            except (OSError, ValueError):
                same = False
            if not same:
                raise BrowserRefused(f"mapped code {m.name} is no longer the installed file")

    def check(self, m, generated):
        """generated: whether the process may have code it made itself (a sandboxed renderer)."""
        if "x" not in m.perms:
            return                      # data; memfd and deleted files are ordinary shared memory
        if m.name.startswith("/"):
            if m.name.endswith(" (deleted)"):
                raise BrowserRefused(f"mapped code {m.name[:-10]} was deleted or replaced"
                                     if not m.name.startswith(("/memfd:", "/dev/", "/SYSV"))
                                     else "executable shared or memory-backed file mapping")
            if "w" in m.perms or m.perms[3:] != "p":
                raise BrowserRefused(f"mapped code {m.name} is writable or shared")
            self.file(m)
        elif m.name in ("[vdso]", "[vsyscall]"):
            if "w" in m.perms or m.ino:
                raise BrowserRefused(f"{m.name} is not the kernel's")
        elif (m.name in ("", "[heap]") or m.name.startswith("[anon:")) and not m.ino:
            # "[heap]" says only where memory lies: V8's code area often covers the unused heap start
            if not generated:
                raise BrowserRefused("anonymous executable memory outside a sandboxed renderer")
        else:
            raise BrowserRefused(f"unknown executable mapping {m.name[:60]!r}")


def gone(pid):
    """Whether the process has ended (a zombie has no memory)."""
    try:
        with open(f"/proc/{pid}/stat") as f:
            return f.read().rsplit(")", 1)[1].split()[0] in "ZX"
    except OSError:
        return True


def check_mappings(pids, generated, judge=None):
    """Checks every process in pids; generated(pid) says whether anonymous code is allowed there.
    Returns the judge, whose files are the code seen."""
    judge = judge or MapJudge()
    for pid in pids:
        try:
            with open(f"/proc/{pid}/maps") as f:
                text = f.read()
        except OSError as e:
            if gone(pid):
                continue
            raise BrowserRefused(f"the memory map of process {pid} cannot be read") from e
        if not text and not gone(pid):
            raise BrowserRefused(f"the memory map of process {pid} is empty")
        may = None
        for m in parse_maps(text):
            if "x" in m.perms and not m.name.startswith("/") and may is None:
                may = generated(pid)
            try:
                judge.check(m, bool(may))
            except BrowserRefused:
                if gone(pid):           # it ended while being examined
                    break
                raise
    return judge
