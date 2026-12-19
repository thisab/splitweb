"""Deadlines and abandoned requests (P2, D-118): a page whose script never yields is
ended at its deadline with an error document, and after STOP without waiting for it; the
next request is served normally and nothing of the abandoned one is shown. Through
server/browse.py and the reference checker (0 problems). Local pages only
(tests/pagesrv.py); needs the Chromium sandbox (no ulimit -v). Run from server/."""
import os
import re
import subprocess
import sys
import time
import unittest

from tests import BROWSER_ARGS

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)

from test_navigation import free_port  # noqa: E402


class DeadlineTest(unittest.TestCase):
    def test_deadline_and_stop(self):
        import pagesrv
        web = pagesrv.start()
        wp, sp = web.server_address[1], free_port()
        srv = subprocess.Popen([sys.executable, os.path.join(ROOT, "server", "browse.py"), "--plaintext", *BROWSER_ARGS,
                                "--port", str(sp), "--allow-test-origin", f"127.0.0.1:{wp}",
                                "--page-deadline", "4"],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        H = f"127.0.0.1:{wp}"
        try:
            line, start = "", ""
            while "listening" not in line:
                line = srv.stdout.readline()
                start += line
                if not line and srv.poll() is not None:
                    self.fail("the server exited before listening:\n" + start)
            actions = [f"go:http://{H}/busy.html",              # ends at its deadline
                       f"go:http://{H}/text.html",              # served normally afterwards
                       f"_go:http://{H}/busy.html", "wait:2", "stop",  # abandoned while blocked
                       f"go:http://{H}/boxes.html"]
            t0 = time.monotonic()
            r = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "synthetic", "check.py"),
                                "--port", str(sp), "--no-scroll"] + actions,
                               capture_output=True, text=True, timeout=180)
            elapsed = time.monotonic() - t0
            out = r.stdout + r.stderr
            self.assertIn(" 0 problems", out, out[-3000:])
            docs = [u.replace(f"http://{H}", "") for u in re.findall(r"document \d+: (\S+)", out)]
            self.assertEqual(docs, ["/busy.html", "/text.html", "/boxes.html"], out[-3000:])
            self.assertLess(elapsed, 60, "a blocked page must not hold the session")
            time.sleep(3)
        finally:
            srv.terminate()
            log = start + srv.communicate(timeout=30)[0]
            web.shutdown()
        self.assertIn("deadline passed", log)
        self.assertIn("abandoned", log)
        self.assertEqual(log.count("watchdog:"), 2, log[-3000:])
        self.assertIn("capture: started", log)
        self.assertIn("load: started", log)
        self.assertNotIn("internal error", log)
        self.assertNotIn("Internal error", log)
        self.assertEqual(log.count("Chromium closed"), 1)
        self.assertNotIn("processes still alive", log)


if __name__ == "__main__":
    unittest.main()
