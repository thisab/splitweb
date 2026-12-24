"""Which installed browsers this server could use, and what a system restriction means for them (D-263). Looks only:
nothing is chosen, changed, started or recorded here, and no command for an administrator is ever run by Splitweb."""
import os
import re
import tempfile
from dataclasses import dataclass

from . import sysbrowser
from .browserconf import BrowserConfig

# In the order in which they are offered (docs/d/PORTABLE-PLAN.md 5.3). Headed only through the configuration file.
CHROMIUM = ("/usr/lib/chromium/chromium", "/usr/lib64/chromium/chromium", "/usr/lib/chromium-browser/chromium-browser",
            "/usr/lib64/chromium-browser/chromium-browser")
SHELLS = tuple(p.rpartition("/")[0] + "/chromium-headless-shell" for p in CHROMIUM) + ("/usr/lib64/chromium-browser/headless_shell",)
CHROME = "/opt/google/chrome/chrome"
# What people may have, and why it cannot serve
CONFINED = "its files and its sandbox belong to {0} and cannot be checked from outside"
ELSEWHERE = (("/snap/chromium/current", "Chromium as a Snap", CONFINED.format("Snap")),
             ("/var/lib/flatpak/app/org.chromium.Chromium", "Chromium as a Flatpak", CONFINED.format("Flatpak")),
             ("/var/lib/flatpak/app/com.google.Chrome", "Google Chrome as a Flatpak", CONFINED.format("Flatpak")),
             ("/opt/google/chrome-beta", "Google Chrome Beta", "only the stable channel is supported"),
             ("/opt/google/chrome-unstable", "Google Chrome Dev", "only the stable channel is supported"))
APPARMOR = "/etc/apparmor.d"
SYSCTL = "/proc/sys"
GUIDE = "docs/RUNNING.md 5.2"


@dataclass(frozen=True)
class Found:
    title: str
    where: str
    backend: str = ""
    profile: str = ""
    version: str = ""
    problem: str = ""           # why it cannot be used
    restricted: str = ""        # the system restriction that its sandbox would probably meet

    def settings(self):
        """The configuration that would choose it."""
        text = f'[browser]\nsource = "system"\nmode = "personal"\nprofile = "{self.profile}"\nbackend = "{self.backend}"\n'
        return text + (f'executable = "{self.where}"\n' if self.profile == "generic" else "")


def browsers():
    """Every browser found, the usable ones first and of these the ones that need no administrator."""
    out, rel = [], sysbrowser.os_release()
    own = next((p["name"] for p in sysbrowser.known_profiles(rel) if "os_id" in p and rel.get("VERSION_CODENAME") in p["releases"]), None)
    for backend, paths in (("headless", CHROMIUM), ("shell", SHELLS)):
        for path in paths:
            if os.path.exists(path):
                known = own and path in sysbrowser.load_profile(own)[backend]["executables"]
                out.append(examine("Chromium" + (" (headless shell)" if backend == "shell" else ""), path, backend, own if known else "generic"))
    if os.path.exists(CHROME):
        out.append(examine("Google Chrome (proprietary)", CHROME, "headless", "chrome"))
    out.sort(key=lambda f: (bool(f.problem), bool(f.restricted)))
    return out + [Found(title, where, problem=why) for where, title, why in ELSEWHERE if os.path.exists(where)]


def examine(title, path, backend, profile):
    """Ownership, packages, version floors and policies, as for a session; whether it really works is known only after the
    qualification (server/check_browser.py)."""
    conf = BrowserConfig(source="system", backend=backend, profile=profile, mode="personal",
                         executable=path if profile == "generic" else None)
    with tempfile.TemporaryDirectory(prefix="splitweb-look-") as state:     # the server's own records stay untouched
        try:
            inst = sysbrowser.SystemBrowser(sysbrowser.replace(conf, state_dir=state)).find()
        except sysbrowser.BrowserRefused as e:
            return Found(title, path, backend, profile, problem=str(e))
    return Found(title, path, backend, profile, inst.upstream or "", restricted=restriction(path))


# ------------------------------------------------------------------ system restrictions, read only

def setting(name):
    try:
        with open(os.path.join(SYSCTL, *name.split("."))) as f:
            return f.read().strip()
    except OSError:
        return None


def restriction(exe):
    """"apparmor", the name of a kernel setting, or "": what would keep the browser's sandbox from starting."""
    if setting("user.max_user_namespaces") == "0":
        return "user.max_user_namespaces"
    if setting("kernel.unprivileged_userns_clone") == "0":
        return "kernel.unprivileged_userns_clone"
    if setting("kernel.apparmor_restrict_unprivileged_userns") == "1" and not has_profile(exe):
        return "apparmor"
    return ""


