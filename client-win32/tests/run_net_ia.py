"""The Win32 client's portable core against the browsing server (D9 checkpoint 5, D-196).

Usage: python3 run_net_ia.py NET_IA [OUTDIR]

Starts the local page server (server/tests/pagesrv.py) and server/browse.py on free loopback
ports, runs each scenario as one session of NET_IA (tests/net_ia.c: caps.c, libsplitweb and
ia.c as the client uses them; its output kept in OUTDIR/NAME.txt), and checks the server's log: no typed text, no field value,
no URL query or fragment. Needs the Chromium sandbox (no ulimit -v); run inside a memory
scope (make netia). About two minutes.
"""
import os
import re
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, "server", "tests"))

# typed by the scenarios, and values the pages hold: none may reach the server's log
SECRETS = ["typed-one", "typed-two", "typed-three", "typed-four", "typed-five", "typed-six",
           "typed-seven", "typed-eight", "typed-nine", "set by the page", "soon gone", "soon hidden",
           "changed late", "typed-ten", "typed-eleven", "typed-twelve", "typed-thirteen", "secret-pw", "hidden-value", "alpha", "gamma"]


def scenarios(base):
    def go(page):
        return f"go:{base}/{page}"
    return {
        # a password field opens nothing; a check box refreshes (SAME_PAGE, RESTORE); a text
        # confirmed while a click is outstanding waits, keeps its field (unchanged) and is
        # sent after the result with the new revision; SUBMIT navigates
        "forms": [go("forms.html"), "expect:docs=1", "open:1=password", "expect:entry=none",
                  "click:checkbox#1=REFRESHED", "expect:same=1", "expect:restore=1",
                  "_click:button#3", "open:1", "expect:value=hello", "confirm:typed-one!=wait",
                  "expect:entry=waiting", "result=REFRESHED", "expect:entry=none", "result=NAVIGATED",
                  "expect:same=0"],
        # a multi-line field keeps CR LF both ways; a single-line one refuses a line break
        "multiline": [go("forms.html"), "open:2", "expect:value=line one\\nline two",
                      "confirm:typed-two\\nsecond line=ok", "result=REFRESHED",
                      "expect:field:2=typed-two\\nsecond line", "open:1", "confirm:a\\nb=bad",
                      "confirm:a\\nb!=bad", "cancel", "expect:entry=none"],
        # the page changes the field while the confirmed entry waits: shown again, nothing
        # sent until confirmed again; a field removed or masked drops the waiting entry; a
        # navigation request drops it too
        "change": [go("change.html"), "_click:button#1", "open:1", "confirm:typed-three=wait",
                   "result=REFRESHED", "expect:entry=open", "expect:changed=1",
                   "expect:value=set by the page", "confirm:typed-three=ok", "result=REFRESHED",
                   "expect:field:1=typed-three",
                   "_click:button#2", "open:2", "confirm:typed-four=wait", "result=REFRESHED",
                   "expect:dropped=gone", "expect:entry=none",
                   "_click:button#3", "open:2", "confirm:typed-four=wait", "result=REFRESHED",
                   "expect:dropped=pass", "expect:entry=none",
                   "_click:button#4", "open:1", "confirm:typed-five=wait", go("forms.html"),
                   "expect:dropped=nav", "expect:entry=none"],
        # the late recapture changes the field of an open entry: its new value, confirmed again
        "late": [go("change.html?late"), "open:1", "expect:value=start", "wait:7000",
                 "expect:restore=1", "expect:changed=1", "expect:value=changed late",
                 "confirm:typed-six=ok", "result=REFRESHED", "expect:field:1=typed-six"],
        # entry.html (the P233 script's page): a button keeps the page busy about 3 s; a text
        # confirmed meanwhile waits and is sent after the result; the page sets the field (shown
        # again), removes another (dropped) or masks a third (dropped); an entry open while a slow
        # submission is outstanding is closed by the page that arrives
        "entry": [go("entry.html"), "_click:button#1", "open:1", "confirm:typed-seven=wait",
                  "result=REFRESHED", "result=REFRESHED", "expect:field:1=typed-seven",
                  "_click:button#2", "open:1", "confirm:typed-eight=wait", "result=REFRESHED",
                  "expect:entry=open", "expect:changed=1", "expect:value=set by the page", "cancel",
                  "expect:entry=none",
                  "_click:button#3", "open:2", "confirm:typed-nine=wait", "result=REFRESHED",
                  "expect:dropped=gone", "expect:entry=none",
                  "_click:button#4", "open:2", "confirm:typed-nine=wait", "result=REFRESHED",
                  "expect:dropped=pass", "expect:entry=none",
                  "_click:button#5", "open:1", "expect:entry=open", "result=NAVIGATED",
                  "expect:dropped=load", "expect:entry=none"],
        # SUBMIT with a multi-line field (D-200): allowed by the client when the text has no
        # line break, refused by it with one; a handler that submits the form navigates, a plain
        # textarea keeps the line break the key inserted, a handler that submits by script
        # without navigating refreshes
        "textarea": [go("textarea.html"), "open:1", "confirm:typed-ten!=ok", "result=NAVIGATED",
                     "back", "open:2", "confirm:typed-eleven!=ok", "result=REFRESHED",
                     "expect:field:2=typed-eleven\\n", "open:3", "confirm:typed-twelve\\nx!=bad",
                     "expect:entry=open", "confirm:typed-twelve!=ok", "result=REFRESHED",
                     "open:3", "confirm:typed-thirteen\\nx=ok", "result=REFRESHED"],
        # viewport-fixed layers (fixed layers, phase 1; fixedlayers.html): a click on the banner's
        # button and on the header's link at their place in their layers after a scroll; a document
        # link the header does not cover at that scroll; the same link where the header covers it:
        # the view's own hit test does not reach it (the layer takes the pixel), nothing is sent
        "fixed": [go("fixedlayers.html"), "list:button", "clickn:button#1@300=NAVIGATED",
                  go("fixedlayers.html"), "clickn:link#8@200=NAVIGATED",
                  go("fixedlayers.html"), "clickn:link#3@300=NAVIGATED",
                  go("fixedlayers.html"), "clickn:link#3@380=nohit"],
        # the field changes when focused: STALE, nothing entered; Enter withheld when the
        # field loses the focus: NOT_SUBMITTED, accepted only for a submitted text
        "fields": [go("fields.html"), "open:2", "confirm:zzz=ok", "result=STALE",
                   "open:1", "confirm:abc!=ok", "result=REFRESHED/ns"],
    }


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def main():
    import ownhome
    ownhome.enter()
    exe = sys.argv[1]
    outdir = sys.argv[2] if len(sys.argv) > 2 else None
    if outdir:
        os.makedirs(outdir, exist_ok=True)
    import pagesrv
    web = pagesrv.start()
    wp, sp = web.server_address[1], free_port()
    srv = subprocess.Popen([sys.executable, os.path.join(ROOT, "server", "browse.py"), "--plaintext", "--port",
                            str(sp), "--allow-test-origin", f"127.0.0.1:{wp}"],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    log, line = "", ""
    deadline = time.monotonic() + 60
    while "listening" not in line and time.monotonic() < deadline:
        line = srv.stdout.readline()
        log += line
        if not line and srv.poll() is not None:
            raise SystemExit("the server exited before listening:\n" + log)
    bad = []
    try:
        for name, steps in scenarios(f"http://127.0.0.1:{wp}").items():
            r = subprocess.run([exe, str(sp)] + steps, capture_output=True, text=True, timeout=300)
            out = r.stdout + r.stderr
            last = out.strip().splitlines()[-1] if out.strip() else ""
            print(f"{name}: {last}")
            if outdir:
                with open(os.path.join(outdir, name + ".txt"), "w") as f:
                    f.write(out)
            if r.returncode or "FAIL" in out:
                bad.append(name)
                print(out[-6000:])
            for s in SECRETS:
                if s in r.stdout:
                    bad.append(f"{name}: the harness printed a typed text or value")
    finally:
        time.sleep(2)
        srv.terminate()
        try:
            log += srv.communicate(timeout=30)[0]
        except subprocess.TimeoutExpired:
            srv.kill()
            log += srv.communicate()[0]
        web.shutdown()
        web.server_close()
    for s in SECRETS:
        if s in log:
            bad.append(f"{s!r} in the server log")
    for m in re.finditer(r"https?://\S+", log):
        if re.search(r"[?#][^<]", m.group(0)):
            bad.append(f"a URL query or fragment in the server log: {m.group(0)}")
    if "internal error" in log or "Traceback" in log:
        bad.append("an internal error in the server log")
        print(log[-4000:])
    print(f"run_net_ia: {len(scenarios(''))} scenarios, {len(bad)} failures{': ' + '; '.join(bad) if bad else ''}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
