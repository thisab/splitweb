"""One Chromium per client session (D-091): sandboxed, with a temporary profile, reaching the
network only through its own network guard (netguard.py).

The session code uses only this class's methods, so a later version can hand out
BrowserContexts of a shared browser instead without changing the session (D-091).
Playwright's sync API is used from the session's own thread.
"""
import os
import re
import shutil
import signal
import threading
import time

from playwright.sync_api import sync_playwright, Error as PlaywrightError

from . import landlock, launch_policy, protected, sysbrowser, watch
from .netguard import Guard
from .xserver import XServer, XServerError

BACKENDS = launch_policy.BACKENDS
DEFAULT_BACKEND = "shell"       # a module variable: tests may set it
LOCALE = "en-US"                # headed and headless backends: as in the D-204 comparison; the pinned shell keeps
TIMEZONE = "UTC"                # the host's language and time zone, as before D-204
# Headed Chromium (D-204, D-206): no scroll bars, no audio, X11 only; the driver gives the headless ones the first two.
# Every backend: no hardware GPU (the GPU process then opens no host render device), no OpenGL, no WebGL (D-216, D-259).
HEADED_ARGS = ["--hide-scrollbars", "--mute-audio", "--ozone-platform=x11"]
# The desktop's sound server stays out of reach as the D-Bus buses do (libpulse's own variable).
NO_PULSE = "unix:/dev/null/splitweb-no-pulse"
SCREEN_MIN = (1280, 1024)       # the private X screen: the viewport, at least this ...
SCREEN_MAX = (2048, 1536)       # ... and at most this (its framebuffer is the X server's memory)
EXECUTABLES = {"shell": "chrome-headless-shell", "headed": "chrome", "headless": "chrome"}
ENV_PASSTHROUGH = ("FONTCONFIG_FILE", "FONTCONFIG_PATH")      # fonts must match the server's own measurements
# The whole environment of the system source and of the pinned full builds (D-235, D-264). HOME is a private directory, so the
# XDG variables, which could lead back to a shared one, are not passed.
OWN_ENV = {"HOME", "PATH", "LANG", "TZ", "DBUS_SESSION_BUS_ADDRESS", "DBUS_SYSTEM_BUS_ADDRESS", "PULSE_SERVER",
           "DISPLAY", "XAUTHORITY"} | set(ENV_PASSTHROUGH)
SYSTEM_PATH = "/usr/bin:/bin"


class SandboxError(Exception):
    pass


# A socket path that cannot exist and that nobody can create: /dev/null is not a directory, so
# connecting fails (ENOTDIR). No directory has to be made for it or removed afterwards (D-205).
NO_BUS = "unix:path=/dev/null/splitweb-no-bus"


def browser_env(base=None):
    """Chromium's environment: the server's own, except the D-Bus session bus address, which
    names a socket that cannot exist (NO_BUS, D-205). Chromium then cannot reach the desktop's
    session bus (from which it would ask the user's systemd for a unit of its own and leave the
    server's memory limit, RUNNING.md 5.8), and libdbus does not start a bus of its own (it does
    that only when the address is unset)."""
    env = dict(os.environ if base is None else base)
    env["DBUS_SESSION_BUS_ADDRESS"] = NO_BUS
    return env


class BackendError(Exception):
    """The chosen backend cannot run (build or X server missing, wrong executable); fails closed."""


def session_pids(sid):
    """Pids of the processes in session `sid`. Playwright starts the browser detached, in a session
    of its own whose id is the browser's pid; its helpers (zygote, renderers) stay in it. A helper
    that starts a session of its own (crash reporting may, if it runs) is not found. (A marker in
    the environment cannot be used: Chromium reuses that memory for its process titles, so
    /proc/<pid>/environ reads empty.)"""
    out = []
    for d in os.listdir("/proc"):
        if not d.isdigit():
            continue
        try:
            with open(f"/proc/{d}/stat") as f:
                fields = f.read().rsplit(")", 1)[1].split()
            if int(fields[3]) == sid:          # state ppid pgrp session ...
                out.append(int(d))
        except (OSError, IndexError, ValueError):
            pass
    return out


def apparmor_label(pid):
    """The process's AppArmor label without the ' (mode)' suffix; None if unreadable."""
    try:
        with open(f"/proc/{pid}/attr/current") as f:
            return f.read().strip().rsplit(" (", 1)[0]
    except OSError:
        return None


def proc_rss_kib(pid):
    try:
        with open(f"/proc/{pid}/status") as f:
            for line in f:
                if line.startswith("VmRSS:"):
                    return int(line.split()[1])
    except OSError:
        pass
    return 0


