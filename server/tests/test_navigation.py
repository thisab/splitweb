"""Phase 2 end to end (D-094): links, history, redirects, fragments, failed loads and STOP,
through server/browse.py and the reference checker (0 problems). The client does not
offer SCROLL_POSITION here, so a fragment of the document shown comes as a new document
(D-115; test_scroll covers the feature). Local pages only
(tests/pagesrv.py); needs the Chromium sandbox (no ulimit -v). Run from server/."""
import os
import re
import socket
import subprocess
import sys
import time
import unittest

from tests import BROWSER_ARGS

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class NavigationTest(unittest.TestCase):
    def test_history_links_stop(self):
        import pagesrv
        web = pagesrv.start()
        wp, sp = web.server_address[1], free_port()
        srv = subprocess.Popen([sys.executable, os.path.join(ROOT, "server", "browse.py"), "--plaintext", *BROWSER_ARGS,
                                "--port", str(sp), "--allow-test-origin", f"127.0.0.1:{wp}"],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        H = f"127.0.0.1:{wp}"
        try:
            line, start = "", ""
            while "listening" not in line:
                line = srv.stdout.readline()
                start += line
                if not line and srv.poll() is not None:
                    self.fail("the server exited before listening:\n" + start)
            actions = [f"go:http://{H}/links.html", "click:20,20", "back", "forward", "reload", "back",
                       "click:20,80", "_forward", "ping:1", "back", "click:310,170", "back",
                       f"go:http://{H}/links.html", "forward", "click:310,50", "back",
                       "_click:310,20", "wait:1", "stop", "ping:2", f"go:http://{H}/text.html", "back",
                       "_click:310,20", "wait:1", f"go:http://{H}/boxes.html", "wait:3",
                       "resize:800x500", "back", "click:20,20"]
            t0 = time.monotonic()
            r = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "synthetic", "check.py"),
                                "--port", str(sp), "--no-scroll"] + actions,
                               capture_output=True, text=True, timeout=240)
            elapsed = time.monotonic() - t0
            out = r.stdout + r.stderr
            self.assertIn(" 0 problems", out, out[-3000:])
            docs = [u.replace(f"http://{H}", "") for u in re.findall(r"document \d+: (\S+)", out)]
            self.assertEqual(docs, [
                "/links.html", "/text.html",            # a link
                "/links.html", "/text.html",            # back, forward
                "/text.html", "/links.html",            # reload (no entry), back
                "/text.html",                           # a redirect: the effective URL
                "/links.html",                          # forward ignored (none after a new entry), back
                "/links.html#far", "/links.html",       # a fragment (no reload), back
                "/links.html", "/links.html#far",       # the same address: reloaded, no entry; forward
                "http://10.0.0.1/", "/links.html#far",  # refused: an error document entry; back
                "/text.html", "/links.html#far",        # STOP: nothing; then a new navigation; back
                "/boxes.html",                          # the abandoned slow load never arrives
                "/boxes.html", "/links.html#far",       # resize, back
                "/text.html"])                          # a click at the new width
            self.assertLess(elapsed, 60, "STOP and abandoned loads must not wait for the slow page")
            time.sleep(3)       # the session closes its browser
        finally:
            srv.terminate()
            log = start + srv.communicate(timeout=30)[0]
            web.shutdown()
        self.assertIn("STOP: abandoned", log)
        self.assertIn("fragment of the document shown, sent again", log)
        self.assertIn("the address shown, reloaded", log)
        self.assertNotIn("slow page", log)
        self.assertNotIn("internal error", log)
        self.assertEqual(log.count("Chromium closed"), 1)
        self.assertNotIn("processes still alive", log)


if __name__ == "__main__":
    unittest.main()
