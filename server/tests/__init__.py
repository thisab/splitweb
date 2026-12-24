"""Which browser the tests run (D-204, D-235, D-238). Read once, before any test:

  SPLITWEB_TEST_SOURCE          pinned (default): Playwright's builds; system: the operating system's browser
  SPLITWEB_TEST_BROWSER         shell (default), headed or headless
  SPLITWEB_TEST_BROWSER_CONFIG  the --browser-config file; required with the system source, refused without it
  SPLITWEB_TEST_RECORD          a file that gets one JSON line for each browser launched
  SPLITWEB_TEST_REAL_XVFB       1: also the tests of a real X server (test_xserver.py)

A wrong value, an unknown SPLITWEB_TEST_ name or a system browser that cannot be used ends the run; one that
fails its qualification fails every test that needs a browser. Nothing falls back to another browser. Every
launch is checked against the request (browsersource.py). The system source runs as in service, with the
environment cleaned and the browser qualified, but reaches local pages only."""
import os
import sys
import unittest

ENV = dict(os.environ)          # as the tests were started: the system source removes most of it
_KNOWN = {"SPLITWEB_TEST_" + n for n in ("SOURCE", "BROWSER", "BROWSER_CONFIG", "RECORD", "REAL_XVFB")}
_unknown = sorted(k for k in ENV if k.startswith("SPLITWEB_TEST_") and k not in _KNOWN)
if _unknown:
    raise SystemExit(f"unknown test setting {', '.join(_unknown)} (known: {', '.join(sorted(_KNOWN))})")

SOURCE = ENV.get("SPLITWEB_TEST_SOURCE", "pinned")
BROWSER = ENV.get("SPLITWEB_TEST_BROWSER", "shell")
CONFIG = ENV.get("SPLITWEB_TEST_BROWSER_CONFIG")
if SOURCE not in ("pinned", "system"):
    raise SystemExit(f"SPLITWEB_TEST_SOURCE must be pinned or system, not {SOURCE!r}")
if BROWSER not in ("shell", "headed", "headless"):
    raise SystemExit(f"SPLITWEB_TEST_BROWSER must be shell, headed or headless, not {BROWSER!r}")
if (SOURCE == "system") != (CONFIG is not None):
    raise SystemExit("SPLITWEB_TEST_BROWSER_CONFIG is needed with SPLITWEB_TEST_SOURCE=system, and only then")

SERVER = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if SERVER not in sys.path:
    sys.path.insert(0, SERVER)
from tests import browsersource, ownhome  # noqa: E402

HOME = ownhome.enter()          # before anything that could store something (D-256)

RECORD = browsersource.start(SOURCE, BROWSER, CONFIG, ENV.get("SPLITWEB_TEST_RECORD"))
BROWSE = os.path.join(SERVER, "tests", "browse_checked.py")     # server/browse.py with the same checks


def browser_args(backend=BROWSER):
    """For every BROWSE the tests start."""
    return ["--test-record", RECORD, "--browser", backend] + (["--browser-config", CONFIG] if CONFIG else [])


BROWSER_ARGS = browser_args()
pinned_only = unittest.skipIf(SOURCE != "pinned", "about Playwright's own build")
