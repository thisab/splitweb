"""One Chromium per client session (D-091): sandboxed, with a temporary profile, reaching the
network only through its own network guard (netguard.py).

The session code uses only this class's methods, so a later version can hand out
BrowserContexts of a shared browser instead without changing the session (D-091).
Playwright's sync API is used from the session's own thread.
"""
import os
import shutil
import tempfile
import time

from playwright.sync_api import sync_playwright, Error as PlaywrightError

from .netguard import Guard


class SandboxError(Exception):
    pass


def browser_env(busdir, base=None):
    """Chromium's environment: the server's own, except the D-Bus session bus address, which
    names a socket in an empty private directory (D-205). Chromium then cannot reach the
    desktop's session bus (from which it would ask the user's systemd for a unit of its own
    and leave the server's memory limit, RUNNING.md 5.8), and libdbus does not start a bus of
    its own (it does that only when the address is unset)."""
    env = dict(os.environ if base is None else base)
    env["DBUS_SESSION_BUS_ADDRESS"] = f"unix:path={os.path.join(busdir, 'no-bus')}"
    return env


def proc_rss_kib(pid):
    try:
        with open(f"/proc/{pid}/status") as f:
            for line in f:
                if line.startswith("VmRSS:"):
                    return int(line.split()[1])
    except OSError:
        pass
    return 0


def renderer_sandboxed(pid, browser_pid):
    """Whether a renderer has seccomp-BPF, no_new_privs and its own user and PID
    namespaces (as server/check_sandbox.py); None if it cannot be read."""
    try:
        with open(f"/proc/{pid}/status") as f:
            st = dict(line.split(":", 1) for line in f if ":" in line)
        seccomp, nnp = st["Seccomp"].strip(), st["NoNewPrivs"].strip()
        own = all(os.readlink(f"/proc/{pid}/ns/{k}") != os.readlink(f"/proc/{browser_pid}/ns/{k}")
                  for k in ("user", "pid"))
    except (OSError, KeyError):
        return None
    return seccomp == "2" and nnp == "1" and own


