"""Interaction (protocol 0.5, feature 13; PROTOCOL.md 9.5, 10.10 to 10.13; D-194).

Unit tests of the server's helpers, then end to end: server/browse.py with the local pages
of server/tests/pages, driven by the scripted client (tools/synthetic/check.py
--interaction), whose reference stream check must report 0 problems. Needs the Chromium
sandbox (no ulimit -v). Run from server/ as the other tests; the end-to-end classes take
about a minute each."""
import os
import re
import socket
import subprocess
import sys
import time
import unittest
import zlib

from tests import BROWSER_ARGS

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

# what the tests type; none of it may appear in the server's log (10.12 step 8)
TYPED = ["world", "abc", "zzz", "hello", "xxxxxxxx", "gsearch", "plainbox", "spabox", "oneline", "refbox"]


class HelperTest(unittest.TestCase):
    def test_field_text(self):
        from browsing.convert import field_text, RF_LOSSY, RF_TRUNCATED
        self.assertEqual(field_text("plain", False, 16384), (b"plain", 0))
        self.assertEqual(field_text("a\nb", True, 16384), (b"a\r\nb", 0))
        self.assertEqual(field_text("a\r\nb\rc", True, 16384), (b"a\r\nb\r\nc", 0))
        self.assertEqual(field_text("a\nb", False, 16384), (b"a b", RF_LOSSY))
        self.assertEqual(field_text("tab\there", False, 16384), (b"tab here", RF_LOSSY))
        self.assertEqual(field_text("café € 中", False, 16384), (b"caf\xe9 \x80 ?", RF_LOSSY))
        self.assertEqual(field_text("x" * 1025, False, 16384), (b"x" * 1024, RF_TRUNCATED))
        # a CR LF pair is never split by the cut
        t, f = field_text("x" * 1023 + "\n", True, 16384)
        self.assertEqual((t, f), (b"x" * 1023, RF_TRUNCATED))
        # the document's total: what is left of it
        self.assertEqual(field_text("abcdef", False, 3), (b"abc", RF_TRUNCATED))
        self.assertEqual(field_text("abcdef", False, 0), (b"", RF_TRUNCATED))

    def test_value_key(self):
        """The whole-value key is the CRC-32 of the UTF-16 code units, as INTERACT_JS computes it
        (also for a lone surrogate, which JavaScript strings may hold)."""
        from browsing.convert import value_key
        v = "aé中\U0001F600\ud800"
        self.assertEqual(value_key(v), [len(v), zlib.crc32(v.encode("utf-16-le", "surrogatepass"))])
        self.assertNotEqual(value_key("ab"), value_key("ba"))

    def test_targets(self):
        """One value per element of a page load, never reused within the session."""
        from browsing.convert import Targets
        t = Targets()
        t.page_load(("f", "l1"))
        a, b = t.of(100), t.of(200)
        self.assertEqual((a, b, t.of(100)), (1, 2, 1))
        t.page_load(("f", "l1"))
        self.assertEqual(t.of(200), 2)
        t.page_load(("f", "l2"))
        self.assertEqual(t.of(100), 3)          # the same backend id in a new load: a new value

    def test_redact(self):
        from swcore.session import redact
        self.assertEqual(redact("document 3 http://h/p?q=secret: 5 objects"), "document 3 http://h/p?<9> 5 objects")
        self.assertEqual(redact("go https://h/a#frag x"), "go https://h/a#<4> x")
        self.assertEqual(redact("cannot open host.example/s?x=1"), "cannot open host.example/s?<3>")
        self.assertEqual(redact("nothing received? ok #3"), "nothing received? ok #3")


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class EndToEnd(unittest.TestCase):
    """One browsing server for the class (SERVER_ARGS), the page server, and a check.py run
    per call of check()."""
    SERVER_ARGS = []

    @classmethod
    def setUpClass(cls):
        import pagesrv
        cls.web = pagesrv.start()
        cls.wp, cls.sp = cls.web.server_address[1], free_port()
        cls.srv = subprocess.Popen([sys.executable, os.path.join(ROOT, "server", "browse.py"), "--plaintext", *BROWSER_ARGS,
                                    "--port", str(cls.sp), "--allow-test-origin", f"127.0.0.1:{cls.wp}"]
                                   + cls.SERVER_ARGS, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        cls.start = ""
        deadline = time.monotonic() + 60
        line = ""
        while "listening" not in line and time.monotonic() < deadline:
            line = cls.srv.stdout.readline()
            cls.start += line
            if not line and cls.srv.poll() is not None:
                raise RuntimeError("the server exited before listening:\n" + cls.start)

    @classmethod
    def tearDownClass(cls):
        time.sleep(2)               # the last session closes its browser
        cls.srv.terminate()
        try:
            log = cls.start + cls.srv.communicate(timeout=30)[0]
        except subprocess.TimeoutExpired:
            cls.srv.kill()
            log = cls.start + cls.srv.communicate()[0]
        cls.web.shutdown()
        cls.web.server_close()
        cls.check_log(log)

    @classmethod
    def check_log(cls, log):
        # 10.12 step 8: no entered text, no field value, no URL query or fragment
        for t in TYPED + ["hidden-value", "secret-pw", "changed by focus", "line one"]:
            assert t not in log, f"{t!r} in the server log"
        for m in re.finditer(r"https?://\S+", log):
            assert not re.search(r"[?#][^<]", m.group(0)), f"a query or fragment in the log: {m.group(0)}"
        assert "internal error" not in log, log[-3000:]
        assert "processes still alive" not in log

    def url(self, page):
        return f"go:http://127.0.0.1:{self.wp}/{page}"

    def check(self, *acts, interaction=True, problems=0):
        r = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "synthetic", "check.py"),
                            "--port", str(self.sp)] + (["--interaction"] if interaction else []) + list(acts),
                           capture_output=True, text=True, timeout=240)
        out = r.stdout + r.stderr
        self.assertIn(f" {problems} problems", out, out[-4000:])
        return out

    @staticmethod
    def steps(out):
        """{action: its lines}, in order (an action repeated gets a numbered key)."""
        res, cur = {}, None
        for line in out.splitlines():
            if line and not line.startswith(" "):
                cur = line if line not in res else f"{line} #{sum(1 for k in res if k.startswith(line))}"
                res[cur] = []
            elif cur is not None:
                res[cur].append(line.strip())
        return res

    def result(self, lines):
        return next((ln for ln in lines if ln.startswith("RESULT ")), None)

    def docs(self, lines):
        return [ln for ln in lines if ln.startswith("document ")]


