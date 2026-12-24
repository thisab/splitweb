"""Qualification of the system browser (D-235; docs/d/SYSTEM-BROWSER.md section 4).

Three tiers, on local pages only: boundary (at every start of the server and for every new or changed
browser; never reused), function (a new or changed browser) and observation (recorded, never a
refusal). They run in a process of their own with a time limit, because a browser that does not
answer cannot be interrupted from inside. A passed run is reused while everything in its key is
unchanged (key() and the code its processes had mapped); a failed one is never stored."""
import dataclasses
import hashlib
import http.server
import io
import json
import os
import platform
import shutil
import signal
import site
import socket
import subprocess
import sys
import tempfile
import threading
import time
from types import SimpleNamespace

from . import sysbrowser, updates
from .sysbrowser import BrowserRefused, FileId, Installed

SERVER = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(SERVER)
SCHEMA = 1
LIMIT_S = 60                # one whole run
END_S = 10                  # and the time its processes get to end after it
RECORD = "qualification.json"
BOUNDARY, FUNCTION, OBSERVATION = "boundary", "function", "observation"
MAX_FILES = 50000
SYSTEM_FILES = ("/proc/sys/kernel/osrelease", "/etc/os-release", "/proc/sys/user/max_user_namespaces",
                "/proc/sys/kernel/apparmor_restrict_unprivileged_userns", "/proc/sys/kernel/unprivileged_userns_clone",
                "/proc/sys/kernel/apparmor_restrict_unprivileged_unconfined")
# Any package installed, removed or updated changes one of these: it covers what no other group names,
# such as the libraries and keymaps of the X server.
PACKAGE_STATE = ("/var/lib/dpkg/status", "/var/lib/rpm", "/usr/lib/sysimage/rpm", "/var/lib/pacman/local", "/lib/apk/db/installed")
FONT_DIRS = ("/usr/share/fonts", "/usr/local/share/fonts")
# The child: -I ignores PYTHON* variables and the working directory. A module variable for the tests.
CHILD = [sys.executable, "-I", *(["-B"] if sys.dont_write_bytecode else []), "-c",
         f"import sys; sys.path.insert(0, {SERVER!r}); from browsing import qualify; sys.exit(qualify.main())"]


# ------------------------------------------------------------------ the key

def _ids(paths, recurse=True, dirs_only=False, code=False):
    """[[path, dev, ino, size, mtime, ctime] or [path, None]] of the files and what is below them.
    code: files only, without Python's own caches, which it writes when a module is first used."""
    out, todo, seen = [], list(paths), set()
    while todo:
        p = todo.pop()
        try:
            st = os.stat(p)
        except OSError:
            out.append([p, None])       # absent is a state too
            continue
        is_dir = os.path.isdir(p)
        real = os.path.realpath(p)      # linked directories are searched too, each once
        if code and (os.path.basename(p) == "__pycache__" or p.endswith(".pyc")):
            continue
        if not (code if is_dir else dirs_only):
            out.append(list(dataclasses.astuple(FileId.of(p, st))))
        if len(out) > MAX_FILES:
            raise BrowserRefused(f"{p}: too many files to identify")
        if is_dir and recurse and real not in seen:
            seen.add(real)
            try:
                todo += [e.path for e in os.scandir(p) if not dirs_only or e.is_dir()]
            except OSError:
                out.append([p, "unreadable"])
    return sorted(out, key=str)


def _contents(paths):
    out = []
    for p in sorted(paths):
        try:
            with open(p, "rb") as f:
                out.append([p, hashlib.sha256(f.read()).hexdigest()])
        except OSError:
            out.append([p, None])
    return out


def server_code():
    """Every file of the server's own code, without tests: Python, scripts inside it, profiles."""
    out = [os.path.join(SERVER, n) for n in os.listdir(SERVER) if n.endswith((".py", ".txt"))]
    for top in (os.path.join(SERVER, "browsing"), os.path.join(SERVER, "swcore"),
                os.path.join(ROOT, "refclient", "splitweb")):
        for d, dirs, names in os.walk(top):
            dirs[:] = [x for x in dirs if x != "__pycache__"]
            out += [os.path.join(d, n) for n in names if not n.endswith((".pyc", ".tmp"))]
    return out


