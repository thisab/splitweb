"""Checks that Chromium runs with its sandbox enabled on this host (Linux).

Usage: .venv/bin/python server/check_sandbox.py [--browser {shell,headed,headless}]

Launches Playwright's Chromium through the browsing server's own Browser class (backend shell
or headed, D-204; chromium_sandbox=True, never --no-sandbox), opens a page, asks the browser for its processes
(SystemInfo.getProcessInfo, over a browser-level CDP session) and inspects each in /proc.

Every renderer (where web content runs) must have:
  - a seccomp-BPF filter ("Seccomp: 2" in /proc/PID/status),
  - no_new_privs ("NoNewPrivs: 1"),
  - a user namespace and a PID namespace other than the browser process's.
No process may have --no-sandbox in its command line (Chromium rewrites its process
title, so the whole command line is searched as one string).

A property that cannot be read is reported as "cannot verify" and the check fails: an
unreadable value is never taken as sandboxed. The GPU and utility processes are listed
for information; on Linux Chromium runs the network service without a sandbox.

Run it without a virtual-memory limit (ulimit -v): the sandbox reserves large address
ranges, and Chromium then fails to start. Exits with 0 only if every renderer is
sandboxed. The browser's environment must hold only allowlisted keys (keys are listed, never
values) and closing it must leave no process behind. The AppArmor label of each process is shown (docs/RUNNING.md, "AppArmor").
"""
import argparse
import os
import sys

from browsing.chromium import HEADED_ENV, NO_BUS, NO_PULSE, BackendError, Browser
from browsing.netguard import Policy


def status(pid):
    out = {}
    try:
        for line in open(f"/proc/{pid}/status"):
            k, _, v = line.partition(":")
            out[k] = v.strip()
    except OSError:
        pass
    return out


def ns(pid, kind):
    try:
        return os.readlink(f"/proc/{pid}/ns/{kind}")
    except OSError:
        return None


def cmdline(pid):
    try:
        return open(f"/proc/{pid}/cmdline", "rb").read().replace(b"\0", b" ").decode("latin-1")
    except OSError:
        return ""


def label(pid):
    try:
        return open(f"/proc/{pid}/attr/current").read().strip()
    except OSError:
        return "?"


def descendants(root):
    kids = {}
    for d in os.listdir("/proc"):
        if d.isdigit():
            ppid = status(d).get("PPid")
            if ppid:
                kids.setdefault(int(ppid), []).append(int(d))
    out, todo = [], [root]
    while todo:
        for c in kids.get(todo.pop(), []):
            out.append(c)
            todo.append(c)
    return out


def check_renderer(pid, browser):
    st = status(pid)
    seccomp, nnp = st.get("Seccomp"), st.get("NoNewPrivs")
    problems = []
    if seccomp is None or nnp is None:
        problems.append("cannot verify seccomp and no_new_privs (/proc status unreadable)")
    else:
        if seccomp != "2":
            problems.append(f"no seccomp-BPF filter (Seccomp {seccomp})")
        if nnp != "1":
            problems.append("no_new_privs not set")
    for kind in ("user", "pid"):
        mine, theirs = ns(pid, kind), ns(browser, kind)
        if mine is None or theirs is None:
            problems.append(f"cannot verify the {kind} namespace (not readable)")
        elif mine == theirs:
            problems.append(f"same {kind} namespace as the browser process")
    return seccomp, nnp, problems


def main():
    ap = argparse.ArgumentParser(description="Checks the Chromium sandbox.")
    ap.add_argument("--browser", choices=("shell", "headed", "headless"), default="shell")
    a = ap.parse_args()
    try:
        b = Browser(Policy(), 320, 240, backend=a.browser)
    except BackendError as e:
        print(f"FAILED: the {a.browser} backend cannot run: {str(e).splitlines()[0]}")
        print("See docs/RUNNING.md, 5.9 (packages, the full build, AppArmor).")
        return 1
    except Exception as e:
        print(f"FAILED: Chromium did not start with its sandbox: {str(e).splitlines()[0]}")
        print("See docs/RUNNING.md, \"Chromium sandbox\" (AppArmor on Ubuntu, virtual-memory limits).")
        return 1
    try:
        print(f"backend: {b.backend}")
        b.page.set_content("<p>sandbox check</p>")
        procs = [{"type": t, "id": p} for t, p in b.processes()]
        main_pid = next((e["id"] for e in procs if e["type"] == "browser"), None)
        ok = main_pid is not None
        if main_pid:
            print(f"executable: {os.readlink(f'/proc/{main_pid}/exe')}")
            print(f"browser {main_pid}: AppArmor label {label(main_pid)}")
            # Chromium's /proc/<pid>/environ reads empty (it reuses that memory for process
            # titles), so the check reads the environment the browser was started with.
            keys = sorted(b.env)
            print("environment keys given to the browser: " + " ".join(keys))
            if b.backend != "shell":
                extra = [k for k in keys if k not in HEADED_ENV or b.backend == "headless" and k in ("DISPLAY", "XAUTHORITY")]
                if b.backend == "headed" and ":" in b.env.get("DISPLAY", ":") or b.xserver and b.env.get("XAUTHORITY") != b.xserver.xauthority:
                    extra.append("DISPLAY/XAUTHORITY")
                if b.env.get("DBUS_SYSTEM_BUS_ADDRESS") != NO_BUS:
                    extra.append("DBUS_SYSTEM_BUS_ADDRESS")
                if b.env.get("PULSE_SERVER") != NO_PULSE:
                    extra.append("PULSE_SERVER")
            else:
                extra = [k for k in keys if k != "DBUS_SESSION_BUS_ADDRESS"
                         and os.environ.get(k) != b.env[k]]
            if extra or b.env.get("DBUS_SESSION_BUS_ADDRESS") != NO_BUS:
                print("FAILED: unexpected browser environment: " + " ".join(extra or ["D-Bus address"]))
                ok = False
            tree = [main_pid] + descendants(main_pid)
            if any("--no-sandbox" in cmdline(q).split() for q in tree):
                print("FAILED: a process runs with --no-sandbox")
                ok = False
        renderers = [e["id"] for e in procs if e["type"] == "renderer"]
        if not renderers:
            print("FAILED: the browser reports no renderer process")
            ok = False
        for r in renderers:
            seccomp, nnp, problems = check_renderer(r, main_pid)
            ok = ok and not problems
            print(f"renderer {r}: seccomp {seccomp}, no_new_privs {nnp}, label {label(r)}: "
                  + ("sandboxed" if not problems else "NOT VERIFIED: " + "; ".join(problems)))
        for e in procs:
            if e["type"] not in ("browser", "renderer"):
                st = status(e["id"])
                print(f"(information) {e['type']} {e['id']}: seccomp {st.get('Seccomp')}, "
                      f"no_new_privs {st.get('NoNewPrivs')}")
    finally:
        left = b.close()
    if left:
        print(f"FAILED: processes remained after closing: {left}")
        ok = False
    print("RESULT: " + ("sandbox enabled" if ok else "FAILED"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
