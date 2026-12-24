"""Bounded host campaign on real sites through the Splitweb protocol and the client's portable
core (tests/net_ia.c in its standard-input mode), not direct browser automation (D-200; the G10
A1 findings). One browsing server on loopback, one client at a time, sites one after another.

  make -j1 netia            # builds build/<profile>/net_ia
  systemd-run --user --scope -q -p MemoryMax=2G -p MemorySwapMax=0 \
      ../.venv/bin/python -I tests/realsite.py [--out DIR] [--port N] [g1 google ddg]

Run from client-win32/. It refuses to start outside a 2 GiB scope without swap, or with less
than 6 GiB of host memory available. A containment scan (every 0.1 s, server/tests/containment.py)
and a sampler (every 2 s) stop the server at once on a containment violation, a scope above
1792 MiB, host memory available below 4 GiB, memory pressure (PSI some avg10) above 20 %, or
more than 41 processes. Regions are chosen from each received document (kind, address pattern,
label, position), never by fixed coordinates or article addresses. Nothing is retried and
nothing evades a site's own checks: a site's error or refusal page is recorded as such
("site" in the digest), separately from Splitweb's own outcomes. Typed text is a fixed search
phrase; no account, no credentials.

Output in DIR (default build/realsite, not tracked): server.log, one transcript per site,
events.json (every step's outcome and latency, document statistics), digest.txt (the server's
documents with their placeholders, interactions with STALE reasons and hit-test notes, BACK
and FORWARD, recaptures, site error pages) and summary.json (aborts, violations, peak memory).
Real sites change: the result is evidence for a review, never a pass/fail gate."""
import argparse
import json
import os
import re
import signal
import subprocess
import sys
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "server" / "tests"))
import containment                              # noqa: E402
from d85run import meminfo_kib, psi_some10, proc_table, subtree, cg_int, cg_read, cg_events  # noqa: E402

PORT = 8095
BROWSER = "shell"                               # browse.py --browser (D-206)
VIEWPORT = "1004x634"                           # a client maximized at 1024x768
NET_IA = ROOT / "client-win32" / "build" / "turbo-mmx" / "net_ia"
OUT = ROOT / "client-win32" / "build" / "realsite"
PY = sys.executable
ABORT_CG, AVAIL_START_KIB, AVAIL_RUN_KIB, PSI_START, PSI_RUN, MAX_TREE = 1792 << 20, 6 << 20, 4 << 20, 5.0, 20.0, 41
ARTICLES = 5
QUERY = "retro computing"
SITE_PAGE = re.compile(r"/static-pages/home-error/|://[^/]*google\.[a-z.]+/sorry/|/captcha", re.I)


def own_scope():
    with open("/proc/self/cgroup") as f:
        return Path("/sys/fs/cgroup") / f.read().strip().split("::", 1)[1].lstrip("/")