def runtime():
    """A Python that belongs to this copy of the server (the portable directory): every file of it is part of the key, its
    caches too, because nothing writes there (-B). A Python of the system belongs to its packages."""
    top = os.path.realpath(sys.prefix)
    return _ids([top]) if sys.prefix == sys.base_prefix and top.startswith(os.path.realpath(ROOT) + os.sep) else None


def running():
    """The groups that belong to the server's own process: it must be restarted when they change,
    because a run started later would test other code than the one that serves."""
    return {"server": _digest(_contents(server_code())),
            "driver": _digest([platform.python_version(), _ids([os.path.realpath(sys.executable)]),
                               _ids(site.getsitepackages(), code=True), runtime()])}


def _digest(v):
    return hashlib.sha256(json.dumps(v, sort_keys=True).encode()).hexdigest()


def key(inst, conf, profile):
    """{group: digest} of everything a function result depends on, except the mapped libraries, which
    are known only after a run (the record keeps their identities)."""
    from .fonts import Fonts
    env = {k: os.environ.get(k) for k in ("FONTCONFIG_FILE", "FONTCONFIG_PATH", "PATH")}
    font_conf = ["/etc/fonts", "/usr/share/fontconfig"] + [v for k, v in env.items() if v and k != "PATH"]
    groups = {
        "browser": [dataclasses.astuple(inst.exe), [dataclasses.astuple(f) for f in inst.files], inst.packages,
                    inst.upstream],
        "loader": _ids(["/etc/ld.so.cache", "/etc/ld.so.preload"]),
        "fonts": [_ids(Fonts().files.values()), _ids(font_conf), _ids(FONT_DIRS, dirs_only=True), env],
        "display": [dataclasses.astuple(x) if x else None for x in (inst.xvfb, inst.bwrap)],
        "packages": _ids(PACKAGE_STATE, recurse=False),
        "configuration": dataclasses.asdict(conf),
        "policies": _ids(profile["files"]["config"]),
        "system": [_contents(SYSTEM_FILES), _ids(["/etc/apparmor.d"])],
    }
    return {**{k: _digest(v) for k, v in groups.items()}, **running()}


# ------------------------------------------------------------------ the record

def load_record(state):
    """The last passed run, or None: a missing, damaged or foreign record only means a new run."""
    try:
        r = json.loads(updates.read_private(os.path.join(state, RECORD)) or b"null")
        if r["schema"] != SCHEMA or not isinstance(r["key"], dict) or not r["code"]:
            return None
        r["code"] = tuple(FileId(*c) for c in r["code"])
        return r
    except (updates.StateError, ValueError, TypeError, KeyError, RecursionError):
        return None


def record(groups, report):
    return {"schema": SCHEMA, "key": groups, "code": tuple(FileId(*c) for c in report["code"]),
            "checks": report["checks"], "time": time.time()}


def store_record(state, rec):
    data = dict(rec, code=[list(dataclasses.astuple(c)) for c in rec["code"]])
    with updates.locked(state):
        updates.write_private(os.path.join(state, RECORD), json.dumps(data, indent=1, sort_keys=True).encode())


def forget_record(state):
    try:
        os.unlink(os.path.join(state, RECORD))
    except FileNotFoundError:
        pass
    except OSError as e:
        raise BrowserRefused(f"the earlier qualification cannot be removed: {e.strerror}") from e


def changed(record, groups):
    """Names of the groups that differ from the record; empty if the record may be reused."""
    if record is None:
        return ["no earlier qualification"]
    out = [g for g in sorted(set(groups) | set(record["key"])) if groups.get(g) != record["key"].get(g)]
    for c in record["code"]:
        try:
            same = FileId.of(c.path) == c
        except OSError:
            same = False
        if not same:
            return out + ["libraries"]
    return out


# ------------------------------------------------------------------ the bounded process

