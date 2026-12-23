"""Images on refreshes and late recaptures, and the history diagnostics (D-200 items 5 and 6).

End to end: server/browse.py with the local pages of server/tests/pages, driven by the scripted
client (tools/synthetic/check.py), whose reference stream check must report 0 problems. Needs
the Chromium sandbox (no ulimit -v); run from server/ as the other tests, through the host's
Chromium serialisation when one applies:
  python -m unittest tests.test_refresh_images -v
SW_SERVER_DIR names another copy of the server directory to run (for measuring the behaviour
of an older tree against these checks); the default is this tree's.

- late-img.html: a click adds six images whose loading completes 0.6 to 1.85 s later. The refresh
  waits for them (light acquisition): no UNAVAILABLE placeholder, "N loading waited for" in the log.
- feed-click.html: an endless feed. The refresh makes no scroll pass: the page does not grow, and
  the interaction ends well within its deadline.
- BACK and FORWARD are logged with the history position (never an address), also when there is
  nowhere to go and for a fragment of the document shown; a BACK to another page loads it again
  with the full acquisition and its document line carries the placeholder counts."""
import ast
import os
import re
import socket
import subprocess
import sys
import threading
import time
import unittest

from tests import BROWSE, BROWSER, BROWSER_ARGS, ENV, SOURCE

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
# SW_SERVER_DIR: another tree's server, for comparisons; its launches are not checked
BROWSE_CMD = ([os.path.join(ENV["SW_SERVER_DIR"], "browse.py"), "--browser", BROWSER] if ENV.get("SW_SERVER_DIR")
              else [BROWSE, *BROWSER_ARGS])
