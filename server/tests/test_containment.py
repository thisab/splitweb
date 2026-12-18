"""D-205: Chromium gets the server's environment with a D-Bus session address that leads nowhere,
so it stays in the server's cgroup (RUNNING.md 5.8). The cgroup check is meaningful when the
tests run with a desktop session bus in the environment (DBUS_SESSION_BUS_ADDRESS set): that is
the case in which Chromium used to leave. Needs the Chromium sandbox (server/check_sandbox.py)."""
import os
import unittest

from browsing.chromium import NO_BUS, Browser, browser_env
from browsing.netguard import Policy


class Environment(unittest.TestCase):
    def test_only_the_bus_address_changes(self):
        base = {"HOME": "/h", "LANG": "de_DE.UTF-8", "TZ": "X", "DBUS_SESSION_BUS_ADDRESS": "unix:path=/run/bus"}
        env = browser_env(base)
        self.assertEqual(env["DBUS_SESSION_BUS_ADDRESS"], NO_BUS)
        self.assertEqual({k: v for k, v in env.items() if k != "DBUS_SESSION_BUS_ADDRESS"},
                         {k: v for k, v in base.items() if k != "DBUS_SESSION_BUS_ADDRESS"})

    def test_set_also_when_absent(self):
        # unset, libdbus would start a bus of its own when a display is set
        env = browser_env({"HOME": "/h"})
        self.assertEqual(env, {"HOME": "/h", "DBUS_SESSION_BUS_ADDRESS": NO_BUS})

    def test_the_address_cannot_exist(self):
        # nothing to create or clean up: the path's parent is a character device, not a directory
        path = NO_BUS.split("=", 1)[1]
        self.assertTrue(NO_BUS.startswith("unix:path=/"))
        import stat
        self.assertTrue(stat.S_ISCHR(os.stat(os.path.dirname(path)).st_mode))
        with self.assertRaises(NotADirectoryError):
            os.stat(path)


class Containment(unittest.TestCase):
    def test_chromium_stays_in_the_server_cgroup(self):
        own = open("/proc/self/cgroup").read().strip()
        b = Browser(Policy(), 320, 240)
        try:
            b.page.set_content("<p>containment</p>")
            procs = b.processes()
            self.assertTrue(procs)
            outside = [(t, p) for t, p in procs if open(f"/proc/{p}/cgroup").read().strip() != own]
            self.assertEqual(outside, [], "Chromium processes outside the server's cgroup")
            self.assertTrue(b.check_sandbox())
        finally:
            alive = b.close()
        self.assertEqual(alive, [])


if __name__ == "__main__":
    unittest.main()
