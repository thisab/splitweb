"""Watches one running browser from a thread of its own (D-250, D-260).

Administrative policies: the browser reads them while it runs, and one of them could lift the network guard. The server
never changes or outvotes a policy; it uses a browser that has none, and ends it when one appears. That is a race with the
browser, not a security boundary (docs/d/PORTABLE-PLAN.md 3.3).

Child processes: each second the switches, the program and the sandbox of every process are compared with what they must
be. A violation ends the browser, and the session with it."""
import ctypes
import errno
import os
import select
import signal
import struct
import threading
import time

from . import launch_policy

EVERY_S = 1.0               # the look; kernel notification comes in between
STALL_S = 3.0               # a watch that stood still for longer has seen nothing meanwhile
GRACE_S = 2.0               # a new process enters its sandbox only after its start
END_S = 2.0                 # the longest the thread goes on ending processes
PARTS = ("managed", "recommended", "enrollment")
# inotify(7), <linux/inotify.h>
MODIFY, ATTRIB, MOVED_FROM, MOVED_TO, CREATE, DELETE = 0x2, 0x4, 0x40, 0x80, 0x100, 0x200
DELETE_SELF, MOVE_SELF, OVERFLOW, ISDIR = 0x400, 0x800, 0x4000, 0x40000000
EVENTS = MODIFY | ATTRIB | MOVED_FROM | MOVED_TO | CREATE | DELETE | DELETE_SELF | MOVE_SELF
# Chromium runs these three without a sandbox on Linux, by its own design
UNSANDBOXED = {"network.mojom.NetworkService", "audio.mojom.AudioService", "video_capture.mojom.VideoCaptureService"}
CDM = "media.mojom.CdmServiceBroker"
MODULE_USED = "a page uses the browser's protected-content module; its process is sandboxed"


PUBLIC = "The server ended the browser, or did not use it, because one of its safety checks failed. The server's log says which"


class WatchError(Exception):
    """The browser cannot be used: it has administrative policies, a process that is not as it must be, or it cannot be
    watched. The text says which; public is what a client may read of it: no numbers, paths or names from inside the server."""

    def __init__(self, text, public=None):
        super().__init__(text)
        self.public = public or PUBLIC


def managed_text(title, where):
    return (f"This computer's {title} is managed by an administrator (files in {where}). Splitweb does not change such "
            f"settings and cannot use this browser")


def policy_files(dirs):
    """The first policy directory of these with anything but subdirectories in it, or None. The browser does not read
    subdirectories of the three. A directory that cannot be read counts: nobody can tell what is in it. WatchError if the
    server has no file descriptors or memory left to look."""
    for top in dirs:
        for d in (top, *(os.path.join(top, p) for p in PARTS)):
            try:
                with os.scandir(d) as entries:
                    if any(not e.is_dir() for e in entries):
                        return top
            except (FileNotFoundError, NotADirectoryError):
                if os.path.lexists(d) and not os.path.isdir(d):     # a file or a dangling link in the directory's place
                    return top
            except OSError as e:
                if e.errno in (errno.EMFILE, errno.ENFILE, errno.ENOMEM):
                    raise WatchError(f"the policy directories cannot be read ({e.strerror})") from e
                return top
    return None


class Notify:
    """inotify on the policy directories and every directory above them, so that one created later is seen."""

    def __init__(self, dirs):
        self.libc = ctypes.CDLL(None, use_errno=True)
        self.fd = self.libc.inotify_init1(os.O_CLOEXEC | os.O_NONBLOCK)
        if self.fd < 0:
            raise WatchError(f"the policy directories cannot be watched ({os.strerror(ctypes.get_errno())}; see the limit "
                          f"fs.inotify.max_user_instances)")
        self.inside = [os.path.join(d, p) for d in dirs for p in PARTS] + list(dirs)
        above = set()
        for d in dirs:
            while (d := os.path.dirname(d)) != "/":
                above.add(d)
        self.paths = sorted(above) + sorted(self.inside)
        self.within = set()                 # watch descriptors of the policy directories themselves
        try:
            self.arm()
        except WatchError:
            self.close()
            raise

    def arm(self):
        for p in self.paths:
            wd = self.libc.inotify_add_watch(self.fd, os.fsencode(p), EVENTS)
            if wd >= 0:
                if p in self.inside:
                    self.within.add(wd)
            elif ctypes.get_errno() not in (errno.ENOENT, errno.ENOTDIR):
                raise WatchError(f"{p} cannot be watched ({os.strerror(ctypes.get_errno())})")

    def read(self):
        """True if a policy file was touched, also one that is gone again; else the watches are set up again, for
        directories that are new."""
        touched = False
        while True:
            try:
                raw = os.read(self.fd, 65536)
            except BlockingIOError:
                break
            at = 0
            while at < len(raw):
                wd, mask, _, n = struct.unpack_from("iIII", raw, at)
                at += 16 + n
                touched |= bool(mask & OVERFLOW) or wd in self.within and n > 0 and not mask & ISDIR
        self.arm()
        return touched

    def close(self):
        os.close(self.fd)