def pattern(glob, variables):
    """An AppArmor path pattern as a regular expression, or None for one that is not understood."""
    for _ in range(4):
        glob = re.sub(r"@\{(\w+)\}", lambda m: variables.get(m[1], "*" if m[1] == "multiarch" else m[0]), glob)
    out, depth, i = "", 0, 0
    while i < len(glob):
        c = glob[i]
        if glob.startswith("**", i):
            out, i = out + ".*", i + 1
        elif c in "*?":
            out += {"*": "[^/]*", "?": "[^/]"}[c]
        elif c == "{":
            out, depth = out + "(?:", depth + 1
        elif c == "}":
            out, depth = out + ")", depth - 1
        elif c == "," and depth:
            out += "|"
        elif c in "[]@\\\"":
            return None
        else:
            out += re.escape(c)
        i += 1
    return re.compile(out) if depth == 0 else None


def has_profile(exe):
    """Whether a file in the AppArmor directory names this program and allows it user namespaces. What is loaded can only
    be read by root, so this is an estimate."""
    try:
        names = sorted(os.listdir(APPARMOR))
    except OSError:
        return False
    for n in names:
        try:
            with open(os.path.join(APPARMOR, n), encoding="utf-8") as f:
                text = re.sub(r"(?m)^\s*#.*$", "", f.read(1 << 20))
        except (OSError, UnicodeDecodeError):
            continue
        variables = dict(re.findall(r"(?m)^@\{(\w+)\}\s*\+?=\s*(\S+)\s*$", text))
        for m in re.finditer(r"(?m)^\s*(?:profile\s+\S+\s+)?(/\S+|@\{\S+)\s+(?:flags=\([^)]*\)\s*)?\{(.*?)^\}", text, re.S):
            p = pattern(m[1], variables)
            if p and p.fullmatch(exe) and re.search(r"(?m)^\s*userns\b", m[2]):
                return True
    return False


def abi():
    """The ABI line of the distribution's own browser profiles, for a new one."""
    for n in ("chrome", "chromium"):
        try:
            with open(os.path.join(APPARMOR, n), encoding="utf-8") as f:
                m = re.search(r"(?m)^abi\s+<abi/[\w.]+>,", f.read())
        except OSError:
            continue
        if m:
            return m[0] + "\n"
    return ""


def after_failure(manager):
    """advice() if the qualification found that the browser cannot start, and "" for every other refusal. manager: the
    SystemBrowser or None."""
    failed = manager and manager.inst and manager.report and any(
        (tier, name, ok) == ("boundary", "launch", False) for tier, name, ok, _ in manager.report["checks"])
    return advice(manager.inst.exe.path) if failed else ""


def advice(exe):
    """For people, after the browser failed: what keeps its sandbox from starting and what can be done; "" if no known
    restriction does. Alternatives without an administrator come first."""
    kind = restriction(exe)
    if not kind:
        return ""
    others = [f for f in browsers() if not f.problem and not f.restricted and f.where != exe] if kind == "apparmor" else []
    choice = ("No administrator is needed for another browser on this computer: " + ", ".join(f"{f.title} ({f.where})" for f in others)
              if others else "Without an administrator: run the server on another computer. An administrator can also install a browser package that this "
                             "system already allows, such as Google Chrome; that needs no change of the security settings")
    head = ("Splitweb runs the browser only with its sandbox, which needs \"user namespaces\", and this system does not allow them here. "
            "Splitweb changed nothing and never does; it does not run without the sandbox.\n\n")
    if kind == "apparmor" and re.search(r"[^\w./+-]", exe):
        return head + f"An exception for this path cannot be written safely, because it has unusual characters: {exe}\n\n{choice}.\n"
    if kind == "apparmor":
        name = next(n for n in ["splitweb-browser"] + [f"splitweb-browser-{k}" for k in range(2, 99)]
                    if not os.path.lexists(os.path.join(APPARMOR, n)))
        return head + f"""What stops it: AppArmor's restriction of unprivileged user namespaces (kernel.apparmor_restrict_unprivileged_userns = 1).
What it is for: it makes it harder for a program that was taken over to attack the kernel.

{choice}.

Or an administrator allows it for this one program. That is optional. It adds one file and changes no other setting:

sudo tee /etc/apparmor.d/{name} <<'END'
{abi()}include <tunables/global>
profile {name} {exe} flags=(unconfined) {{
  userns,
}}
END
sudo apparmor_parser -r /etc/apparmor.d/{name}

If the system already has a profile for this program under another name, add the line "userns," to that one instead.

What it means: only the program at this path may create user namespaces again, as Google Chrome's own package may. Whoever can
write to that path can use the permission too, so it is safest for a program that only root can change.
Check:  sudo aa-status | grep {name}
Undo:   sudo apparmor_parser -R /etc/apparmor.d/{name} && sudo rm /etc/apparmor.d/{name}
Do not switch the restriction off for the whole system. More: {GUIDE}
"""
    return head + f"""What stops it: the kernel setting {kind} = 0.
What it is for: it takes user namespaces from every program, because errors in the kernel were often reached through them.

Another browser on this computer would meet the same setting. Without an administrator: run the server on another computer.

This setting has no exception for one program: changing it affects the whole system. Splitweb does not recommend that on a computer
that somebody else administers. If you decide to, {GUIDE} explains how to check and undo it.
"""
