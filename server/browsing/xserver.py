"""Private X server of one browser session (D-204 follow-up): headed Chromium runs on its
own Xvfb, which itself runs inside a bubblewrap sandbox.

Why a sandbox: Xvfb keeps its display number, lock file, sockets and keymap files in
shared host locations (/tmp/.X11-unix, /tmp/.X<n>-lock, the abstract socket namespace,
TCP). A bare Xvfb can take over or delete those of another server, as an earlier run
showed with the operator's desktop display. Inside bwrap it sees only what is bound in:
a read-only system tree, a private tmpfs /tmp, its own network namespace (so no host
abstract or TCP sockets) and one writable directory, bound over /tmp/.X11-unix, that is a
subdirectory of this object's private 0700 directory. Whatever Xvfb creates or deletes
lands there or in the tmpfs, never on a host X11 resource, whatever its flags.

Chromium stays outside the sandbox (its own namespace sandbox cannot run in it) and
connects by full socket path: DISPLAY=<dir>/x11/X1 has no colon, so libxcb takes it as a
path. The display number inside the sandbox is the constant 1; it is never 0.

Access: other users cannot reach the socket (the directory is 0700). A process of the
same user can still try to connect, and the cookie is then the only gate: a fresh
MIT-MAGIC-COOKIE-1 in <dir>/Xauthority, written before the server exists, is Xvfb's only
authorization. It is not a boundary against same-user code that can read that file.
IPC: the sandbox has its own IPC namespace, so no SysV shared memory, semaphores or
message queues of the host are reachable from it. MIT-SHM is disabled in Xvfb: its SysV
form cannot work across the namespaces, and Chromium then sends images over the socket.

Fail closed: a missing piece (bwrap, Xvfb, a sound private directory) is an XServerError;
there is no fallback to the shared X11 namespace. Before it execs Xvfb, a guard in the
sandbox refuses (exit 97) unless /tmp/.X11-unix is the private directory, is empty, and
no X11 socket is visible in the network namespace.

Lifetime: bwrap --die-with-parent makes the kernel kill the sandbox when its parent
dies; the parent is the thread that started it (PR_SET_PDEATHSIG is per thread), which is
the session's worker thread for the session's whole life. -terminate ends Xvfb when the
last client (Chromium) disconnects. stop() kills only what this object started: the
namespace's init (child-pid from bwrap's --info-fd; this ends every process in the pid
namespace), then bwrap. orphans() reports leftovers of a killed parent and never kills.
"""
import json
import os
import secrets
import select
import shutil
import signal
import stat
import subprocess
import tempfile
import threading
import time

DIR_PREFIX = "splitweb-x-"
COOKIE_BYTES = 16
AUTH_NAME = b"MIT-MAGIC-COOKIE-1"
FAMILY_WILD = 0xFFFF
DISPLAY_NUMBER = 1          # inside the sandbox; never 0
GUARD_EXIT = 97
SUN_PATH_MAX = 108          # sizeof(sockaddr_un.sun_path)
INFO_MAX = 4096
SANDBOX_PATH = "/usr/bin:/bin"
SYSTEM_LINKS = ("bin", "sbin", "lib", "lib32", "lib64", "libx32")
ETC_FILES = ("/etc/ld.so.cache", "/etc/ld.so.conf", "/etc/ld.so.conf.d", "/etc/X11/xkb")

# Runs inside the sandbox. $1 is the private directory's "st_dev:st_ino" seen from the host,
# $2 the Xvfb binary, the rest its arguments: all passed as parameters, never interpolated.
GUARD_SCRIPT = r"""
fail() { echo "guard: $1" >&2; exit 97; }
[ "$#" -ge 3 ] || fail "bad arguments"
want=$1; xvfb=$2; shift 2
got=$(stat -c %d:%i /tmp/.X11-unix 2>/dev/null) || fail "/tmp/.X11-unix is missing"
[ "$got" = "$want" ] || fail "/tmp/.X11-unix is not the private directory"
entries=$(ls -A /tmp/.X11-unix) || fail "/tmp/.X11-unix cannot be listed"
[ -z "$entries" ] || fail "/tmp/.X11-unix is not empty"
[ -r /proc/net/unix ] || fail "cannot read /proc/net/unix"
while read -r line; do
    case $line in *"/tmp/.X11-unix"*) fail "an X11 socket is visible in the network namespace";; esac
done < /proc/net/unix || fail "cannot read /proc/net/unix"
exec "$xvfb" "$@"
"""

