"""Host replay of the network scripts (C2g g4): what the Win32 client would ask the server.

Usage: python3 replay_net.py NETDIR HELLO_DUMP [--port P] [--keep DIR] [--only NAME,...]

NETDIR holds the files of gen_net.py. HELLO_DUMP is tests/hello_dump (it writes the
client's HELLO for each memory profile and display, and the [images] overrides of the NI
INI files, and describes their limits). The script starts tools/synthetic/server.py on
127.0.0.1:P (default 8096), in plaintext and with --ping-interval 2, and stops it at the end.

Two checks:
1. Every line of every script starts with a command the client's script interpreter
   knows (the names test.c compares the command word with).
2. The scripts that talk to the synthetic server are turned into actions of
   tools/synthetic/check.py and run against it, once per client profile, with the limits,
   pixel format and features of that profile's HELLO. check.py decodes the server's stream
   with refclient 0.4 and checks it, including the image rules of PROTOCOL.md 9.4, 9.10
   and 10.5. A replay passes when check.py reports no problem other than the expected ones
   (the corrupt test image's DEFLATE failure; a document cut by test.invalid/drop), each
   accepted only in a session that requested that page; no session ends early (the server
   closing it, except for test.invalid/drop, or a 30 s silence); and the server logs no
   session end other than the client closing or the drop page (no protocol error it
   detected, no lost connection, no internal error).

The translation keeps what reaches the server: addresses typed or followed, Back, Forward,
Reload, Stop, resizes, clicks (window coordinates plus the scroll position the script set),
downloads and their answers, waits, disconnections (each starts a new session). A download
the script leaves running (no wait after it) and later cancels from the download window
(dlwin press while it runs, or dlwin close yes) is replayed in check.py's hold mode: credit
stops after HOLD bytes, as when the client's writes lag, so the download is still open when
the script's next documents are requested and when the cancel (DOWNLOAD_CANCEL, reason USER)
is sent; check.py then requires its DOWNLOAD_END. Without this the outcome depended on
whether the loopback transfer finished first. What the
client does by itself is approximated: after a document of test.invalid/corrupt, a client
that can hold a DEFLATE image reports DECODE_FAILED for it; after "imgfail N", the next
document's first N drawn images are reported with DECODE_NO_MEMORY. Assertions about the
client's window, log and files are not checked here: they need the client (on Windows).

Not replayed (client-only, or another server): NE, NX (no server), NB (a server at
--max-sessions 0), NK, NK2, N01 (several servers and endpoints), NR, NT, D1, D1T (the browsing
server, its test origin and the internet), NL (one 100 MB download; ND covers the paths).
"""
import argparse
import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CHECK = ROOT / "tools" / "synthetic" / "check.py"
SERVER = ROOT / "tools" / "synthetic" / "server.py"
FORMATS = {1: "pal8", 2: "rgb555", 3: "rgb565", 4: "rgb888"}

# script -> the profiles it is replayed with (hello_dump names without .BIN)
PLAN = {
    "NI": ["H8_8", "H16_8", "H16_16", "H32_16", "H64_8", "H32_16R", "H32_16D", "H32_16Z", "H32_16T"],
    "NQ": ["H64_8", "H16_16"],
    "NQ8": ["H64_8", "H16_16"],
    "N1": ["H64_8", "H16_16"],
    "NS": ["H64_8", "H32_16"],
    "NW": ["H64_8", "H16_8"],
    "NC": ["H64_8"],
    "ND": ["H64_8"],
    "NF": ["H64_8"],
    "NH": ["H64_8"],
    "NH2": ["H64_8"],
    "NP": ["H64_8"],
}
NOT_REPLAYED = {"NE", "NX", "NB", "NK", "NK2", "N01", "NR", "NT", "NL", "D1", "D1T"}
# problems a session may report only when it requested the page that causes them
EXPECTED = {"test.invalid/corrupt": re.compile(r"DEFLATE decoding fails"),
            "test.invalid/drop": re.compile(r"truncated frame|stream ends inside a document|"
                                            r"connection closed by the server")}