class FormsTest(EndToEnd):
    SERVER_ARGS = ["--late-recapture", "0"]

    def test_forms(self):
        """Regions and flags of a form; a checkbox, a script button and a button that does
        nothing; text with SUBMIT on a GET form, then BACK; a password field refused."""
        st = self.steps(self.check(self.url("forms.html"), "ckind:checkbox#1", "ckind:button#3",
                                   "ckind:button#2", "type:3=abc", "type:1=world!", "back"))
        first = st[self.url("forms.html")]
        # the checkbox and the radio buttons are inside labels with text: each label has a region
        # of its control's kind (D-225), before its control's
        for want in ("region 3 CHECKBOX []", "region 4 CHECKBOX []", "region 5 CHECKBOX [CHECKED, RADIO]",
                     "region 6 CHECKBOX [CHECKED, RADIO]", "region 7 CHECKBOX [RADIO]", "region 8 CHECKBOX [RADIO]",
                     "region 10 BUTTON [SUBMIT]", "region 11 BUTTON []", "region 12 BUTTON []",
                     f"region 1 TEXT_INPUT [] value 5 bytes crc {zlib.crc32(b'hello'):08x}",
                     f"region 2 TEXT_INPUT [MULTILINE] value 18 bytes crc {zlib.crc32(b'line one' + bytes([13, 10]) + b'line two'):08x}",
                     f"region 9 TEXT_INPUT [PASSWORD] value 0 bytes crc {zlib.crc32(b''):08x}"):
            self.assertIn(want, first)
        self.assertEqual(sum(1 for ln in first if ln.startswith("region ")), 12)  # not disabled, not read-only
        cb = st["ckind:checkbox#1"]         # the label "Check me": the browser checks its checkbox
        self.assertIn("region 3 CHECKBOX [CHECKED]", cb)
        self.assertIn("region 4 CHECKBOX [CHECKED]", cb)
        self.assertTrue(self.docs(cb)[0].endswith("flags 4 cost " + self.docs(cb)[0].split()[-1]))
        self.assertTrue(any(ln.startswith("SCROLL_TO RESTORE") for ln in cb))
        self.assertTrue(self.result(cb).startswith("RESULT 1 REFRESHED"))
        self.assertTrue(self.result(st["ckind:button#3"]).startswith("RESULT 2 REFRESHED"))
        self.assertEqual(self.result(st["ckind:button#2"]), "RESULT 3 NO_CHANGE revision 3")
        self.assertFalse(self.docs(st["ckind:button#2"]))
        self.assertEqual(self.result(st["type:3=abc"]), "RESULT 4 REFUSED revision 3")
        sub = st["type:1=world!"]
        self.assertIn("/result.html?q=world", self.docs(sub)[0])
        self.assertIn(" flags 0 ", self.docs(sub)[0])
        self.assertEqual(self.result(sub), "RESULT 5 NAVIGATED revision 4")
        self.assertIn("forms.html 640x400 flags 0", self.docs(st["back"])[0])

    def test_fields(self):
        """Enter withheld when the field loses the focus (NOT_SUBMITTED); a value changed by the
        focus (STALE, nothing entered); 1024 bytes with Enter; an older revision of the same
        page load whose field did not change; 1025 bytes end the session."""
        st = self.steps(self.check(self.url("fields.html"), "type:1=abc!", "type:2=zzz", "type:3=x*1024!",
                                   "ckind:button#1", "type:4@prev=hello", "type:5=hello", "type:4=x*1025"))
        self.assertTrue(self.result(st["type:1=abc!"]).startswith("RESULT 1 REFRESHED NOT_SUBMITTED"))
        z = st["type:2=zzz"]
        self.assertTrue(self.result(z).startswith("RESULT 2 STALE"))
        self.assertIn(f"region 2 TEXT_INPUT [] value 16 bytes crc {zlib.crc32(b'changed by focus'):08x}", z)
        long_ = st["type:3=x*1024!"]
        self.assertTrue(self.result(long_).startswith("RESULT 3 REFRESHED revision"))
        self.assertIn(f"region 3 TEXT_INPUT [] value 1024 bytes crc {zlib.crc32(b'x' * 1024):08x}", long_)
        self.assertIn("region 7 CHECKBOX [CHECKED]", st["ckind:button#1"])
        old = st["type:4@prev=hello"]
        self.assertTrue(self.result(old).startswith("RESULT 5 REFRESHED"))
        self.assertIn(f"region 4 TEXT_INPUT [] value 5 bytes crc {zlib.crc32(b'hello'):08x}", old)
        self.assertTrue(self.result(st["type:5=hello"]).startswith("RESULT 6 REFUSED"))     # password
        self.assertIn("ERROR 1: text longer than 1024 bytes", st["type:4=x*1025"])

    def test_clicks(self):
        """Targets changed between the document and the click (removed, covered): STALE after a
        refresh; a click while scrolled, below a fixed header; a point outside the viewport;
        history.pushState; a link to a fragment; a link that opens a new window."""
        out = self.check(self.url("interact.html"), "wait:2", "iclick:20,72", "iclick:20,144", "back",
                         "wait:2", "iclick:20,108", "iclick:20,1760@1432", "iclick:20,1760",
                         "ckind:link#1", "ckind:link#2")
        st = self.steps(out)
        gone = st["iclick:20,72"]
        self.assertIn(" flags 4 ", self.docs(gone)[0])
        self.assertTrue(self.result(gone).startswith("RESULT 1 STALE"))
        push = st["iclick:20,144"]
        self.assertIn("interact.html?step=2", self.docs(push)[0])
        self.assertTrue(self.result(push).startswith("RESULT 2 REFRESHED"))
        self.assertIn("interact.html 640x", self.docs(st["back"])[0])
        covered = st["iclick:20,108"]
        self.assertTrue(self.result(covered).startswith("RESULT 3 STALE"))
        low = st["iclick:20,1760@1432"]
        self.assertTrue(self.result(low).startswith("RESULT 4 REFRESHED"))
        outside = st["iclick:20,1760"]
        self.assertFalse(self.docs(outside))
        self.assertTrue(self.result(outside).startswith("RESULT 5 STALE"))
        frag = st["ckind:link#1"]
        self.assertTrue(any(ln.startswith("SCROLL_TO FRAGMENT") and ln.endswith("applies to revision "
                            + frag[-1].split()[-1]) or "#bottom" in ln for ln in frag))
        self.assertTrue(self.result(frag).startswith("RESULT 6 NAVIGATED"))
        blank = st["ckind:link#2"]
        self.assertIn("/result.html 640x400 flags 0", self.docs(blank)[0])
        self.assertTrue(self.result(blank).startswith("RESULT 7 NAVIGATED"))

    def test_superseded_and_one_at_a_time(self):
        """A NAVIGATE while a slow submission is pending ends it with SUPERSEDED before the
        new document; a second interaction before the result is a violation."""
        st = self.steps(self.check(self.url("interact.html"), "_iclick:20,216", self.url("forms.html"),
                                   "_ckind:button#1", "ckind:button#2"))
        nav = st[self.url("forms.html")]
        self.assertTrue(nav[0].startswith("RESULT 1 SUPERSEDED"), nav)
        self.assertIn("forms.html 640x400 flags 0", self.docs(nav)[0])
        self.assertIn("ERROR 1: CLICK before the result of interaction 2 (10.11)", st["ckind:button#2"])

    def test_resize_waits(self):
        """RESIZE lays the same page load out again (SAME_PAGE); one received during an
        interaction waits for its result."""
        st = self.steps(self.check(self.url("forms.html"), "resize:800x500", "_ckind:checkbox#1",
                                   "resize:700x450", "wait:3"))
        self.assertIn("800x500 flags 4", self.docs(st["resize:800x500"])[0])
        lines = st["resize:700x450"] + st["wait:3"]
        order = [ln.split()[0] + (" " + ln.split()[2] if ln.startswith("document") else "")
                 for ln in lines if ln.startswith(("document", "RESULT"))]
        self.assertEqual([o.split()[0] for o in order], ["document", "RESULT", "document"], lines)
        self.assertIn("700x450 flags 4", [ln for ln in lines if ln.startswith("document")][1])

    def test_without_interaction(self):
        """A session without INTERACTION: links only, 0.4 clicks."""
        out = self.check(self.url("forms.html"), interaction=False)
        self.assertNotIn("region ", out)