START_S = 90                # a start that takes longer is ended (a session waits 120 s for it) ...
CLOSE_S = 10                # ... and so is a browser that does not close: it may have stopped answering


def renderer_sandboxed(pid, browser_pid):
    """Whether a renderer has seccomp-BPF, no_new_privs and its own user and PID
    namespaces (as server/check_sandbox.py); None if it cannot be read."""
    return watch.confined(pid, browser_pid or "none")       # without its number nothing can be told


class Browser:
    system = code = None            # the system source only (D-235)
    home = None                     # the private directory of every browser but the pinned shell
    folder = None                   # the directory of the browser's programs, once it runs
    profile = None                  # Playwright's temporary profile
    landlock = "Landlock: not used"
    has_module = False              # the browser comes with a module for protected content (D-249)
    protected_content = "protected content: the browser has no module for it"
    watcher = None                  # the thread that watches policies and child processes (D-260)

    def __init__(self, policy, width, height, log=None, color_scheme="light", backend=None, system=None):
        """system: the sysbrowser.Installed to run (D-235). Without it the pinned build runs, whose
        network guard admits local test pages only."""
        self.log = log or (lambda s: None)
        self.system = system        # code: the FileIds of the code it had mapped
        self.backend = system.backend if system else backend or DEFAULT_BACKEND
        if self.backend not in BACKENDS:
            raise ValueError(f"unknown browser backend {self.backend!r} (one of {', '.join(BACKENDS)})")
        if sysbrowser.privileged():
            raise BackendError("a browser is not started by root or with capabilities")
        t0 = time.monotonic()
        self.xserver = self.bpid = None
        self.guard = Guard(policy if system else policy.for_tests(), self.log).start()
        self.pw = self.browser = self.context = self.page = None
        self.popups = []            # pages the tab opened (window.open, target=_blank)
        self.nav_requests = 0       # navigation requests of the tab's main frame so far ...
        self.nav_done = 0           # ... and those of them that ended (finished or failed)
        over = threading.Event()
        try:
            self.end_after(START_S, over)
            launch_policy.check_driver()
            if system:                  # Playwright's driver inherits this environment
                extra = sorted(k for k in os.environ if not sysbrowser.allowed_variable(k))
                if extra:
                    raise BackendError(f"the server's environment was not cleaned: {', '.join(extra)}")
            self.watcher = watch.Watch(system.policies, system.title, self.log) if system else watch.Watch(log=self.log)
            self.pw = sync_playwright().start()
            args = self.guard.chromium_args()
            if self.backend == "headed":
                args += HEADED_ARGS
                try:
                    sw = min(max(width, SCREEN_MIN[0]), SCREEN_MAX[0])
                    sh = min(max(height, SCREEN_MIN[1]), SCREEN_MAX[1])
                    tools = {"xvfb": system.xvfb.path, "bwrap": system.bwrap.path} if system else {}
                    self.xserver = XServer(sw, sh, self.log, **tools).start()
                except XServerError as e:
                    raise BackendError(f"X server: {e}")
            if system:                      # known before the start, so that a start that fails finds every process
                self.folder = os.path.dirname(os.path.realpath(system.exe.path))
            if system or self.backend != "shell":
                self.home = sysbrowser.make_home()
            self.env = self.environment()
            program, start = None, {}
            if system:          # the starter takes its variables out again, so self.env stays the browser's environment
                report = os.path.join(self.home, "landlock")
                program, start = landlock.command(system.exe.path, self.guard.port, report, sorted(self.env))
            try:
                # The sandbox is always on; there is no option to turn it off (D-091).
                shell = self.backend == "shell"
                self.browser = self.pw.chromium.launch(
                    channel=None if shell or system else "chromium", chromium_sandbox=True,
                    executable_path=program,
                    headless=self.backend != "headed", env={**self.env, **start}, args=args + launch_policy.REQUIRED,
                    ignore_default_args=launch_policy.IGNORE)
            except PlaywrightError as e:
                first = str(e).splitlines()[0]
                if "executable doesn't exist" in str(e).lower():
                    build = ("the full Chromium build (Playwright's 'chromium' channel)"
                             if not shell else "Chromium's headless shell")
                    raise BackendError(f"{build} is not installed; see docs/RUNNING.md: {first}")
                if self.backend == "headed" and self.xserver and not self.xserver.alive():
                    raise BackendError(f"X server ended while Chromium started: {first}")
                raise SandboxError(first)
            # The colour scheme is stated for this context only (D-111): pages see
            # prefers-color-scheme: light whatever the host's settings, as the client draws
            # on a light window. Pages that set dark colours themselves keep them.
            self.context = self.browser.new_context(viewport={"width": width, "height": height},
                                                    device_scale_factor=1, accept_downloads=False,
                                                    service_workers="block", java_script_enabled=True,
                                                    color_scheme=color_scheme,
                                                    **self.context_locale())
            self.page = self.context.new_page()
            self.watch(self.page)
            self.cdp = self.page.context.new_cdp_session(self.page)
            self.bcdp = self.browser.new_browser_cdp_session()
            self.pids = self.processes()
            self.bpid = next((p for t, p in self.pids if t == "browser"), None)
            self.profile = sysbrowser.temporary_profile(self.bpid)
            self.folder = os.path.dirname(os.readlink(f"/proc/{self.bpid}/exe"))     # own_pids() needs it: before all checks
            self.verify_executable()
            self.has_module = protected.has_module(os.readlink(f"/proc/{self.bpid}/exe"))
            self.register_camera()
            launch_policy.check_browser(self.bpid, args, self.backend, self.browser.version, system)
            launch_policy.check_inside(self.bcdp.send("SystemInfo.getInfo")["commandLine"], args, self.backend,
                                       self.browser.version, system)
            if system:
                self.landlock = landlock.describe(report)
                if self.has_module:
                    self.switch_off_protected_content()
                self.verify_boundary()
                self.code = self.verify_code()
                sysbrowser.check_unchanged(system)
            # the pinned builds' crash handler belongs to the user, like the build itself
            helper = None if system else os.path.join(self.folder, "chrome_crashpad_handler")
            self.watcher.attach(self.bpid, self.own_pids,       # looks again: policies that came meanwhile
                                lambda p: p == helper or sysbrowser.trusted(p))
            self.watcher.start()
        except (launch_policy.PolicyError, sysbrowser.BrowserRefused, watch.WatchError) as e:
            self.close()
            raise BackendError(str(e)) from e
        except Exception:
            self.close()
            raise
        finally:
            over.set()
        self.startup_ms = int((time.monotonic() - t0) * 1000)

    def environment(self):
        """The browser's whole environment (Playwright replaces the server's, it does not merge).
        The pinned shell: the server's own with the D-Bus address leading nowhere (D-205). Every other browser: an
        allowlist (OWN_ENV) with a private home, a stated language and time zone, and both D-Bus addresses (no logind
        inhibitor or other system service, D-206) and the sound server's leading nowhere; headed also the private X
        server's display and authority file, always explicit, never inherited (an inherited XAUTHORITY would offer the
        desktop's cookie to the X server)."""
        if self.backend == "shell" and not self.system:
            return browser_env()
        env = {"HOME": os.path.join(self.home, "home"), "PATH": SYSTEM_PATH, "LANG": "C.UTF-8", "TZ": TIMEZONE,
               "DBUS_SESSION_BUS_ADDRESS": NO_BUS, "DBUS_SYSTEM_BUS_ADDRESS": NO_BUS, "PULSE_SERVER": NO_PULSE}
        env.update({k: os.environ[k] for k in ENV_PASSTHROUGH if k in os.environ})
        if self.xserver:
            env.update(self.xserver.env())
            if ":" in env["DISPLAY"] or env["XAUTHORITY"] != self.xserver.xauthority:
                raise BackendError("the display is not the private X server's")
        if not set(env) <= OWN_ENV or bool(self.xserver) != ("DISPLAY" in env):
            raise BackendError("the browser's environment is not the allowlisted one")
        return env

    def context_locale(self):
        """The full builds and the system source state their language and time zone (D-204, D-235);
        the pinned shell sets neither, so it behaves as before D-204."""
        return {"locale": LOCALE, "timezone_id": TIMEZONE} if self.backend != "shell" or self.system else {}

    def all_pids(self):
        """Every process of this browser that can be found: those CDP lists and own_pids()."""
        return list(dict.fromkeys([p for _, p in self.processes()] + self.own_pids()))

    def own_pids(self):
        """Without asking the browser: the processes of its session, and this account's processes of the browser's own
        programs whose command line names its private home, such as a crash handler that left the session; before its number is
        known, the process that was given this browser's network guard. For any thread."""
        found = dict.fromkeys(session_pids(self.bpid) if self.bpid else [])
        guard = re.compile(rb"--proxy-server=http://127\.0\.0\.1:%d(?:[\0 ]|$)" % self.guard.port)
        home = os.fsencode(self.home) + b"/" if self.home else None
        for d in os.listdir("/proc"):
            if d.isdigit() and int(d) not in found:
                try:
                    if os.stat(f"/proc/{d}").st_uid != os.getuid():
                        continue
                    with open(f"/proc/{d}/cmdline", "rb") as f:
                        line = f.read()
                    if guard.search(line) or home and home in line and os.path.dirname(os.readlink(f"/proc/{d}/exe")) == self.folder:
                        found[int(d)] = None
                except OSError:
                    pass
        return list(found)

    def end_after(self, seconds, over):
        """Ends the browser if over is not set by then: Playwright waits without a limit for one that does not answer.
        Again every second, for a process that could not be found at first."""
        def run():
            wait = seconds
            while not over.wait(wait):
                self.kill()
                wait = 1
        threading.Thread(target=run, daemon=True, name="browser-limit").start()

    def running(self):
        try:
            return [p for p in self.own_pids() if (watch.status(p) or "Z")[0] not in "ZX"]
        except OSError:
            return [None]

    def kill(self):
        """Ends every process of this browser at once, from any thread. What waits for an answer from it fails then."""
        try:
            pids = self.own_pids()
        except OSError:                     # no descriptors left to look with
            pids = [self.bpid] if self.bpid else []
        for p in pids:
            try:
                os.kill(p, signal.SIGKILL)
            except OSError:
                pass

    def verify_code(self):
        """SYSTEM-BROWSER.md 3.1: every executable mapping of every process. Generated code is allowed
        only in a process that is a renderer and has the renderer sandbox."""
        def generated(pid):
            try:
                with open(f"/proc/{pid}/cmdline", "rb") as f:
                    named = "--type=renderer" in launch_policy.arguments(f.read())
            except OSError:
                named = False
            return ((named or pid in {p for t, p in self.processes() if t == "renderer"})
                    and renderer_sandboxed(pid, self.bpid) is True)
        files = sysbrowser.check_mappings(self.all_pids(), generated).files
        for known in self.system.code:
            if files.get(known.path, known) != known:
                raise BackendError(f"{known.path} changed since the browser was qualified")
        return files

    def verify_boundary(self, wait=2.0):
        """System source, at every launch and before any client address: every process is in the
        server's cgroup and every renderer has the renderer sandbox. A renderer that has just
        started may not have entered its sandbox yet, so an incomplete answer is asked again."""
        with open("/proc/self/cgroup") as f:
            own = f.read()
        deadline = time.monotonic() + wait
        while True:
            outside = []
            for pid in self.all_pids():
                try:
                    with open(f"/proc/{pid}/cgroup") as f:
                        if f.read() != own:
                            outside.append(pid)
                except OSError:
                    if not sysbrowser.gone(pid):
                        outside.append(pid)
            if outside:
                raise BackendError(f"browser processes outside the server's cgroup: {outside}")
            state = self.check_sandbox()
            if state:
                return
            if time.monotonic() >= deadline:
                raise SandboxError("a renderer runs without its sandbox" if state is False
                                   else "the renderer sandbox could not be verified")
            time.sleep(0.05)

    def verify_executable(self):
        """Fails closed unless the browser process runs the backend's own executable."""
        bpid = next((p for t, p in self.pids if t == "browser"), None)
        if self.system:
            want = self.system.exe
            try:
                path, st = os.readlink(f"/proc/{bpid}/exe"), os.stat(f"/proc/{bpid}/exe")
            except OSError as e:
                raise BackendError("the browser's executable cannot be identified") from e
            if path != want.path or (st.st_dev, st.st_ino) != (want.dev, want.ino):
                raise BackendError(f"the browser runs {path}, not the executable that was checked")
            return
        want = EXECUTABLES[self.backend]
        try:
            got = os.path.basename(os.readlink(f"/proc/{bpid}/exe")) if bpid else None
        except OSError:
            got = None
        if got != want:
            raise BackendError(f"the {self.backend} backend runs {got or 'an unreadable executable'}, "
                               f"not {want}")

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
        self.register_camera()
        old.close()

    def register_camera(self):
        protected.Camera(self.page, self.cdp, self.module_used if self.has_module else None).register()

    def module_used(self):
        """Whether the module for protected content runs now, or ran for a while since the last question: a page can use it, copy
        a picture into a canvas and give it up between two captures."""
        seen, self.watcher.module_used = self.watcher.module_used, False
        return protected.cdm_running(self.own_pids()) or seen

    def switch_off_protected_content(self):
        """D-249: a smaller surface for pages, never a condition."""
        t = time.monotonic()
        try:
            protected.turn_off(self.bcdp, self.page.wait_for_timeout)
            self.protected_content = "protected content: switched off for pages"
            self.log(f"{self.protected_content} ({int((time.monotonic() - t) * 1000)} ms)")
        except protected.Failed as e:
            self.protected_content = f"protected content: could not be switched off ({e}); its pictures are not sent"
            self.log(f"WARNING: {self.protected_content}")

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
        """Resident memory of all the browser's processes and, for the headed backend, of its private
        X server, KiB (shared pages counted in each)."""
        procs = self.processes()
        self.pids = procs or self.pids
        return sum(proc_rss_kib(p) for _, p in self.pids) + (self.xserver.rss_kib() if self.xserver else 0)

    def resize(self, width, height):
        self.page.set_viewport_size({"width": width, "height": height})

    def close(self):
        """Closes the browser and its proxy; returns the pids that were still alive then, and had to be ended."""
        over = threading.Event()
        try:
            self.end_after(CLOSE_S, over)
        except RuntimeError:                # no thread to be had: at once, so that nothing below waits
            self.kill()
        try:
            return self.shut()
        finally:
            over.set()

    def shut(self):
        if self.watcher:
            self.watcher.stop()
        pids = [p for _, p in getattr(self, "pids", [])]
        try:
            pids = list(dict.fromkeys(pids + self.all_pids()))
        except OSError:                     # no descriptors left to look with; closing frees some
            pass
        for step in (lambda: self.context and self.context.close(),
                     lambda: self.browser and self.browser.close(),
                     lambda: self.pw and self.pw.stop(),
                     lambda: self.guard.stop()):
            try:
                step()
            except Exception:
                pass
        survivors = []
        if self.xserver:
            try:
                survivors = list(self.xserver.stop())
            except Exception:
                pass
        deadline = time.monotonic() + 5
        alive = pids
        while True:
            # Also the browser's helpers that CDP does not list (zygote, crashpad), found by
            # the browser's session; a helper that starts a session of its own is not found.
            alive = [p for p in dict.fromkeys(pids + (session_pids(self.bpid) if self.bpid else []))
                     if os.path.exists(f"/proc/{p}")]
            if not alive or time.monotonic() >= deadline:
                break
            time.sleep(0.1)
        gone = not alive
        while not gone and time.monotonic() < deadline + 1:         # nobody watches them any more; a number in the list may
            self.kill()                                             # belong to somebody else by now, so they are looked up again
            time.sleep(0.02)
            gone = not self.running()
        if self.profile and gone:      # Playwright removes it, but can lose a race with the browser's end
            sysbrowser.remove_profile(self.profile)
        if self.home:
            shutil.rmtree(self.home, ignore_errors=True)
            self.home = None
        return list(dict.fromkeys(alive + survivors))


