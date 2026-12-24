"""Known updates of the system browser that are not installed yet (D-235), and the age of what the
package lists say about security updates (D-237).

Every package version newer than the installed one is recorded with its age: how long ago it was first
seen. The time allowed runs from the oldest of them. A record ends only when that version, or a newer
one, is installed: a superseding release is added beside it, and missing, stale or older package lists
remove nothing. Versions once installed keep their age too, so that going back to an older browser does
not start again from zero.

Ages grow by the time that passed since the last look: the larger of what the wall clock and the
kernel's boot clock say. A wall clock set back or corrected therefore cannot stop them. After a reboot
only the wall clock is left; if it is then behind the last time recorded, the system browser is
refused until the clock is right. A record that cannot be read or written refuses it too.

The age of the security lists follows the same rules. It is the time since the archive signed the newest
ones seen, so only a refresh that brought newer ones lowers it: not a failed refresh, one from a mirror
that stands still, or lists that disappear and come back."""
import calendar
import fcntl
import json
import os
import stat
import time
from contextlib import contextmanager
from dataclasses import dataclass

SCHEMA = 3
MAX_BYTES = 1 << 20
MAX_VERSIONS = 500
KEEP_OLD = 50               # versions no newer than the installed one, the latest seen
RELEASE = None              # (name, "YYYY-MM-DD") of a published release; set when it is built, None in the source tree
OLD_RELEASE_MONTHS = 6
DAY = 86400.0
MARGIN_S = 3600.0          # a wall clock this much behind is an ordinary correction


class StateError(Exception):
    pass


@dataclass(frozen=True)
class Status:
    outstanding: tuple = ()     # ((version, age in seconds), ...), oldest first
    clock_back: bool = False    # the wall clock went back since the last look
    lists_age: float | None = None  # seconds since the security lists were signed; None: never seen any
    lists_ahead: float = 0.0        # seconds by which their date is later than the wall clock

    def age_days(self):
        return self.outstanding[0][1] / DAY if self.outstanding else 0.0


def private_dir(path):
    """Creates or checks a directory of this user, mode 0700, not a symbolic link. Returns its path."""
    try:
        os.makedirs(os.path.dirname(path), mode=0o700, exist_ok=True)
        try:
            os.mkdir(path, 0o700)
        except FileExistsError:
            pass
        st = os.lstat(path)
    except OSError as e:
        raise StateError(f"the state directory cannot be used: {e.strerror}") from e
    if not stat.S_ISDIR(st.st_mode) or st.st_uid != os.geteuid() or st.st_mode & 0o077:
        raise StateError("the state directory must be a real directory of the server's user, mode 0700")
    return path


def read_private(path, limit=MAX_BYTES):
    """The bytes of a private regular file, or None if it does not exist."""
    try:
        fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK | os.O_CLOEXEC)
    except FileNotFoundError:
        return None
    except OSError as e:
        raise StateError(f"{os.path.basename(path)} cannot be read: {e.strerror}") from e
    if stat.S_ISDIR(os.fstat(fd).st_mode):
        os.close(fd)
        raise StateError(f"{os.path.basename(path)} is a directory")
    with open(fd, "rb") as f:
        st = os.fstat(f.fileno())
        if not stat.S_ISREG(st.st_mode) or st.st_uid != os.geteuid() or st.st_mode & 0o077:
            raise StateError(f"{os.path.basename(path)} is not a private file of the server's user")
        data = f.read(limit + 1)
    if len(data) > limit:
        raise StateError(f"{os.path.basename(path)} is too long")
    return data


def write_private(path, data):
    """Replaces a private file atomically and durably."""
    tmp = f"{path}.{os.getpid()}.{time.monotonic_ns()}.tmp"
    try:
        fd = os.open(tmp, os.O_CREAT | os.O_EXCL | os.O_WRONLY | os.O_NOFOLLOW | os.O_CLOEXEC, 0o600)
        try:
            with open(fd, "wb") as f:
                f.write(data)
                f.flush()
                os.fsync(f.fileno())
            os.replace(tmp, path)
        except BaseException:
            try:
                os.unlink(tmp)
            except OSError:
                pass
            raise
        d = os.open(os.path.dirname(path), os.O_RDONLY | os.O_DIRECTORY)
        try:
            os.fsync(d)
        finally:
            os.close(d)
    except OSError as e:
        raise StateError(f"{os.path.basename(path)} cannot be written: {e.strerror}") from e


