"""The tests' own home directory (D-256). enter() is the first thing that tests/__init__.py and every script that starts a
server or a browser does: HOME and the XDG directories become new, empty, temporary ones, so that nothing the code under test
stores can reach the account's real home. The run is refused if that does not hold, and fails at its end if one of the places
where Splitweb stores something in a home directory changed meanwhile. check() is for programs that a test starts."""
import atexit
import os
import pwd
import shutil
import stat
import sys
import tempfile

XDG = {"XDG_STATE_HOME": ".local/state", "XDG_DATA_HOME": ".local/share", "XDG_CONFIG_HOME": ".config", "XDG_CACHE_HOME": ".cache"}
PREFIX = "splitweb-test-home-"


def real_home():
    """The account's home from the user database, whatever HOME says."""
    return os.path.realpath(pwd.getpwuid(os.getuid()).pw_dir)


def inside(path, top):
    path, top = os.path.realpath(path), os.path.realpath(top)
    return top != "/" and (path == top or path.startswith(top + os.sep))


def problem(env, real):
    """Why these variables do not give a home apart from the real one, or None. Links are resolved. The system source
    removes all XDG variables but that of the state from the environment; their places are then below HOME."""
    for k in ("HOME", *XDG):
        v = env.get(k) if k in ("HOME", "XDG_STATE_HOME") else env.get(k, os.path.join(env["HOME"], XDG[k]))
        if not v or not os.path.isabs(v):
            return f"{k} is not set to an absolute path"
        if os.path.realpath(v) == real or inside(real, v):
            return f"{k} is the account's real home"
        if any(inside(v, os.path.join(real, d)) for d in XDG.values()):
            return f"{k} is one of the real home's own directories"
        if k != "HOME" and not inside(v, env["HOME"]):
            return f"{k} is outside the tests' home"
    if env.get("STATE_DIRECTORY"):
        return "STATE_DIRECTORY names a service's directory"
    return None


def check(env=None):
    why = problem(os.environ if env is None else env, real_home())
    if why:
        raise SystemExit(f"tests: {why}: refused. The tests never use the account's own home")


def snapshot(places):
    """What Splitweb would have stored there: every entry named after it, and everything below."""
    out = {}

    def add(p):
        try:
            st = os.lstat(p)
        except OSError:
            return
        out[p] = (st.st_mode, st.st_ino, st.st_size, st.st_mtime_ns)
        if stat.S_ISDIR(st.st_mode):
            try:
                for n in os.listdir(p):
                    add(os.path.join(p, n))
            except OSError:
                pass
    for d in places:
        try:
            names = os.listdir(d)
        except OSError:
            continue
        for n in names:
            if "splitweb" in n.lower():
                add(os.path.join(d, n))
    return out


def places(env, real):
    """Where the server, the launcher and the menu entry store something: in the real home and where the caller's own variables point."""
    dirs = [real] + [os.path.join(real, d) for d in XDG.values()] + [env[k] for k in XDG if env.get(k)]
    dirs += [os.path.join(d, "applications") for d in list(dirs)]
    return sorted({os.path.realpath(d) for d in dirs})


def enter(env=os.environ, at_exit=atexit.register):
    """Gives this process, and all that it starts, a new home. Returns its path."""
    real = real_home()
    watched = places(env, real)
    before = snapshot(watched)
    builds = env.get("PLAYWRIGHT_BROWSERS_PATH") or os.path.join(env.get("XDG_CACHE_HOME") or os.path.join(real, ".cache"), "ms-playwright")
    home = os.path.realpath(tempfile.mkdtemp(prefix=PREFIX))
    env["HOME"] = home
    for k, d in XDG.items():
        env[k] = os.path.join(home, d)
        os.makedirs(env[k], mode=0o700)
    # Playwright looks for its builds below the home; the tests only read them
    os.symlink(os.path.realpath(builds), os.path.join(env["XDG_CACHE_HOME"], "ms-playwright"))
    env.pop("STATE_DIRECTORY", None)
    check(env)
    me = os.getpid()

    def end():
        if os.getpid() != me:                       # a forked child
            return
        if os.path.basename(home).startswith(PREFIX):
            shutil.rmtree(home, ignore_errors=True)
        after = snapshot(watched)
        if after != before:
            bad = sorted(p for p in set(before) | set(after) if before.get(p) != after.get(p))
            print(f"tests: FAILED: the account's own home changed during the run: {len(bad)} entries, first {bad[0]}. "
                  f"A Splitweb server of this account that runs meanwhile writes there too", file=sys.stderr)
            sys.stdout.flush()
            sys.stderr.flush()
            os._exit(1)                             # a later sys.exit value would not count any more
    at_exit(end)
    return home
