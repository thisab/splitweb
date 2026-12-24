"""The system browser (D-235; docs/d/SYSTEM-BROWSER.md): a Chromium that the operating system
installs and updates. This module finds it, checks that only root can change it, identifies it, and
judges what its processes have mapped as code. It never installs, holds or downgrades anything, and
nothing here falls back to another browser: every doubt is a BrowserRefused.

Distribution knowledge is data (profiles/*.toml) plus one package-manager class; the generic profile
uses neither."""
import calendar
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
from dataclasses import dataclass, replace

from . import launch_policy, updates, watch
from .xserver import _boot_id, _parse_owner, _proc_start, runtime_root, write_owner

SYSTEM_UID = 0              # who may own the browser; a module variable only for the tests
MAX_FILES = 20000
MAX_LINKS = 40
LISTS_MAX_AGE_DAYS = 7      # new sessions need security lists signed less than this long ago (D-237) ...
LISTS_WARN_DAYS = 3         # ... and the operator hears of it from here on
CHANGING_S = 5              # before the server's start tries again after a change
RETRY_S = 60                # a failed qualification is not repeated sooner for the same browser
OLD_BINARY_DAYS = 35
COMMAND_ENV = {"PATH": "/usr/bin:/bin", "LC_ALL": "C"}
# Variables that change the dynamic loader, Python, Node.js, OpenSSL or Playwright refuse the start:
# some have already acted on this process.
OVERRIDES = re.compile(r"LD_.*|GLIBC_TUNABLES|GCONV_PATH|PYTHON.*|OPENSSL_.*|SSL_CERT.*|SSLKEYLOGFILE|NODE_.*|"
                       r"PLAYWRIGHT_.*|PW_.*|PWDEBUG.*|PWTEST.*|SELENIUM_.*|DEBUG|DEBUG_.*")
# Every other variable that is not listed here is removed: Playwright's driver, which holds the
# browser's control pipe, inherits this process's environment (clean_environment()).
SERVER_ENV = {"HOME", "PATH", "LANG", "LANGUAGE", "TZ", "USER", "LOGNAME", "TMPDIR", "RUNTIME_DIRECTORY",
              "STATE_DIRECTORY", "XDG_RUNTIME_DIR", "XDG_STATE_HOME", "FONTCONFIG_FILE", "FONTCONFIG_PATH"}
SERVER_PATH = "/usr/bin:/bin"
HOME_PREFIX = "splitweb-home-"


class BrowserRefused(Exception):
    """The system browser may not be used; the message names the cause."""


class Told(BrowserRefused):
    """One whose text a client may read: no detail of this server but the system's own directory of a policy (D-260)."""


class Changing(BrowserRefused):
    """Refused for now: something changed while the browser was examined or qualified, or its packages
    are half installed, as during an update. It says nothing against the browser: another try decides."""


def clean_environment():
    """Leaves only SERVER_ENV in this process's environment, for the system source. Called by the
    programs before any thread or browser starts."""
    bad = sorted(k for k in os.environ if OVERRIDES.fullmatch(k))
    if bad:
        raise BrowserRefused(f"the server's environment sets {', '.join(bad)}: remove them")
    for k in list(os.environ):
        if not allowed_variable(k):
            del os.environ[k]
    os.environ["PATH"] = SERVER_PATH


def allowed_variable(name):
    return name in SERVER_ENV or name.startswith("LC_")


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
        raise Changing(f"{path} changed while being examined")
    return FileId.of(real, st)


def tree_ids(directory, trust):
    """FileIds of everything below the browser's directory, each checked as the executable's path."""
    out, todo, seen = [], [directory], {directory}
    while todo:
        d = todo.pop()
        try:
            entries = list(os.scandir(d))
        except OSError as e:
            raise BrowserRefused(f"{d} cannot be listed: {e.strerror}") from e
        for e in entries:
            try:
                real, st = trust.path(e.path)
            except BrowserRefused as err:
                if isinstance(err.__cause__, FileNotFoundError):    # a package manager's temporary file
                    raise Changing(f"{e.path} vanished while the browser was examined") from err
                raise
            if stat.S_ISDIR(st.st_mode) and real not in seen:   # a linked directory is searched as well
                seen.add(real)
                todo.append(real)
            out.append(FileId.of(e.path, st))
            if len(out) > MAX_FILES:
                raise BrowserRefused(f"{directory} holds too many files")
    return tuple(sorted(out, key=lambda f: f.path))


