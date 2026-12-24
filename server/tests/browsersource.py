"""The tests' browser, checked at every launch (D-238). A Browser that a test or the session code creates
without naming one is the requested one: with the system source, the installed browser as
SystemBrowser.current() returns it for a session. After each launch the running process is compared with
the request: its executable, its command line, its backend and the network policy, read independently
of the launcher. A difference is an error, never another browser. Used by tests/__init__.py in the tests' own
process and by browse_checked.py in the servers they start."""
import atexit
import ipaddress
import json
import os
import sys
import tempfile
from dataclasses import replace


class WrongBrowser(AssertionError):
    pass


def manager(config, backend):
    """The SystemBrowser of a configuration file, already found and with its updates checked; or the end
    of the run. The qualification follows with the first launch."""
    from browsing import browserconf, sysbrowser
    try:
        conf = browserconf.load(config)
        if conf.source != "system":
            raise browserconf.ConfigError('does not select the system browser (source = "system")')
        sysbrowser.clean_environment()
        m = sysbrowser.SystemBrowser(replace(conf, backend=backend), lambda s: print(s, file=sys.stderr, flush=True))
        m.check_updates(m.find())
        return m
    except browserconf.ConfigError as e:
        raise SystemExit(f"tests: the browser configuration {e}") from None
    except sysbrowser.BrowserRefused as e:
        raise SystemExit(f"tests: the system browser is refused: {e}") from None


def identify(b):
    """What runs, from the process itself: (executable, whether it is Playwright's, headless)."""
    from browsing.launch_policy import arguments
    exe = os.readlink(f"/proc/{b.bpid}/exe")
    with open(f"/proc/{b.bpid}/cmdline", "rb") as f:
        headless = any(a.partition("=")[0] == "--headless" for a in arguments(f.read()))
    builds = os.path.realpath(os.path.join(b.pw.chromium.executable_path, "..", "..", ".."))
    return exe, os.path.commonpath([exe, builds]) == builds, headless


def compare(source, backend, b, exe, pinned, headless):
    from browsing.netguard import LocalPolicy
    if pinned != (source == "pinned") or (b.system is None) != (source == "pinned"):
        raise WrongBrowser(f"the tests asked for the {source} browser; {exe} runs")
    if b.system is not None and exe != b.system.exe.path:
        raise WrongBrowser(f"{exe} runs, not the installed {b.system.exe.path}")
    if (b.backend != backend or headless != (backend != "headed")
            or pinned and (os.path.basename(exe) == "chrome") != (backend != "shell")):
        raise WrongBrowser(f"the tests asked for the {backend} backend; {exe} runs {'without' if headless else 'with'} a window")
    p = b.guard.policy
    if (not (isinstance(p, LocalPolicy) if source == "system" else p.test_only)
            or not all(ipaddress.ip_address(h).is_loopback for h, _ in p.test_origins)):
        raise WrongBrowser("the browser is not limited to local pages")


def install(source, backend, record, current=None, always=False):
    """Checks every Browser made from now on in this process. current: what gives the installed browser.
    always: also those made with an explicit browser (a server that the tests start)."""
    from browsing import chromium
    from browsing.netguard import LocalPolicy
    real = chromium.Browser.__init__

    def init(self, policy, width, height, log=None, color_scheme="light", backend=None, system=None, **kw):
        requested = always or backend is None and system is None
        if requested and source == "system":
            if system is None:
                system = current()
            policy = LocalPolicy(policy.test_origins)       # what the browser asks for on its own stays here
        real(self, policy, width, height, log, color_scheme, backend or wanted, system, **kw)
        try:
            exe, pinned, headless = identify(self)
            if requested:
                compare(source, wanted, self, exe, pinned, headless)
            line = json.dumps({"requested": requested, "source": "pinned" if pinned else "system", "backend": self.backend,
                               "exe": exe, "version": self.browser.version}) + "\n"
            with open(record, "a", encoding="utf-8") as f:
                f.write(line)
        except BaseException:
            self.close()
            raise
    wanted = backend
    chromium.Browser.__init__ = init


def summary(source, backend, record, begin):
    """The lines for the end of a run: how many browsers ran, and which. Those of the qualification are not
    among them: it runs in a process of its own and says so in the log. begin: the size of the record when the run
    began; what a kept file held before belongs to other runs."""
    with open(record, encoding="utf-8") as f:
        f.seek(begin)
        rows = [json.loads(line) for line in f]
    count = {}
    for r in rows:
        k = r["requested"], r["source"], r["backend"], r["exe"], r["version"]
        count[k] = count.get(k, 0) + 1
    n = sum(v for k, v in count.items() if k[0])
    return "\n".join([f"test browser: {source} source, {backend} backend: {n} launched as requested"]
                     + [f"  {v} x {src} source, {be} backend{'' if asked else ', chosen by a test itself'}: {exe} {version}"
                        for (asked, src, be, exe, version), v in sorted(count.items(), reverse=True)])


def start(source, backend, config, record=None):
    """For the tests' own process. Returns the path of the record of launches."""
    current = manager(config, backend).current if source == "system" else None
    keep = record is not None
    if not keep:
        fd, record = tempfile.mkstemp(prefix="splitweb-test-launches-")
        os.close(fd)
    else:
        record = os.path.abspath(record)
        open(record, "a", encoding="utf-8").close()
    me, begin = os.getpid(), os.path.getsize(record)
    install(source, backend, record, current)

    def end():
        if os.getpid() != me:           # a forked child
            return
        print(summary(source, backend, record, begin), file=sys.stderr, flush=True)
        if not keep:
            os.unlink(record)
    atexit.register(end)
    return record
