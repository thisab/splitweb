"""Click validation after the scroll (PROTOCOL.md 10.12 step 4, D-200; G10 A1-11), end to end
with tests/pages/stale.html: the page reacts to the click's scroll before the hit test; a
target no longer at the point, a page that scrolls itself or starts a navigation meanwhile,
and a target that changed kind are STALE and nothing else is clicked; the click is never
moved; a STALE result's diagnostics name elements and boxes only. Needs the Chromium sandbox;
run from server/ as the other tests (about a minute and a half)."""
import os
import re
import subprocess
import sys
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

from test_interaction import EndToEnd          # noqa: E402

DEEP = "ckind:link#3@900"       # the target link, centre at y 1100, scrolled to 900: viewport y 200
# mode: (outcome, the page the click must lead to or None, a page it must never lead to)
MODES = [("none", "NAVIGATED", "t=ok", None),
         ("shift", "STALE", None, "t=wrong"),
         ("transient", "NAVIGATED", "t=ok", None),
         ("busy", "NAVIGATED", "t=ok", None),
         ("rerender", "STALE", None, "t=ok"),
         ("cover", "STALE", None, "t=ok"),
         ("fight", "STALE", None, "t=wrong"),
         ("navigate", "STALE", "t=nav", "t=ok"),
         ("unlink", "STALE", None, "t=ok"),
         ("tcover", "STALE", None, "t=ok"),
         ("tcoverpe", "NAVIGATED", "t=ok", None)]


class StaleTest(EndToEnd):
    SERVER_ARGS = ["--late-recapture", "0"]
    stopped = False

    @classmethod
    def stop_server(cls):
        """Stops the browsing server and returns its log (checked as every class's is)."""
        time.sleep(2)
        cls.srv.terminate()
        try:
            log = cls.start + cls.srv.communicate(timeout=30)[0]
        except subprocess.TimeoutExpired:
            cls.srv.kill()
            log = cls.start + cls.srv.communicate()[0]
        cls.stopped = True
        cls.check_log(log)
        return log

    @classmethod
    def tearDownClass(cls):
        if not cls.stopped:
            return super().tearDownClass()
        cls.web.shutdown()
        cls.web.server_close()

    def test_after_scroll(self):
        acts = []
        for m, *_ in MODES:
            acts += [self.url(f"stale.html?m={m}"), "wait:4", DEEP]
        acts += [self.url("stale.html?m=none"), "ckind:link#1"]
        out = self.check(*acts)
        st = self.steps(out)
        steps = [v for k, v in st.items() if k.startswith(DEEP)]
        self.assertEqual(len(steps), len(MODES), out[-3000:])
        for i, ((m, want, to, never), lines) in enumerate(zip(MODES, steps)):
            res, docs = self.result(lines), self.docs(lines)
            self.assertTrue(res and res.startswith(f"RESULT {i + 1} {want}"), (m, res))
            if to:
                self.assertTrue(docs and f"result.html?{to}" in docs[0], (m, docs))
            if never:
                self.assertFalse(any(never in d for d in docs), (m, docs))
        top = self.result(st["ckind:link#1"])
        self.assertTrue(top.startswith(f"RESULT {len(MODES) + 1} NAVIGATED"), top)

        log = self.stop_server()
        ia = {}
        for n, text in re.findall(r"interaction (\d+): (.*)", log):
            ia.setdefault(int(n), []).append(text)
        j = {MODES[n - 1][0] if n <= len(MODES) else "top": "\n".join(v) for n, v in ia.items()}
        waited = [m for m, *_ in MODES if m != "navigate"]   # navigate: the document may go during the wait
        for m in waited:
            self.assertRegex(j[m], r"scrolled 900 px; the page (settled|still changing)", (m, j[m]))
        self.assertNotIn("scrolled", j["top"])                      # no scroll: no wait
        # the wait saw the page's reaction: 300 ms quiet after it, or the 1 s bound for the busy page
        settle = {m: int(re.search(r"(?:settled in|after) (\d+) ms", j[m]).group(1)) for m in waited}
        for m in ("shift", "transient", "cover", "rerender"):
            self.assertGreaterEqual(settle[m], 300, (m, settle[m]))
        self.assertGreaterEqual(settle["transient"], 440, settle)     # 150 ms change, then 300 ms quiet
        self.assertRegex(j["busy"], r"still changing after (9\d\d|1\d\d\d) ms")
        for m in waited:
            if m != "busy":
                self.assertLess(settle[m], 1300, (m, settle[m]))
        # the point clicked is the client's: viewport y 1100 - 900
        for m in ("none", "transient", "busy", "tcoverpe"):
            self.assertRegex(j[m], r"clicked at \d+(\.\d+)?,200\.0 \(viewport\)", (m, j[m]))
        for m in ("shift", "rerender", "cover", "fight", "navigate", "unlink", "tcover"):
            self.assertNotIn("clicked at", j[m], m)
        self.assertRegex(j["shift"], r"hit test: the target <a> is now at 0,1120 \d+x40 \(page px\), "
                                     r"0,20 px from the point")
        self.assertIn("found <a>, not related to the target", j["shift"])
        self.assertIn("stale: another element is at the point (a)", j["shift"])
        self.assertIn("stale: the element is gone", j["rerender"])
        self.assertRegex(j["cover"], r"found <div>, not related to the target, position fixed")
        self.assertRegex(j["tcover"], r"found <div>, not related to the target, position fixed, transparent")
        self.assertIn("stale: the page scrolled by itself during the checks", j["fight"])
        self.assertRegex(j["navigate"], r"the page started a navigation (during the wait after the scroll|during "
                                        r"the checks): nothing clicked|the page navigated during the checks")
        self.assertIn("stale: the element is of another kind", j["unlink"])
        for line in log.splitlines():
            if "hit test:" in line:
                self.assertNotIn("link", line.lower().replace("<a>", ""))   # no text of the page


if __name__ == "__main__":
    unittest.main()