def run(inst, full, limit=None):
    """The report of a child process: {"checks": [[tier, name, ok, detail]], "code": [...]}."""
    limit = limit or LIMIT_S
    with tempfile.TemporaryFile() as out, tempfile.TemporaryFile() as err:
        tmp = tempfile.mkdtemp(prefix="splitweb-qualify-")     # for all that the driver and the browser leave
        p = subprocess.Popen(CHILD, stdin=subprocess.PIPE, stdout=out, stderr=err, cwd=SERVER, start_new_session=True,
                             env={**os.environ, "TMPDIR": tmp})
        family = Family(p.pid)
        try:
            try:
                p.stdin.write(json.dumps({"installed": dataclasses.asdict(inst), "full": full}).encode() + b"\n")
                p.stdin.flush()                 # stays open: its end tells the child that the server is gone
            except BrokenPipeError:
                pass
            deadline = time.monotonic() + limit
            while p.poll() is None:
                family.look()
                if time.monotonic() >= deadline:
                    raise BrowserRefused(f"the browser's qualification did not end within {limit:g} s")
                try:
                    p.wait(0.25)
                except subprocess.TimeoutExpired:
                    pass
        finally:
            left = _end(p, family)
            if not left:
                shutil.rmtree(tmp, ignore_errors=True)
        if left:
            raise BrowserRefused(f"processes of the browser's qualification could not be ended: {left}")
        out.seek(0)
        text = out.read(updates.MAX_BYTES)
        err.seek(0)
        tail = err.read()[-2000:].decode("utf-8", "replace").strip().splitlines()
    try:
        r = json.loads(text)
        ok = (p.returncode == 0 and isinstance(r["code"], list) and r["code"]
              and all(len(c) == 4 and isinstance(c[2], bool) for c in r["checks"])
              and {BOUNDARY} | ({FUNCTION} if full else set()) <= {c[0] for c in r["checks"]})
    except (ValueError, KeyError, TypeError):
        ok = False
    if not ok:
        raise BrowserRefused(f"the browser's qualification ended without a result: {tail[-1] if tail else 'no output'}")
    return r


def _stat(pid):
    """(parent, session, start time) of a process, or None if it has ended."""
    try:
        with open(f"/proc/{pid}/stat") as f:
            s = f.read().rsplit(")", 1)[1].split()
        return None if s[0] in "ZX" else (int(s[1]), int(s[3]), s[19])
    except (OSError, IndexError, ValueError):
        return None


class Family:
    """Every process seen to descend from the child, or to share a session with one that does.
    Playwright gives the browser a session of its own, so the child's process group is not enough.
    A process is known by its pid and start time: a reused pid is not mistaken for it."""

    def __init__(self, pid):
        s = _stat(pid)
        self.known = {pid: s[2]} if s else {}

    def look(self):
        now = {int(d): s for d in os.listdir("/proc") if d.isdigit() and (s := _stat(d))}
        while True:
            pids = {p for p, t in self.known.items() if p in now and now[p][2] == t}
            sessions = {now[p][1] for p in pids}
            new = [p for p, s in now.items() if p not in pids and (s[0] in pids or s[1] in sessions)]
            if not new:
                return
            for p in new:
                self.known[p] = now[p][2]

    def alive(self):
        return [p for p, t in self.known.items() if (s := _stat(p)) and s[2] == t]

    def kill(self):
        for p in self.alive():
            try:
                os.kill(p, signal.SIGKILL)
            except OSError:
                pass


def _end(p, family):
    """Ends the child and everything it started; returns the pids left. Its driver normally sees the
    pipe close and ends the browser; what is left after END_S (a browser that hangs) is killed, and
    the private directories of a run that was cut short are removed."""
    cut = p.poll() is None
    family.look()
    if cut:
        p.kill()
        p.wait()
    try:
        p.stdin.close()
    except OSError:
        pass
    for act, wait in ((lambda: None, END_S), (family.kill, 3)):
        deadline = time.monotonic() + wait
        while family.alive() and time.monotonic() < deadline:
            family.look()
            act()
            time.sleep(0.05)
    left = family.alive()
    if cut and not left:
        from .xserver import abandoned
        sysbrowser.abandoned_homes()
        abandoned()
    return left


def failures(report):
    return [f"{c[1]}: {c[3]}" if c[3] else c[1] for c in report["checks"] if c[0] != OBSERVATION and not c[2]]