def status(pid):
    """(state, session, start time) of a process, or None."""
    try:
        with open(f"/proc/{pid}/stat") as f:
            s = f.read().rsplit(")", 1)[1].split()
        return s[0], int(s[3]), s[19]
    except (OSError, IndexError, ValueError):
        return None


def fields(pid):
    with open(f"/proc/{pid}/status") as f:
        return {k: v.strip() for k, _, v in (line.partition(":") for line in f)}


def confined(pid, bpid, namespaces=True):
    """Whether a process has no_new_privs and a system-call filter of its own, more than the browser process bpid, which may
    have inherited one from a container or a service; and, if asked, its own user and process namespaces. None if it
    cannot be read."""
    try:
        st, browsers = fields(pid), fields(bpid)
        ok = st["Seccomp"] == "2" and st["NoNewPrivs"] == "1"
        if "Seccomp_filters" in st:             # Linux 5.9
            ok = ok and int(st["Seccomp_filters"]) > int(browsers["Seccomp_filters"])
        elif browsers["Seccomp"] != "0":
            return None                         # nobody can tell whose filter it is
        return ok and (not namespaces or all(os.readlink(f"/proc/{pid}/ns/{k}") != os.readlink(f"/proc/{bpid}/ns/{k}")
                                             for k in ("user", "pid")))
    except (OSError, KeyError, ValueError):
        return None


def judge(pid, bpid, trusted, accepted=None):
    """(problem, may pass): what is wrong with one process of the browser, or None, and whether it can still come right
    because the process has only just started; then what to log about it once, or None. accepted: a set of the other programs'
    files found right before; a package update removes their names while they run."""
    accepted = set() if accepted is None else accepted
    try:
        with open(f"/proc/{pid}/cmdline", "rb") as f:
            argv = launch_policy.arguments(f.read())
        mine, exe = os.stat(f"/proc/{pid}/exe"), os.readlink(f"/proc/{pid}/exe")
        browsers = os.stat(f"/proc/{bpid}/exe")
    except OSError:
        return "a process that cannot be examined", True, None
    if (mine.st_dev, mine.st_ino) != (browsers.st_dev, browsers.st_ino):
        # a tool of the system that the browser asks something; it is as trusted as the browser's own package
        if (mine.st_dev, mine.st_ino) not in accepted:
            if not trusted(exe):
                return f"the unknown program {exe}", False, None
            accepted.add((mine.st_dev, mine.st_ino))
        return None, False, f"the browser started {exe.removesuffix(' (deleted)')}"
    bad = launch_policy.forbidden(argv)
    if bad:
        return f"a process started with {', '.join(bad)}", False, None
    if pid == bpid:
        return None, False, None
    value = {k: v for k, _, v in (a.partition("=") for a in argv)}
    kind, service, box = value.get("--type"), value.get("--utility-sub-type", ""), value.get("--service-sandbox-type")
    if kind == "utility" and box == "none":
        return None, False, None if service in UNSANDBOXED else f"the browser runs {service or 'a service'} without a sandbox"
    if kind in ("renderer", "gpu-process", "utility", "ppapi"):
        if not confined(pid, bpid, kind == "renderer"):
            return f"a {kind} process without its sandbox", True, None
        if service == CDM:
            return None, False, MODULE_USED
    return None, False, None