if ENV.get("SW_SERVER_DIR") and SOURCE != "pinned":
    raise SystemExit("SW_SERVER_DIR is for the pinned source only")
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class RefreshImagesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        import pagesrv
        cls.web = pagesrv.start()
        cls.wp, cls.sp = cls.web.server_address[1], free_port()
        cls.srv = subprocess.Popen([sys.executable, *BROWSE_CMD, "--plaintext",
                                    "--port", str(cls.sp), "--allow-test-origin", f"127.0.0.1:{cls.wp}",
                                    "--late-recapture", "0"],
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        cls.lines, cls.lock = [], threading.Lock()
        cls.reader = threading.Thread(target=cls.read_log, daemon=True)
        cls.reader.start()
        cls.wait_log(r"listening", 0, 60)

    @classmethod
    def read_log(cls):
        for line in cls.srv.stdout:
            with cls.lock:
                cls.lines.append(line.rstrip("\n"))

    @classmethod
    def wait_log(cls, pattern, start, timeout=10):
        """The log lines from index start on, once one of them matches pattern."""
        end = time.monotonic() + timeout
        while True:
            with cls.lock:
                got = cls.lines[start:]
            if any(re.search(pattern, ln) for ln in got) or time.monotonic() > end:
                return got
            time.sleep(0.1)

    @classmethod
    def tearDownClass(cls):
        time.sleep(2)               # the last session closes its browser
        cls.srv.terminate()
        try:
            cls.srv.wait(timeout=30)
        except subprocess.TimeoutExpired:
            cls.srv.kill()
        cls.reader.join(5)
        cls.web.shutdown()
        cls.web.server_close()
        log = "\n".join(cls.lines)
        if ENV.get("SW_TEST_LOG"):
            print(log, file=sys.stderr)
        for m in re.finditer(r"https?://\S+", log):
            assert not re.search(r"[?#][^<]", m.group(0)), f"a query or fragment in the log: {m.group(0)}"
        assert "internal error" not in log, log[-3000:]
        assert "processes still alive" not in log

    def url(self, page):
        return f"go:http://127.0.0.1:{self.wp}/{page}"

    def check(self, *acts, interaction=True):
        """(the check's output split per action, the server's log lines of the run)."""
        with self.lock:
            start = len(self.lines)
        r = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "synthetic", "check.py"),
                            "--port", str(self.sp)] + (["--interaction"] if interaction else []) + list(acts),
                           capture_output=True, text=True, timeout=240)
        out = r.stdout + r.stderr
        self.assertIn(" 0 problems", out, out[-4000:])
        time.sleep(0.5)
        with self.lock:
            log = self.lines[start:]
        return self.steps(out), log

    @staticmethod
    def steps(out):
        res, cur = {}, None
        for line in out.splitlines():
            if line and not line.startswith(" "):
                cur = line if line not in res else f"{line} #{sum(1 for k in res if k.startswith(line))}"
                res[cur] = []
            elif cur is not None:
                res[cur].append(line.strip())
        return res

    @staticmethod
    def placeholders(lines):
        """{reason: count} of the last "images:" line of an action's output."""
        ln = [x for x in lines if x.startswith("images:")][-1]
        tail = ln.split("placeholders", 1)[1].strip()
        return {} if tail == "-" else {k: int(v) for k, v in (t.rsplit("x", 1) for t in tail.split())}

    @staticmethod
    def lazy(log, which):
        """The lazy-image summary of the which-th "captured again" line of the log."""
        return [ln for ln in log if "captured again:" in ln][which].split("lazy images", 1)[1]

    def test_refresh_waits_for_images(self):
        """A click reveals six images that complete 0.6 to 1.85 s later: the refresh holds them all."""
        st, log = self.check(self.url("late-img.html"), "ckind:button#1")
        step = st["ckind:button#1"]
        self.assertTrue(any(ln.startswith("RESULT 1 REFRESHED") for ln in step), step)
        got = self.placeholders(step)
        self.assertEqual(got, {}, f"UNAVAILABLE placeholders in the refresh: {got}")
        # six images registered by the refresh (the same photograph, one image)
        reg = [ln for ln in step if ln.startswith("images:")][-1]
        self.assertNotIn("registered -", reg)
        note = self.lazy(log, 0)
        m = re.search(r"(\d+) loading waited for \((\d+) ms\), no scroll pass, (\d+) unloaded at capture", note)
        self.assertTrue(m, note)
        self.assertGreaterEqual(int(m.group(1)), 1)                 # images were loading
        self.assertGreaterEqual(int(m.group(2)), 500)               # and the capture waited for them
        self.assertEqual(int(m.group(3)), 0)
        self.assertEqual(len([ln for ln in log if "captured again:" in ln]), 1)     # acquired once

    def test_feed_not_extended(self):
        """An endless feed: the refresh makes no scroll pass, the page keeps its height, and the
        interaction ends within the deadline."""
        st, log = self.check(self.url("feed-click.html"), "ckind:button#1")
        load = [ln for ln in st[self.url("feed-click.html")] if ln.startswith("document ")][0]
        step = st["ckind:button#1"]
        self.assertTrue(any(ln.startswith("RESULT 1 REFRESHED") for ln in step), step)
        refreshed = [ln for ln in step if ln.startswith("document ")][0]
        # "document N url WxH flags F cost C": the same size, the load's pass having run the batches it ran
        size = lambda ln: re.search(r" (\d+x\d+) flags", ln).group(1)
        self.assertEqual(size(refreshed), size(load))
        again = [ln for ln in log if "captured again:" in ln]
        self.assertEqual(len(again), 1)
        self.assertIn("no scroll pass", self.lazy(log, 0))
        # the load's own acquisition made its pass, which followed the page to the height it had
        loaded = [ln for ln in log if "lazy images" in ln and "captured again" not in ln]
        self.assertEqual(len(loaded), 1)
        self.assertRegex(loaded[0], r"lazy images \d+ made eager, scroll pass \d+ steps")
        # the refresh holds as many objects as the load's document: the feed was not extended
        objs = [int(m.group(1)) for ln in log for m in [re.search(r"\] document \d+ \S+: (\d+) objects", ln)] if m]
        self.assertEqual(len(objs), 2)
        self.assertEqual(objs[0], objs[1])
        took = [float(m.group(1)) for ln in log for m in [re.search(r"interaction 1: .*?([\d.]+) s after receipt", ln)] if m]
        self.assertTrue(took and took[0] < 20, took)

    def test_back_forward_log(self):
        """BACK and FORWARD with the history position, nowhere to go, a fragment of the document
        shown, and a BACK that loads a page again with the acquisition."""
        a, b, c = self.url("feed-click.html"), self.url("anchors.html"), self.url("anchors.html") + "#deep"
        st, log = self.check(a, b, c, "back", "back", "forward", "forward", "_forward", "wait:1",
                             "back", "back", "_back", "wait:1", interaction=False)
        text = "\n".join(log)
        moves = re.findall(r"(BACK|FORWARD)(?: to entry (\d+) of (\d+)(?: \(a fragment[^)]*\))?|: no (?:earlier|later) entry[^;]*; nothing done)",
                           text)
        self.assertEqual([(m[0], m[1], m[2]) for m in moves],
                         [("BACK", "2", "3"), ("BACK", "1", "3"), ("FORWARD", "2", "3"), ("FORWARD", "3", "3"),
                          ("FORWARD", "", ""), ("BACK", "2", "3"), ("BACK", "1", "3"), ("BACK", "", "")], text)
        frag = r" \(a fragment of the document shown: no load\)"
        self.assertEqual(len(re.findall(r"BACK to entry 2 of 3" + frag, text)), 2)
        self.assertEqual(len(re.findall(r"FORWARD to entry 3 of 3" + frag, text)), 1)
        self.assertEqual(len(re.findall(r"(?:BACK|FORWARD) to entry \d of 3\n", text + "\n")), 3)   # loads
        self.assertIn("BACK: no earlier entry (at entry 1 of 3); nothing done", text)
        self.assertIn("FORWARD: no later entry (at entry 3 of 3); nothing done", text)
        # the BACKs to entry 1 (the feed) load it again with the full acquisition (its scroll pass),
        # and every document's log line carries the placeholder counts
        loads = [ln for ln in log if "lazy images" in ln and "captured again" not in ln and "feed-click" in ln]
        self.assertEqual(len(loads), 3, loads)
        for ln in loads:
            self.assertRegex(ln, r"lazy images \d+ made eager, scroll pass \d+ steps")
        docs = [ln for ln in log if re.search(r"\] document \d+ ", ln)]
        self.assertEqual(len(docs), 5)
        for ln in docs:
            self.assertRegex(ln, r"'placeholders': \{[^}]*\}", ln)
        self.assertEqual([self.placeholders_of(ln) for ln in docs if "feed-click" in ln], [{"UNAVAILABLE": 10}] * 3)

    @staticmethod
    def placeholders_of(doc_line):
        m = re.search(r"'placeholders': (\{[^}]*\})", doc_line)
        return ast.literal_eval(m.group(1))


if __name__ == "__main__":
    unittest.main()
