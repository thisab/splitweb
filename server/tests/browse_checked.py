"""server/browse.py as the tests start it (D-238): the same program and options, with every browser it launches
compared with the options and recorded (browsersource.py), and with the system source limited to local pages.

Usage: browse_checked.py --test-record FILE --browser {shell,headed,headless} [--browser-config FILE] [browse.py's options]"""
import argparse
import os
import sys

SERVER = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[0] = SERVER            # as for browse.py, not this directory
import browse  # noqa: E402


def load(name):
    """A module of the tests by path: importing the package "tests" would set up the tests' own process."""
    import importlib.util
    spec = importlib.util.spec_from_file_location(name, os.path.join(SERVER, "tests", name + ".py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


ap = argparse.ArgumentParser(add_help=False, allow_abbrev=False)
ap.add_argument("--test-record", required=True)
ap.add_argument("--browser", choices=("shell", "headed", "headless"), required=True)
ap.add_argument("--browser-config")
a, rest = ap.parse_known_args()
load("ownhome").check()          # the tests gave this process a home of its own
load("browsersource").install("system" if a.browser_config else "pinned", a.browser, a.test_record, always=True)
sys.argv = [browse.__file__, "--browser", a.browser] + (["--browser-config", a.browser_config] if a.browser_config else []) + rest
browse.main()