class Server:
    def __init__(self):
        self.t0 = time.monotonic()
        self.clock = lambda: round(time.monotonic() - self.t0, 3)
        self.cg = own_scope()
        self.abort = None
        self.stop = threading.Event()
        self.checker = containment.Checker(os.getpid(), containment.own_cgroup())
        self.peak_cg = 0

    def start(self):
        env = dict(os.environ)
        for k in ("DBUS_SESSION_BUS_ADDRESS", "D85_DIAG", "D85_DIAG_CTL"):
            env.pop(k, None)
        self.p = subprocess.Popen([PY, str(ROOT / "server" / "browse.py"), "--plaintext", "--port", str(PORT),
                                   "--browser", BROWSER],
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1,
                                  cwd=str(ROOT), env=env)
        ready = threading.Event()

        def read():
            with open(OUT / "server.log", "w") as f:
                for line in self.p.stdout:
                    f.write(f"{self.clock():9.3f} {line}")
                    f.flush()
                    if "listening on" in line:
                        ready.set()
            ready.set()
        threading.Thread(target=read, daemon=True).start()
        if not ready.wait(120) or self.p.poll() is not None:
            raise SystemExit("server did not start")
        for fn in (self.contain, self.sample):
            threading.Thread(target=fn, daemon=True).start()

    def set_abort(self, why):
        if not self.abort:
            self.abort = why
            print("ABORT:", why, flush=True)
            self.halt()

    def halt(self):
        if self.p.poll() is None:
            self.p.send_signal(signal.SIGINT)
            try:
                self.p.wait(20)
            except subprocess.TimeoutExpired:
                self.p.kill()
                self.p.wait(10)

    def contain(self):
        while not self.stop.is_set():
            for v in self.checker.scan(self.clock()):
                self.set_abort(f"containment: pid {v['pid']} ({v['comm']})")
            time.sleep(0.1)

    def sample(self):
        with open(OUT / "samples.jsonl", "w") as f:
            while not self.stop.is_set():
                tab = proc_table()
                srv = self.p.pid if self.p.poll() is None else None
                tree = subtree(tab, srv) if srv else []
                cur = cg_int(self.cg, "memory.current") or 0
                self.peak_cg = max(self.peak_cg, cur)
                s = {"t": self.clock(), "cg": cur, "tree": len(tree), "avail_kib": meminfo_kib(), "psi": psi_some10()}
                f.write(json.dumps(s) + "\n")
                f.flush()
                if cur > ABORT_CG:
                    self.set_abort(f"scope {cur >> 20} MiB")
                elif (s["avail_kib"] or AVAIL_RUN_KIB) < AVAIL_RUN_KIB:
                    self.set_abort("host available below 4 GiB")
                elif (s["psi"] or 0) > PSI_RUN:
                    self.set_abort("memory pressure")
                elif len(tree) > MAX_TREE:
                    self.set_abort("process tree")
                elif srv is None and not self.stop.is_set():
                    self.set_abort("server exited")
                time.sleep(2.0)


