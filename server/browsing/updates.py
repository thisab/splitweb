"""Known updates of the system browser that are not installed yet (D-235).

Every package version newer than the installed one is recorded with the time it was first seen. The
time allowed runs from the oldest of them. A record ends only when that version, or a newer one, is
installed: a superseding release is added beside it, and missing, stale or older package lists
remove nothing. The latest time seen is stored too, so a clock set back does not extend anything.
A record that cannot be read or written refuses the system browser."""
import fcntl
import json
import os
import stat
import time
from contextlib import contextmanager
from dataclasses import dataclass

SCHEMA = 1
MAX_BYTES = 1 << 20
MAX_VERSIONS = 500
DAY = 86400.0


class StateError(Exception):
    pass


@dataclass(frozen=True)
class Status:
    outstanding: tuple = ()     # ((version, first seen), ...), oldest first
    now: float = 0.0
    clock_back: bool = False    # the system clock is more than a day behind the latest time seen

    @property
    def oldest(self):
        return self.outstanding[0] if self.outstanding else None

    def age_days(self):
        return (self.now - self.outstanding[0][1]) / DAY if self.outstanding else 0.0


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
        return {"schema": SCHEMA, "clock": 0.0, "browsers": {}}
    try:
        d = json.loads(data.decode("utf-8"))
        ok = (isinstance(d, dict) and set(d) == {"schema", "clock", "browsers"} and d["schema"] == SCHEMA
              and _number(d["clock"]) and isinstance(d["browsers"], dict)
              and all(isinstance(b, dict) and set(b) == {"installed", "outstanding"}
                      and isinstance(b["installed"], str) and isinstance(b["outstanding"], dict)
                      and all(k and _number(t) and t <= d["clock"] for k, t in b["outstanding"].items())
                      for b in d["browsers"].values()))
    except (UnicodeDecodeError, ValueError, RecursionError):
        ok = False
    if not ok:
        raise StateError("the record of outstanding updates is damaged; an operator must examine it")
    return d


def observe(directory, key, installed, available, newer, now=None):
    """Records what the package lists show for browser `key` and returns its Status.

    installed: the installed package version. available: the versions the lists offer (empty or None
    when they are missing or unreadable). newer(a, b): whether package version a is newer than b."""
    path = os.path.join(directory, "updates.json")
    now = time.time() if now is None else now
    with locked(directory):
        d = _load(read_private(path))
        latest = d["clock"]
        at = max(now, latest)
        b = d["browsers"].setdefault(key, {"installed": installed, "outstanding": {}})
        seen = dict(b["outstanding"])
        if b["installed"] != installed and newer(b["installed"], installed):
            seen.setdefault(b["installed"], at)     # an older browser came back: the newer one is outstanding
        for v in available or ():
            seen.setdefault(v, at)
        seen = {v: t for v, t in seen.items() if v != installed and newer(v, installed)}
        if len(seen) > MAX_VERSIONS:
            raise StateError("too many outstanding updates are recorded")
        d["clock"], d["browsers"][key] = at, {"installed": installed, "outstanding": seen}
        write_private(path, json.dumps(d, indent=1, sort_keys=True).encode("utf-8"))
    return Status(tuple(sorted(seen.items(), key=lambda i: (i[1], i[0]))), at, now < latest - DAY)