class Browser:
    def __init__(self, policy, width, height, log=None, headed=False, color_scheme="light"):
        self.log = log or (lambda s: None)
        t0 = time.monotonic()
        self.guard = Guard(policy, self.log).start()
        self.busdir = tempfile.mkdtemp(prefix="splitweb-bus-")     # stays empty (D-205)
        self.pw = self.browser = self.context = self.page = None
        self.popups = []            # pages the tab opened (window.open, target=_blank)
        self.nav_requests = 0       # navigation requests of the tab's main frame so far ...
        self.nav_done = 0           # ... and those of them that ended (finished or failed)
        try:
            self.pw = sync_playwright().start()
            try:
                # The sandbox is always on; there is no option to turn it off (D-091).
                self.browser = self.pw.chromium.launch(chromium_sandbox=True, headless=not headed,
                                                       args=self.guard.chromium_args(),
                                                       env=browser_env(self.busdir))
            except PlaywrightError as e:
                raise SandboxError(str(e).splitlines()[0])
            # The colour scheme is stated for this context only (D-111): pages see
            # prefers-color-scheme: light whatever the host's settings, as the client draws
            # on a light window. Pages that set dark colours themselves keep them.
            self.context = self.browser.new_context(viewport={"width": width, "height": height},
                                                    device_scale_factor=1, accept_downloads=False,
                                                    service_workers="block", java_script_enabled=True,
                                                    color_scheme=color_scheme)
            self.page = self.context.new_page()
            self.watch(self.page)
            self.cdp = self.page.context.new_cdp_session(self.page)
            self.bcdp = self.browser.new_browser_cdp_session()
            self.pids = self.processes()
        except Exception:
            self.close()
            raise
        self.startup_ms = int((time.monotonic() - t0) * 1000)

    def fresh_page(self):
        """Replaces the tab with a new one: no navigation of an earlier attempt (such as
        Chromium's error page after a failure) can then interrupt the next."""
        vp = self.page.viewport_size
        old = self.page
        self.page = self.context.new_page()
        self.watch(self.page)
        if vp:
            self.page.set_viewport_size(vp)
        self.cdp = self.context.new_cdp_session(self.page)
        old.close()

    def watch(self, page):
        page.on("crash", self.crashed)
        page.on("popup", lambda p: self.popups.append(p))
        page.on("request", lambda r, page=page: self.on_request(page, r))
        page.on("requestfinished", lambda r, page=page: self.on_request(page, r, True))
        page.on("requestfailed", lambda r, page=page: self.on_request(page, r, True))

    def on_request(self, page, req, ended=False):
        """Counts the navigations of the tab's main frame (a form submitted, a link followed,
        a script that sets location), and those that ended: an interaction compares the
        counts before and after. A redirect is one more request."""
        try:
            if page is self.page and req.is_navigation_request() and req.frame == page.main_frame:
                if ended:
                    self.nav_done += 1
                else:
                    self.nav_requests += 1
        except Exception:
            pass

    def close_popups(self):
        """Closes the pages the tab opened; returns them (closed)."""
        out, self.popups = self.popups, []
        for p in out:
            try:
                p.close()
            except Exception:
                pass
        return out

    def crashed(self, page):
        """A tab whose renderer ended (the worker's watchdog, or a crash) is closed at once.
        Playwright fails its own pending calls on such a tab, but not CDP commands sent
        through a CDP session (the capture's scripts, screenshots and snapshot, D-192): those
        would wait for an answer that never comes. Closing the tab ends them with an error."""
        self.log("renderer ended: tab closed")
        try:
            page.close()
        except Exception:
            pass

    def processes(self):
        """[(type, pid)] of the browser's processes (SystemInfo.getProcessInfo)."""
        try:
            return [(e["type"], e["id"]) for e in self.bcdp.send("SystemInfo.getProcessInfo")["processInfo"]]
        except Exception:
            return []

    def check_sandbox(self):
        """True if every renderer is sandboxed; False, or None when it cannot be read."""
        procs = self.processes()
        bpid = next((p for t, p in procs if t == "browser"), None)
        res = [renderer_sandboxed(p, bpid) for t, p in procs if t == "renderer"]
        if not res or bpid is None:
            return None
        if any(r is False for r in res):
            return False
        return None if any(r is None for r in res) else True

    def memory_kib(self):
        """Resident memory of all the browser's processes, KiB (shared pages counted in each)."""
        procs = self.processes()
        self.pids = procs or self.pids
        return sum(proc_rss_kib(p) for _, p in self.pids)

    def resize(self, width, height):
        self.page.set_viewport_size({"width": width, "height": height})

    def close(self):
        """Closes the browser and its proxy; returns the pids still alive afterwards."""
        pids = [p for _, p in getattr(self, "pids", [])]
        for step in (lambda: self.context and self.context.close(),
                     lambda: self.browser and self.browser.close(),
                     lambda: self.pw and self.pw.stop(),
                     lambda: self.guard.stop(),
                     lambda: shutil.rmtree(self.busdir, ignore_errors=True)):
            try:
                step()
            except Exception:
                pass
        deadline = time.monotonic() + 5
        alive = pids
        while alive and time.monotonic() < deadline:
            alive = [p for p in pids if os.path.exists(f"/proc/{p}")]
            if alive:
                time.sleep(0.1)
        return alive


RUNNING_HINT = 'See docs/RUNNING.md, "Chromium sandbox".'


def preflight(log=None):
    """Startup check, before any session is accepted: Chromium starts with its sandbox and
    its renderers are sandboxed. Returns (ok, message); never changes the system and never
    retries without the sandbox."""
    from .netguard import Policy
    try:
        b = Browser(Policy(), 320, 240, log)
    except SandboxError as e:
        return False, (f"Chromium did not start with its sandbox: {e}. On Ubuntu 23.10 and later "
                       f"this usually means the AppArmor profile for Playwright's Chromium is "
                       f"missing or names another path. Do not run under ulimit -v. {RUNNING_HINT}")
    except Exception as e:
        return False, f"Chromium could not be started: {str(e).splitlines()[0]}. {RUNNING_HINT}"
    try:
        b.page.set_content("<p>startup check</p>")
        state = b.check_sandbox()
        ms = b.startup_ms
    finally:
        alive = b.close()
    if state is None:
        return False, f"the Chromium sandbox could not be verified (process state unreadable). {RUNNING_HINT}"
    if not state:
        return False, f"a Chromium renderer runs without its sandbox. {RUNNING_HINT}"
    if alive:
        return False, f"Chromium processes remained after closing: {alive}"
    return True, f"Chromium sandbox verified (startup {ms} ms)"
