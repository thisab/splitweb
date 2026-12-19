"""Reviewed Linux browser launch policy (D-216). Check the actual browser
process before it receives any client navigation. Never log a profile path."""
from collections import Counter
from importlib.metadata import version
import json
from pathlib import Path

import playwright


PLAYWRIGHT_VERSION = "1.65.3"
CORE_VERSION = "1.65.2"
BROWSER_VERSION = "159.0.8154.6"

# Playwright filters whole arguments by equality. One compound switch must
# match the pinned driver's exact spelling and order, then be replaced once.
DRIVER_DISABLED = (
    "AvoidUnnecessaryBeforeUnloadCheckSync,DestroyProfileOnBrowserClose,"
    "HttpsUpgrades,HttpsFirstBalancedModeAutoEnable,LensOverlay,MediaRouter,PaintHolding,"
    "ThirdPartyStoragePartitioning,AvoidCorsURLLoaderRestartOnRedirect,TcpPortRandomizationWin,"
    "OptimizationHints,NetworkTimeServiceQuerying,AimEnabled,PreconnectToSearch,"
    "msForceBrowserSignIn,msEdgeUpdateLaunchServicesPreferredVersion"
)
RESTORE = {"HttpsUpgrades", "HttpsFirstBalancedModeAutoEnable", "ThirdPartyStoragePartitioning"}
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


def verify(argv, extra, headless, browser_version):
    if browser_version != BROWSER_VERSION:
        raise PolicyError("unreviewed Chromium version (see RUNNING.md 5.2)")
    profiles = [a for a in argv if a.startswith("--user-data-dir=")]
    if len(profiles) != 1 or not profiles[0].partition("=")[2]:
        raise PolicyError("missing or ambiguous temporary browser profile")
    # PLAYWRIGHT_LEGACY_SCREENSHOT affects this one driver default.
    features = "--enable-features=SkipListAccountsWithoutGaiaCookies"
    if features not in argv:
        features = "--enable-features=CDPScreenshotNewSurface,SkipListAccountsWithoutGaiaCookies"
    expected = COMMON + (SHELL if headless else []) + REQUIRED + extra + profiles + [features]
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


def check_browser(pid, extra, headless, browser_version):
    try:
        raw = Path(f"/proc/{pid}/cmdline").read_bytes()
    except OSError as e:
        raise PolicyError("cannot read the browser arguments") from e
    verify(arguments(raw), extra, headless, browser_version)