_live_lock = threading.Lock()
_live_dirs = set()


class XServerError(Exception):
    """The private X server could not be started or verified."""


def runtime_root():
    """Directory for private X directories: systemd RuntimeDirectory=, else XDG_RUNTIME_DIR, else temp."""
    d = os.environ.get("RUNTIME_DIRECTORY", "").split(":")[0]
    if d:
        return d
    return os.environ.get("XDG_RUNTIME_DIR") or tempfile.gettempdir()


def xau_record(cookie):
    """One Xauthority record, family wild, any address and display, MIT-MAGIC-COOKIE-1.

    Format reference: Xau(3), the X11 authorization file layout: family as big-endian u16,
    then address, display number, name and data, each as a big-endian u16 length and bytes.
    """
    def counted(b):
        return len(b).to_bytes(2, "big") + b
    return (FAMILY_WILD.to_bytes(2, "big") + counted(b"") + counted(b"")
            + counted(AUTH_NAME) + counted(cookie))


def xvfb_argv(xvfb, width, height):
    """Xvfb's command line inside the sandbox: its own cookie, no TCP, no abstract socket,
    no MIT-SHM."""
    return [xvfb, ":%d" % DISPLAY_NUMBER, "-auth", "/tmp/splitweb-auth",
            "-nolisten", "tcp", "-nolisten", "local", "-terminate", "-tst",
            "-extension", "MIT-SHM",
            "-screen", "0", "%dx%dx24" % (width, height)]


def guard_argv(devino, xvfb_cmd):
    """The inner command: the guard script, then (if it passes) Xvfb by exec."""
    return ["/bin/sh", "-c", GUARD_SCRIPT, "splitweb-guard", devino] + list(xvfb_cmd)


def bwrap_argv(inner_argv, bwrap, private_dir, info_fd, host_root="/"):
    """The bwrap command line. Order matters: mounts apply in sequence.

    Only a read-only system tree is visible (/usr and the top-level links or directories
    that usually point into it, plus the loader cache and the keymap data), a private
    tmpfs /tmp, and <private_dir>/x11 over /tmp/.X11-unix; the sandbox's own root is then
    remounted read-only. Every namespace bwrap can unshare is unshared, IPC included.
    """
    argv = [bwrap, "--die-with-parent", "--new-session", "--unshare-user", "--unshare-pid",
            "--unshare-net", "--unshare-uts", "--unshare-ipc", "--unshare-cgroup-try",
            "--info-fd", str(info_fd),
            "--ro-bind", "/usr", "/usr"]
    for name in SYSTEM_LINKS:
        p = os.path.join(host_root, name)
        if os.path.islink(p):
            argv += ["--symlink", os.readlink(p), "/" + name]
        elif os.path.isdir(p):
            argv += ["--ro-bind", "/" + name, "/" + name]
    for p in ETC_FILES:
        argv += ["--ro-bind-try", p, p]
    argv += ["--dev", "/dev", "--proc", "/proc", "--tmpfs", "/tmp",
             "--dir", "/tmp/.X11-unix",
             "--bind", os.path.join(private_dir, "x11"), "/tmp/.X11-unix",
             "--ro-bind", os.path.join(private_dir, "Xauthority"), "/tmp/splitweb-auth",
             "--remount-ro", "/",          # bwrap's own root (and /etc in it) read-only too
             "--clearenv", "--setenv", "PATH", SANDBOX_PATH, "--chdir", "/"]
    return argv + list(inner_argv)