RUNNING_HINT = 'See docs/RUNNING.md, "Chromium sandbox".'


def preflight(log=None, backend=None, system=None):
    """Startup check, before any session is accepted: Chromium starts with its sandbox and
    its renderers are sandboxed. Returns (ok, message); never changes the system and never
    retries without the sandbox."""
    from .netguard import Policy
    if system:                          # its own checks, which include all of these (qualify.py)
        try:
            return True, system.startup()
        except sysbrowser.BrowserRefused as e:
            return False, f"the system browser is refused: {e}. See docs/RUNNING.md 5.10"
    try:
        b = Browser(Policy(), 320, 240, log, backend=backend)
    except BackendError as e:
        return False, f"the browser backend cannot run: {e}. {RUNNING_HINT}"
    except SandboxError as e:
        return False, (f"Chromium did not start with its sandbox: {e}. On Ubuntu 23.10 and later "
                       f"this usually means the AppArmor profile for Playwright's Chromium is "
                       f"missing or names another path. Do not run under ulimit -v. {RUNNING_HINT}")
    except Exception as e:
        return False, f"Chromium could not be started: {str(e).splitlines()[0]}. {RUNNING_HINT}"
    warning = ""
    try:
        b.page.set_content("<p>startup check</p>")
        state = b.check_sandbox()
        ms = b.startup_ms
        bpid = next((p for t, p in b.processes() if t == "browser"), None)
        mine, theirs = apparmor_label("self"), apparmor_label(bpid) if bpid else None
        if theirs and theirs == mine and theirs != "unconfined":
            warning = ("; WARNING: sandbox works only because of the label inherited from the "
                       "launching session; see docs/RUNNING.md")
    finally:
        alive = b.close()
    if state is None:
        return False, f"the Chromium sandbox could not be verified (process state unreadable). {RUNNING_HINT}"
    if not state:
        return False, f"a Chromium renderer runs without its sandbox. {RUNNING_HINT}"
    if alive:
        return False, f"Chromium processes remained after closing: {alive}"
    return True, f"Chromium sandbox verified (backend {b.backend}, startup {ms} ms){warning}"
