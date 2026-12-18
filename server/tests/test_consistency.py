"""Capture consistency (P3, D-118): a page whose layout moves while its bitmaps are
captured (here: the viewport capture scrolls to the image, and the page inserts a block
above it on its first scroll or resize) is captured once more; the second capture is stable and shown.
Through server/browse.py and the reference checker (0 problems). Local pages only
(tests/pagesrv.py); needs the Chromium sandbox (no ulimit -v). Run from server/."""
import os
import re
import subprocess
import sys
import unittest

from tests import BROWSER_ARGS

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)

from test_navigation import free_port  # noqa: E402


class ConsistencyTest(unittest.TestCase):
    def test_recapture_when_layout_moves(self):
        import pagesrv
        web = pagesrv.start()
        wp, sp = web.server_address[1], free_port()
        srv = subprocess.Popen([sys.executable, os.path.join(ROOT, "server", "browse.py"), "--plaintext", *BROWSER_ARGS,
                                "--port", str(sp), "--allow-test-origin", f"127.0.0.1:{wp}"],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        H = f"http://127.0.0.1:{wp}"
        try:
            line, start = "", ""
            while "listening" not in line:
                line = srv.stdout.readline()
                start += line
                if not line and srv.poll() is not None:
                    self.fail("the server exited before listening:\n" + start)
            r = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "synthetic", "check.py"),
                                "--port", str(sp), "--no-scroll", f"go:{H}/shift.html", f"go:{H}/boxes.html"],
                               capture_output=True, text=True, timeout=120)
            out = r.stdout + r.stderr
            self.assertIn(" 0 problems", out, out[-3000:])
            docs = [u.replace(H, "") for u in re.findall(r"document \d+: (\S+)", out)]
            self.assertEqual(docs, ["/shift.html", "/boxes.html"])
        finally:
            srv.terminate()
            log = start + srv.communicate(timeout=30)[0]
            web.shutdown()
        self.assertEqual(log.count("layout changed during the capture"), 1, log[-3000:])
        self.assertNotIn("layout changed again", log)
        self.assertIn("captured again (the layout changed)", log)
        # the shift page's bitmap owners were verified in both captures (D-191 R1)
        self.assertGreaterEqual(log.count("owners verified"), 2)


if __name__ == "__main__":
    unittest.main()
