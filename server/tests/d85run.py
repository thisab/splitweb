"""D8.5 concurrent-session harness (host only; test code, not part of the server).

  python -I server/tests/d85run.py run --mode isolated|concurrent --configs A,B --out DIR
                                       [--probe-refusal] [--max-sessions N] [--variant CFG]
  python -I server/tests/d85run.py compare REFERENCE_DIR OTHER_DIR [--same-config-only]

`run` starts, inside the bounded scope it is itself run in (it refuses to run outside a
cgroup with memory.max at or below 2 GiB unless --allow-unbounded), the test pages
(tests/pagesrv.py, 127.0.0.1:8097), the browsing server with test-only observation
(tests/obs_browse.py, 127.0.0.1:8094, --log-images) and one reference client
(tools/synthetic/check.py) per configuration, each with its own negotiated limits and
script. `isolated` runs the sessions one after another (each alone on the server);
`concurrent` starts them together. While they run it samples the cgroup's memory, the
server's process tree (each session's Chromium separately), host available memory and
memory pressure; it stops everything it started on unexpected memory pressure,
uncontrolled process growth or a failed session, and checks that nothing it started is left.

`compare` checks two runs for semantic equivalence per configuration: every client-side
document field (URL, revision, size, flags, cost, image ids registered with their codec,
ids freed, placeholders), every server-side document field (objects, bytes, registrations,
reuses, frees, placeholders, encoded bytes per codec, U, truncation, pressure), every
per-image record (kind, size, sizes of each form, quality, preferred and chosen form,
reason, placeholder, resize result, content key) and the resizing counters (classified,
photographs, SSIM runs and hits, reductions, protected kinds). Only durations and memory
figures are left out of the equivalence; they are reported side by side instead.
"""
import argparse
import ast
import json
import os
import re
import signal
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
import containment                     # noqa: E402  (test-only containment check)
PY = sys.executable
CONTAIN_INTERVAL_S = 0.1
SERVER_PORT, WEB_PORT = 8094, 8097
WEB = f"http://127.0.0.1:{WEB_PORT}"
MAX_SESSIONS_EVER = 4          # D8.5 operator limit: never more than four concurrent sessions
SCOPE_LIMIT = 2 << 30

# Negotiated limits: each configuration has its own viewport, which also identifies its
# session in the server log (the HELLO line).
CONFIGS = {
    "A": {"format": "rgb565", "image-budget": 8_000_000, "decode-reserve": 1_333_333, "viewport": "760x498",
          "script": "long"},
    "B": {"format": "rgb555", "image-budget": 1_500_000, "decode-reserve": 250_000, "viewport": "612x366",
          "script": "short"},
    "C": {"format": "pal8", "image-budget": 2_000_000, "decode-reserve": 333_333, "viewport": "640x400",
          "script": "long", "extra": ["--no-jpeg"]},
    "D": {"format": "rgb565", "image-budget": 4_000_000, "decode-reserve": 666_666, "viewport": "800x500",
          "script": "short", "extra": ["--no-deflate", "--document-budget", "400000"]},
}
SCRIPTS = {
    "long": ["go:{web}/gallery?set=1", "go:{web}/text.html", "back", "resize:{alt}",
             "go:{web}/gallery?set=2", "reload", "go:{web}/boxes.html", "back"],
    "short": ["go:{web}/gallery?set=2", "go:{web}/text.html", "back"],
    # negative control: the same limits with a different navigation (set 2 before set 1)
    "variant": ["go:{web}/gallery?set=2", "go:{web}/text.html", "back", "resize:{alt}",
                "go:{web}/gallery?set=1", "reload", "go:{web}/boxes.html", "back"],
}

# safety limits (D8.5 host resource rules)
ABORT_CGROUP = int(1.75 * (1 << 30))
ABORT_AVAIL_KIB = 4 << 20
ABORT_PSI_SOME10 = 20.0
ABORT_PROCS_PER_SESSION = 40
RUN_TIMEOUT_S = 900


# ------------------------------------------------------------------ host and processes

def meminfo_kib(key="MemAvailable"):
    for line in open("/proc/meminfo"):
        if line.startswith(key + ":"):
            return int(line.split()[1])
    return None


def psi_some10():
    try:
        line = open("/proc/pressure/memory").readline()
        return float(re.search(r"avg10=([\d.]+)", line).group(1))
    except (OSError, AttributeError):
        return None


def own_cgroup():
    rel = open("/proc/self/cgroup").read().strip().split("::", 1)[1]
    return Path("/sys/fs/cgroup") / rel.lstrip("/")


def cg_read(cg, name):
    try:
        v = (cg / name).read_text().strip()
    except OSError:
        return None
    return v


def cg_int(cg, name):
    v = cg_read(cg, name)
    return None if v in (None, "max") else int(v)


def cg_events(cg):
    v = cg_read(cg, "memory.events") or ""
    return {k: int(n) for k, n in (l.split() for l in v.splitlines())}


def proc_table():
    """{pid: (ppid, comm, rss_kib)} of the processes this user can see."""
    out = {}
    page = os.sysconf("SC_PAGE_SIZE") // 1024
    for d in os.listdir("/proc"):
        if not d.isdigit():
            continue
        try:
            with open(f"/proc/{d}/stat") as f:
                st = f.read()
            comm = st[st.index("(") + 1:st.rindex(")")]
            rest = st[st.rindex(")") + 2:].split()
            with open(f"/proc/{d}/statm") as f:
                rss = int(f.read().split()[1]) * page
            out[int(d)] = (int(rest[1]), comm, rss)
        except (OSError, ValueError, IndexError):
            continue
    return out


def subtree(tab, root):
    kids = {}
    for p, (pp, _, _) in tab.items():
        kids.setdefault(pp, []).append(p)
    out, todo = [], [root]
    while todo:
        p = todo.pop()
        if p in tab:
            out.append(p)
            todo.extend(kids.get(p, []))
    return out


def port_free(port):
    with socket.socket() as s:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)   # TIME_WAIT is not a listener
        try:
            s.bind(("127.0.0.1", port))
            return True
        except OSError:
            return False


# ------------------------------------------------------------------ the run

class Aborted(Exception):
    """A safeguard stopped the run: no further client is started."""


