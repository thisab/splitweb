"""Reviewed Linux browser launch policy (D-216). Check the actual browser
process before it receives any client navigation. Never log a profile path."""
from collections import Counter
from importlib.metadata import version
import json
from pathlib import Path
import re

import playwright


PLAYWRIGHT_VERSION = "1.66.1"
CORE_VERSION = "1.66.1"
BROWSER_VERSION = "161.0.8219.4"      # the pinned source only (local test pages, D-235)

# The system source (D-235) has a floor for each maintained major instead of one exact version. A
# major between two of these receives no fixes and is refused; one above them all is new.
FLOORS = {156: (156, 0, 8078, 159),     # Extended Stable
          159: (159, 0, 8154, 112)}     # Stable
# Majors whose full suites passed with a driver version; any other is qualified as new.
QUALIFIED_MAJORS = {"1.66.1": frozenset()}

# Playwright filters whole arguments by equality. One compound switch must
# match the pinned driver's exact spelling and order, then be replaced once.
DRIVER_DISABLED = (
    "AvoidUnnecessaryBeforeUnloadCheckSync,DestroyProfileOnBrowserClose,"
    "HttpsUpgrades,HttpsFirstBalancedModeAutoEnable,LensOverlay,MediaRouter,PaintHolding,"
    "SuppressFullscreenFromUnfocusedView,ThirdPartyStoragePartitioning,"
    "AvoidCorsURLLoaderRestartOnRedirect,TcpPortRandomizationWin,"
    "OptimizationHints,NetworkTimeServiceQuerying,AimEnabled,PreconnectToSearch,"
    "msForceBrowserSignIn,msEdgeUpdateLaunchServicesPreferredVersion"
)
# Chromium's own protections that the driver switches off for tests; left at Chromium's defaults here.
RESTORE = {"HttpsUpgrades", "HttpsFirstBalancedModeAutoEnable", "ThirdPartyStoragePartitioning",
           "SuppressFullscreenFromUnfocusedView"}
IGNORE = ["--enable-unsafe-swiftshader", "--disable-ipc-flooding-protection",
          "--disable-features=" + DRIVER_DISABLED]
REQUIRED = ["--disable-webgl", "--disable-features=" + ",".join(
    f for f in DRIVER_DISABLED.split(",") if f not in RESTORE)]

# The retained defaults, grouped by purpose. This inventory checks the result
# of launch, it is never used to replace the driver's default arguments.
COMMON = """
--remote-debugging-pipe --no-startup-window --no-first-run --no-default-browser-check
--disable-default-apps --disable-extensions --disable-sync --no-service-autorun
--disable-component-extensions-with-background-pages --disable-component-update
--disable-background-networking --disable-field-trial-config --disable-breakpad
--disable-stack-profiler --metrics-recording-only --disable-dev-shm-usage
--disable-background-timer-throttling --disable-backgrounding-occluded-windows
--disable-renderer-backgrounding --disable-back-forward-cache --disable-hang-monitor
--allow-pre-commit-input --disable-popup-blocking --disable-prompt-on-repost
--force-color-profile=srgb --disable-search-engine-choice-screen --disable-infobars
--optimization-guide-performance-class=8
--password-store=basic --use-mock-keychain --unsafely-disable-devtools-self-xss-warnings
--disable-edgeupdater --disable-updater-scheduler --edge-skip-compat-layer-relaunch
--do-not-de-elevate
""".split()
SHELL = ["--headless", "--hide-scrollbars", "--mute-audio",
         "--blink-settings=primaryHoverType=2,availableHoverTypes=2,primaryPointerType=4,availablePointerTypes=4"]


class PolicyError(Exception):
    pass


def check_driver():
    manifest = Path(playwright.__file__).parent / "driver" / "package" / "package.json"
    try:
        core = json.loads(manifest.read_text(encoding="utf-8"))["version"]
    except (OSError, ValueError, KeyError, TypeError) as e:
        raise PolicyError("cannot verify the bundled Playwright driver") from e
    if version("playwright") != PLAYWRIGHT_VERSION or core != CORE_VERSION:
        raise PolicyError("unreviewed Playwright version (see RUNNING.md 5.2)")


def parse_version(text):
    """The four numbers of an upstream browser version. Distribution package versions are another
    thing: only the package manager compares those (browsing/sysbrowser.py)."""
    if not isinstance(text, str) or not re.fullmatch(r"\d{1,6}(\.\d{1,6}){3}", text, re.A):
        raise PolicyError(f"unreadable browser version {text!r}")
    return tuple(int(n) for n in text.split("."))


