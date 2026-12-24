"""Checks the operating system's browser as the browsing server does (D-235; docs/RUNNING.md 5.10).

Usage: .venv/bin/python server/check_browser.py --browser-config FILE [--browser {shell,headed,headless}] [--json]
       .venv/bin/python server/check_browser.py --list [--json]     the browsers installed here, and why some cannot be used

Finds the configured browser, checks who can change it, its version, its packages and pending
updates, then runs every qualification check on local pages (at most a minute): the boundary checks,
the functions the server uses, and observations that are only reported. Run it as the server's user
and from the same kind of session (a service, for a server that is a service).

It uses the server's own state directory: updates seen are recorded there, and a passed
qualification is stored for the server to reuse. Every destination but
its own local pages is refused, also for what the browser asks for on its own. Exits with 0 only if the
server would accept the browser."""
import argparse
import dataclasses
import json
import os
import sys
from dataclasses import replace

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))     # -I leaves it out
from browsing import browserconf, discover, sysbrowser, updates


def show(found, as_json):
    if as_json:
        print(json.dumps([dataclasses.asdict(f) for f in found], indent=1))
        return 0
    for f in found:
        print(f"{f.title}{' ' + f.version if f.version else ''}: {f.where}")
        if f.problem:
            print(f"  cannot be used: {f.problem}")
            continue
        print("  can be used" + (", but its sandbox probably needs an administrator's permission on this system" if f.restricted
                                 else " without an administrator") + "; whether it works is known after the check. To choose it, "
              "write to a configuration file:")
        print("".join(f"    {line}\n" for line in f.settings().splitlines()), end="")
    if not found:
        print("No browser was found that Splitweb knows. docs/RUNNING.md 5.10 names the supported ones.")
    return 0


def main():
    ap = argparse.ArgumentParser(description="Checks the system browser.")
    what = ap.add_mutually_exclusive_group(required=True)
    what.add_argument("--browser-config", metavar="FILE")
    what.add_argument("--list", action="store_true", help="name the installed browsers; starts, chooses and changes nothing")
    ap.add_argument("--browser", choices=("shell", "headed", "headless"), default=None, help="overrides the file's backend")
    ap.add_argument("--json", action="store_true", help="one JSON object instead of text")
    ap.add_argument("--accept-clock", action="store_true",
                    help="the system clock is right and the last time recorded was wrong; the time that known "
                         "updates have been outstanding is kept")
    a = ap.parse_args()
    if a.list:
        try:
            sysbrowser.clean_environment()
        except sysbrowser.BrowserRefused as e:
            sys.exit(f"check_browser: {e}")
        return show(discover.browsers(), a.json)
    notes, error, m = [], None, None
    try:
        conf = browserconf.load(a.browser_config)
        if conf.source != "system":
            raise browserconf.ConfigError('does not select the system browser (source = "system")')
        sysbrowser.clean_environment()
        m = sysbrowser.SystemBrowser(replace(conf, backend=a.browser or conf.backend), notes.append)
        if a.accept_clock:
            updates.accept_clock(m.state)
        m.startup(fresh=True)
    except browserconf.ConfigError as e:
        error = f"the browser configuration {e}"
    except (sysbrowser.BrowserRefused, updates.StateError) as e:
        error = str(e)
    inst = m.inst if m else None
    advice = discover.advice(inst.exe.path) if error and inst else ""
    checks = m.report["checks"] if m and m.report else []
    out = {"accepted": error is None, "error": error, "notes": notes, "advice": advice,
           "browser": None if inst is None else {
               "backend": inst.backend, "profile": inst.profile, "executable": inst.exe.path,
               "packages": dict(inst.packages), "upstream_version": inst.upstream, "new_version": inst.fresh},
           "checks": [dict(zip(("tier", "name", "passed", "detail"), c)) for c in checks]}
    if a.json:
        print(json.dumps(out, indent=1))
        return 0 if error is None else 1
    if inst:
        print(f"browser: {inst.exe.path} (backend {inst.backend}, profile {inst.profile})")
        for n, v in inst.packages:
            print(f"package: {n} {v}")
    for n in notes:
        print(f"note: {n}")
    for tier, name, ok, detail in checks:
        print(f"{tier}: {name}: {'passed' if ok else 'FAILED'}{': ' + detail if detail else ''}" if tier != "observation"
              else f"observed: {name}: {detail}")
    if advice:
        print("\n" + advice)
    print(f"RESULT: {'accepted' if error is None else 'REFUSED: ' + error}")
    return 0 if error is None else 1


if __name__ == "__main__":
    sys.exit(main())
