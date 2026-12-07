"""Checks that Chromium runs with its sandbox enabled on this host (Linux).

Usage: .venv/bin/python server/check_sandbox.py

Launches Playwright's Chromium as the browsing server does (chromium_sandbox=True, never
--no-sandbox), opens a page, asks the browser for its processes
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
sandboxed. The AppArmor label of each process is shown (docs/RUNNING.md, "AppArmor").
"""
import os
import sys

from playwright.sync_api import sync_playwright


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
    with sync_playwright() as p:
        try:
            browser = p.chromium.launch(chromium_sandbox=True)
        except Exception as e:
            print(f"FAILED: Chromium did not start with its sandbox: {str(e).splitlines()[0]}")
            print("See docs/RUNNING.md, \"Chromium sandbox\" (AppArmor on Ubuntu, virtual-memory limits).")
            return 1
        page = browser.new_page()
        page.set_content("<p>sandbox check</p>")
        procs = browser.new_browser_cdp_session().send("SystemInfo.getProcessInfo")["processInfo"]
        main_pid = next((e["id"] for e in procs if e["type"] == "browser"), None)
        ok = main_pid is not None
        if main_pid:
            print(f"executable: {os.readlink(f'/proc/{main_pid}/exe')}")
            print(f"browser {main_pid}: AppArmor label {label(main_pid)}")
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
        browser.close()
    print("RESULT: " + ("sandbox enabled" if ok else "FAILED"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