def check_unchanged(inst):
    """After a launch: the browser's directory is still the one that was examined. An update that began in
    between could give the program the resources of another version."""
    if tree_ids(os.path.dirname(inst.exe.path), Trust()) != inst.files:
        raise Changing("the browser was updated while it started; try again")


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

    @staticmethod
    def there():
        return os.path.exists("/usr/bin/dpkg-query")

    def owns(self, path):
        """Whether any package has this file; a query that fails is a refusal, not a no."""
        out = command(["/usr/bin/dpkg-query", "-S", path], ok=(0, 1))       # 1: no package has it
        if out is None:
            raise BrowserRefused("the package manager cannot be asked who owns the browser")
        return path in (line.rpartition(": ")[2] for line in out.splitlines())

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
                raise Changing(f"package {name} is not completely installed (an update may be in progress)")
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

    def lists(self, names, codename, archive):
        """(versions, date): every version of the packages in the lists of the release's own suites, whatever
        a pin or a hold says, as far as the source's index names the archive's publisher as its origin, and when the archive signed the security suite's lists: the newest of the
        sources whose own list names every package and whose index says that it is this archive
        ({"Origin": .., "Label": ..}). No versions if the lists cannot be read, no date without such a source."""
        before = self.security_dates(codename, archive)     # first: a refresh meanwhile counts as the old lists
        arch = (command(["/usr/bin/dpkg", "--print-architecture"]) or "").strip()
        out = command(["/usr/bin/apt-cache", "madison", *names]) or ""
        suites = {b + s for b in (codename, "stable") for s in ("", "-security", "-updates")}
        found, named, own = set(), {}, {}
        for line in out.splitlines():
            f = [x.strip() for x in line.split("|")]
            where = f[2].split() if len(f) == 3 else []         # URI, suite/component, architecture, "Packages"
            if len(where) != 4 or f[0] not in names or where[3] != "Packages" or where[1].split("/")[0] not in suites:
                continue
            index = self.index_name(where[0], where[1].split("/")[0])
            if index not in own:
                own[index] = self.origin(index) in (archive["Origin"], None)
            if where[2] == arch and own[index]:         # another publisher's version would never be installed, and refuse for ever
                found.add(f[1])
                named.setdefault(index, set()).add(f[0])
        dates = [t for n, t in before.items() if named.get(n, set()) >= set(names)]
        return sorted(found), max(dates, default=None)

    def origin(self, index):
        """What a source's index says about its publisher: "" for nothing or no index, None if it is there and cannot be read (its
        versions count then: an error must not hide an update)."""
        for kind in ("InRelease", "Release"):
            try:
                with open(os.path.join(self.LISTS, f"{index}_{kind}"), encoding="utf-8", errors="replace") as f:
                    return (re.findall(r"^Origin: (.*)$", f.read(65536), re.M) or [""])[0]
            except FileNotFoundError:
                continue
            except OSError:
                return None
        return ""

    @staticmethod
    def index_name(uri, suite):
        """How the package manager names a source's index in its lists directory, without the last part."""
        text = re.sub(r"^[A-Za-z0-9+.-]+:(//([^/@]*@)?)?", "", uri).rstrip("/") + f"/dists/{suite}"
        text = re.sub(r"^\[([0-9A-Fa-f:.]+)\]", r"\1", text)      # an IPv6 address loses its brackets
        return "".join(f"%{ord(c):02x}" if c in '\\|{}[]<>"^~_=!@#$%&*' or not " " < c < "\x7f" else c for c in text).replace("/", "_")

    def security_dates(self, codename, archive):
        """{index name: its Date, in seconds since 1970} of the security suite's signed indexes of this
        archive. The package manager checked the signature when it fetched the file, unless a source is
        marked as trusted without one; only root can do that or write there."""
        dates = {}
        try:
            there = set(os.listdir(self.LISTS))
        except OSError:
            return dates
        for n in there:
            name, _, kind = n.rpartition("_")
            if kind != "InRelease" and not (kind == "Release" and n + ".gpg" in there):
                continue
            try:
                with open(os.path.join(self.LISTS, n), encoding="utf-8", errors="replace") as f:
                    head = f.read(65536)
            except OSError:
                continue
            want = {"Codename": f"{codename}-security", **archive}      # a publisher's own archive names its codename
            if any(re.findall(rf"^{k}: (.*)$", head, re.M) != [v] for k, v in want.items()):
                continue
            date = re.findall(r"^Date: (\w{3}, +\d{1,2} \w{3} \d{4} \d\d:\d\d:\d\d) (?:UTC|GMT|\+0000)$", head, re.M | re.A)
            try:
                dates[name] = email.utils.parsedate_to_datetime(date[0] + " +0000").timestamp()
            except (IndexError, TypeError, ValueError, OverflowError):
                continue
        return dates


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
    code: tuple = ()            # FileIds of the code its processes had mapped when it was qualified
    title: str = "browser"      # its name for people
    policies: tuple = ()        # the directories of its administrative policies (D-250)

    @property
    def package_version(self):
        return self.packages[0][1] if self.packages else None