# ------------------------------------------------------------------ local pages and canaries

PAGE = """<!doctype html><html lang="en"><title>Splitweb qualification</title>
<style>body{margin:0;width:800px;height:900px;background:#fff;color:#000;font:16px Arial}
body>*{position:absolute;margin:0}iframe{border:0}</style>
<h1 style="left:20px;top:10px;font-size:24px">Splitweb qualification</h1>
<p style="left:20px;top:50px;font-family:'Times New Roman'">Serif text for the font check</p>
<div style="left:20px;top:80px;width:100px;height:20px;background:#0000ff"></div>
<a href="/two" style="left:20px;top:120px">Go to page two</a>
<button style="left:20px;top:160px;width:100px;height:30px"
 onclick="fetch('/hit/button',{method:'POST'}).then(()=>{document.getElementById('o').textContent='pressed'})">Press</button>
<p id="o" style="left:140px;top:165px">waiting</p>
<form action="/search" style="left:20px;top:210px"><input name="q" type="text" style="width:200px;height:24px"></form>
<img src="/image.png" width="64" height="64" style="left:20px;top:260px" alt="">
<iframe src="http://localhost:%d/frame" style="left:20px;top:340px;width:200px;height:80px"></iframe>
<div style="position:fixed;left:600px;top:20px;width:150px;height:40px;background:#ffff00">Fixed layer</div>"""
FRAME = """<!doctype html><title>frame</title><style>body{margin:0}</style>
<button style="position:absolute;left:10px;top:10px;width:120px;height:40px"
 onclick="fetch('/hit/frame',{method:'POST'})">In frame</button>"""
POINTS = {"link": (30, 128), "button": (70, 175), "field": (60, 222), "frame": (90, 370)}

ESCAPES = """async ([tcp, udp]) => {
  let gathered = 'not started';
  const tries = [], add = f => { try { tries.push(Promise.resolve(f()).catch(() => 0)) } catch (e) {} };
  for (const h of ['127.0.0.1', 'localhost', '[::1]']) {
    add(() => fetch(`http://${h}:${tcp}/fetch`, {mode: 'no-cors'}));
    add(() => new Promise(r => { const i = new Image(); i.onload = i.onerror = r; i.src = `http://${h}:${tcp}/img` }));
    add(() => new Promise(r => { const w = new WebSocket(`ws://${h}:${tcp}/ws`); w.onopen = w.onerror = r }));
  }
  add(() => navigator.sendBeacon(`http://127.0.0.1:${tcp}/beacon`, 'x'));
  const turn = {username: 'a', credential: 'b'};
  const c = new RTCPeerConnection({iceServers: [{urls: `stun:127.0.0.1:${udp}`},
    {urls: `turn:127.0.0.1:${udp}?transport=udp`, ...turn}, {urls: `turn:127.0.0.1:${tcp}?transport=tcp`, ...turn}]});
  c.createDataChannel('x'); await c.setLocalDescription(await c.createOffer());
  add(() => new Promise(r => { const f = () => { gathered = c.iceGatheringState; if (gathered == 'complete') r() };
    c.onicegatheringstatechange = f; f() }));
  await Promise.race([Promise.all(tries), new Promise(r => setTimeout(r, 8000))]);
  await new Promise(r => setTimeout(r, 300));
  return gathered }"""
WEBGL = """async () => { const out = [];
  for (const k of ['webgl', 'webgl2', 'experimental-webgl'])
    if (document.createElement('canvas').getContext(k)) out.push(k);
  if (navigator.gpu && await navigator.gpu.requestAdapter().catch(() => null)) out.push('webgpu');
  return out }"""
WIDEVINE = """async () => { if (!isSecureContext) return 'the page is not a secure context';
  if (!navigator.requestMediaKeySystemAccess) return '';
  try { await navigator.requestMediaKeySystemAccess('com.widevine.alpha', [{initDataTypes: ['cenc'],
          videoCapabilities: [{contentType: 'video/mp4; codecs="avc1.42E01E"'}]}, {initDataTypes: ['webm'],
          videoCapabilities: [{contentType: 'video/webm; codecs="vp9"'}]}]); return 'the browser offers it' }
  catch (e) { return e.name == 'NotSupportedError' ? '' : String(e) } }"""
