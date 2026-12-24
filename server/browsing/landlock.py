"""Landlock for the system browser: defence in depth, no containment (D-254, D-261).

Where the kernel offers it, the browser and all its processes can open TCP connections only to the port of their network
guard, and no TCP port of their own. That stops the ordinary consequence of a lost proxy setting. It does not stop hostile
code: rules know ports, not addresses; UDP and Multipath TCP get through; so does a helper reached by a Unix socket file.
Never a condition: without it the browser starts as usual, and no other check is relaxed because of it.

Run as a program (by confine.sh) it applies the rules to itself and then becomes the browser."""
import ctypes
import errno
import json
import os
import signal
import socket
import sys

PROGRAM = os.path.abspath(__file__)
STARTER = os.path.join(os.path.dirname(PROGRAM), "confine.sh")
VARIABLES = ("SPLITWEB_START", "SPLITWEB_START_PYTHON", "SPLITWEB_START_PROGRAM")
AT_MOST = None              # tests: behave like a kernel with an older interface
# Linux documentation, userspace-api/landlock.rst; the numbers are the same on every architecture but alpha
CREATE, ADD_RULE, RESTRICT = 444, 445, 446
BIND, CONNECT = 1, 2                    # network rights, since version 4
ABSTRACT_SOCKETS, SIGNALS = 1, 2        # scopes, since version 6
NET_PORT = 2
NO_NEW_PRIVS = 38


class Ruleset(ctypes.Structure):
    _fields_ = [("files", ctypes.c_uint64), ("net", ctypes.c_uint64), ("scoped", ctypes.c_uint64)]


class PortRule(ctypes.Structure):
    _fields_ = [("access", ctypes.c_uint64), ("port", ctypes.c_uint64)]


libc = ctypes.CDLL(None, use_errno=True)


def call(number, *args):
    r = libc.syscall(ctypes.c_long(number), *args)
    if r < 0:
        raise OSError(ctypes.get_errno(), os.strerror(ctypes.get_errno()))
    return r


def version():
    """The kernel's interface version; 0 if it has no Landlock or it is switched off."""
    try:
        return call(CREATE, None, ctypes.c_size_t(0), ctypes.c_uint32(1))
    except OSError as e:
        if e.errno in (errno.ENOSYS, errno.EOPNOTSUPP):
            return 0
        raise


def restrict(port, abi):
    """Restricts this process and those it starts, for good. Returns what is restricted, for people."""
    if abi < 4:
        return []
    rules = Ruleset(0, BIND | CONNECT, ABSTRACT_SOCKETS | SIGNALS if abi >= 6 else 0)
    fd = call(CREATE, ctypes.byref(rules), ctypes.c_size_t(24 if abi >= 6 else 16), ctypes.c_uint32(0))
    try:
        call(ADD_RULE, fd, NET_PORT, ctypes.byref(PortRule(CONNECT, port)), ctypes.c_uint32(0))
        if libc.prctl(NO_NEW_PRIVS, 1, 0, 0, 0):
            raise OSError(ctypes.get_errno(), "no_new_privs")
        call(RESTRICT, fd, ctypes.c_uint32(0))
    finally:
        os.close(fd)
    with socket.socket() as s:          # believed only after a look
        s.setblocking(False)
        got = s.connect_ex(("127.0.0.1", 1 if port != 1 else 2))
    if got != errno.EACCES:
        raise OSError(got, "the rules have no effect")
    return (["TCP connections only to the network guard's port", "no TCP port of its own"]
            + (["no abstract Unix sockets or signals to other programs"] if abi >= 6 else []))


def command(exe, port, report, keep=()):
    """(program for the driver to start, variables to add to its environment); the browser itself if the starter
    cannot run. keep: the names of the browser's own variables."""
    if not os.access(STARTER, os.X_OK):
        return exe, {}
    spec = {"exe": exe, "port": port, "report": report, "at_most": AT_MOST, "keep": list(keep)}
    return STARTER, dict(zip(VARIABLES, (json.dumps(spec), sys.executable, PROGRAM)))


def describe(report):
    """What was applied, for the log: from the report that the starter wrote."""
    try:
        with open(report, encoding="utf-8") as f:
            r = json.load(f)
    except (OSError, ValueError):
        return "Landlock: not used (the starter did not run)"
    if r["applied"]:
        return f"Landlock (version {r['version']}): {'; '.join(r['applied'])}"
    return f"Landlock: not used ({r['why']})"


def main():
    spec = json.loads(os.environ["SPLITWEB_START"])
    for v in VARIABLES:
        os.environ.pop(v, None)
    r = {"version": 0, "applied": [], "why": ""}
    try:
        r["version"] = version() if spec["at_most"] is None else min(version(), spec["at_most"])
        r["applied"] = restrict(spec["port"], r["version"])
        if not r["applied"]:
            r["why"] = (f"the kernel's version {r['version']} has no network rules" if r["version"]
                        else "the kernel does not offer it")
    except Exception as e:
        r["why"] = f"{type(e).__name__}: {e}"
    try:
        with open(spec["report"], "x", encoding="utf-8") as f:
            json.dump(r, f)
    except OSError:
        pass
    for v in set(os.environ) - set(spec["keep"]):       # what the shell in between added
        del os.environ[v]
    for s in (signal.SIGPIPE, signal.SIGXFSZ):          # Python ignores them, and a new program would inherit that
        signal.signal(s, signal.SIG_DFL)
    os.execv(spec["exe"], [spec["exe"], *sys.argv[1:]])


if __name__ == "__main__":
    main()