class Run:
    def __init__(self, a):
        self.a = a
        self.out = Path(a.out)
        self.out.mkdir(parents=True, exist_ok=True)
        self.t0 = time.monotonic()
        self.cg = own_cgroup()
        self.server = None
        self.web = None
        self.clients = {}           # name -> Popen
        self.client_lines = {}      # name -> [(t, line)]
        self.server_lines = []      # (t, line)
        self.samples = []
        self.abort = None
        self.stop_sampling = threading.Event()
        self.lock = threading.Lock()
        self.abort_cg = ABORT_CGROUP
        self.checker = containment.Checker(os.getpid(), containment.own_cgroup())
        self.stop_contain = threading.Event()
        self.contain_lock = threading.Lock()
        self.client_dir = self.out
        self.gallery_info = None
        self.diag_ctl = self.out / "diag-ctl.txt"
        self.diag_seq = 0
        if a.stop_cgroup_mib:
            if (a.stop_cgroup_mib << 20) > ABORT_CGROUP:
                raise SystemExit("--stop-cgroup-mib may only lower the 1.75 GiB abort limit")
            self.abort_cg = a.stop_cgroup_mib << 20

    def now(self):
        return round(time.monotonic() - self.t0, 3)

    # -- checks before starting
    def preflight(self):
        mx = cg_int(self.cg, "memory.max")
        if not self.a.allow_unbounded and (mx is None or mx > SCOPE_LIMIT):
            raise SystemExit(f"not inside a bounded scope (memory.max {cg_read(self.cg, 'memory.max')}): "
                             f"run under systemd-run --user --scope -p MemoryMax=2G -p MemorySwapMax=0")
        av, psi = meminfo_kib(), psi_some10()
        if av is not None and av < 6 << 20:
            raise SystemExit(f"host available memory {av // 1024} MiB is below 6 GiB: not started")
        if psi is not None and psi > 5:
            raise SystemExit(f"host memory pressure some avg10={psi}: not started")
        for p in (SERVER_PORT, WEB_PORT):
            if not port_free(p):
                raise SystemExit(f"port {p} is in use: not started")
        return {"memory.max": mx, "avail_kib": av, "psi_some10": psi, "cgroup": str(self.cg.name)}

    # -- processes
    def start_web(self):
        import pagesrv
        if self.a.gallery_files:
            # Generated once by a short-lived process (its memory ends with it), then every file
            # checked against the index; the page server never generates while files are in use.
            d = self.out / "gallery-files"
            subprocess.run([PY, "-I", str(HERE / "gallery.py"), "--write", str(d)], check=True,
                           stdout=subprocess.DEVNULL, timeout=300)
            index = pagesrv.use_gallery_files(d)
            self.gallery_info = {"files": len(index), "bytes": sum((d / n).stat().st_size for n in index),
                                 "pinned_photo_800x600_11": index.get("photo-800x600-11.png", "")[:16]}
        self.web = pagesrv.start(WEB_PORT)

    def start_server(self, max_sessions):
        cmd = [PY, str(HERE / "obs_browse.py"), "--plaintext", "--port", str(SERVER_PORT),
               "--allow-test-origin", f"127.0.0.1:{WEB_PORT}", "--log-images", "--max-sessions", str(max_sessions)]
        env = dict(os.environ)
        if self.a.session_bus == "remove":
            # Test environment only (D8-VALIDATION §9.6): without a session-bus address the
            # browser does not ask the user's systemd for its own scope, so it stays in this one.
            env.pop("DBUS_SESSION_BUS_ADDRESS", None)
        if self.a.diag_cycles:
            env["D85_DIAG"] = "cycles"  # session-object cycles without collecting (obs_browse.py); not authoritative
            env["D85_DIAG_CTL"] = str(self.diag_ctl)
            self.diag_ctl.write_text("")
        elif self.a.diag and self.a.bursts:
            env["D85_DIAG"] = "points"  # point-mode diagnostics (obs_browse.py); not authoritative
            env["D85_DIAG_CTL"] = str(self.diag_ctl)
            self.diag_ctl.write_text("")
        elif self.a.diag:
            env["D85_DIAG"] = "1"       # diagnostic lines (obs_browse.py); not an authoritative measurement
        self.server = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                                       cwd=str(ROOT), bufsize=1, env=env)
        ready = threading.Event()

        def read():
            with open(self.out / "server.log", "w") as f:
                for line in self.server.stdout:
                    t = self.now()
                    with self.lock:
                        self.server_lines.append((t, line.rstrip("\n")))
                    f.write(f"{t:9.3f} {line}")
                    f.flush()
                    if "listening on" in line:
                        ready.set()
            ready.set()
        threading.Thread(target=read, daemon=True).start()
        if not ready.wait(120) or self.server.poll() is not None:
            raise RuntimeError("the browsing server did not start")

    def start_client(self, name, cfg, script):
        if self.abort:              # nothing new starts once the run is stopping
            raise Aborted(self.abort)
        alt = "x".join(str(int(v) - 40) for v in cfg["viewport"].split("x"))
        acts = [s.format(web=WEB, alt=alt) for s in SCRIPTS[script]]
        cmd = [PY, "-I", "-u", str(ROOT / "tools" / "synthetic" / "check.py"), "--port", str(SERVER_PORT),
               "--format", cfg["format"], "--image-budget", str(cfg["image-budget"]),
               "--decode-reserve", str(cfg["decode-reserve"]), "--viewport", cfg["viewport"]] \
            + cfg.get("extra", []) + acts
        p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1)
        self.clients[name] = p
        self.client_lines[name] = []

        def read():
            with open(self.client_dir / f"client-{name}.log", "w") as f:
                f.write(f"# {' '.join(cmd[2:])}\n")
                for line in p.stdout:
                    t = self.now()
                    self.client_lines[name].append((t, line.rstrip("\n")))
                    f.write(f"{t:9.3f} {line}")
                    f.flush()
        th = threading.Thread(target=read, daemon=True)
        th.start()
        return p, th

    # -- sampling
    def session_browsers(self):
        out = {}
        with self.lock:
            lines = list(self.server_lines)
        for _, l in lines:
            m = re.match(r"\S+ \[(\d+)\] d85 chromium (.*)$", l)
            if m:
                out[int(m.group(1))] = json.loads(m.group(2))["browser"]
        return out

    def sample(self):
        tab = proc_table()
        srv = self.server.pid if self.server else None
        tree = subtree(tab, srv) if srv else []
        per = {}
        for sid, b in self.session_browsers().items():
            if b in tab:
                st = subtree(tab, b)
                drv = tab[b][0]
                per[sid] = {"procs": len(st), "rss_kib": sum(tab[p][2] for p in st),
                            "driver_rss_kib": tab[drv][2] if drv in tab and drv != srv else 0}
        ms = dict(l.split() for l in (cg_read(self.cg, "memory.stat") or "").splitlines()[:40])
        s = {"t": self.now(), "cg_current": cg_int(self.cg, "memory.current"),
             "cg_anon": int(ms.get("anon", 0)), "cg_file": int(ms.get("file", 0)),
             "server_tree_procs": len(tree), "server_tree_rss_kib": sum(tab[p][2] for p in tree),
             "server_rss_kib": tab[srv][2] if srv in tab else 0, "sessions": per,
             "harness_rss_kib": tab[os.getpid()][2] if os.getpid() in tab else 0,   # harness + page server
             "avail_kib": meminfo_kib(), "psi_some10": psi_some10(),
             "cgroup_procs": len((cg_read(self.cg, "cgroup.procs") or "").split())}
        return s

    def sampler(self, n_sessions):
        with open(self.out / "samples.jsonl", "w") as f:
            while not self.stop_sampling.is_set():
                s = self.sample()
                self.samples.append(s)
                f.write(json.dumps(s) + "\n")
                f.flush()
                why = None
                if s["cg_current"] and s["cg_current"] > self.abort_cg:
                    why = f"cgroup memory {s['cg_current'] >> 20} MiB above {self.abort_cg >> 20} MiB"
                elif s["avail_kib"] is not None and s["avail_kib"] < ABORT_AVAIL_KIB:
                    why = f"host available memory {s['avail_kib'] >> 10} MiB"
                elif s["psi_some10"] is not None and s["psi_some10"] > ABORT_PSI_SOME10:
                    why = f"memory pressure some avg10={s['psi_some10']}"
                elif s["server_tree_procs"] > ABORT_PROCS_PER_SESSION * max(1, n_sessions) + 1:
                    why = f"{s['server_tree_procs']} processes in the server tree"
                elif self.now() > RUN_TIMEOUT_S:
                    why = f"run longer than {RUN_TIMEOUT_S} s"
                if why and not self.abort:
                    self.abort = why
                    self.kill_clients()
                time.sleep(0.25)

    def kill_clients(self):
        for p in self.clients.values():
            if p.poll() is None:
                p.terminate()

    # -- waiting
    def server_has(self, pattern, sid=None):
        with self.lock:
            lines = list(self.server_lines)
        rx = re.compile(pattern)
        return [(t, l) for t, l in lines if rx.search(l) and (sid is None or f"[{sid}]" in l)]

    def wait_released(self, timeout=60):
        """Until the server tree is the server alone (every session's Chromium gone)."""
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            tab = proc_table()
            if len(subtree(tab, self.server.pid)) == 1:
                return True
            time.sleep(0.25)
        return False

    def stop_server(self):
        if self.server is None or self.server.poll() is not None:
            return
        self.server.send_signal(signal.SIGINT)
        try:
            self.server.wait(20)
        except subprocess.TimeoutExpired:
            self.server.terminate()
            try:
                self.server.wait(10)
            except subprocess.TimeoutExpired:
                self.server.kill()
                self.server.wait(10)

    def leftovers(self):
        """Processes of this scope other than this harness, after everything was stopped."""
        tab = proc_table()
        mine, p = set(), os.getpid()
        while p in tab and p > 1:               # this harness and the wrappers that started it
            mine.add(p)
            p = tab[p][0]
        pids = [int(x) for x in (cg_read(self.cg, "cgroup.procs") or "").split()]
        return [(x, tab.get(x, (0, "?", 0))[1]) for x in pids if x not in mine]

    # -- containment
    def contain(self):
        """Every process this harness starts, and their descendants, stay in this scope;
        the first one seen outside stops the run."""
        while not self.stop_contain.is_set():
            with self.contain_lock:
                found = self.checker.scan(self.now())
            for v in found:
                if not self.abort:
                    self.abort = f"containment: pid {v['pid']} ({v['comm']}) outside the scope"
                    self.kill_clients()
            time.sleep(CONTAIN_INTERVAL_S)

    def contain_cleanup(self):
        """After everything was stopped: owned processes still alive (escaped ones included),
        ended by identity. Never touches a process this harness did not start."""
        self.checker.scan(self.now())
        left = [i for i in self.checker.alive() if i != self.checker.root]
        names = {i[0]: self.checker.owned[i]["comm"] for i in left}
        res = self.checker.terminate(left) if left else {}
        return {"owned_alive_after_stop": [(pid, names[pid]) for pid, _ in left], "terminated": res}

    # -- repeated bursts (one server, D8-VALIDATION §9.10)
    def smaps(self, pid):
        """Read-only /proc/PID/smaps_rollup: resident, proportional, private and shared kB."""
        out = {}
        try:
            with open(f"/proc/{pid}/smaps_rollup") as f:
                for line in f:
                    k, _, v = line.partition(":")
                    if v.strip().endswith("kB"):
                        out[k.strip()] = int(v.split()[0])
        except (OSError, ValueError):
            return None
        keep = ("Rss", "Pss", "Pss_Anon", "Pss_File", "Shared_Clean", "Shared_Dirty", "Private_Clean",
                "Private_Dirty", "Anonymous", "Swap")
        return {k: out[k] for k in keep if k in out}

    def server_state(self, tag):
        s = self.sample()
        return {"tag": tag, "t": self.now(), "server_rss_kib": s["server_rss_kib"], "cg_current": s["cg_current"],
                "cg_anon": s["cg_anon"], "harness_rss_kib": s["harness_rss_kib"],
                "server_tree_procs": s["server_tree_procs"], "smaps_kib": self.smaps(self.server.pid)}

    def owned_extra(self):
        """Owned processes alive other than this harness and the server (clients, drivers, Chromium)."""
        with self.contain_lock:
            self.checker.scan(self.now())
            alive = self.checker.alive()
            return [(pid, self.checker.owned[(pid, st)]["comm"]) for pid, st in alive
                    if (pid, st) != self.checker.root and pid != self.server.pid]

    def peak_fd(self):
        """memory.peak opened and reset for this descriptor only (cgroup v2): the burst's own peak."""
        try:
            fd = os.open(self.cg / "memory.peak", os.O_RDWR)
            os.write(fd, b"reset\n")
            return fd
        except OSError:
            return None

    def diag_point(self, tag, timeout=120):
        """Point-mode diagnostics: ask the server for one recording point and wait for it."""
        if not ((self.a.diag and self.a.bursts) or self.a.diag_cycles):
            return None
        self.diag_seq += 1
        n = self.diag_seq
        with open(self.diag_ctl, "a") as f:
            f.write(f"{n} {tag}\n")
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            if self.server_has(rf"d85 point done {n}$"):
                return True
            time.sleep(0.2)
        return False

    def idle(self, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end and not self.abort:
            time.sleep(0.25)

    def run_bursts(self, names, script_of, info):
        a = self.a
        ref = json.loads((Path(a.reference) / "summary.json").read_text())
        bursts = info["bursts"] = []
        sid_rx = re.compile(r"\[(\d+)\]")
        for k in range(1, a.bursts + 1):
            rel, extra = self.wait_released(), self.owned_extra()
            if not rel or extra:
                self.abort = f"burst {k}: incomplete cleanup before it: released {rel}, alive {extra}"
                break
            b = {"burst": k, "before": self.server_state("before")}
            bursts.append(b)
            b["diag"] = {"before": self.diag_point(f"b{k} before")}
            fd = self.peak_fd()
            self.client_dir = self.out / f"burst-{k}"
            self.client_dir.mkdir(exist_ok=True)
            self.clients, self.client_lines = {}, {}
            s0 = len(self.samples)
            with self.lock:
                l0 = len(self.server_lines)
            b["t_start"] = self.now()
            started = [self.start_client(n, CONFIGS[n], script_of[n]) for n in names]
            for p, th in started:
                p.wait(RUN_TIMEOUT_S)
                th.join(10)
            b["released"] = self.wait_released()
            b["after_release"] = self.server_state("after release")
            if fd is not None:
                os.lseek(fd, 0, 0)
                b["cgroup_peak_burst"] = int(os.read(fd, 64))
                os.close(fd)
            b["diag"]["after release"] = self.diag_point(f"b{k} after release")
            samples = list(self.samples[s0:])
            with self.lock:
                lines = list(self.server_lines[l0:])
            sids = {int(m.group(1)) for t, l in lines if "connection from" in l for m in [sid_rx.search(l)] if m}
            blines = [(t, l) for t, l in lines if (m := sid_rx.search(l)) and int(m.group(1)) in sids]
            binfo = {"args": vars(a), "burst": k, "exit_codes": {n: q.returncode for n, q in self.clients.items()}}
            summ = summarize(self.client_dir, binfo, dict(self.client_lines), blines, samples, names)
            (self.client_dir / "summary.json").write_text(json.dumps(summ, indent=1, sort_keys=True))
            b["sessions"] = sorted(sids)
            b["server_peak_kib"] = max((x["server_rss_kib"] for x in samples), default=None)
            b["sampled_cg_peak"] = max((x["cg_current"] or 0 for x in samples), default=None)
            b["all_busy_s"] = summ["all_busy_s"]
            b["clients"] = {n: {"exit": summ["clients"][n]["exit"], "problems": summ["clients"][n]["problems"],
                                "docs": len(summ["clients"][n]["docs"])} for n in names}
            b["max_doc_ms"] = {n: max((d["ms"] for d in summ["server"][n].get("docs", [])), default=None)
                               for n in names}
            b["equivalence"] = {}
            for n in names:
                d, cnt = diff(ref, summ, n)
                b["equivalence"][n] = {"fields": cnt, "differ": len(d), "first": d[:3]}
            bad = [n for n in names if b["equivalence"][n]["differ"] or b["clients"][n]["problems"] != 0
                   or b["clients"][n]["exit"] != 0]
            if not b["released"] or bad:
                self.abort = self.abort or f"burst {k}: released {b['released']}, divergent or failed {bad}"
            if self.abort:
                break
            self.idle(15)
            b["after_15s"] = self.server_state("idle 15 s")
            b["diag"]["idle 15 s"] = self.diag_point(f"b{k} idle 15 s")
            if k == a.bursts:
                self.idle(15)
                b["after_30s"] = self.server_state("idle 30 s")
                b["diag"]["idle 30 s"] = self.diag_point(f"b{k} idle 30 s")
                self.idle(30)
                b["after_60s"] = self.server_state("idle 60 s")
                b["diag"]["idle 60 s"] = self.diag_point(f"b{k} idle 60 s full")
                if a.diag:          # the only collection of the run: after the last observation
                    b["diag"]["final-gc"] = self.diag_point("final-gc")
                    b["after_final_gc"] = self.server_state("after diagnostic gc")
            b["owned_extra_after_idle"] = self.owned_extra()
            if b["owned_extra_after_idle"]:
                self.abort = self.abort or f"burst {k}: owned processes left {b['owned_extra_after_idle']}"
                break

    # -- the campaign
    def run(self):
        a = self.a
        names = a.configs.split(",")
        if len(names) > MAX_SESSIONS_EVER or len(set(names)) != len(names):
            raise SystemExit("at most four distinct configurations")
        info = {"args": vars(a), "preflight": self.preflight(), "started": time.strftime("%Y-%m-%d %H:%M:%S"),
                "abort_cgroup_mib": self.abort_cg >> 20}
        max_sessions = a.max_sessions or (len(names) if a.mode == "concurrent" else 1)
        if max_sessions > MAX_SESSIONS_EVER:
            raise SystemExit("--max-sessions above four")
        if a.bursts and (a.mode != "concurrent" or not a.reference or a.bursts > 3 or a.probe_refusal):
            raise SystemExit("--bursts: concurrent mode, --reference, at most 3, no probe")
        cth = threading.Thread(target=self.contain, daemon=True)
        cth.start()
        self.start_web()
        self.start_server(max_sessions)
        samp = threading.Thread(target=self.sampler, args=(len(names),), daemon=True)
        samp.start()
        time.sleep(2)
        info["baseline"] = self.samples[-1] if self.samples else None
        script_of = {n: (a.variant_script if n == a.variant else CONFIGS[n]["script"]) for n in names}
        info["scripts"] = script_of
        probe = None
        trace = info["release_trace"] = []    # isolated mode: state after each session ends
        try:
            if a.bursts:
                self.run_bursts(names, script_of, info)
            elif a.mode == "isolated":
                for n in names:
                    p, th = self.start_client(n, CONFIGS[n], script_of[n])
                    p.wait(RUN_TIMEOUT_S)
                    th.join(10)
                    rel = self.wait_released()
                    time.sleep(1)
                    last = self.samples[-1] if self.samples else {}
                    trace.append({"after": n, "released": rel, "server_rss_kib": last.get("server_rss_kib"),
                                  "cg_current": last.get("cg_current"), "cg_anon": last.get("cg_anon"),
                                  "server_tree_procs": last.get("server_tree_procs")})
            else:
                started = [self.start_client(n, CONFIGS[n], script_of[n]) for n in names]
                if a.probe_refusal:
                    probe = self.refusal_probe(len(names))
                for p, th in started:
                    p.wait(RUN_TIMEOUT_S)
                    th.join(10)
            info["released"] = self.wait_released()
            time.sleep(2)
            info["after_release"] = self.samples[-1] if self.samples else None
            if a.diag_cycles:               # D8.7 stage D: one walk, no collection
                info["cycles_walk"] = self.diag_point("cycles", timeout=600)
            if a.diag and not a.bursts:     # let the server's idle-time diagnostic collection run first
                end = time.monotonic() + 30
                while time.monotonic() < end and not self.server_has(r"d85 diag .*after gc"):
                    time.sleep(0.5)
                time.sleep(2.5)
        except Aborted:
            info["released"] = self.wait_released()
            info["after_release"] = self.samples[-1] if self.samples else None
        finally:
            self.kill_clients()
            self.stop_server()
            self.stop_sampling.set()
            samp.join(5)
            if self.web:
                self.web.shutdown()
            self.stop_contain.set()
            cth.join(5)
            info["containment_cleanup"] = self.contain_cleanup()
            info["leftovers"] = self.leftovers() + info["containment_cleanup"]["owned_alive_after_stop"]
            info["containment"] = self.checker.summary()
            info["containment"]["session_bus"] = self.a.session_bus
        info["abort"] = self.abort
        info["gallery_files"] = self.gallery_info
        info["exit_codes"] = {n: p.returncode for n, p in self.clients.items()}
        info["refusal_probe"] = probe
        info["cgroup_peak"] = cg_int(self.cg, "memory.peak")
        info["cgroup_events"] = cg_events(self.cg)
        info["server_exit"] = self.server.returncode if self.server else None
        summary = summarize(self.out, info, self.client_lines, self.server_lines, self.samples, names)
        (self.out / "summary.json").write_text(json.dumps(summary, indent=1, sort_keys=True))
        print(report_run(summary))
        bad = (self.abort or info["leftovers"] or info["containment"]["violations"]
               or any(summary["clients"][n]["problems"] != 0 or summary["clients"][n]["exit"] != 0 for n in names))
        return 1 if bad else 0

    def refusal_probe(self, n):
        """When the n sessions are live (each has its Chromium), one more client must be refused
        before any Chromium is started for it."""
        end = time.monotonic() + 120
        while time.monotonic() < end and len(self.server_has(r"Chromium started in")) < n:
            time.sleep(0.2)
        if len(self.server_has(r"Chromium started in")) < n:
            return {"ok": False, "why": "the sessions did not all start"}
        ENDED = r"\] (closed: |connection lost|internal error)"
        accepted = [c for n_, c in self.clients.items()]
        if any(c.poll() is not None for c in accepted) or self.server_has(ENDED):
            return {"ok": False, "why": "a session ended before the probe; not launched"}
        before = proc_table()
        nb = len(subtree(before, self.server.pid))
        cfg = dict(CONFIGS["B"], viewport="500x300")
        p, th = self.start_client("probe", cfg, "short")
        p.wait(60)
        th.join(10)
        alive_after = [c.poll() is None for c in accepted]
        time.sleep(1.5)
        after = proc_table()
        out = "\n".join(l for _, l in self.client_lines["probe"])
        refused = self.server_has(r"refused: SERVER_BUSY")
        sid = int(re.search(r"\[(\d+)\]", refused[-1][1]).group(1)) if refused else None
        t_ref = refused[-1][0] if refused else None
        # every accepted session live at the refusal: Chromium started before it, none ended before it
        live_sids = sorted({int(re.search(r"\[(\d+)\]", l).group(1))
                            for t, l in self.server_has(r"Chromium started in") if t_ref is not None and t <= t_ref})
        ended_before = [l for t, l in self.server_has(ENDED) if t_ref is not None and t <= t_ref]
        started_for = self.server_has(r"Chromium started|d85 chromium", sid) if sid else []
        new = set(subtree(after, self.server.pid)) - set(subtree(before, self.server.pid))
        new_chrome = [(q, after[q][1]) for q in new if "chrom" in after[q][1] or "headless" in after[q][1]
                      or after[q][1] == "node"]
        genuine = len(live_sids) == n and not ended_before and all(alive_after)
        return {"ok": p.returncode == 2 and "too many sessions" in out and sid is not None and not started_for
                and genuine, "limit_exercised": genuine, "live_sessions_at_refusal": live_sids,
                "ended_before_refusal": ended_before, "clients_alive_after_probe": all(alive_after),
                "t_refused": t_ref, "exit": p.returncode, "client_said": [l for _, l in self.client_lines["probe"] if "refused" in l],
                "server_sid": sid, "chromium_for_refused": started_for, "tree_before": nb,
                "tree_after": len(subtree(after, self.server.pid)), "new_processes": sorted(new_chrome)}


# ------------------------------------------------------------------ parsing

# durations and memory figures only: everything else in a page line stays compared
TIMING = re.compile(r"'\w+_ms': \d+|\b\d+(\.\d+)? ms\b|Chromium \d+ MB, server \d+ MB resident")


def parse_client(lines):
    docs, cur_act, act_t = [], None, None
    out = {"docs": docs, "problems": None, "refused": None}
    for t, l in lines:
        if l.startswith("#"):
            continue
        if l and not l.startswith(" ") and not re.match(r"^\d+ bytes", l) \
                and not l.startswith(("protocol ", "server refused", "Traceback")):
            cur_act, act_t = l, t
            continue
        m = re.match(r"^  document (\d+): (\S+) (\d+)x(\d+) flags (\d+) cost (\d+)$", l)
        if m:
            docs.append({"action": cur_act, "t_action": act_t, "t_begin": t, "revision": int(m.group(1)),
                         "url": m.group(2), "size": f"{m.group(3)}x{m.group(4)}", "flags": int(m.group(5)),
                         "cost": int(m.group(6))})
            continue
        m = re.match(r"^  images: registered (.*); freed (.*); placeholders (.*)$", l)
        if m and docs:
            docs[-1].update(registered=m.group(1).split() if m.group(1) != "-" else [],
                            freed=m.group(2).split() if m.group(2) != "-" else [],
                            placeholders=m.group(3) if m.group(3) != "-" else "", t_end=t)
            continue
        m = re.match(r"^  images: before the document: registered (.*); freed (.*)$", l)
        if m:
            out.setdefault("between", []).append(l.strip())
            continue
        m = re.match(r"^(\d+) bytes, (\d+) frames, (\d+) problems$", l)
        if m:
            out["problems"] = int(m.group(3))
            out["bytes"], out["frames"] = int(m.group(1)), int(m.group(2))
        if "server refused" in l:
            out["refused"] = l
        if l.startswith("  ERROR"):
            out.setdefault("errors", []).append(l.strip())
    return out


def parse_server(lines):
    """Per session id: hello, documents (server side), records, strategy, page lines, life."""
    ses = {}
    for t, l in lines:
        m = re.match(r"^\S+ \[(\d+)\] (.*)$", l)
        if not m:
            continue
        sid, text = int(m.group(1)), m.group(2)
        s = ses.setdefault(sid, {"docs": [], "pages": [], "records": [], "strategy": [], "life": []})
        if text.startswith("protocol ") and "HELLO from" in text:
            s["hello"] = text
            s["viewport"] = re.search(r"viewport (\d+x\d+)", text).group(1)
        elif text.startswith("d85 records "):
            s["records"].append(json.loads(text[12:]))
        elif text.startswith("d85 strategy "):
            s["strategy"].append(json.loads(text[13:]))
        elif text.startswith("d85 chromium "):
            s["chromium"] = json.loads(text[13:])
        elif text.startswith("image "):
            pass                                   # the per-image lines: the records carry the same
        else:
            md = re.match(r"^document (\d+) (\S+): (\d+) objects, (\d+) bytes, (\{.*\}), (\d+) ms$", text)
            if md:
                st = ast.literal_eval(md.group(5))     # the server's own repr of literals
                s["docs"].append({"t": t, "revision": int(md.group(1)), "url": md.group(2),
                                  "objects": int(md.group(3)), "bytes": int(md.group(4)), "st": st,
                                  "ms": int(md.group(6))})
                continue
            mp = re.match(r"^(\S+): (.*), capture (\d+) ms (\{[^}]*\}), convert (\d+) ms; (.*)$", text)
            if text.split(": ", 1)[-1].startswith("outcome: "):
                s["pages"].append({"t": t, "url": text.split(": ", 1)[0], "capture_ms": None, "convert_ms": None,
                                   "chromium_mb": None, "server_mb": None, "semantic": TIMING.sub("#", text)})
                continue
            if mp:
                mm = re.search(r"Chromium (\d+) MB, server (\d+) MB resident", text)
                s["pages"].append({"t": t, "url": mp.group(1), "capture_ms": int(mp.group(3)),
                                   "convert_ms": int(mp.group(5)), "chromium_mb": int(mm.group(1)) if mm else None,
                                   "server_mb": int(mm.group(2)) if mm else None,
                                   "semantic": TIMING.sub("#", text)})
                continue
            if any(k in text for k in ("connection from", "Chromium started", "Chromium closed", "closed:",
                                       "connection lost", "refused:", "internal error", "captured again",
                                       "layout changed", "deadline", "timed out")):
                s["life"].append((t, text))
    return ses


def summarize(out, info, client_lines, server_lines, samples, names):
    ses = parse_server(server_lines)
    by_vp = {}
    for sid, s in ses.items():
        if "viewport" in s:
            by_vp.setdefault(s["viewport"], []).append(sid)
    clients, server = {}, {}
    for n in names:
        c = parse_client(client_lines.get(n, []))
        c["exit"] = info["exit_codes"].get(n)
        clients[n] = c
        sids = by_vp.get(CONFIGS[n]["viewport"], [])
        server[n] = dict(ses[sids[0]], sid=sids[0]) if len(sids) == 1 else {"error": f"sessions {sids}"}
    if info.get("refusal_probe") is not None:
        clients["probe"] = parse_client(client_lines.get("probe", []))
        clients["probe"]["exit"] = info["exit_codes"].get("probe")
    # resources
    peak = {"cg_current": max((s["cg_current"] or 0) for s in samples) if samples else None,
            "cg_anon": max((s.get("cg_anon", 0) for s in samples), default=None),
            "server_tree_rss_kib": max((s["server_tree_rss_kib"] for s in samples), default=None),
            "server_rss_kib": max((s["server_rss_kib"] for s in samples), default=None),
            "server_tree_procs": max((s["server_tree_procs"] for s in samples), default=None),
            "min_avail_kib": min((s["avail_kib"] for s in samples if s["avail_kib"]), default=None),
            "max_psi_some10": max((s["psi_some10"] or 0 for s in samples), default=None)}
    per_session = {}
    for n in names:
        sid = server[n].get("sid")
        vals = [s["sessions"][str(sid)] if str(sid) in s["sessions"] else s["sessions"].get(sid)
                for s in samples]
        vals = [v for v in vals if v]
        per_session[n] = {"peak_rss_kib": max((v["rss_kib"] + v["driver_rss_kib"] for v in vals), default=None),
                          "peak_procs": max((v["procs"] for v in vals), default=None)}
    # overlap: intervals from the first action to the last document end, per client
    iv = {}
    for n in names:
        d = clients[n]["docs"]
        if d:
            iv[n] = (d[0]["t_action"], max(x.get("t_end", x["t_begin"]) for x in d))
    busy = []
    for n in names:
        for d in clients[n]["docs"]:
            busy.append((d["t_action"], d.get("t_end", d["t_begin"]), n))
    overlap = 0.0
    if len(iv) > 1:
        pts = sorted({p for a, b, _ in busy for p in (a, b)})
        for x0, x1 in zip(pts, pts[1:]):
            mid = (x0 + x1) / 2
            if len({n for a, b, n in busy if a <= mid < b}) >= 2:
                overlap += x1 - x0
    all_busy = 0.0
    if len(iv) > 1:
        for x0, x1 in zip(pts, pts[1:]):
            mid = (x0 + x1) / 2
            if len({n for a, b, n in busy if a <= mid < b}) == len(iv):
                all_busy += x1 - x0
    all_live = round(max(0.0, min(e for _, e in iv.values()) - max(b for b, _ in iv.values())), 3) if iv else 0.0
    ends = {}
    for n in names:
        sid = server[n].get("sid")
        if n not in iv or sid is None:
            continue
        t_end = iv[n][1]
        at = [x for x in samples if x["t"] <= t_end]
        gone = [x for x in samples if x["t"] > t_end and str(sid) not in x["sessions"] and sid not in x["sessions"]]
        pick = lambda x: x and {"t": x["t"], "server_rss_kib": x["server_rss_kib"], "cg_current": x["cg_current"],
                                "server_tree_procs": x["server_tree_procs"]}
        ends[n] = {"t_last_doc": t_end, "before": pick(at[-1] if at else None), "chromium_gone": pick(gone[0] if gone else None)}
    after_end = {}
    for n in names:
        others_end = [iv[m][1] for m in iv if m != n]
        if others_end and n in iv:
            first_end = min(others_end)
            after_end[n] = sum(1 for d in clients[n]["docs"] if d["t_action"] > first_end)
    return {"info": info, "clients": clients, "server": server, "peak": peak, "per_session": per_session,
            "intervals": iv, "overlap_s": round(overlap, 3), "all_busy_s": round(all_busy, 3), "all_live_s": all_live,
            "session_ends": ends, "docs_after_another_ended": after_end}


def report_run(s):
    i = s["info"]
    lines = [("DIAGNOSTIC RUN (not an authoritative resource measurement)\n" if i["args"].get("diag") else "")
             + f"run {i['args']['mode']} {i['args']['configs']}: abort {i['abort']}, leftovers {i['leftovers']}, "
             f"released {i.get('released')}, server exit {i['server_exit']}"]
    for n, c in s["clients"].items():
        lines.append(f"  {n}: exit {c.get('exit')}, {len(c['docs'])} documents, problems {c['problems']}"
                     + (f", refused: {c['refused']}" if c.get("refused") else ""))
    p = s["peak"]
    lines.append(f"  peak cgroup {(p['cg_current'] or 0) >> 20} MiB, anon {(p.get('cg_anon') or 0) >> 20} MiB "
                 f"(memory.peak {(i['cgroup_peak'] or 0) >> 20} MiB), "
                 f"server tree RSS {(p['server_tree_rss_kib'] or 0) >> 10} MiB in {p['server_tree_procs']} processes, "
                 f"server process {(p['server_rss_kib'] or 0) >> 10} MiB; host min available "
                 f"{(p['min_avail_kib'] or 0) >> 10} MiB, max PSI some10 {p['max_psi_some10']}")
    for n, v in s["per_session"].items():
        lines.append(f"  session {n}: peak Chromium+driver RSS {(v['peak_rss_kib'] or 0) >> 10} MiB, "
                     f"{v['peak_procs']} Chromium processes")
    lines.append(f"  overlap {s['overlap_s']} s (all {len(s['intervals'])} busy at once {s.get('all_busy_s')} s, all live "
                 f"{s.get('all_live_s')} s); documents after another session ended {s['docs_after_another_ended']}")
    for n, e in (s.get("session_ends") or {}).items():
        b, g = e["before"] or {}, e["chromium_gone"] or {}
        lines.append(f"  {n} ends at {e['t_last_doc']} s: server RSS {(b.get('server_rss_kib') or 0) >> 10} MiB, cgroup "
                     f"{(b.get('cg_current') or 0) >> 20} MiB; Chromium gone at {g.get('t')} s: server RSS "
                     f"{(g.get('server_rss_kib') or 0) >> 10} MiB, cgroup {(g.get('cg_current') or 0) >> 20} MiB, "
                     f"{g.get('server_tree_procs')} processes")
    if i.get("refusal_probe"):
        lines.append(f"  refusal probe: {i['refusal_probe']}")
    c = i.get("containment")
    if c:
        lines.append(f"  containment (session bus {c.get('session_bus')}): {len(c['violations'])} violations, "
                     f"{c['owned_seen']} owned processes seen {c['owned_by_comm']}, {c['scans']} scans, "
                     f"max gap {c['max_scan_gap_s']} s, first observed outside {c['first_observed_outside']}, "
                     f"never observed {c['never_observed_cgroup']}; after stop {i.get('containment_cleanup')}")
        for v in c["violations"][:5]:
            lines.append(f"    violation: pid {v['pid']} ({v['comm']}) at {v['t']} s in {v['cgroup']}")
    if i.get("after_release"):
        ar, bl = i["after_release"], i.get("baseline") or {}
        lines.append(f"  after release: cgroup {(ar['cg_current'] or 0) >> 20} MiB, anon {ar.get('cg_anon', 0) >> 20} MiB, "
                     f"file {ar.get('cg_file', 0) >> 20} MiB (baseline {(bl.get('cg_current') or 0) >> 20} MiB, anon "
                     f"{bl.get('cg_anon', 0) >> 20}, file {bl.get('cg_file', 0) >> 20}); server tree "
                     f"{ar['server_tree_procs']} processes, server RSS {ar['server_rss_kib'] >> 10} MiB "
                     f"(baseline {bl.get('server_rss_kib', 0) >> 10} MiB); harness and page server RSS "
                     f"{ar.get('harness_rss_kib', 0) >> 10} MiB (baseline {bl.get('harness_rss_kib', 0) >> 10} MiB)")
    for b in i.get("bursts") or []:
        M = lambda st, key="server_rss_kib": ((st or {}).get(key) or 0) >> 10
        sm = lambda st: {k: v >> 10 for k, v in ((st or {}).get("smaps_kib") or {}).items()
                         if k in ("Rss", "Private_Dirty", "Private_Clean", "Shared_Clean", "Anonymous")}
        eq = {n: f"{e['differ']}/{e['fields']}" for n, e in b["equivalence"].items()}
        lines.append(f"  burst {b['burst']}: sessions {b['sessions']}, clients {b['clients']}, all busy {b['all_busy_s']} s, "
                     f"equivalence {eq}, max doc ms {b['max_doc_ms']}")
        lines.append(f"    server RSS before {M(b['before'])} MiB {sm(b['before'])}; burst cgroup peak "
                     f"{(b.get('cgroup_peak_burst') or 0) >> 20} MiB (sampled {(b['sampled_cg_peak'] or 0) >> 20}); "
                     f"server peak {(b['server_peak_kib'] or 0) >> 10} MiB")
        for key in ("after_release", "after_15s", "after_30s", "after_60s", "after_final_gc"):
            if b.get(key):
                lines.append(f"    {key}: server RSS {M(b[key])} MiB {sm(b[key])}; cgroup {(b[key]['cg_current'] or 0) >> 20} "
                             f"MiB, harness {M(b[key], 'harness_rss_kib')} MiB, tree {b[key]['server_tree_procs']}")
        lines.append(f"    released {b['released']}, owned processes left after idle {b.get('owned_extra_after_idle')}")
    for r in i.get("release_trace") or []:
        lines.append(f"  after {r['after']}: released {r['released']}, server RSS {(r['server_rss_kib'] or 0) >> 10} MiB, "
                     f"cgroup {(r['cg_current'] or 0) >> 20} MiB, anon {(r['cg_anon'] or 0) >> 20} MiB, "
                     f"{r['server_tree_procs']} processes")
    return "\n".join(lines)


# ------------------------------------------------------------------ comparison

STAT_COUNTS = ("classified", "class_hits", "photos", "ssim_runs", "ssim_hits", "reduced", "protected")


def semantic(summary, n):
    """The comparable view of configuration n: lists of (where, value)."""
    c, s = summary["clients"][n], summary["server"][n]
    out = [("hello", re.sub(r"^protocol \S+; ", "", s.get("hello", "")))]
    for k, d in enumerate(c["docs"]):
        for f in ("action", "url", "revision", "size", "flags", "cost", "registered", "freed", "placeholders"):
            out.append((f"client doc {k} {f}", d.get(f)))
    out.append(("client problems", c["problems"]))
    out.append(("client exit", c["exit"]))
    for k, d in enumerate(s.get("docs", [])):
        for f in ("revision", "url", "objects", "bytes"):
            out.append((f"server doc {k} {f}", d[f]))
        for f, v in sorted(d["st"].items()):
            out.append((f"server doc {k} st.{f}", v))
    for k, recs in enumerate(s.get("records", [])):
        out.append((f"records doc {k} count", len(recs)))
        for j, r in enumerate(recs):
            for f, v in sorted(r.items()):
                if f != "encode_ms":
                    out.append((f"records doc {k} image {j} {f}", v))
    for k, st in enumerate(s.get("strategy", [])):
        for f in sorted(set(st) | set(STAT_COUNTS)):
            if not f.endswith("_ms"):           # every counter; durations are reported by timing()
                out.append((f"strategy doc {k} {f}", st.get(f)))
    for k, p in enumerate(s.get("pages", [])):
        out.append((f"page {k}", p["semantic"]))
    return out


def timing(summary, n):
    s = summary["server"][n]
    st = s.get("strategy", [])
    last = st[-1] if st else {}
    return {"doc_ms": [d["ms"] for d in s.get("docs", [])],
            "convert_ms": [p["convert_ms"] for p in s.get("pages", []) if p["convert_ms"] is not None],
            "capture_ms": [p["capture_ms"] for p in s.get("pages", []) if p["capture_ms"] is not None],
            # a reused image repeats its cached record in later documents: count each image id once
            "encode_ms_total": round(sum({r["image_id"]: r.get("encode_ms") or 0
                                          for recs in s.get("records", []) for r in recs}.values()), 1),
            "classify_ms": round(last.get("classify_ms", 0), 1), "ssim_ms": round(last.get("ssim_ms", 0), 1),
            "reduce_ms": round(last.get("reduce_ms", 0), 1),
            "chromium_mb": [p["chromium_mb"] for p in s.get("pages", []) if p["chromium_mb"] is not None],
            "peak_rss_kib": summary["per_session"].get(n, {}).get("peak_rss_kib")}


def diff(ref, oth, n_ref, n_oth=None):
    a, b = semantic(ref, n_ref), semantic(oth, n_oth or n_ref)
    out = []
    da, db = dict(a), dict(b)
    for k, v in a:
        if k not in db:
            out.append((k, v, "<missing>"))
        elif db[k] != v:
            out.append((k, v, db[k]))
    for k, v in b:
        if k not in da:
            out.append((k, "<missing>", v))
    return out, len(a)


def cmd_compare(a):
    ref = json.loads((Path(a.reference) / "summary.json").read_text())
    oth = json.loads((Path(a.other) / "summary.json").read_text())
    pairs = [(n, n) for n in ref["clients"] if n in oth["clients"] and n != "probe"]
    if a.pair:
        pairs = [tuple(a.pair.split(":"))]
    bad = 0
    for x, y in pairs:
        d, n = diff(ref, oth, x, y)
        print(f"{x} vs {y}: {n} fields compared, {len(d)} differ")
        for k, v, w in d[:a.show]:
            print(f"   {k}: {str(v)[:120]} | {str(w)[:120]}")
        bad += bool(d)
        print(f"   timing ref {timing(ref, x)}")
        print(f"   timing oth {timing(oth, y)}")
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("run")
    r.add_argument("--mode", choices=("isolated", "concurrent"), required=True)
    r.add_argument("--configs", required=True)
    r.add_argument("--out", required=True)
    r.add_argument("--max-sessions", type=int, default=0)
    r.add_argument("--probe-refusal", action="store_true")
    r.add_argument("--variant", help="this configuration runs the variant script (negative control)")
    r.add_argument("--variant-script", default="variant")
    r.add_argument("--allow-unbounded", action="store_true")
    r.add_argument("--session-bus", choices=("remove", "keep"), default="remove",
                   help="server environment: remove DBUS_SESSION_BUS_ADDRESS (default) or keep it "
                        "(negative control: the browser then moves itself to its own systemd scope)")
    r.add_argument("--bursts", type=int, default=0,
                   help="repeat the concurrent set this many times (at most 3) in one server, 15 s idle between")
    r.add_argument("--reference", help="isolated reference run for the per-burst equivalence check")
    r.add_argument("--gallery-files", action="store_true",
                   help="serve the gallery from files generated once before the run (hash-checked)")
    r.add_argument("--diag-cycles", action="store_true",
                   help="D8.7 stage D diagnostic: after the sessions end, one walk of the session-object "
                        "reference cycles in the server, without collecting (isolated or concurrent mode, "
                        "no bursts, not with --diag); not an authoritative measurement")
    r.add_argument("--diag", action="store_true",
                   help="DIAGNOSTIC run: the server logs heap and session-object figures (obs_browse.py)")
    r.add_argument("--stop-cgroup-mib", type=int, default=0,
                   help="stage stop: abort when the cgroup exceeds this (only below the 1.75 GiB limit)")
    c = sub.add_parser("compare")
    c.add_argument("reference")
    c.add_argument("other")
    c.add_argument("--pair", help="REF_CFG:OTHER_CFG (default: each configuration with itself)")
    c.add_argument("--show", type=int, default=12)
    a = ap.parse_args()

    def on_term(*_):
        raise KeyboardInterrupt("SIGTERM")    # the run's finally stops what it started
    signal.signal(signal.SIGTERM, on_term)
    if a.cmd == "run":
        if a.diag_cycles and (a.diag or a.bursts):
            raise SystemExit("--diag-cycles is a run of its own: not with --diag or --bursts")
        return Run(a).run()
    return cmd_compare(a)


if __name__ == "__main__":
    sys.exit(main())
