"""D-205: Chromium gets the server's environment with a D-Bus session address that leads nowhere,
so it stays in the server's cgroup (RUNNING.md 5.8). The cgroup check is meaningful when the
tests run with a desktop session bus in the environment (DBUS_SESSION_BUS_ADDRESS set): that is
the case in which Chromium used to leave. Needs the Chromium sandbox (server/check_sandbox.py)."""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import tests  # noqa: E402,F401  the browser asked for, checked (D-238)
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


class HeadedEnvironment(unittest.TestCase):
    """D-206: the headed backend's environment is built, not inherited: no desktop variable
    reaches Chromium, both buses and the sound server lead nowhere (no X server or browser runs)."""

    def environment(self, host):
        from unittest import mock
        from browsing import chromium
        b = Browser.__new__(Browser)                # only environment() is exercised
        b.backend, b.home = "headed", "/private"
        b.xserver = mock.Mock()
        b.xserver.xauthority = "/private/Xauthority"
        b.xserver.env.return_value = {"DISPLAY": "/private/x11/X1", "XAUTHORITY": "/private/Xauthority"}
        with mock.patch.dict(os.environ, host, clear=True):
            return b.environment(), chromium

    def test_desktop_variables_do_not_pass(self):
        host = {"HOME": "/h", "PATH": "/usr/bin", "LANG": "de_DE.UTF-8", "TZ": "Europe/Berlin",
                "DISPLAY": ":0", "XAUTHORITY": "/h/.Xauthority", "WAYLAND_DISPLAY": "wayland-0",
                "XDG_RUNTIME_DIR": "/run/user/1", "XDG_CONFIG_HOME": "/h/.config", "XDG_SESSION_TYPE": "wayland",
                "DBUS_SESSION_BUS_ADDRESS": "unix:path=/run/user/1/bus",
                "DBUS_SYSTEM_BUS_ADDRESS": "unix:path=/run/dbus/system_bus_socket",
                "PULSE_SERVER": "unix:/run/user/1/pulse/native", "SSH_AUTH_SOCK": "/tmp/agent",
                "FONTCONFIG_FILE": "/f/fonts.conf"}
        env, chromium = self.environment(host)
        self.assertLessEqual(set(env), chromium.OWN_ENV)
        self.assertEqual(env["DISPLAY"], "/private/x11/X1")
        self.assertEqual(env["XAUTHORITY"], "/private/Xauthority")
        self.assertEqual(env["DBUS_SESSION_BUS_ADDRESS"], NO_BUS)
        self.assertEqual(env["DBUS_SYSTEM_BUS_ADDRESS"], NO_BUS)
        self.assertEqual(env["PULSE_SERVER"], chromium.NO_PULSE)
        self.assertEqual((env["LANG"], env["TZ"]), ("C.UTF-8", "UTC"))
        self.assertEqual((env["HOME"], env["PATH"]), ("/private/home", "/usr/bin:/bin"))       # never the user's own (D-264)
        self.assertEqual(env["FONTCONFIG_FILE"], "/f/fonts.conf")
        for k in ("WAYLAND_DISPLAY", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "XDG_SESSION_TYPE", "SSH_AUTH_SOCK"):
            self.assertNotIn(k, env)

    def test_a_display_with_a_colon_is_refused(self):
        from unittest import mock
        from browsing.chromium import BackendError
        b = Browser.__new__(Browser)
        b.backend, b.home = "headed", "/private"
        b.xserver = mock.Mock()
        b.xserver.xauthority = "/p/Xauthority"
        b.xserver.env.return_value = {"DISPLAY": ":1", "XAUTHORITY": "/p/Xauthority"}
        with self.assertRaises(BackendError):
            b.environment()

    def test_the_x11_only_flags(self):
        from browsing import chromium
        for f in ("--ozone-platform=x11", "--mute-audio", "--hide-scrollbars"):
            self.assertIn(f, chromium.HEADED_ARGS)
        self.assertTrue(chromium.NO_PULSE.startswith("unix:/dev/null/"))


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