class Watch(threading.Thread):
    """policies: the policy directories, none for the pinned source. Once reason is set the browser's processes have been
    sent SIGKILL and ended() is called; nothing else ends it."""

    def __init__(self, policies=(), title="browser", log=None):
        super().__init__(daemon=True, name="browser-watch")
        self.policies, self.title, self.log = tuple(policies), title, log or (lambda s: None)
        self.reason, self.public, self.ended = None, None, lambda: None
        self.bpid = self.born = self.pids = self.pidfd = None
        self.known, self.accepted = set(), set()        # processes seen, as (pid, start time); programs, as (device, inode)
        self.trusted = lambda path: False
        self.said, self.since = set(), {}
        self.module_used = False            # seen since this was last asked and set back (protected.Camera)
        self.lock = threading.Lock()
        self.wake_r, self.wake_w = os.pipe()
        self.stopping = False
        self.notify = None
        try:
            self.notify = Notify(self.policies) if self.policies else None
            self.look()                     # after the watch began: nothing can come in between
        except WatchError:
            self.close()
            raise

    def look(self):
        where = policy_files(self.policies)
        if where:
            raise WatchError(*[managed_text(self.title, where)] * 2)

    def attach(self, bpid, pids, trusted):
        """The browser runs. pids(): every process of it that can be found without asking the browser. Returns when each
        of them is as it must be, before any page of a client."""
        with self.lock:
            st = status(bpid)
            self.born = st and st[2]
            self.pids, self.trusted, self.bpid = pids, trusted, bpid
            try:
                self.pidfd = os.pidfd_open(bpid)        # to end it even when nothing can be opened any more
            except OSError:
                pass
            self.children(time.monotonic())
            while self.since and self.reason is None:
                time.sleep(0.02)
                self.children(time.monotonic())
        self.check()

    def check(self):
        """Raises WatchError if a policy exists now, appeared since the watch began, or the watch ended the browser for
        another reason. The caller closes the browser."""
        with self.lock:
            if self.notify and self.reason is None and self.notify.read():
                self.end(*[self.touched()] * 2)
        if self.reason:
            raise WatchError(self.reason, self.public)
        self.look()

    def touched(self):
        return managed_text(self.title, policy_files(self.policies) or f"{self.policies[0]}, changed just now")

    def run(self):
        last, fds = time.monotonic(), [self.wake_r] + ([self.notify.fd] if self.notify else [])
        due = last
        try:
            while not self.stopping and self.reason is None:
                ready = select.select(fds, [], [], max(0.0, due - time.monotonic()))[0]
                if self.wake_r in ready or self.stopping:
                    return
                if self.bpid and not self.alive():
                    return self.kill()      # it ended by itself; what it left behind does not go on unwatched
                now = time.monotonic()
                with self.lock:
                    try:
                        if self.reason is None and self.notify:
                            if now - last > STALL_S:
                                self.end(f"the server stood still for {now - last:.0f} s and could not watch for "
                                         f"administrative policies")
                            elif self.notify.read():
                                self.end(*[self.touched()] * 2)
                            else:
                                self.look()
                        if self.reason is None and self.bpid and now >= due:
                            self.children(now)
                    except WatchError as e:
                        self.end(str(e), e.public)
                    except Exception as e:          # an unwatched browser does not go on
                        self.end(f"the watch over the browser failed ({type(e).__name__}: {e})")
                last = now                  # what took long within this turn counts too
                if now >= due:
                    due = time.monotonic() + EVERY_S
        finally:
            if self.reason:
                self.ended()

    def children(self, now):
        found = {}
        for pid in self.pids():
            st = status(pid)
            if st is None or st[0] in "ZX":
                continue
            self.known.add((pid, st[2]))
            problem, passing, note = judge(pid, self.bpid, self.trusted, self.accepted)
            self.module_used |= note == MODULE_USED
            if note and note not in self.said and len(self.said) < 50:
                self.said.add(note)
                self.say(note)
            if problem:
                st = status(pid)            # it may have ended while being examined
                if st is None or st[0] in "ZX":
                    continue
                found[pid, st[2]] = first = self.since.get((pid, st[2]), now)
                if not passing or now - first >= GRACE_S:
                    return self.end(f"The browser had {problem} (pid {pid}). The session was ended")
        self.since = found

    def alive(self):
        """Whether the browser's process still is the one that was attached."""
        if self.pidfd is not None:          # needs no new descriptor, and the number cannot have changed hands
            end = select.poll()
            end.register(self.pidfd, select.POLLIN)
            return not end.poll(0)
        st = status(self.bpid)
        return st is not None and st[2] == self.born and st[0] not in "ZX"

    def say(self, text):
        """Logs from a thread of its own: an output that nobody reads must not stop the watch."""
        t = threading.Thread(target=self.log, args=(text,), daemon=True)
        t.start()
        t.join(0.2)

    def kill(self):
        """Ends the browser's processes. Once the browser itself is gone its number may belong to somebody else: then only the
        processes seen before are ended."""
        deadline, all_ = time.monotonic() + END_S, self.alive()
        while True:
            try:
                if self.pidfd is not None:
                    signal.pidfd_send_signal(self.pidfd, signal.SIGKILL)
            except OSError:
                pass
            left = []
            try:
                for p in self.pids() if all_ else [p for p, _ in self.known]:
                    st = status(p)
                    if st and st[0] not in "ZX" and (all_ or (p, st[2]) in self.known):
                        self.known.add((p, st[2]))
                        left.append(p)
                        os.kill(p, signal.SIGKILL)
            except OSError:         # no descriptors left: the browser itself has got the signal, and its other processes end with it
                left.append(None)
            if not left or time.monotonic() >= deadline:
                return
            time.sleep(0.002)

    def end(self, reason, public=None):
        """The processes first, then the explanation."""
        self.reason, self.public = reason, public or PUBLIC
        if self.bpid:
            self.kill()
            self.say(f"the browser was ended: {reason}")

    def stop(self):
        """Before the browser is closed in the ordinary way: its processes end then in any order."""
        self.stopping = True
        if self.wake_w is not None:
            os.write(self.wake_w, b"x")
        if self.is_alive():
            self.join(END_S + 3)
        self.close()

    def close(self):
        if self.wake_w is None or self.is_alive():
            return
        for fd in (self.wake_r, self.wake_w):
            os.close(fd)
        self.wake_r = self.wake_w = None
        if self.pidfd is not None:
            os.close(self.pidfd)
            self.pidfd = None
        if self.notify:
            self.notify.close()
            self.notify = None