def system_state(version, minimum=None):
    """"qualified" or "new" for a system browser's upstream version; PolicyError if it is refused."""
    v = parse_version(version)
    if v[0] in FLOORS:
        floor = FLOORS[v[0]]
        if v < floor:
            raise PolicyError(f"browser version {version} is below the minimum {'.'.join(map(str, floor))}")
    elif v[0] < max(FLOORS):
        raise PolicyError(f"browser version {version} belongs to a major that receives no security fixes")
    if minimum is not None and v < parse_version(minimum):
        raise PolicyError(f"browser version {version} is below the configured minimum {minimum}")
    return "qualified" if v[0] in QUALIFIED_MAJORS.get(PLAYWRIGHT_VERSION, ()) else "new"


def check_version(browser_version, system=None):
    """system: the sysbrowser.Installed of the system source; None for the pinned source."""
    if system is None:
        if browser_version != BROWSER_VERSION:
            raise PolicyError("unreviewed Chromium version (see RUNNING.md 5.2)")
        return
    system_state(browser_version, system.minimum)
    if system.upstream is not None and browser_version != system.upstream:
        raise PolicyError(f"the browser reports version {browser_version}, its package {system.upstream}")


# What a browser may add to its own command line in new headless mode, each at most once and with this value only. Chromium
# and Chrome for Testing rewrite the line with their additions; Google Chrome leaves the line as it was given.
HEADLESS_MAY = ("--noerrdialogs", "--ozone-platform=headless", "--ozone-override-screen-size=800,600",
                "--use-angle=swiftshader-webgl")
BACKENDS = ("shell", "headed", "headless")


# The headless shell shows its additions only inside; each at most once more than the driver gave it.
SHELL_MAY_INSIDE = ("--allow-pre-commit-input", "--disable-gpu", "--ozone-platform=headless")


def verify(argv, extra, backend, browser_version, system=None, inside=False):
    if backend not in BACKENDS:
        raise ValueError(f"unknown browser backend {backend!r}")
    check_version(browser_version, system)
    profiles = [a for a in argv if a.startswith("--user-data-dir=")]
    if len(profiles) != 1 or not profiles[0].partition("=")[2]:
        raise PolicyError("missing or ambiguous temporary browser profile")
    # PLAYWRIGHT_LEGACY_SCREENSHOT affects this one driver default.
    features = "--enable-features=SkipListAccountsWithoutGaiaCookies"
    if features not in argv:
        features = "--enable-features=CDPScreenshotNewSurface,SkipListAccountsWithoutGaiaCookies"
    expected = COMMON + (SHELL if backend != "headed" else []) + REQUIRED + extra + profiles + [features]
    if backend == "headless":
        expected += [a for a in HEADLESS_MAY if a in argv]
    elif backend == "shell" and inside:
        expected += [a for a in SHELL_MAY_INSIDE if argv.count(a) > expected.count(a)]
    actual, want = Counter(argv), Counter(expected)
    if actual != want:
        def names(diff):
            return ", ".join(sorted(a.split("=")[0] for a in diff if a.startswith("--"))) or "none"
        raise PolicyError(f"unexpected Chromium arguments (extra: {names(actual - want)}, "
                          f"missing: {names(want - actual)}). Review launch policy (RUNNING.md 5.2)")


def arguments(raw):
    # Chromium can replace the original argv with a single process title.
    # Keep spaces inside paths and split only at the next switch.
    argv = raw.rstrip(b"\0").decode(errors="replace").split("\0")
    if len(argv) == 1:
        argv = argv[0].replace(" --", "\0--").split("\0")
    return argv[1:]


# Markers that the browser puts around the switches of its own settings page: nothing may stand between them.
MARKERS = ["--flag-switches-begin", "--flag-switches-end"]
# Switches that take a protection away, in whatever process they appear
FORBIDDEN = {"--no-sandbox", "--single-process", "--in-process-gpu", "--no-zygote", "--disable-seccomp-filter-sandbox",
             "--disable-namespace-sandbox", "--disable-setuid-sandbox", "--disable-gpu-sandbox", "--disable-web-security",
             "--remote-debugging-port", "--remote-debugging-address"}


def check_inside(command_line, extra, backend, browser_version, system=None):
    """The same rule on the line as the browser itself has it (CDP SystemInfo.getInfo), with what it added. Google
    Chrome does not show its additions in /proc."""
    argv = arguments(command_line.encode())
    if [argv.count(m) for m in MARKERS] != ([0, 0] if backend == "shell" else [1, 1]):     # the shell has no such page
        raise PolicyError("the browser's own command line cannot be read")
    if backend != "shell" and argv.index(MARKERS[1]) != argv.index(MARKERS[0]) + 1:
        raise PolicyError("the browser added switches of its settings page")
    verify([a for a in argv if a not in MARKERS], extra, backend, browser_version, system, inside=True)


def forbidden(argv):
    return sorted(FORBIDDEN & {a.partition("=")[0] for a in argv})


def check_browser(pid, extra, backend, browser_version, system=None):
    try:
        raw = Path(f"/proc/{pid}/cmdline").read_bytes()
    except OSError as e:
        raise PolicyError("cannot read the browser arguments") from e
    verify(arguments(raw), extra, backend, browser_version, system)