class TextareaTest(EndToEnd):
    SERVER_ARGS = ["--late-recapture", "0"]

    def test_submit_multiline(self):
        """SUBMIT (Enter after the text) with a multi-line field when the text has no line break
        (D-200): a handler that submits the form navigates; a plain textarea gets the line break
        the key inserts, kept in its value, and reports the page as it is (REFRESHED); a handler
        that submits by script without navigating also gives REFRESHED; a line break in the text
        with SUBMIT is REFUSED; a single-line field submits as before."""
        st = self.steps(self.check(self.url("textarea.html"), "type:1=gsearch!", "back", "type:2=plainbox!",
                                   "type:3=spabox!", "type:3=ref\\nbox!", "type:3=refbox\\nx", "type:4=oneline!"))
        first = st[self.url("textarea.html")]
        kinds = [re.sub(r"^region \d+ ", "", ln) for ln in first if " TEXT_INPUT " in ln]
        self.assertEqual(kinds, ["TEXT_INPUT [MULTILINE] value 0 bytes crc 00000000"] * 3
                         + ["TEXT_INPUT [] value 0 bytes crc 00000000"], first)
        nav = st["type:1=gsearch!"]
        self.assertIn("/result.html?q=gsearch", self.docs(nav)[0])
        self.assertTrue(self.result(nav).startswith("RESULT 1 NAVIGATED"), nav)
        self.assertIn("textarea.html 640x400 flags 0", self.docs(st["back"])[0])
        plain = st["type:2=plainbox!"]
        self.assertTrue(self.result(plain).startswith("RESULT 2 REFRESHED"), plain)
        self.assertNotIn("NOT_SUBMITTED", self.result(plain))
        self.assertTrue(any(re.fullmatch(r"region \d+ TEXT_INPUT \[MULTILINE\] value 10 bytes crc "
                                         + f"{zlib.crc32(b'plainbox' + bytes([13, 10])):08x}", ln) for ln in plain), plain)
        spa = st["type:3=spabox!"]
        self.assertTrue(self.result(spa).startswith("RESULT 3 REFRESHED"), spa)
        self.assertNotIn("NOT_SUBMITTED", self.result(spa))
        self.assertFalse(any("/result.html" in ln for ln in self.docs(spa)))
        # Enter reached the page's handler (it shows a button), which kept the value as typed
        self.assertFalse(any(" BUTTON " in ln for ln in first), first)
        self.assertTrue(any(" BUTTON " in ln for ln in spa), spa)
        self.assertTrue(any(re.fullmatch(r"region \d+ TEXT_INPUT \[MULTILINE\] value 6 bytes crc "
                                         + f"{zlib.crc32(b'spabox'):08x}", ln) for ln in spa), spa)
        self.assertTrue(self.result(st["type:3=ref\\nbox!"]).startswith("RESULT 4 REFUSED"))
        self.assertTrue(self.result(st["type:3=refbox\\nx"]).startswith("RESULT 5 REFRESHED"))
        one = st["type:4=oneline!"]
        self.assertIn("/result.html?l=oneline", self.docs(one)[0])
        self.assertTrue(self.result(one).startswith("RESULT 6 NAVIGATED"), one)


class RecaptureTest(EndToEnd):
    SERVER_ARGS = []

    def test_late_recapture(self):
        """A page that adds content after its load gets exactly one refresh (SAME_PAGE, RESTORE);
        one that keeps changing also gets exactly one; a request cancels it."""
        st = self.steps(self.check(self.url("late.html"), "wait:7", self.url("churn.html"), "wait:9",
                                   self.url("late.html"), "_resize:640x400", "wait:6"))
        late = st["wait:7"]
        self.assertEqual(len(self.docs(late)), 1, late)
        self.assertIn(" flags 4 ", self.docs(late)[0])
        self.assertTrue(any(ln.startswith("SCROLL_TO RESTORE") for ln in late))
        churn = st["wait:9"]
        self.assertEqual(len(self.docs(churn)), 1, churn)
        # a RESIZE to the same size: no document of its own, and none from the recapture
        self.assertEqual(self.docs(st["wait:6"]), [])
