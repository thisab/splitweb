"""HTTP diagnostics (P4, D-118): the main document's status and redirect chain are
logged, and each request's outcome distinguishes upstream HTTP answers (an error status,
an HTTP 200 with almost no content) from network failures and internal errors.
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


class HttpDiagnosticsTest(unittest.TestCase):
    def test_status_chain_outcome(self):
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
            actions = [f"go:{H}/redirect?to=/text.html", f"go:{H}/status/403",
                       f"go:{H}/almostempty.html", "go:http://10.0.0.1/"]
            r = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "synthetic", "check.py"),
                                "--port", str(sp), "--no-scroll"] + actions,
                               capture_output=True, text=True, timeout=120)
            out = r.stdout + r.stderr
            self.assertIn(" 0 problems", out, out[-3000:])
            docs = [u.replace(H, "") for u in re.findall(r"document \d+: (\S+)", out)]
            self.assertEqual(docs, ["/text.html", "/status/403", "/almostempty.html", "http://10.0.0.1/"])
        finally:
            srv.terminate()
            log = start + srv.communicate(timeout=30)[0]
            web.shutdown()
        self.assertRegex(log, r"main document: 302 \S+/redirect\?<\d+> -> 200 \S+/text\.html \(1 redirect\)")
        self.assertRegex(log, r"text\.html: outcome: HTTP 200, content")
        self.assertRegex(log, r"main document: 403 \S+/status/403")
        self.assertRegex(log, r"status/403: outcome: upstream error, HTTP 403")
        self.assertRegex(log, r"almostempty\.html: outcome: HTTP 200 with almost no content \(13 characters")
        self.assertIn("load failed (network)", log)
        self.assertNotIn("(internal)", log)


if __name__ == "__main__":
    unittest.main()
