"""Test-only backend selection (D-204): SPLITWEB_TEST_BROWSER=headed runs the Chromium tests with
the full build in a private X server; unset or "shell", the headless shell (the default)."""
import os

BROWSER = os.environ.get("SPLITWEB_TEST_BROWSER", "shell")
if BROWSER not in ("shell", "headed"):
    raise SystemExit(f"SPLITWEB_TEST_BROWSER must be shell or headed, not {BROWSER!r}")
BROWSER_ARGS = ["--browser", BROWSER]       # appended to every server/browse.py the tests start
if BROWSER != "shell":                      # Browsers the tests create in their own process
    from browsing import chromium
    chromium.DEFAULT_BACKEND = BROWSER