class Client:
    """net_ia in interactive mode: one step per line, each answered up to '@done MS'."""

    def __init__(self, name, record):
        env = dict(os.environ, NET_IA_VIEWPORT=VIEWPORT)
        self.p = subprocess.Popen([str(NET_IA), str(PORT), "-"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, text=True, bufsize=1, env=env)
        self.f = open(OUT / f"{name}.txt", "w")
        self.record = record
        self.lines = []
        self.head = self._until_ready()

    def _until_ready(self):
        # HELLO exchange output precedes the first step; read it lazily with the first step
        return []

    def step(self, s, timeout=150):
        t = time.monotonic()
        self.p.stdin.write(s + "\n")
        self.p.stdin.flush()
        out = []
        while True:
            line = self.p.stdout.readline()
            if not line:
                out.append("(client ended)")
                break
            line = line.rstrip("\n")
            out.append(line)
            if line.startswith("@done"):
                break
            if time.monotonic() - t > timeout:
                out.append("(driver timeout)")
                break
        shown = s if not s.startswith("confirm:") else "confirm"
        self.f.write(f"## {shown}\n" + "\n".join(out) + "\n")
        self.f.flush()
        self.lines += out
        return out

    def close(self):
        try:
            self.p.stdin.close()
            self.p.wait(20)
        except Exception:
            self.p.kill()
        self.f.close()


def parse_list(out):
    regs = []
    for l in out:
        m = re.match(r"\s+(\w+)#(\d+) target (\d+) at (-?\d+),(-?\d+) (\d+)x(\d+) flags 0x(\w+) action (\d+)"
                     r"(?: layer (\d+))?(?: href \"(.*)\"| label \"(.*)\")?$", l)
        if m:
            regs.append({"kind": m.group(1), "n": int(m.group(2)), "target": int(m.group(3)), "x": int(m.group(4)),
                         "y": int(m.group(5)), "w": int(m.group(6)), "h": int(m.group(7)),
                         "flags": int(m.group(8), 16), "action": int(m.group(9)), "layer": int(m.group(10) or 0),
                         "href": m.group(11), "label": (m.group(12) or "").strip()})
    return regs


def outcome(out):
    for l in out:
        m = re.match(r"\s+result (\w+)( NOT_SUBMITTED)? after (\d+) ms", l)
        if m:
            return m.group(1) + (m.group(2) or ""), int(m.group(3))
    for l in out:
        if "clickn: target" in l or "click not sent" in l or "FAIL" in l:
            return "NOT_SENT: " + l.strip()[:80], 0
    return "NONE", 0


def stats(out):
    for l in out:
        m = re.search(r"stats: docs (\d+) revision (\d+) height (\d+) records (\d+) images (\d+) regions (\d+) "
                      r"placeholders TOO_LARGE (\d+) CACHE_FULL (\d+) UNAVAILABLE (\d+) DECODING_FAILED (\d+)", l)
        if m:
            k = ("docs", "rev", "height", "records", "images", "regions", "too_large", "cache_full", "unavailable",
                 "decoding_failed")
            return dict(zip(k, map(int, m.groups())))
    return {}


def ev(rec, site, action, out=None, **kw):
    e = {"site": site, "action": action, **kw}
    if out is not None:
        o, ms = outcome(out)
        if o != "NONE":
            e["outcome"], e["ms"] = o, ms
        e["step_ms"] = next((int(l.split()[1]) for l in out if l.startswith("@done")), None)
        e["protocol_fail"] = [l.strip() for l in out if "FAIL" in l and "expected" not in l][:3]
    rec.append(e)
    print(json.dumps(e)[:300], flush=True)
    return e


def snap(c, rec, site, label):
    s = stats(c.step("stats"))
    ev(rec, site, "stats " + label, **s)
    return s


# ------------------------------------------------------------------ scenarios

COOKIE = re.compile(r"aceit|concord|entendi|prosseguir|accept|agree|ok\b|fechar|continuar", re.I)


def g1(c, rec):
    """Cookie notice, five article links (the first ones, then deeper ones), a link deep in each
    of the first three articles (scrolled, as in A1-11), BACK after each, then FORWARD and BACK."""
    site = "g1"
    out = c.step("go:https://g1.globo.com/")
    ev(rec, site, "load home", out)
    snap(c, rec, site, "home")
    c.step("wait:3000")
    snap(c, rec, site, "home after late recapture window")
    btns = parse_list(c.step("list:button"))
    ck = [b for b in btns if COOKIE.search(b["label"] or "")]
    if ck:
        out = c.step(f"clickn:button#{ck[0]['n']}")
        ev(rec, site, f"cookie button '{ck[0]['label'][:30]}'", out)
        snap(c, rec, site, "after cookie")
    else:
        ev(rec, site, "cookie button not found", labels=[b["label"][:30] for b in btns[:12]])
    visited = set()
    for i in range(ARTICLES):
        links = parse_list(c.step("list:link"))
        cand = [l for l in links if l["href"] and re.match(r"https?://g1\.globo\.com/.+/noticia/.+\.ghtml", l["href"])
                and l["href"] not in visited and l["w"] > 20 and l["h"] > 8]
        cand.sort(key=lambda l: l["y"])
        if not cand:
            ev(rec, site, "no unvisited article link", links=len(links))
            break
        a = cand[min(i, len(cand) - 1)] if i < 2 else cand[(i * 3) % len(cand)]   # top ones, then deeper ones
        visited.add(a["href"])
        out = c.step(f"clickn:link#{a['n']}")
        ev(rec, site, f"article {i + 1} link at y {a['y']}", out, href=a["href"][:90])
        art = snap(c, rec, site, f"article {i + 1}")
        c.step("wait:3000")
        snap(c, rec, site, f"article {i + 1} after late recapture window")
        deep = [l for l in parse_list(c.step("list:link")) if l["y"] > max(3000, art.get("height", 0) * 0.6)
                and l["href"] and l["w"] > 20]
        if deep and i < 3:
            d = deep[len(deep) // 2]
            out = c.step(f"clickn:link#{d['n']}")
            e = ev(rec, site, f"article {i + 1} deep link at y {d['y']}", out, href=(d["href"] or "")[:90])
            if e.get("outcome") == "NAVIGATED":
                snap(c, rec, site, f"article {i + 1} deep target")
                out = c.step("back")
                ev(rec, site, f"back from deep target {i + 1}", out)
        out = c.step("back")
        ev(rec, site, f"back to home after article {i + 1}", out)
        snap(c, rec, site, f"home after back {i + 1}")
    out = c.step("forward")
    ev(rec, site, "forward", out)
    snap(c, rec, site, "after forward")
    out = c.step("back")
    ev(rec, site, "back", out)
    snap(c, rec, site, "after back")


def search(c, rec, site, url, button_re):
    """The search box with Enter (SUBMIT; a multi-line box too, D-200), then, after a new load,
    the text without Enter and the buttons nearest to the box, re-listed after each click."""
    out = c.step(f"go:{url}")
    ev(rec, site, "load", out)
    snap(c, rec, site, "home")
    texts = parse_list(c.step("list:text"))
    ev(rec, site, "text regions", regions=[(t["n"], t["flags"], t["x"], t["y"], t["w"], t["h"]) for t in texts[:6]])
    if not texts:
        return
    c.step("open:1")
    out = c.step(f"confirm:{QUERY}!=ok")
    out += c.step("result?")
    ev(rec, site, "text with Enter (SUBMIT)", out, multiline=bool(texts[0]["flags"] & 1))
    snap(c, rec, site, "after Enter")
    out = c.step(f"go:{url}")
    ev(rec, site, "load again", out)
    texts = parse_list(c.step("list:text"))
    if not texts:
        return
    t = texts[0]
    c.step("open:1")
    out = c.step(f"confirm:{QUERY}=ok")
    out += c.step("result?")
    ev(rec, site, "text sent (no Enter)", out)
    tried = set()
    for k in range(3):
        btns = parse_list(c.step("list:button"))
        labelled = [b for b in btns if button_re.search(b["label"] or "")]
        near = labelled + sorted((b for b in btns if b not in labelled), key=lambda b: abs(
            (b["y"] + b["h"] / 2) - (t["y"] + t["h"] / 2)) + abs(b["x"] - (t["x"] + t["w"])))
        near = [b for b in near if (b["x"], b["y"], b["w"], b["h"]) not in tried]
        if k == 0:
            ev(rec, site, "buttons (labelled first, then by distance to the box)",
               buttons=[(b["n"], b["x"], b["y"], b["w"], b["h"], b["label"][:20]) for b in near[:6]])
        if not near:
            break
        b = near[0]
        tried.add((b["x"], b["y"], b["w"], b["h"]))
        out = c.step(f"clickn:button#{b['n']}")
        ev(rec, site, f"button at {b['x']},{b['y']} {b['w']}x{b['h']} '{b['label'][:20]}'", out)
        snap(c, rec, site, f"after button {k + 1}")
        if outcome(out)[0] == "NAVIGATED":
            break


def google(c, rec):
    search(c, rec, "google", "https://www.google.com/", re.compile(r"pesquisa google|google search", re.I))


def ddg(c, rec):
    search(c, rec, "ddg", "https://duckduckgo.com/", re.compile(r"^search$|pesquisar|buscar", re.I))


SCEN = {"g1": g1, "google": google, "ddg": ddg}


# ------------------------------------------------------------------ digest of the server log

DIGEST = re.compile(r"\] (document \d+ |interaction \d+: (CLICK|INPUT_TEXT|stale|hit test|refused|scrolled|result|"
                    r"Enter|entered|the page navigated)|BACK|FORWARD|RELOAD|late recapture|captured again|"
                    r"layout changed|.*: outcome: )")


def digest(log_lines):
    """The lines of the server log that matter for the A1 findings, documents shortened to
    their address, placeholders and SAME_PAGE; the server log has no typed text, field value,
    query or fragment (10.12 step 8)."""
    out, site = [], []
    for ln in log_lines:
        if not DIGEST.search(ln):
            continue
        m = re.search(r"\] document (\d+) (\S+?):? (\d+) objects, .*?(same page, (?:refresh, )?)?\{.*?'placeholders': (\{[^}]*\})", ln)
        if m:
            ln = f"{ln.split(']')[0]}] document {m.group(1)} {m.group(2)} {m.group(3)} objects {m.group(4) or ''}placeholders {m.group(5)}"
            if SITE_PAGE.search(m.group(2)):
                site.append(f"document {m.group(1)} {m.group(2)}")
        out.append(ln.rstrip()[:400])
    return out, site


def run(names):
    OUT.mkdir(parents=True, exist_ok=True)
    cg = own_scope()
    if not cg_int(cg, "memory.max") or cg_int(cg, "memory.max") > (2 << 30) or cg_read(cg, "memory.swap.max") != "0":
        raise SystemExit("not in a 2 GiB scope without swap")
    if (meminfo_kib() or 0) < AVAIL_START_KIB or (psi_some10() or 0) > PSI_START:
        raise SystemExit("host memory: not started")
    srv = Server()
    srv.start()
    rec = []
    try:
        for n in names:
            if srv.abort:
                break
            c = Client(n, rec)
            try:
                SCEN[n](c, rec)
            except Exception as e:  # driver problem: recorded, the next site goes on
                ev(rec, n, "driver exception", error=repr(e)[:200])
            finally:
                c.close()
            time.sleep(2)
    finally:
        srv.stop.set()
        srv.halt()
        time.sleep(2)
        srv.checker.scan(srv.clock())
        left = [i for i in srv.checker.alive() if i != srv.checker.root]
        lines, site = digest(open(OUT / "server.log").read().splitlines())
        (OUT / "digest.txt").write_text("\n".join(lines) + "\n")
        fails = [e for e in rec if e.get("protocol_fail") or e.get("outcome") == "FAILED"
                 or str(e.get("outcome", "")).startswith("NOT_SENT") or e["action"] == "driver exception"]
        summ = {"abort": srv.abort, "violations": srv.checker.summary()["violations"], "left": len(left),
                "terminated": srv.checker.terminate(left) if left else {}, "peak_scope_mib": srv.peak_cg >> 20,
                "cgroup_peak_mib": (cg_int(cg, "memory.peak") or 0) >> 20, "events": cg_events(cg),
                "site_pages": site, "splitweb_or_driver_problems": len(fails),
                "outcomes": {o: sum(1 for e in rec if e.get("outcome") == o)
                             for o in sorted({e["outcome"] for e in rec if "outcome" in e})}}
        (OUT / "events.json").write_text(json.dumps(rec, indent=1))
        (OUT / "summary.json").write_text(json.dumps(summ, indent=1))
        print(json.dumps(summ), flush=True)


def main():
    global OUT, PORT, NET_IA, BROWSER
    import ownhome
    ownhome.enter()
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("sites", nargs="*", default=list(SCEN), help="g1, google, ddg (default: all, in this order)")
    ap.add_argument("--out", type=Path, default=OUT)
    ap.add_argument("--port", type=int, default=PORT)
    ap.add_argument("--net-ia", type=Path, default=NET_IA)
    ap.add_argument("--browser", choices=("shell", "headed"), default=BROWSER,
                    help="the server's browser backend (default shell)")
    a = ap.parse_args()
    bad = [s for s in a.sites if s not in SCEN]
    if bad:
        ap.error(f"unknown site {bad[0]} (choose from {', '.join(SCEN)})")
    OUT, PORT, NET_IA, BROWSER = a.out.resolve(), a.port, a.net_ia.resolve(), a.browser
    if not NET_IA.exists():
        raise SystemExit(f"{NET_IA.name} not built: make -j1 netia")
    run(a.sites)


if __name__ == "__main__":
    main()