# how check.py reports that the session ended early (not counted in its problems)
ENDED = re.compile(r"^  (connection closed by the server|nothing received for 30 s)$")
# the server's session ends that a replay may cause (session.py logs every end)
SERVER_ENDS_OK = re.compile(r"closed: (connection closed by the client|test page: connection closed inside a document)$")
NAV = {"back", "forward", "reload"}
HOLD = 1000000


def commands(test_c):
    return set(re.findall(r'lstrcmpA\(cmd, "([a-z0-9]+)"\)', test_c.read_text(encoding="latin-1")))


def profiles(dump, out):
    out.mkdir(parents=True, exist_ok=True)
    text = subprocess.run([str(dump), str(out)], capture_output=True, text=True, check=True).stdout
    prof = {}
    for line in text.splitlines():
        name, *fields = line.split()
        prof[name[:-4]] = dict(f.split("=", 1) for f in fields)
    return prof


INI_PROFILE = {"NIR.INI": "H32_16R", "NID.INI": "H32_16D", "NIZ.INI": "H32_16Z", "NIT.INI": "H32_16T"}
INI_LIMIT = {"ImageBudgetKiB": "image_budget", "DecodeReserveKiB": "decode_reserve",
             "MaxEncodedKiB": "max_encoded", "MaxDecodedKiB": "max_decoded"}


def ini_matches(net, prof):
    """The [images] of each NI INI file against the HELLO hello_dump made for it: every limit
    at most the INI's value, and the codecs offered as the INI lists them."""
    bad = []
    for ini, pn in INI_PROFILE.items():
        keys = {}
        sec = None
        for line in (net / ini).read_text().splitlines():
            if line.startswith("["):
                sec = line.strip("[]")
            elif sec == "images" and "=" in line:
                k, v = line.split("=", 1)
                keys[k] = v
        p = prof[pn]
        for k, lim in INI_LIMIT.items():
            if k in keys and int(p[lim]) > int(keys[k]) * 1024:
                bad.append(f"{ini}: {lim} {p[lim]} above {k}={keys[k]}")
        if "Codecs" in keys:
            want = {f for n, f in (("deflate", 11), ("jpeg", 12)) if n in keys["Codecs"].lower()}
            got = {int(f) for f in p["features"].split(",")} & {11, 12}
            if want != got:
                bad.append(f"{ini}: codecs offered {sorted(got)}, the INI lists {sorted(want)}")
        if keys.get("ImageBudgetKiB") == "0" and p["image_budget"] != "0":
            bad.append(f"{ini}: image_budget {p['image_budget']} with ImageBudgetKiB=0")
    return bad


def options(p):
    feats = {int(f) for f in p["features"].split(",")}
    o = ["--format", FORMATS[int(p["format"])]]
    for k in ("max_message", "document_budget", "image_budget", "decode_reserve", "max_encoded",
              "max_decoded", "max_images"):
        o += ["--" + k.replace("_", "-"), p[k]]
    if 11 not in feats:
        o.append("--no-deflate")
    if 12 not in feats:
        o.append("--no-jpeg")
    return o, feats