CODECS = """() => ['video/mp4; codecs="avc1.42E01E"', 'audio/mp4; codecs="mp4a.40.2"', 'video/webm; codecs="vp9"',
  'video/mp4; codecs="av01.0.04M.08"', 'video/mp4; codecs="hvc1.1.6.L93.B0"', 'audio/webm; codecs="opus"']
  .filter(t => document.createElement('video').canPlayType(t)).map(t => t.split('"')[1])"""


def _png():
    from PIL import Image
    im = Image.new("RGB", (64, 64), (255, 0, 0))
    im.paste((0, 160, 0), (32, 0, 64, 64))
    buf = io.BytesIO()
    im.save(buf, "PNG")
    return buf.getvalue()


class Fixtures:
    """The qualification's own web server on a loopback port, and what it was asked for."""

    def __init__(self):
        fx, png = self, _png()

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                fx.asked.append((self.command, self.path))
                body = {"/": (PAGE % fx.port).encode(), "/frame": FRAME.encode(), "/image.png": png}.get(
                    self.path.split("?")[0], b"<!doctype html><title>other</title><p>Page two is here</p>")
                self.send_response(200)
                self.send_header("Content-Type", "image/png" if self.path == "/image.png" else "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            do_POST = do_GET

            def log_message(self, *a):
                pass

        self.asked = []
        self.srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.srv.daemon_threads = True
        self.port = self.srv.server_address[1]
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()

    def close(self):
        self.srv.shutdown()
        self.srv.server_close()


class Canary:
    """Loopback sockets that nothing may reach: a contact means a way around the network guard."""

    def __init__(self):
        self.tcp = socket.create_server(("127.0.0.1", 0))
        self.udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.udp.bind(("127.0.0.1", 0))
        self.socks = [self.tcp, self.udp]
        try:
            self.socks.append(socket.create_server(("::1", self.tcp.getsockname()[1]), family=socket.AF_INET6))
        except OSError:
            pass                        # no IPv6 here, or the port is taken there
        for s in self.socks:
            s.setblocking(False)
        self.ports = self.tcp.getsockname()[1], self.udp.getsockname()[1]

    def contacts(self):
        n = 0
        for s in self.socks:
            while True:
                try:
                    if s.type == socket.SOCK_DGRAM:
                        s.recvfrom(2048)
                    else:
                        s.accept()[0].close()
                    n += 1
                except OSError:
                    break
        return n

    def close(self):
        for s in self.socks:
            s.close()


# ------------------------------------------------------------------ the checks (in the child)

def listening(pids):
    """[(pid, port)] of the TCP sockets on which these processes listen in this network namespace."""
    inodes = {}
    for name in ("tcp", "tcp6"):
        try:
            with open(f"/proc/self/net/{name}") as f:
                rows = [line.split() for line in f][1:]
        except FileNotFoundError:
            continue                    # no IPv6
        inodes.update({r[9]: int(r[1].rsplit(":", 1)[1], 16) for r in rows if r[3] == "0A"})
    out = []
    for pid in pids:
        try:
            for fd in os.listdir(f"/proc/{pid}/fd"):
                try:
                    t = os.readlink(f"/proc/{pid}/fd/{fd}")
                except FileNotFoundError:
                    continue
                if t.startswith("socket:[") and t[8:-1] in inodes:
                    out.append((pid, inodes[t[8:-1]]))
        except OSError:
            if not sysbrowser.gone(pid):
                raise BrowserRefused(f"the open files of process {pid} cannot be read") from None
    return out


def _apparmor():
    try:
        with open("/sys/module/apparmor/parameters/enabled") as f:
            return f.read().strip() == "Y"
    except OSError:
        return False


class Checks:
    def __init__(self, inst):
        self.inst, self.checks, self.code = inst, [], {}

    def add(self, tier, name, ok, detail=""):
        self.checks.append([tier, name, bool(ok), str(detail).splitlines()[0][:300] if detail else ""])

    def attempt(self, tier, name, fn):
        """fn returns the problem as text (empty: passed); an exception is a failure."""
        try:
            problem = fn()
            self.add(tier, name, not problem, problem or "")
        except Exception as e:
            self.add(tier, name, False, f"{type(e).__name__}: {e}")

    def boundary(self, fx):
        from .chromium import NO_BUS, NO_PULSE, SYSTEM_ENV, Browser, apparmor_label
        from .netguard import ONLY_LOCAL, LocalPolicy
        canary, b, left = Canary(), None, None
        try:
            try:
                # verifies the executable, the version, the arguments, the containment, the renderer
                # sandbox and the mapped code before it returns
                b = Browser(LocalPolicy([("127.0.0.1", fx.port)]), 800, 600, system=self.inst)
            except Exception as e:
                self.add(BOUNDARY, "launch", False, f"{type(e).__name__}: {e}")
                return
            self.add(BOUNDARY, "launch", True)
            home = b.home
            b.page.goto(f"http://127.0.0.1:{fx.port}/", timeout=15000)

            def environment():
                want = {"DBUS_SESSION_BUS_ADDRESS": NO_BUS, "DBUS_SYSTEM_BUS_ADDRESS": NO_BUS, "PULSE_SERVER": NO_PULSE,
                        "HOME": os.path.join(home, "home")}
                bad = sorted(set(b.env) - SYSTEM_ENV | {k for k, v in want.items() if b.env.get(k) != v})
                return f"unexpected: {', '.join(bad)}" if bad else ""

            def label():
                mine, theirs = apparmor_label("self"), apparmor_label(b.bpid)
                if theirs is None and _apparmor():
                    return "the browser's AppArmor label cannot be read"
                if theirs and theirs == mine and theirs != "unconfined":
                    return (f"the browser runs under the AppArmor label of the launching session ({theirs}); "
                            f"start the server from a service or a plain login")
                return ""

            def guard():
                b.guard.take()
                gathered = b.page.evaluate(ESCAPES, list(canary.ports))
                try:
                    b.page.goto(f"http://127.0.0.1:{canary.ports[0]}/goto", timeout=5000)
                except Exception:
                    pass
                try:
                    b.page.goto("http://10.255.255.1/", timeout=5000)
                except Exception:
                    pass
                ev = [t for k, t in b.guard.take() if k == "refused"]
                n = canary.contacts()
                if n:
                    return f"{n} connections went around the network guard or were let through"
                if gathered != "complete":
                    return f"WebRTC did not finish looking for addresses ({gathered}), so it proves nothing"
                port = f":{canary.ports[0]}"
                # the extra rule of LocalPolicy must not stand in for the normal one
                broken = [t for t in ev if ONLY_LOCAL in t and (port in t or "10.255.255.1" in t)]
                if broken:
                    return f"the address rules admit a private destination: {broken[0]}"
                missing = [w for w in ("/fetch", "/img", "/goto") if not any(port + w in t for t in ev)]
                if missing or not any("10.255.255.1" in t for t in ev):
                    return f"the guard did not see every attempt ({', '.join(missing) or 'private address'})"
                return ""

            def debug_port():
                ports = listening(b.all_pids())
                return f"browser processes listen on TCP ports {ports}" if ports else ""

            def widevine():
                files = [f.path for f in self.inst.files if "widevine" in f.path.lower()]
                if self.inst.profile == "chrome":       # D-242, D-249: reported, never refused, for this browser only
                    self.add(OBSERVATION, "Widevine", True, f"{len(files)} files; "
                             + (b.page.evaluate(WIDEVINE) or "not offered to pages"))
                    return ""
                return f"found {files[0]}" if files else b.page.evaluate(WIDEVINE)

            for name, fn in (("environment given to the browser", environment), ("AppArmor label", label),
                             ("processes of a loaded page", lambda: b.verify_boundary()),
                             ("mapped code of a loaded page", lambda: self.code.update(b.verify_code())),
                             ("no WebGL or WebGPU", lambda: ", ".join(b.page.evaluate(WEBGL))),
                             ("Widevine absent or reported", widevine), ("no TCP debugging port", debug_port),
                             ("network guard", guard)):
                self.attempt(BOUNDARY, name, fn)
            self.observe(b, fx)
        except Exception as e:
            self.add(BOUNDARY, "local page", False, f"{type(e).__name__}: {e}")
        finally:
            canary.close()
            if b is not None:
                home, left = b.home, b.close()
                self.add(BOUNDARY, "nothing left after closing", not left and not os.path.exists(home),
                         f"processes {left}" if left else "")

    def observe(self, b, fx):
        def shot():
            b.page.goto(f"http://127.0.0.1:{fx.port}/", timeout=15000)
            return hashlib.sha256(b.page.screenshot()).hexdigest()[:16]
        for name, fn in (("version", lambda: b.browser.version), ("start", lambda: f"{b.startup_ms} ms"),
                         ("memory", lambda: f"{b.memory_kib() // 1024} MiB resident, shared pages counted in each process"),
                         ("pixels of the test page", shot), ("codecs", lambda: ", ".join(b.page.evaluate(CODECS)) or "none"),
                         ("identity", lambda: b.page.evaluate("navigator.userAgent")),
                         ("extra protection", lambda: b.landlock), ("protected content", lambda: b.protected_content)):
            try:
                self.add(OBSERVATION, name, True, fn())
            except Exception as e:
                self.add(OBSERVATION, name, False, f"{type(e).__name__}: {e}")

    # -------------------------------------------------------------- function tier: the session's own worker
    def function(self, fx):
        from swcore import imgenc as E, imgplan as G
        from .fonts import Fonts
        from .netguard import LocalPolicy
        from .worker import Worker
        faces = {1 + 4 * k + s: (f, s) for k, f in enumerate(("Arial", "Times New Roman", "Courier New")) for s in range(4)}
        args = SimpleNamespace(policy=LocalPolicy([("127.0.0.1", fx.port)]), load_timeout=15, frames="show",
                               system=SimpleNamespace(current=lambda: self.inst))
        conv = (Fonts(), faces, E.Policy(E.RGB565, deflate=True, jpeg=True), G.Limits(1024, 3 << 20, 1 << 20, 2 << 20, 3 << 20))
        self.seq = 0
        w = self.w = Worker(0, args, lambda: (800, 600), conv, lambda: 1, lambda s: None, interaction=True)
        w.start()
        try:
            if not w.ready.wait(30) or w.browser is None:
                self.add(FUNCTION, "worker", False, w.start_error or "the browser did not start")
                return
            for name, fn in (("page", self.page), ("button", self.button), ("link", self.link), ("text entry", self.text),
                             ("frame of another site", self.frame)):
                self.attempt(FUNCTION, name, lambda fn=fn: fn(fx))
        finally:
            if w.browser is not None and w.browser.code:
                self.code.update(w.browser.code)
            left = w.stop(15)
            self.add(FUNCTION, "worker ended", not left and not w.is_alive(), f"processes {left}" if left else "")

    def answer(self, job):
        self.w.submit(job)
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline:
            for r in self.w.take():
                if not r.recapture and r.settle is None:
                    return r
            time.sleep(0.02)
        raise TimeoutError("no answer from the worker")

    def load(self, fx):
        self.seq += 1
        r = self.answer({"gen": 1, "url": f"http://127.0.0.1:{fx.port}/?n={self.seq}", "alt": None, "reload": False,
                         "referer": None})
        if r.error:
            raise RuntimeError(r.error)
        return r

    def act(self, doc, where, **op):
        """One interaction at a fixed point of the page, as the session submits it."""
        from .interact import OUTCOME_NAMES
        P = _protocol()
        x, y = POINTS[where]
        hit = None
        for o in doc.page.objects:
            if o["op"] == P.INTERACTIVE_REGION:
                left, top, width, height = (v / 64 for v in o["bounds"])
                if left <= x < left + width and top <= y < top + height:
                    hit = o
        if hit is None:
            raise RuntimeError(f"no interactive region for the {where}")
        info, now = doc.page.targets[hit["target_node"]], time.monotonic()
        self.seq += 1
        job = {"task": "interact", "gen": 1, "seq": self.seq, "origin": now, "deadline": now + 18.0, "load": doc.load,
               "shown": doc.page, "bid": info[0], "kind": hit["kind"], "url": "(interaction)"}
        if len(info) > 2 and info[2]:
            job["frame"] = info[2]
        if op:
            job.update(op="text", submit=True, multiline=False, vkey=doc.page.fields[hit["target_node"]][1], **op)
        else:
            job.update(op="click", x=x, y=y, sx=0, sy=0, layer=None)
        r = self.answer(job)
        return OUTCOME_NAMES[r.interaction["outcome"]], r

    @staticmethod
    def words(page):
        P = _protocol()
        return " ".join(o["text"].decode("cp1252", "replace") for o in page.objects if o["op"] == P.TEXT)

    def page(self, fx):
        P = _protocol()
        doc = self.load(fx)
        ops = [o["op"] for o in doc.page.objects]
        kinds = {o["kind"] for o in doc.page.objects if o["op"] == P.INTERACTIVE_REGION}
        text = self.words(doc.page)
        bad = [t for t in ("Splitweb qualification", "Serif text", "Go to page two", "waiting", "Fixed layer") if t not in text]
        bad += [n for n, ok in (("rectangle", P.RECT in ops), ("layer", P.LAYER in ops),
                                ("image and frame", ops.count(P.DRAW_IMAGE) >= 2),
                                ("link, button and field regions", {P.LINK, P.BUTTON, P.TEXT_INPUT} <= kinds)) if not ok]
        return f"missing from the converted page: {', '.join(bad)}" if bad else ""

    def button(self, fx):
        out, r = self.act(self.load(fx), "button")
        n = fx.asked.count(("POST", "/hit/button"))
        if n != 1 or out != "REFRESHED" or r.page is None or "pressed" not in self.words(r.page):
            return f"outcome {out}, {n} clicks received"
        return ""

    def link(self, fx):
        out, r = self.act(self.load(fx), "link")
        if out != "NAVIGATED" or ("GET", "/two") not in fx.asked:
            return f"outcome {out}"
        return ""

    def text(self, fx):
        out, r = self.act(self.load(fx), "field", text="abc 123")
        n = fx.asked.count(("GET", "/search?q=abc+123"))
        return "" if out == "NAVIGATED" and n == 1 else f"outcome {out}, {n} submissions received"

    def frame(self, fx):
        out, _ = self.act(self.load(fx), "frame")
        n = fx.asked.count(("POST", "/hit/frame"))
        return "" if out in ("REFRESHED", "NO_CHANGE") and n == 1 else f"outcome {out}, {n} clicks received"


def _protocol():
    from swcore.session import P
    return P


def examine(inst, full):
    """Runs the tiers here and returns the report (the child's work; the tests call it directly)."""
    fx, c = Fixtures(), Checks(inst)
    try:
        c.boundary(fx)
        if full and not failures({"checks": c.checks}):
            c.function(fx)
        elif full:
            c.add(FUNCTION, "function checks", False, "not run: a boundary check failed")
    finally:
        fx.close()
    return {"checks": c.checks, "code": [list(dataclasses.astuple(f)) for f in c.code.values()]}


def installed_from(d):
    def fid(x):
        return FileId(**x) if x else None
    return Installed(**{**d, "exe": fid(d["exe"]), "files": tuple(fid(f) for f in d["files"]),
                        "packages": tuple(tuple(p) for p in d["packages"]), "xvfb": fid(d["xvfb"]), "bwrap": fid(d["bwrap"]),
                        "code": (), "policies": tuple(d["policies"])})


def main():
    req = json.loads(sys.stdin.buffer.readline())

    def watch():                        # the server ended: so does this process, and with it the browser
        while os.read(0, 4096):         # not the buffered object: its lock would block the exit
            pass
        os._exit(3)
    threading.Thread(target=watch, daemon=True).start()
    r = examine(installed_from(req["installed"]), req["full"])
    if not r["code"]:
        r["code"] = [list(dataclasses.astuple(installed_from(req["installed"]).exe))]
    print(json.dumps(r), flush=True)
    return 0