class SystemBrowser:
    """The configured system browser of one server. current() is called for every session."""

    def __init__(self, conf, log=None):
        self.conf, self.log = conf, log or (lambda s: None)
        self.lock = threading.Lock()
        self.said = {}
        self.inst = self.report = None      # the last browser found, and the last qualification run
        self.passed = None                  # the record of the qualification in force in this process
        self.failed = None                  # (key, time, message) of the last one that failed
        if privileged():
            raise BrowserRefused("the server must not run as root or with capabilities")
        bad = sorted(k for k in os.environ if OVERRIDES.fullmatch(k))
        if bad:
            raise BrowserRefused(f"the server's environment sets {', '.join(bad)}: remove them")
        from . import qualify
        self.profile = load_profile(conf.profile)
        self.packages = PACKAGES[self.profile["packages"]]()
        try:
            self.state = updates.private_dir(state_dir(conf))
        except updates.StateError as e:
            raise BrowserRefused(str(e)) from e
        self.codename = None
        self.started = qualify.running()    # the server's code and driver, as this process runs them
        self.personal = conf.mode == "personal"
        if self.packages and "codename" in self.profile:        # a publisher's own archive, for every distribution
            self.codename = self.profile["codename"]
            if not self.packages.there():
                raise BrowserRefused(f"the {conf.profile} profile needs a system with Debian packages (dpkg)")
        elif self.packages:
            rel = os_release()
            self.codename = rel.get("VERSION_CODENAME", "")
            if rel.get("ID") != self.profile["os_id"]:
                raise BrowserRefused(f"the {conf.profile} profile is for another distribution; use the generic one")
            if self.codename not in self.profile["releases"]:
                raise BrowserRefused(f"release {self.codename or 'unknown'} is not on the {conf.profile} profile's "
                                     f"list of releases with a supported browser")

    def say(self, topic, text):
        """Logs a condition once, until it changes or ends (text None) and comes back."""
        if text is not None and self.said.get(topic) != text:
            self.log(text)
        self.said[topic] = text

    def find(self):
        """The Installed browser, from the files and packages as they are now."""
        side, trust = self.profile[self.conf.backend], Trust()
        try:
            managed = watch.policy_files(self.profile["policies"])
        except watch.WatchError as e:
            raise BrowserRefused(str(e)) from e
        if managed:
            raise Told(watch.managed_text(self.profile["title"], managed) + self.profile.get("managed", ""))
        paths = [self.conf.executable] if self.conf.executable else side["executables"]
        if self.profile.get("only") and not set(paths) <= set(side["executables"]):
            raise BrowserRefused(f"the {self.conf.profile} profile is for {', '.join(side['executables'])} only")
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
            raise Changing("the browser is being updated")
        up = upstream_version(pk[0][1]) if pk else None
        fresh = False
        if up:
            try:
                fresh = launch_policy.system_state(up, self.conf.minimum_version) == "new"
            except launch_policy.PolicyError as e:
                raise Told(str(e)) from e
        return Installed(self.conf.backend, self.conf.profile, exe, files, pk, up, self.conf.minimum_version,
                         fresh=fresh, title=self.profile["title"], policies=tuple(self.profile["policies"]), **extra)

    def packages_of(self, path, trust):
        if not self.packages:
            for known in known_profiles(os_release()):
                pk, real = PACKAGES[known["packages"]](), trust.path(path)[0]
                if real in known.get("only", ()) or not known.get("only") and pk.owns(real):
                    raise BrowserRefused(f"{path} belongs to a package: use the {known['name']} profile, which also "
                                         f"checks its updates")
            return ()
        name = self.packages.owner(trust.path(path)[0])
        if name != self.profile.get("package", name):
            raise BrowserRefused(f"{path} belongs to the package {name}, not to {self.profile['package']}")
        names = [name] + [c for c in self.profile["companions"] if c != name]
        got = self.packages.installed(names)
        if len(set(got.values())) != 1:
            raise Changing("the browser's packages have different versions: "
                                 + ", ".join(f"{k} {v}" for k, v in sorted(got.items())))
        if not re.fullmatch(self.profile["version"], got[name], re.A):
            raise BrowserRefused(f"package version {got[name]} is not one of the {self.conf.profile} profile's distribution")
        return tuple((n, got[n]) for n in names)

    def check_updates(self, inst):
        """Refuses a browser with a known update outstanding for too long, or without recent word from the
        distribution's security archive; warns before that."""
        if not self.packages:
            age = (time.time() - inst.exe.mtime_ns / 1e9) / updates.DAY
            self.say("generic", "system browser: the generic profile cannot tell whether an update is pending"
                     + (f"; the executable is {int(age)} days old" if age > OLD_BINARY_DAYS else ""))
            return
        names = [n for n, _ in inst.packages]
        versions, date = self.packages.lists(names, self.codename, self.profile["archive"])
        try:
            st = updates.observe(self.state, f"{inst.profile}/{self.profile['source']}", inst.package_version,
                                 versions, self.packages.newer, date, self.codename)
        except updates.StateError as e:
            raise BrowserRefused(str(e)) from e
        self.say("clock", "system browser: the system clock went back; the time since the last look comes from the "
                          "kernel's boot clock" if st.clock_back else None)
        if not st.outstanding:
            self.say("update", None)
        else:
            newest = st.outstanding[-1][0]
            if st.age_days() >= self.conf.max_lag_days:
                raise Told(f"an update of the browser has been outstanding for {st.age_days():.1f} days "
                                     f"(limit {self.conf.max_lag_days:g}): installed {inst.package_version}, "
                                     f"known {newest}. Install it{self.how_to_update(inst)}")
            self.say("update", f"system browser: update {newest} is not installed (installed {inst.package_version})"
                     f"{self.how_to_update(inst)}; new sessions are refused {self.conf.max_lag_days:g} days after the first one was seen")
        self.check_lists(st, date is not None)

    @staticmethod
    def how_to_update(inst):
        return (f" with the system's update program (as administrator: apt install --only-upgrade "
                f"{' '.join(n for n, _ in inst.packages)})")

    def check_lists(self, st, there):
        """D-237: a pending update is known only from the archive's lists, so a browser whose lists are old
        may lack fixes that nobody here has heard of. Managed mode refuses it then; personal mode warns (D-253)."""
        what = self.profile.get("lists") or f"the security package lists of {self.codename}"
        days = None if st.lists_age is None else st.lists_age / updates.DAY
        problem = None
        if st.lists_ahead:
            problem = f"were signed {st.lists_ahead / updates.DAY:.1f} days after the time the system clock shows: correct the clock"
        elif days is None:
            problem = ("are missing or do not name the browser's packages: refresh them (apt update) and check the package "
                       "sources")
        elif days >= LISTS_MAX_AGE_DAYS:
            problem = (f"were last refreshed with success {days:.1f} days ago, by the archive's own date (limit "
                       f"{LISTS_MAX_AGE_DAYS}): refresh them (apt update) and check why that stopped")
        if self.personal:
            if problem is None and not there:
                problem = "are missing or do not name the browser's packages: check the package sources"
            if problem:             # the number of days would make a new message at each session
                problem = re.sub(r"(\d+)\.\d days", lambda m: f"{m[1]} days", problem.replace(f" (limit {LISTS_MAX_AGE_DAYS})", ""))
            self.say("lists", problem and f"system browser: WARNING: {what} {problem}. Until then nothing is known here about new "
                                          f"updates of the browser; keep it updated yourself")
            return
        if problem:
            raise Told(f"{what} {problem}")
        problem = ("are missing or do not name the browser's packages" if not there
                   else f"are more than {LISTS_WARN_DAYS} days old" if days >= LISTS_WARN_DAYS else None)
        self.say("lists", problem and f"system browser: {what} {problem}; new sessions are refused {LISTS_MAX_AGE_DAYS} days "
                                      f"after the archive signed the newest ones seen")

    def check_floor(self, version):
        """The recommended floor (D-243): a warning during its days of grace, then a refusal. The security floor and
        rejected versions have no grace; launch_policy.system_state() refuses them."""
        low = launch_policy.recommended(version) if version else None
        if low is None:
            self.say("floor", None)
            return
        floor, date, reason = low
        since = calendar.timegm(time.strptime(date, "%Y-%m-%d"))
        try:
            left = launch_policy.GRACE_DAYS - updates.age_since(self.state, f"floor {floor} {date}", since) / updates.DAY
        except updates.StateError as e:
            raise BrowserRefused(str(e)) from e
        if left <= 0:
            raise Told(f"browser version {version} is below the recommended minimum {floor} of {date} ({reason}): "
                                 f"update the browser")
        self.say("floor", f"system browser: WARNING: version {version} is below the recommended minimum {floor} ({reason}): "
                          f"update the browser; new sessions are refused {launch_policy.GRACE_DAYS} days after {date}")

    def current(self):
        """The browser a new session may start now, or BrowserRefused. A new or changed browser is
        qualified first, which takes several seconds; other sessions wait for it."""
        with self.lock:
            inst = self.inst = self.find()
            self.check_updates(inst)
            return self.qualified_above_floor(inst)

    def qualified_above_floor(self, inst, fresh=False):
        """The generic profile learns the version only from the qualification."""
        if inst.upstream:
            self.check_floor(inst.upstream)
            return self.qualified(inst, fresh)
        inst = self.qualified(inst, fresh)
        self.check_floor(self.version(inst))
        return inst

    def version(self, inst):
        """The browser's version: its package's, or (generic profile) what it said when it was qualified."""
        checks = (self.passed or self.report or {}).get("checks", ())
        return inst.upstream or next((c[3] for c in checks if c[:2] == ["observation", "version"]), None)

    def look(self):
        """Records known updates while no session starts; the refusal, if any, comes with the session."""
        with self.lock:
            try:
                self.check_updates(self.find())
                self.say("look", None)
            except BrowserRefused as e:
                self.say("look", f"system browser: new sessions are refused: {e}")

    def startup(self, fresh=False):
        """The server's start: the boundary checks always run, the function checks when the browser or
        anything in the key changed (fresh: always). Returns the message for the log."""
        with self.lock:
            self.passed = self.failed = None
            for tries in range(3):
                try:
                    inst = self.inst = self.find()
                    self.check_updates(inst)
                    inst = self.qualified_above_floor(inst, fresh)
                    break
                except Changing as e:
                    if tries == 2:
                        raise
                    self.log(f"system browser: {e}")
                    time.sleep(CHANGING_S)
            return (f"system browser verified: {inst.exe.path}, version {self.version(inst)}"
                    + (f", package {inst.package_version}" if inst.packages else "")
                    + (f", backend {inst.backend}")
                    + (", a version not yet on the qualified list" if inst.fresh or not inst.packages else ""))

    def qualified(self, inst, fresh=False):
        from . import qualify
        groups = qualify.key(inst, self.conf, self.profile)
        old = [g for g, v in self.started.items() if groups.get(g) != v]
        if old:
            raise BrowserRefused(f"the files of this server changed since it started ({', '.join(old)}): restart it")
        if self.passed is not None and not qualify.changed(self.passed, groups):
            return replace(inst, code=self.passed["code"])
        if self.failed and self.failed[0] == groups and time.monotonic() - self.failed[1] < RETRY_S:
            raise BrowserRefused(self.failed[2])
        record = None if fresh else self.passed or qualify.load_record(self.state)
        why = ["requested"] if fresh else qualify.changed(record, groups)
        if why:
            self.log(f"system browser: qualification needed ({', '.join(why)})")
        self.passed = self.report = None
        try:
            died = None
            try:
                report = self.report = qualify.run(inst, full=bool(why))
                bad = qualify.failures(report)
            except BrowserRefused as e:             # the child ended without an answer
                died = e
            if self.find() != inst or qualify.key(inst, self.conf, self.profile) != groups:     # also why it may have failed
                raise Changing("the browser or the system changed during the qualification; try again")
            if died:
                raise died
            if bad:
                raise BrowserRefused("the browser failed its qualification: " + "; ".join(bad))
            if why:
                record = qualify.record(groups, report)
                late = qualify.changed(record, groups)
                if late:
                    raise Changing("a library of the browser changed during the qualification; try again")
                try:
                    qualify.store_record(self.state, record)
                except updates.StateError as e:
                    raise BrowserRefused(str(e)) from e
        except Changing:
            raise
        except BrowserRefused as e:
            self.failed = groups, time.monotonic(), str(e)
            qualify.forget_record(self.state)       # an earlier pass is no longer believed
            raise
        self.passed = record
        return replace(inst, code=record["code"])


