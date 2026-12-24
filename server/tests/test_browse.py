"""End to end: server/browse.py with a local test origin, driven by the reference
checker (tools/synthetic/check.py), whose stream check must report 0 problems.
Needs the Chromium sandbox (no ulimit -v). Run from server/ as the other tests."""
import functools
import http.server
import os
import socket
import subprocess
import sys
import threading
import time
import unittest
from types import SimpleNamespace
from unittest.mock import Mock, patch

from tests import BROWSE, BROWSER_ARGS, SOURCE

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *a):
        pass


class BrowseTest(unittest.TestCase):
    def test_startup_statistics_on_owner_thread(self):
        from browse import BrowseSession
        s = BrowseSession(None, 1, SimpleNamespace(policy=None))
        s.vw, s.vh, s.features = 640, 480, []
        s.fonts_db = lambda: None
        s.face_info = s.policy = s.limits = s.strategy = None
        callers = []
        b = Mock(bpid=17, startup_ms=42)
        b.watcher.reason = None

        def memory():
            callers.append(threading.current_thread())
            return 2048

        b.memory_kib.side_effect = memory
        b.close.return_value = []
        with patch("browsing.chromium.Browser", return_value=b), patch("browse.log") as log:
            try:
                s.after_hello()
                self.assertEqual(callers, [s.worker])
                self.assertEqual(s.worker.browser_pid, b.bpid)
                log.assert_called_once_with(1, "Chromium started in 42 ms (viewport 640x480, 2 MB resident)")
            finally:
                s.worker.stop()

    def test_end_to_end(self):
        web = http.server.ThreadingHTTPServer(("127.0.0.1", 0),
                                              functools.partial(Quiet, directory=os.path.join(HERE, "pages")))
        threading.Thread(target=web.serve_forever, daemon=True).start()
        wp, sp = web.server_address[1], free_port()
        srv = subprocess.Popen([sys.executable, BROWSE, "--plaintext", *BROWSER_ARGS,
                                "--port", str(sp), "--allow-test-origin", f"127.0.0.1:{wp}"],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        try:
            line, start = "", ""
            deadline = time.monotonic() + 60
            while "listening" not in line and time.monotonic() < deadline:
                line = srv.stdout.readline()
                start += line
                if not line and srv.poll() is not None:
                    self.fail("the server exited before listening")
            for fmt, extra in (("rgb555", []), ("pal8", ["--document-budget", "1500"])):
                r = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "synthetic", "check.py"),
                                    "--port", str(sp), "--format", fmt] + extra +
                                   [f"go:127.0.0.1:{wp}/text.html",   # TLS to a plaintext server must fail
                                    f"go:http://127.0.0.1:{wp}/text.html", "resize:800x500",
                                    f"go:http://127.0.0.1:{wp}/boxes.html", "reload",
                                    "go:nosuch.invalid", "go:http://10.0.0.1/", "_go:ftp://x/", "ping:7", "back"],
                                   capture_output=True, text=True, timeout=180)
                out = r.stdout + r.stderr
                self.assertIn(" 0 problems", out, out[-3000:])
                self.assertEqual(r.returncode, 0, out[-3000:])
                self.assertIn(f"https://127.0.0.1:{wp}/text.html", out)
                self.assertIn(f"http://127.0.0.1:{wp}/text.html", out)
            time.sleep(3)       # the last session closes its browser
        finally:
            srv.terminate()
            log = start + srv.communicate(timeout=30)[0]
            web.shutdown()
        self.assertIn("system browser verified: " if SOURCE == "system" else "Chromium sandbox verified", log)
        # only local test pages open (D-235, D-238): in each of the two sessions the name (not
        # even resolved), the address, and the name again on "back" are refused
        self.assertEqual(log.count("load failed (network): refused: " + ("the address is not a public" if SOURCE == "system" else
                                                                         "this server runs the pinned test browser")), 6)
        self.assertEqual("PINNED TEST BROWSER" in log, SOURCE == "pinned")
        self.assertIn("ERROR 4", log)
        self.assertEqual(log.count("Chromium closed"), 2)
        self.assertNotIn("processes still alive", log)
        self.assertNotIn("internal error", log)


if __name__ == "__main__":
    unittest.main()