@contextmanager
def locked(directory, name="lock"):
    """One process and thread at a time in the state directory."""
    try:
        fd = os.open(os.path.join(directory, name), os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW | os.O_CLOEXEC, 0o600)
    except OSError as e:
        raise StateError(f"the state directory cannot be locked: {e.strerror}") from e
    try:
        fcntl.flock(fd, fcntl.LOCK_EX)
        yield
    finally:
        os.close(fd)


def _number(v):
    return isinstance(v, (int, float)) and not isinstance(v, bool) and 0 <= v < 1e12


def _load(data):
    if data is None:
        return None
    try:
        d = json.loads(data.decode("utf-8"))
        if isinstance(d, dict) and d.get("schema") == 2 and "lists" not in d:    # before D-237: no lists seen yet
            d.update(schema=SCHEMA, lists={})
        ok = (isinstance(d, dict) and set(d) == {"schema", "wall", "boot", "uptime", "browsers", "lists"}
              and d["schema"] == SCHEMA and _number(d["wall"]) and _number(d["uptime"]) and isinstance(d["boot"], str)
              and isinstance(d["browsers"], dict)
              and all(isinstance(b, dict) and all(v and _number(age) for v, age in b.items())
                      for b in d["browsers"].values())
              and isinstance(d["lists"], dict)
              and all(isinstance(r, dict) and set(r) == {"date", "age"} and _number(r["date"]) and _number(r["age"])
                      for r in d["lists"].values()))
    except (UnicodeDecodeError, ValueError, RecursionError):
        ok = False
    if not ok:
        raise StateError("the record of outstanding updates is damaged; an operator must examine it")
    return d


def boot_clock():
    """(boot id, seconds since that boot, time asleep included)."""
    with open("/proc/sys/kernel/random/boot_id", encoding="ascii") as f:
        return f.read().strip(), time.clock_gettime(time.CLOCK_BOOTTIME)


def accept_clock(directory):
    """An operator's statement that the clock is right now. The ages stay as they are."""
    with locked(directory):
        for name, load in (("updates.json", _load), ("dates.json", _load_dates)):
            path = os.path.join(directory, name)
            d = load(read_private(path))
            if d is not None:
                boot, uptime = boot_clock()
                d.update(wall=time.time(), boot=boot, uptime=uptime)
                write_private(path, json.dumps(d, indent=1, sort_keys=True).encode("utf-8"))


def _clocks():
    try:
        return time.time(), *boot_clock()
    except (OSError, ValueError) as e:
        raise StateError("the time since the system started cannot be read") from e


def _passed(d, wall, boot, uptime):
    """(seconds since the record was written, whether the wall clock went back meanwhile)."""
    by_wall = wall - d["wall"]
    if d["boot"] == boot:
        return max(by_wall, uptime - d["uptime"], 0.0), by_wall < -MARGIN_S
    if by_wall < -MARGIN_S:
        raise StateError(f"the system clock is {-by_wall / DAY:.1f} days behind the last time recorded. Correct it; if "
                         f"it is right, the recorded time was wrong: run check_browser.py with --accept-clock")
    return max(by_wall, 0.0), False


def _load_dates(data):
    if data is None:
        return None
    try:
        d = json.loads(data.decode("utf-8"))
        ok = (isinstance(d, dict) and set(d) == {"schema", "wall", "boot", "uptime", "ages"} and d["schema"] == 1
              and _number(d["wall"]) and _number(d["uptime"]) and isinstance(d["boot"], str)
              and isinstance(d["ages"], dict) and all(k and _number(v) for k, v in d["ages"].items()))
    except (UnicodeDecodeError, ValueError, RecursionError):
        ok = False
    if not ok:
        raise StateError("the record of dates is damaged; an operator must examine it")
    return d