def segments(lines, deflate_room):
    """The script as sessions of check.py actions: (viewport, [actions])."""
    segs, acts, vp, sy, failing, dl_open = [], [], "640x400", 0, 0, False
    live = False

    def flush():
        nonlocal acts, live, dl_open
        if dl_open:
            acts.append("dlend")
            dl_open = False
        if acts:
            segs.append((vp, acts))
        acts, live = [], False

    words = [l.split() for l in lines if l.strip()]
    dl_mode = None

    def user_cancel(w):
        return w[0] == "dlwin" and w[1:] in (["press"], ["close", "yes"])

    def cancelled_later(i):
        """Whether the script cancels the download started at line i before another starts."""
        for w in words[i + 1:]:
            if user_cancel(w):
                return True
            if w[0] in ("disconnect", "quit") or (w[0] in ("type", "go") and "download.invalid" in w[1]):
                return False
        return False

    for i, w in enumerate(words):
        cmd, args = w[0], w[1:]
        nxt = words[i + 1][0] if i + 1 < len(words) else ""
        waits = nxt == "wait"
        pre = "" if waits else "_"
        if cmd == "size" and len(args) == 2:
            if live:
                acts.append(f"{pre}resize:{args[0]}x{args[1]}")
            else:
                vp = f"{args[0]}x{args[1]}"
        elif cmd in ("type", "go"):
            url = args[0]
            if "download.invalid" in url:
                if dl_open:             # one download at a time in check.py: let it end first
                    acts.append("dlend")
                    dl_open = False
                mode = dl_mode or "accept"
                if not waits and mode == "accept" and cancelled_later(i):
                    mode = f"hold@{HOLD}"
                acts.append(f"{'' if waits else '_'}dl:{url},{mode}")
                dl_open = dl_open or not waits
                dl_mode = None
            else:
                acts.append(f"{pre}go:{url}")
                sy = 0
            live = True
            if "test.invalid/drop" in url:
                flush()
                continue
            if waits and "test.invalid/corrupt" in url and deflate_room:
                acts += ["wait:1", "report:12,drawn1"]
            if waits and failing and "download.invalid" not in url:
                acts += ["wait:1"] + [f"report:13,drawn{k}" for k in range(1, failing + 1)]
                failing = 0
        elif cmd in NAV:
            acts.append(f"{pre}{cmd}")
            live = True
            sy = 0
            if waits and failing:
                acts += ["wait:1"] + [f"report:13,drawn{k}" for k in range(1, failing + 1)]
                failing = 0
        elif user_cancel(w) and dl_open:
            acts.append("dlcancel")
            dl_open = False
        elif cmd == "stop":
            acts.append("stop")
        elif cmd == "click" and len(args) >= 2:
            acts.append(f"{pre}click:{args[0]},{int(args[1]) + sy}")
        elif cmd == "scroll":
            sy = int(args[0])
        elif cmd == "scrollby":
            sy += int(args[0])
        elif cmd == "sleep":
            if live and int(args[0]) >= 500:
                acts.append(f"wait:{int(args[0]) / 1000:g}")
        elif cmd == "dl":
            if args[0] == "save":
                dl_mode = "accept"
                if "cancelat" in args or "failat" in args:
                    dl_mode = "cancel@" + args[-1]
            elif args[0] == "decline":
                dl_mode = "reject"
            elif args[0] == "none":
                dl_mode = "ignore"
            elif args[0] == "dialog":
                dl_mode = "accept"
        elif cmd == "imgfail":
            failing = int(args[0])
        elif cmd in ("disconnect", "quit"):
            flush()
            sy = 0
    flush()
    return segs


