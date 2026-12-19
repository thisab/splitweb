"""Scroll position (PROTOCOL.md 10.9, D-115) end to end, checked by the reference decoder
(0 problems) and its clamped position: the synthetic server's sections page, and the
browsing server on a local page (tests/pages/anchors.html; needs the Chromium sandbox, no
ulimit -v). A client that does not offer SCROLL_POSITION receives no SCROLL_TO. Run from
server/."""
import os
import re
import socket
import subprocess
import sys
import unittest

from tests import BROWSER_ARGS

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "client-win32", "tests"))      # the 0.4 scenes
sys.path.insert(0, os.path.join(ROOT, "refclient"))
CHECK = os.path.join(ROOT, "tools", "synthetic", "check.py")


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def start(args):
    srv = subprocess.Popen([sys.executable] + args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           text=True)
    out = ""
    while "listening" not in out.splitlines()[-1:][0] if out else True:
        line = srv.stdout.readline()
        out += line
        if not line and srv.poll() is not None:
            raise AssertionError("the server exited before listening:\n" + out)
    return srv


def answers(out):
    """[(action, [lines])] of a check.py run."""
    res = []
    for line in out.splitlines():
        if line.startswith("  ") and res:
            res[-1][1].append(line.strip())
        elif not line.startswith("  "):
            res.append((line, []))
    return res


def run(port, *actions, no_scroll=False):
    r = subprocess.run([sys.executable, CHECK, "--port", str(port)] + (["--no-scroll"] if no_scroll else [])
                       + list(actions), capture_output=True, text=True, timeout=240)
    out = r.stdout + r.stderr
    if " 0 problems" not in out:
        raise AssertionError(out[-3000:])
    return dict((i, a) for i, a in enumerate(answers(out)))


def summary(lines):
    """One word per answer: doc, initial, fragment, url-only; and the final position."""
    kinds = []
    for t in lines:
        if t.startswith("document "):
            kinds.append("doc")
        elif t.startswith("SCROLL_TO INITIAL"):
            kinds.append("initial")
        elif t.startswith("SCROLL_TO FRAGMENT"):
            kinds.append("url-only" if " URL_ONLY" in t else "fragment")
    pos = [t for t in lines if t.startswith("position ")]
    return kinds, (tuple(int(v) for v in re.findall(r"\d+", pos[-1])) if pos else None)


class SyntheticScrollTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        import gen_scenes as GS
        GS.scene_sections()
        cls.links = {k: (x + w / 2, y + h / 2) for k, (x, y, w, h) in GS.SECTION_LINKS.items()}
        cls.port = free_port()
        cls.srv = start([os.path.join(ROOT, "tools", "synthetic", "server.py"), "--plaintext",
                         "--port", str(cls.port)])

    @classmethod
    def tearDownClass(cls):
        cls.srv.terminate()
        cls.srv.communicate(timeout=10)

    def click(self, label):
        x, y = self.links[label]
        return f"click:{x:g},{y:g}"

    def test_initial_fragments_history_clamp(self):
        a = run(self.port, "go:scene.invalid/sections#s3", self.click("To section 4"),
                self.click("Missing target"), "back", "back", "forward",
                "go:http://scene.invalid/sections#end", "go:scene.invalid/sections#end",
                "resize:640x300", "go:scene.invalid/sections#TOP", "go:scene.invalid/rects", "back")
        got = [summary(a[i][1]) for i in range(1, 13)]
        self.assertEqual(got, [
            (["doc", "initial"], (0, 1520)),        # opened at its target
            (["fragment"], (0, 2080)),              # a link to another fragment: no document
            (["url-only"], (0, 2080)),              # no target: the address only
            (["fragment"], (0, 2080)),              # back
            (["fragment"], (0, 1520)),              # back
            (["fragment"], (0, 2080)),              # forward
            (["fragment"], (0, 2800)),              # clamped: 3150 > 3200 - 400
            (["fragment"], (0, 2800)),              # the fragment shown: scrolled to again
            (["doc", "initial"], (0, 2900)),        # a new layout at the new size, clamped again
            (["fragment"], (0, 0)),                 # "top", in any case
            (["doc"], (0, 0)),                      # another document starts at its top
            (["doc"], (0, 0))])                     # back: #TOP opens at the top, no INITIAL

    def test_without_the_feature(self):
        a = run(self.port, "go:scene.invalid/sections#s3", self.click("To section 4"), "back",
                no_scroll=True)
        got = [summary(a[i][1]) for i in range(1, 4)]
        self.assertEqual(got, [(["doc"], (0, 0))] * 3)


class BrowseScrollTest(unittest.TestCase):
    maxDiff = None

    def test_browsing_server(self):
        import pagesrv
        web = pagesrv.start()
        wp, sp = web.server_address[1], free_port()
        H = f"127.0.0.1:{wp}"
        srv = start([os.path.join(ROOT, "server", "browse.py"), "--plaintext", *BROWSER_ARGS, "--port", str(sp),
                     "--allow-test-origin", H])
        try:
            a = run(sp, f"go:http://{H}/anchors.html#named", "click:20,20", "click:20,140", "back",
                    f"go:http://{H}/anchors.html#caf%C3%A9", "click:20,80", "click:20,170",
                    "click:320,20", "back")
            got = [summary(a[i][1]) for i in range(1, 10)]
            n = run(sp, f"go:http://{H}/anchors.html#deep", "click:20,170", no_scroll=True)
            plain = [summary(n[i][1]) for i in range(1, 3)]
        finally:
            srv.terminate()
            log = srv.communicate(timeout=60)[0]
            web.shutdown()
            web.server_close()
        self.assertNotIn("internal error", log)
        self.assertEqual(got, [
            (["doc", "initial"], (0, 1300)),        # <a name>
            (["fragment"], (0, 900)),               # the first element with the id
            (["url-only"], (0, 900)),               # #missing
            (["fragment"], (0, 900)),               # back
            (["fragment"], (0, 2100)),              # percent-encoded id
            (["fragment"], (0, 1700)),              # an empty span: the next box
            (["fragment"], (0, 2600)),              # #end, clamped to 3000 - 400
            (["doc"], (0, 0)),                      # another page
            (["doc", "initial"], (0, 2600))])       # back: loaded again at its fragment
        self.assertEqual(plain, [(["doc"], (0, 0)), (["doc"], (0, 0))])


if __name__ == "__main__":
    unittest.main()