def parse_info(data):
    """child-pid from bwrap's --info-fd JSON; strict, raises ValueError."""
    try:
        obj = json.loads(data.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as e:
        raise ValueError("invalid sandbox report: %s" % e)
    pid = obj.get("child-pid") if isinstance(obj, dict) else None
    if not isinstance(pid, int) or isinstance(pid, bool) or pid <= 1:
        raise ValueError("invalid sandbox report: no usable child-pid")
    return pid


def _proc_start(pid):
    """Start time (clock ticks, /proc/<pid>/stat field 22) of a live process, else None.
    Identifies a process, so a reused pid is never signalled by mistake."""
    try:
        with open("/proc/%d/stat" % pid) as f:
            rest = f.read().rsplit(")", 1)[1].split()
    except (OSError, IndexError):
        return None
    if rest[0] == "Z":
        return None
    try:
        return rest[19]
    except IndexError:
        return None


def _ppid(pid):
    """Parent pid of a process, else None."""
    try:
        with open("/proc/%d/stat" % pid) as f:
            return int(f.read().rsplit(")", 1)[1].split()[1])
    except (OSError, IndexError, ValueError):
        return None


def _err_tail(path):
    """The last 2 KiB of the sandbox's stderr, as lines."""
    try:
        with open(path, "rb") as f:
            f.seek(0, os.SEEK_END)
            f.seek(max(0, f.tell() - 2048))
            return f.read().decode("utf-8", "replace").strip().splitlines()
    except OSError:
        return []


def _last_line(path):
    """The last informative stderr line (a bare "(EE)" marker is skipped)."""
    lines = [l.strip() for l in _err_tail(path) if l.strip() not in ("", "(EE)")]
    return lines[-1][:200] if lines else ""


def _which(name, given, package):
    """Absolute real path of an executable; XServerError naming the package if absent."""
    p = given or shutil.which(name)
    if not p or not os.path.isfile(os.path.realpath(p)) or not os.access(p, os.X_OK):
        raise XServerError("%s is not installed (package %s)" % (name, package))
    return os.path.realpath(p)


class XServer:
    """One Xvfb in a bwrap sandbox with a private socket directory and cookie; see the module docstring."""

    def __init__(self, width, height, log=None, xvfb=None, deadline_s=10.0, root=None, bwrap=None):
        self.width = int(width)
        self.height = int(height)
        self.log = log
        self.xvfb = xvfb
        self.bwrap = bwrap
        self.deadline_s = deadline_s
        self.root = os.path.realpath(root or runtime_root())
        self.display = None
        self.xauthority = None
        self.dir = None
        self.pid = None             # bwrap's pid, the process this object started
        self._proc = None
        self._child = None          # (pid, start time) of the namespace's init
        self._pidfd = None          # pidfd of that init: signals cannot reach a reused pid
        self._errfile = None

    def _say(self, msg):
        if self.log:
            self.log(msg)

    def start(self):
        """Start Xvfb; returns self. On failure raises XServerError and leaves nothing behind."""
        t0 = time.monotonic()
        try:
            self._start(t0)
        except BaseException as e:
            self.stop()
            if isinstance(e, OSError):
                raise XServerError("private X server setup failed: %s" % e) from e
            raise
        self._say("xserver: display %s pid %d started in %d ms"
                  % (self.display, self.pid, (time.monotonic() - t0) * 1000))
        return self

    def _start(self, t0):
        bwrap = _which("bwrap", self.bwrap, "bubblewrap")
        xvfb = _which("Xvfb", self.xvfb, "xvfb")
        try:
            self.dir = tempfile.mkdtemp(prefix=DIR_PREFIX, dir=self.root)
        except OSError as e:
            raise XServerError("cannot create the private directory: %s" % e.strerror)
        with _live_lock:
            _live_dirs.add(os.path.realpath(self.dir))
        write_owner(self.dir)           # first: a directory left at any later point is recognisable
        self._private_dir_checks()
        sock = os.path.join(self.dir, "x11", "X%d" % DISPLAY_NUMBER)
        if ":" in sock or len(sock.encode()) >= SUN_PATH_MAX:
            raise XServerError("the socket path is unusable (a colon, or %d bytes, limit %d)"
                               % (len(sock.encode()), SUN_PATH_MAX - 1))
        self.display = sock
        self.xauthority = os.path.join(self.dir, "Xauthority")
        fd = os.open(self.xauthority, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
        try:
            os.write(fd, xau_record(secrets.token_bytes(COOKIE_BYTES)))
        finally:
            os.close(fd)
        xst = os.stat(os.path.join(self.dir, "x11"))
        inner = guard_argv("%d:%d" % (xst.st_dev, xst.st_ino),
                           xvfb_argv(xvfb, self.width, self.height))
        self._errfile = os.path.join(self.dir, "sandbox.err")
        rfd, wfd = os.pipe()
        try:
            argv = bwrap_argv(inner, bwrap, self.dir, wfd)
            err = os.open(self._errfile, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
            try:
                # No preexec_fn and no PDEATHSIG here: bwrap sets its own (--die-with-parent).
                self._proc = subprocess.Popen(
                    argv, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=err,
                    pass_fds=(wfd,), env={"PATH": SANDBOX_PATH}, start_new_session=True)
            except OSError as e:
                raise XServerError("cannot run bwrap: %s" % e.strerror)
            finally:
                os.close(err)
                os.close(wfd)
                wfd = -1
            self.pid = self._proc.pid
            self._child = self._read_info(rfd, t0)
        finally:
            os.close(rfd)
            if wfd >= 0:
                os.close(wfd)
        self._wait_socket(sock, t0)

    def _private_dir_checks(self):
        """The directory must be ours and 0700; its x11 subdirectory is created 0700."""
        st = os.stat(self.dir)
        if (st.st_mode & 0o777) != 0o700 or st.st_uid != os.geteuid():
            raise XServerError("the private directory has the wrong mode or owner")
        sub = os.path.join(self.dir, "x11")
        os.mkdir(sub, 0o700)
        os.chmod(sub, 0o700)
        st = os.stat(sub)
        if (st.st_mode & 0o777) != 0o700 or st.st_uid != os.geteuid():
            raise XServerError("the socket directory has the wrong mode or owner")

    def _failure(self):
        """A reason if the sandbox process has exited, else None."""
        try:
            rc = self._proc.wait(1.0)
        except subprocess.TimeoutExpired:
            return None
        line = _last_line(self._errfile)
        if rc == GUARD_EXIT:
            return "guard refused to start Xvfb%s" % (": " + line if line else "")
        return "the sandbox exited with status %d%s" % (rc, ": " + line if line else "")

    def _read_info(self, rfd, t0):
        """Read bwrap's JSON report (bounded, strict); returns (child pid, its start time)."""
        data = b""
        while True:
            left = self.deadline_s - (time.monotonic() - t0)
            if left <= 0:
                line = _last_line(self._errfile)
                raise XServerError("the sandbox did not report within the deadline%s"
                                   % (": " + line if line else ""))
            if self._proc.poll() is not None and not select.select([rfd], [], [], 0)[0]:
                raise XServerError(self._failure() or "the sandbox exited")
            if not select.select([rfd], [], [], min(left, 0.05))[0]:
                continue
            chunk = os.read(rfd, INFO_MAX + 1 - len(data))
            data += chunk
            if len(data) > INFO_MAX:
                raise XServerError("invalid sandbox report: too long")
            try:
                pid = parse_info(data)
            except ValueError as e:
                if chunk:
                    continue                    # maybe incomplete
                reason = self._failure()        # EOF
                raise XServerError(reason or str(e))
            start = _proc_start(pid)
            if start is None or _ppid(pid) != self.pid:
                raise XServerError(self._failure() or "the sandbox's init is not bwrap's child")
            try:
                self._pidfd = os.pidfd_open(pid)
            except OSError as e:
                raise XServerError("cannot hold the sandbox's init: %s" % e.strerror)
            if _ppid(pid) != self.pid or _proc_start(pid) != start:     # the pidfd is that process
                # refused either way; when the sandbox has exited meanwhile (a guard that refused
                # at once, reaped by bwrap), its own reason is the one reported (D-226)
                raise XServerError(self._failure() or "the sandbox's init changed while it was being identified")
            return pid, start

    def _wait_socket(self, sock, t0):
        """Wait until Xvfb's socket exists. No X connection is opened to probe: -terminate
        would end the server when that client left."""
        while True:
            try:
                if stat.S_ISSOCK(os.lstat(sock).st_mode):
                    return
            except OSError:
                pass
            if self._proc.poll() is not None:
                raise XServerError(self._failure() or "the sandbox exited")
            if time.monotonic() - t0 > self.deadline_s:
                line = _last_line(self._errfile)
                raise XServerError("Xvfb did not listen within the deadline%s"
                                   % (": " + line if line else ""))
            time.sleep(0.02)

    def env(self):
        return {"DISPLAY": self.display, "XAUTHORITY": self.xauthority}

    def _child_alive(self):
        return (self._child is not None and self._child[1] is not None
                and _proc_start(self._child[0]) == self._child[1])

    def rss_kib(self):
        """Resident memory of the sandbox's processes (bwrap and everything below it), KiB, for
        the session's memory accounting; 0 when it is not running."""
        if not self.pid:
            return 0
        children = {}
        for d in os.listdir("/proc"):
            if d.isdigit():
                try:
                    with open(f"/proc/{d}/stat") as f:
                        children.setdefault(int(f.read().rsplit(")", 1)[1].split()[1]), []).append(int(d))
                except (OSError, IndexError, ValueError):
                    pass
        total, todo = 0, [self.pid]
        while todo:
            q = todo.pop()
            todo += children.get(q, [])
            try:
                with open(f"/proc/{q}/status") as f:
                    total += next((int(l.split()[1]) for l in f if l.startswith("VmRSS:")), 0)
            except OSError:
                pass
        return total

    def alive(self):
        return self._proc is not None and self._proc.poll() is None and self._child_alive()

    def stop(self, timeout=5.0):
        """Stop the sandbox, remove the directory. Idempotent.

        Kills the namespace's init (ending every process in the sandbox), then bwrap if it
        is still running, and reaps it. Only processes this object started are signalled.
        Returns the pids still alive afterwards: [bwrap pid] or [child pid], else [].
        """
        t0 = time.monotonic()
        survivors = []
        p = self._proc
        if p is not None:
            if p.poll() is None:
                try:
                    if self._pidfd is not None:
                        signal.pidfd_send_signal(self._pidfd, signal.SIGKILL)
                    else:
                        p.terminate()       # no sandbox init reported (yet)
                except ProcessLookupError:
                    pass
            if p.poll() is None:
                try:
                    p.wait(min(timeout, 2.0))
                except subprocess.TimeoutExpired:
                    for sig in (signal.SIGTERM, signal.SIGKILL):
                        try:
                            p.send_signal(sig)
                            p.wait(max(timeout - (time.monotonic() - t0), 1.0))
                            break
                        except ProcessLookupError:
                            break
                        except subprocess.TimeoutExpired:
                            continue
            if p.poll() is None:
                survivors.append(p.pid)
            else:
                self._proc = None
        if not survivors and self._child is not None:
            end = t0 + timeout
            while self._child_alive() and time.monotonic() < end:
                time.sleep(0.02)
            if self._child_alive():
                survivors.append(self._child[0])
            else:
                self._child = None
        if not survivors and self._pidfd is not None:
            os.close(self._pidfd)
            self._pidfd = None
        if self.dir is not None:
            shutil.rmtree(self.dir, ignore_errors=True)
            with _live_lock:
                _live_dirs.discard(os.path.realpath(self.dir))
            self.dir = None
            self._say("xserver: display %s pid %s stopped in %d ms"
                      % (self.display, self.pid, (time.monotonic() - t0) * 1000))
        if not survivors:
            self.pid = None             # no later accounting of a reused pid
        return survivors


def _bwrap_dirs(root):
    """{private directory under root: [pids]} for this user's bwrap processes whose command
    line names it (every such directory, this process's own included)."""
    prefix = os.path.join(root, DIR_PREFIX)
    found = {}
    me = os.getuid()
    for name in os.listdir("/proc"):
        if not name.isdigit():
            continue
        try:
            if os.stat("/proc/" + name).st_uid != me:
                continue
            with open("/proc/%s/cmdline" % name, "rb") as f:
                argv = f.read().decode("utf-8", "replace").split("\0")
        except OSError:
            continue
        if not argv or os.path.basename(argv[0]) != "bwrap":
            continue
        for d in {prefix + a[len(prefix):].split("/", 1)[0] for a in argv if a.startswith(prefix)}:
            found.setdefault(d, []).append((int(name), " ".join(a for a in argv if a)))
    return found


def orphans(root=None):
    """This user's bwrap processes whose command line names a private directory under
    root that no live XServer of this process owns, as [(pid, cmdline)]. Each sandbox shows
    as two processes (bwrap and its namespace init), and a sandbox of another server
    process running concurrently is listed as well; directories left without processes are
    not reported (abandoned() reports those). For a startup report; never kills."""
    root = os.path.realpath(root or runtime_root())
    with _live_lock:
        mine = set(_live_dirs)
    found = []
    for d, procs in _bwrap_dirs(root).items():
        if d not in mine:
            found.extend(procs)
    return sorted(found)


# --- owner record and abandoned private directories ---

OWNER_NAME = "owner"
OWNER_MAX = 1024
BOOT_ID_PATH = "/proc/sys/kernel/random/boot_id"
EXPECTED_FILES = ("owner", "Xauthority", "sandbox.err")


def _boot_id():
    with open(BOOT_ID_PATH) as f:
        return f.read().strip()


def write_owner(directory):
    """<directory>/owner (0600, created exclusively, before the sandbox starts): who owns the
    directory, as JSON: uid, the server's pid and its start time (stat field 22) and the boot id."""
    start = _proc_start(os.getpid())
    if start is None:
        raise XServerError("cannot read this process's start time")
    rec = {"uid": os.geteuid(), "pid": os.getpid(), "start": int(start), "boot_id": _boot_id()}
    fd = os.open(os.path.join(directory, OWNER_NAME),
                 os.O_CREAT | os.O_EXCL | os.O_WRONLY | os.O_NOFOLLOW, 0o600)
    try:
        os.write(fd, json.dumps(rec).encode("ascii"))
    finally:
        os.close(fd)


def _parse_owner(data):
    """The owner record, strictly; raises ValueError."""
    try:
        obj = json.loads(data.decode("ascii"))
    except (UnicodeDecodeError, json.JSONDecodeError) as e:
        raise ValueError("owner record unreadable: %s" % e)
    if not isinstance(obj, dict) or set(obj) != {"uid", "pid", "start", "boot_id"}:
        raise ValueError("owner record has the wrong fields")
    for k in ("uid", "pid", "start"):
        if not isinstance(obj[k], int) or isinstance(obj[k], bool) or obj[k] < 0:
            raise ValueError("owner record: bad %s" % k)
    if obj["pid"] < 1 or not isinstance(obj["boot_id"], str) or not 0 < len(obj["boot_id"]) <= 64:
        raise ValueError("owner record: bad pid or boot id")
    return obj


def _lstat_at(name, dfd):
    try:
        return os.lstat(name, dir_fd=dfd)
    except OSError:
        return None


def _check_dir(dfd, expected_stat):
    """Contents check of an open private directory; returns (None, plan) when it holds only
    what XServer creates (regular files, x11/ with at most one socket), else (reason, None)."""
    me = os.geteuid()
    st = os.fstat(dfd)
    if (st.st_dev, st.st_ino) != (expected_stat.st_dev, expected_stat.st_ino):
        return "the directory changed while being examined", None
    names = os.listdir(dfd)
    files, sub = [], False
    for n in names:
        s = _lstat_at(n, dfd)
        if s is None:
            return "an entry vanished while being examined", None
        if n in EXPECTED_FILES and stat.S_ISREG(s.st_mode) and s.st_uid == me:
            files.append(n)
        elif n == "x11" and stat.S_ISDIR(s.st_mode) and s.st_uid == me:
            sub = True
        else:
            return "unexpected entry %r" % n[:40], None
    sock = False
    if sub:
        try:
            xfd = os.open("x11", os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW, dir_fd=dfd)
        except OSError:
            return "x11 cannot be opened", None
        try:
            inner = os.listdir(xfd)
            for n in inner:
                s = _lstat_at(n, xfd)
                if n != "X1" or s is None or not stat.S_ISSOCK(s.st_mode) or s.st_uid != me:
                    return "unexpected entry x11/%s" % n[:40], None
            sock = bool(inner)
        finally:
            os.close(xfd)
    return None, (files, sub, sock)


def _remove_dir(rootfd, name, dfd, plan):
    """Unlinks exactly the entries of the plan (relative to the open directories), then the
    directory. No recursion and no symlink is followed."""
    files, sub, sock = plan
    if sub:
        xfd = os.open("x11", os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW, dir_fd=dfd)
        try:
            if sock:
                os.unlink("X1", dir_fd=xfd)
        finally:
            os.close(xfd)
        os.rmdir("x11", dir_fd=dfd)
    for n in EXPECTED_FILES:            # the owner record last: an interrupted removal stays recognisable
        if n in files and n != "owner":
            os.unlink(n, dir_fd=dfd)
    if "owner" in files:
        os.unlink("owner", dir_fd=dfd)
    os.rmdir(name, dir_fd=rootfd)


def _classify(rootfd, root, name, bwrap_dirs, mine, boot):
    """(removable, reason, directory fd or None, stat) for one entry named DIR_PREFIX*."""
    me = os.geteuid()
    path = os.path.join(root, name)
    st = _lstat_at(name, rootfd)
    if st is None:
        return False, "vanished", None, None
    if stat.S_ISLNK(st.st_mode):
        return False, "a symbolic link", None, None
    if not stat.S_ISDIR(st.st_mode):
        return False, "not a directory", None, None
    if st.st_uid != me:
        return False, "not owned by this user", None, None
    if stat.S_IMODE(st.st_mode) != 0o700:
        return False, "mode is not 0700", None, None
    if path in mine:
        return False, "in use by this server", None, None
    if path in bwrap_dirs:
        return False, "a sandbox process (pid %d) still names it" % bwrap_dirs[path][0][0], None, None
    try:
        dfd = os.open(name, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW, dir_fd=rootfd)
    except OSError as e:
        return False, "cannot be opened: %s" % e.strerror, None, None
    keep = False
    try:
        o = _lstat_at(OWNER_NAME, dfd)
        if o is None:
            return False, "no owner record", None, None
        if not stat.S_ISREG(o.st_mode) or o.st_uid != me:
            return False, "owner record is not a regular file of this user", None, None
        try:
            ofd = os.open(OWNER_NAME, os.O_RDONLY | os.O_NOFOLLOW, dir_fd=dfd)
        except OSError as e:
            return False, "owner record cannot be read: %s" % e.strerror, None, None
        try:
            data = os.read(ofd, OWNER_MAX + 1)
        finally:
            os.close(ofd)
        if len(data) > OWNER_MAX:
            return False, "owner record too long", None, None
        try:
            rec = _parse_owner(data)
        except ValueError as e:
            return False, str(e), None, None
        if rec["uid"] != me:
            return False, "owner record names another user", None, None
        if rec["boot_id"] == boot:
            if _proc_start(rec["pid"]) == str(rec["start"]):
                return False, "its server (pid %d) is running" % rec["pid"], None, None
        reason, plan = _check_dir(dfd, st)
        if reason:
            return False, reason, None, None
        keep = True
        return True, plan, dfd, st
    finally:
        if not keep:
            os.close(dfd)


def abandoned(root=None):
    """Private directories under root left by a server that is provably gone.

    Returns [(name, removed, reason)] for every entry named DIR_PREFIX*. A directory is
    removed only when it is a real directory of this user, mode 0700, holds a well-formed
    owner record of this user whose server is gone (another boot, or no process with that
    pid and start time), is not in use by this process, is named by no live bwrap process,
    and holds nothing but what XServer creates; then exactly those entries are unlinked
    (relative to open directory descriptors; no recursion, no symlink followed, nothing
    outside root). Anything else is reported and left alone."""
    root = os.path.realpath(root or runtime_root())
    try:
        names = sorted(n for n in os.listdir(root) if n.startswith(DIR_PREFIX))
        rootfd = os.open(root, os.O_RDONLY | os.O_DIRECTORY)
    except OSError:
        return []
    out = []
    try:
        with _live_lock:
            mine = set(_live_dirs)
        bw = _bwrap_dirs(root)
        try:
            boot = _boot_id()
        except OSError:
            return [(n, False, "boot id unavailable") for n in names]
        for name in names:
            ok, info, dfd, st = _classify(rootfd, root, name, bw, mine, boot)
            if not ok:
                out.append((name, False, info))
                continue
            try:
                _remove_dir(rootfd, name, dfd, info)
                out.append((name, True, "owner gone"))
            except OSError as e:
                out.append((name, False, "removal failed: %s" % e.strerror))
            finally:
                os.close(dfd)
    finally:
        os.close(rootfd)
    return out