def trusted(path):
    """Whether only root can change this file (as Trust, which the browser's own files pass too)."""
    try:
        Trust().path(path)
        return True
    except (BrowserRefused, OSError):
        return False


def privileged():
    """Root in any form, or any capability: no part of the server runs with it (D-264)."""
    with open("/proc/self/status") as f:
        return 0 in os.getresuid() or any(line.startswith(("CapEff:", "CapPrm:")) and int(line.split()[1], 16) for line in f)


def known_profiles(rel):
    """The package profiles that know something about this system: its distribution's, whatever its release, and those
    of a publisher's own archive."""
    folder = os.path.join(os.path.dirname(os.path.abspath(__file__)), "profiles")
    every = [load_profile(n[:-5]) for n in sorted(os.listdir(folder)) if n.endswith(".toml")]
    return [p for p in every if p.get("packages") and (p["os_id"] == rel.get("ID") if "os_id" in p else p.get("only"))]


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


def temporary_profile(pid):
    """Playwright's temporary profile named on a browser's command line, or None."""
    try:
        with open(f"/proc/{pid}/cmdline", "rb") as f:
            text = f.read()
    except OSError:
        return None
    # Chromium rewrites its command line with spaces between the arguments
    tmp = os.fsencode(os.path.realpath(tempfile.gettempdir()))
    m = re.search(rb"--user-data-dir=(" + re.escape(tmp) + rb"/playwright_[A-Za-z0-9_-]+)(?=[\0 ]|$)", text)
    return os.fsdecode(m[1]) if m else None


def remove_profile(d):
    """Removes a profile that Playwright left; its processes have ended."""
    try:
        st = os.lstat(d)
    except OSError:
        return
    if stat.S_ISDIR(st.st_mode) and st.st_uid == os.geteuid():
        shutil.rmtree(d, ignore_errors=True)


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