def run_check(port, vp, opts, acts, log):
    try:
        r = subprocess.run([sys.executable, str(CHECK), "--port", str(port), "--viewport", vp] + opts + acts,
                           capture_output=True, text=True, timeout=300)
    except subprocess.TimeoutExpired as e:
        out = e.stdout.decode() if isinstance(e.stdout, bytes) else (e.stdout or "")
        log.write(out + "\n(timed out after 300 s)\n")
        return -1, [f"check.py timed out after 300 s; last line {out.strip().splitlines()[-1:]}"], {}, {}, 0
    log.write(r.stdout + r.stderr)
    m = re.search(r"(\d+) bytes, (\d+) frames, (\d+) problems", r.stdout)
    probs = [l.strip() for l in r.stdout.splitlines() if l.startswith("   ") or ENDED.match(l)]
    allowed = [e for page, e in EXPECTED.items() if any(page in act for act in acts)]
    unexpected = [p for p in probs if not any(e.search(p) for e in allowed)]
    if m is None:
        unexpected.append(f"check.py ended without a summary (exit {r.returncode}): "
                          f"{(r.stdout + r.stderr).strip().splitlines()[-1:]}")
    ph = {}
    for k, v in re.findall(r"([A-Z_]+)x(\d+)", r.stdout):
        ph[k] = ph.get(k, 0) + int(v)
    codecs = {}
    for c in re.findall(r"\d+:(RAW|DEFLATE|JPEG)", r.stdout):
        codecs[c] = codecs.get(c, 0) + 1
    return (int(m.group(3)) if m else -1), unexpected, ph, codecs, r.stdout.count("  document ")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("netdir")
    ap.add_argument("hello_dump")
    ap.add_argument("--port", type=int, default=8096)
    ap.add_argument("--keep", help="directory for the logs (default: NETDIR/replay)")
    ap.add_argument("--only", help="scripts to replay, comma-separated")
    a = ap.parse_args()
    net = Path(a.netdir)
    keep = Path(a.keep) if a.keep else net / "replay"
    keep.mkdir(parents=True, exist_ok=True)
    known = commands(ROOT / "client-win32" / "src" / "test.c")
    bad = []
    scripts = sorted(net.glob("N*.TXT"))
    for f in scripts:
        for n, line in enumerate(f.read_text(encoding="cp1252").splitlines(), 1):
            if line.strip() and line.split()[0] not in known:
                bad.append(f"{f.name}:{n}: unknown command {line.split()[0]!r}")
    print(f"commands: {len(scripts)} scripts, {len(known)} known commands, {len(bad)} unknown")
    prof = profiles(Path(a.hello_dump), keep / "hello")
    bad += ini_matches(net, prof)
    only = set(a.only.split(",")) if a.only else None
    srv_log = open(keep / "server.log", "w")
    srv = subprocess.Popen([sys.executable, str(SERVER), "--plaintext", "--host", "127.0.0.1", "--port",
                            str(a.port), "--ping-interval", "2"], stdout=srv_log, stderr=subprocess.STDOUT)
    try:
        time.sleep(1.5)
        if srv.poll() is not None:
            raise SystemExit("the synthetic server did not start; see " + str(keep / "server.log"))
        for name, plist in PLAN.items():
            if only and name not in only:
                continue
            lines = (net / f"{name}.TXT").read_text(encoding="cp1252").splitlines()
            for pn in plist:
                opts, feats = options(prof[pn])
                deflate_room = 11 in feats and int(prof[pn]["image_budget"]) > int(prof[pn]["decode_reserve"])
                segs = segments(lines, deflate_room)
                tot, docs, ph, codecs = 0, 0, {}, {}
                with open(keep / f"{name}-{pn}.txt", "w") as log:
                    for vp, acts in segs:
                        n, unexpected, p, c, d = run_check(a.port, vp, opts, acts, log)
                        tot += max(n, 0)
                        docs += d
                        for k, v in p.items():
                            ph[k] = ph.get(k, 0) + v
                        for k, v in c.items():
                            codecs[k] = codecs.get(k, 0) + v
                        bad += [f"{name} {pn}: {u}" for u in unexpected]
                print(f"{name:4} {pn:8} sessions {len(segs):2} documents {docs:3} problems {tot:2} "
                      f"registered {' '.join(f'{k}:{v}' for k, v in sorted(codecs.items())) or '-'} "
                      f"placeholders {' '.join(f'{k}:{v}' for k, v in sorted(ph.items())) or '-'}")
    finally:
        srv.terminate()
        try:
            srv.wait(10)
        except subprocess.TimeoutExpired:
            srv.kill()
        srv_log.close()
    text = (keep / "server.log").read_text()
    for line in text.splitlines():
        if "Traceback" in line or "internal error" in line or "AssertionError" in line:
            bad.append(f"server: {line.strip()}")
        elif re.search(r"\] (closed: |connection lost: )", line) and not SERVER_ENDS_OK.search(line):
            bad.append(f"server: {line.strip()}")
    for b in bad[:40]:
        print("FAIL:", b)
    print(f"replay: {len(bad)} failures; not replayed (client-only): {', '.join(sorted(NOT_REPLAYED))}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