def age_since(directory, name, date):
    """Seconds since `date` (seconds since 1970), a date that this release of the server carries. Like the ages of updates it
    never goes back with the clock: once the date has come, its age is kept under `name` and grows on."""
    path = os.path.join(directory, "dates.json")
    with locked(directory):
        wall, boot, uptime = _clocks()
        d = _load_dates(read_private(path)) or {"schema": 1, "wall": wall, "boot": boot, "uptime": uptime, "ages": {}}
        passed, _ = _passed(d, wall, boot, uptime)
        for k in d["ages"]:
            d["ages"][k] += passed
        if name in d["ages"] or wall >= date:
            d["ages"][name] = max(d["ages"].get(name, 0.0), wall - date)
        while len(d["ages"]) > MAX_VERSIONS:        # floors of long ago, the oldest first
            del d["ages"][max((k for k in d["ages"] if k != name), key=d["ages"].get)]
        d.update(wall=wall, boot=boot, uptime=uptime)
        write_private(path, json.dumps(d, indent=1, sort_keys=True).encode("utf-8"))
        return d["ages"].get(name, 0.0)


def _lists_age(d, key, passed, wall, date):
    """(age, ahead) for Status, after bringing the record up to date. date: when the archive signed the
    lists that are there now, or None if there are none that can be used."""
    for r in d["lists"].values():
        r["age"] += passed
    if date is not None and date - wall > MARGIN_S:
        return None, date - wall            # one of the two is wrong: nothing is recorded from it
    r = d["lists"].get(key)
    if date is not None and (r is None or date > r["date"]):
        r = d["lists"][key] = {"date": date, "age": 0.0}
    if r is None:
        return None, 0.0
    r["age"] = max(r["age"], wall - r["date"])
    return (r["age"] if date is None else max(r["age"], wall - date)), 0.0      # older lists put back count as old


def observe(directory, key, installed, available, newer, lists_date=None, release=""):
    """Records what the package lists show for browser `key` and returns its Status.

    installed: the installed package version. available: the versions the lists offer (empty or None
    when they are missing or unreadable). newer(a, b): whether package version a is newer than b.
    lists_date: when the security lists that are there now were signed (seconds since 1970), or None.
    release: the distribution's release; the lists of one say nothing about another."""
    path = os.path.join(directory, "updates.json")
    with locked(directory):
        wall, boot, uptime = _clocks()
        d = _load(read_private(path)) or {"schema": SCHEMA, "wall": wall, "boot": boot, "uptime": uptime, "browsers": {},
                                              "lists": {}}
        passed, back = _passed(d, wall, boot, uptime)
        for b in d["browsers"].values():
            for v in b:
                b[v] += passed
        lists_age, ahead = _lists_age(d, f"{key}/{release}", passed, wall, lists_date)
        seen = d["browsers"].setdefault(key, {})
        for v in [installed, *(available or ())]:
            seen.setdefault(v, 0.0)
        old = sorted((v for v in seen if v != installed and not newer(v, installed)), key=seen.get)
        for v in old[KEEP_OLD:]:
            del seen[v]
        if len(seen) > MAX_VERSIONS:
            raise StateError("too many versions are recorded")
        d.update(wall=wall, boot=boot, uptime=uptime)
        write_private(path, json.dumps(d, indent=1, sort_keys=True).encode("utf-8"))
    out = [(v, age) for v, age in seen.items() if v != installed and newer(v, installed)]
    return Status(tuple(sorted(out, key=lambda i: (-i[1], i[0]))), back, lists_age, ahead)


def release_note(now=None):
    """A warning if this copy of the server is old (D-248, D-253), else None. It never refuses anything because of it."""
    if RELEASE is None:
        return None
    months = int(((time.time() if now is None else now) - calendar.timegm(time.strptime(RELEASE[1], "%Y-%m-%d"))) / DAY / 30.44)
    if months < OLD_RELEASE_MONTHS:
        return None
    return (f"this Splitweb release ({RELEASE[0]}) is {months} months old. It may not know about recent browser problems. Look for a "
            f"newer release, and keep the browser updated")
