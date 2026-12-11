"""Placeholder reasons on the wire, session level (C2h h4; docs/c2/C2H-PLAN.md §7.2-§7.3).

The shared session core (swcore/session.py) runs in this process, behind a test session whose
pages are built here, so that faults are injected in the test and never in production code:
- UNAVAILABLE from a capture failure: the browsing pipeline's Bitmaps (browsing/bitmaps.py)
  with a fake pixel source that does not return one box (the failure Chromium's capture can
  have), no Chromium;
- UNAVAILABLE from the session's defensive fallback: a DRAW_IMAGE whose image is not among the
  page's images (session.py, Session.build);
- DECODING_FAILED after a scripted CLIENT_ERROR DECODE_FAILED;
- TOO_LARGE and CACHE_FULL as planner inputs, as the capture limits produce them.
Every stream is checked by the reference decoder (test_session_images.Client) and by the
placeholder diagnostics (refclient/splitweb/diag.py, decode.py --diag). Run from server/."""
import argparse
import copy
import os
import sys
import threading
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, "refclient"))
sys.path.insert(0, os.path.join(ROOT, "server"))
sys.path.insert(0, HERE)

from splitweb import diag  # noqa: E402
from splitweb import protocol as P  # noqa: E402
from swcore import imgplan as G  # noqa: E402
from swcore import imgsrc as S  # noqa: E402
from swcore import session as SS  # noqa: E402
from test_imgsrc import FakeSource, photo  # noqa: E402
from test_session_images import Client  # noqa: E402

BASE = "http://inject.invalid/"
FAIL_BOX = (10, 10, 60, 40)          # the box the fake source does not return
OK_BOX = (200, 100, 300, 180)


def header(objs):
    for i, o in enumerate(objs):
        o.update(object_id=i + 1, parent_id=0, paint_order=i, header_flags=0, clip=None)
    return objs


def draw(key, x, y, w, h):
    return {"op": P.DRAW_IMAGE, "image_id": key, "dest": (x * 64, y * 64, w * 64, h * 64)}


class InjectSession(SS.Session):
    """Pages built by the test; capture through browsing.bitmaps with a failing source."""

    def resolve(self, typed):
        return (typed, typed) if typed.startswith(BASE) else None

    def after_hello(self):
        self.store = S.CandidateStore(self.policy, self.limits)

    def page(self, key):
        name = key[len(BASE):]
        if name == "capture":
            return self.captured(fail={FAIL_BOX})
        if name == "fallback":
            objs = header([draw("never-captured", 0, 0, 80, 40),
                           {"op": P.DRAW_MASK, "image_id": "no-mask", "dest": (0, 64 * 50, 64 * 8, 64 * 8),
                            "color": (0, 0, 0)}])
            return SS.Page(key, b"fallback", 800 * 64, 600 * 64, (255, 255, 255), {}, {}, objs)
        if name == "matrix":
            page = self.captured(fail={FAIL_BOX})
            page.images["big"] = G.ImageIn("big", None, False, G.TOO_LARGE)
            page.images["full"] = G.ImageIn("full", None, False, G.CACHE_FULL)
            page.objects += header([draw("big", 0, 300, 100, 50), draw("full", 120, 300, 100, 50)])
            header(page.objects)
            return page
        return None

    def captured(self, fail):
        from browsing.bitmaps import Bitmaps
        src = FakeSource(photo(400, 300, 5), fail=fail)
        bm = Bitmaps(src, self.policy, self.limits, self.store, page_area=10 ** 9)
        objs = []
        for box in (OK_BOX, FAIL_BOX):
            x0, y0, x1, y1 = box
            bm.request("img", x0, y0, x1 - x0, y1 - y0, None, objs.append)
        images = bm.resolve()
        self.capture_stats = dict(bm.stats)
        return SS.Page(BASE, b"capture", 800 * 64, 600 * 64, (255, 255, 255), {}, dict(images),
                       header(objs))


class RecordingClient(Client):
    """The scripted client of test_session_images, keeping every byte it received."""

    @property
    def s(self):
        return self._s

    @s.setter
    def s(self, sock):
        self.raw = bytearray()
        self.diag_session = copy.deepcopy(self.sess)
        self._s = _Recorder(sock, self.raw)

    def events(self):
        return diag.diagnose(bytes(self.raw), self.diag_session)


class _Recorder:
    def __init__(self, sock, raw):
        self.sock, self.raw = sock, raw

    def recv(self, n):
        b = self.sock.recv(n)
        self.raw += b
        return b

    def sendall(self, b):
        self.sock.sendall(b)

    def close(self):
        self.sock.close()


class Placeholders(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        ap = argparse.ArgumentParser()
        SS.add_common_args(ap)
        a = ap.parse_args(["--plaintext", "--port", "0"])
        cls.srv = SS.Server(("127.0.0.1", 0), SS.Handler)
        cls.srv.args, cls.srv.lock, cls.srv.count, cls.srv.live = a, threading.Lock(), 0, 0
        cls.srv.session_class = InjectSession
        cls.port = cls.srv.server_address[1]
        cls.thread = threading.Thread(target=cls.srv.serve_forever, daemon=True)
        cls.thread.start()

    @classmethod
    def tearDownClass(cls):
        cls.srv.shutdown()
        cls.srv.server_close()
        cls.thread.join(30)

    def client(self, **kw):
        return RecordingClient(self.port, **kw)

    def placeholders(self, events, revision=None):
        return [(e["reason_name"], e["valid"]) for e in events if e["event"] == "placeholder"
                and (revision is None or e["revision"] == revision)]

    def test_capture_failure_is_unavailable(self):
        """Injected capture failure: the box the source did not return is IMAGE_PLACEHOLDER
        UNAVAILABLE on the wire, at the request's geometry; the captured box is registered."""
        c = self.client()
        d = c.go(BASE + "capture")
        self.assertEqual(d["placeholders"], ["UNAVAILABLE"])
        self.assertEqual(len(d["registered"]), 1)
        geo = [g for g in d["geometry"]]
        x0, y0, x1, y1 = FAIL_BOX
        self.assertIn((x0 * 64, y0 * 64, (x1 - x0) * 64, (y1 - y0) * 64), [g[5] for g in geo])
        c.check(self)
        ev = c.events()
        self.assertEqual(self.placeholders(ev), [("UNAVAILABLE", True)])
        self.assertEqual(ev[-1]["problems"], 0)

    def test_defensive_fallback(self):
        """A DRAW_IMAGE of an image the page does not have: UNAVAILABLE, never omitted
        (9.10.1); a DRAW_MASK without a mask is dropped, not replaced (9.9.2)."""
        c = self.client()
        d = c.go(BASE + "fallback")
        self.assertEqual(d["placeholders"], ["UNAVAILABLE"])
        self.assertEqual((d["registered"], d["draws"], d["masks"]), ([], [], []))
        c.check(self)
        ev = c.events()
        self.assertEqual(self.placeholders(ev), [("UNAVAILABLE", True)])
        self.assertEqual(ev[-1]["placeholders"]["UNAVAILABLE"], 1)

    def test_decode_failed_report(self):
        """Scripted CLIENT_ERROR DECODE_FAILED (12) for the captured image: from the next
        document on it is DECODING_FAILED."""
        c = self.client()
        d1 = c.go(BASE + "capture")
        bad = d1["draws"][0]
        self.assertEqual(c.report(12, bad), [])
        d2 = c.reload()
        self.assertEqual(sorted(d2["placeholders"]), ["DECODING_FAILED", "UNAVAILABLE"])
        self.assertIn(bad, d2["freed"])
        c.check(self)
        ev = c.events()
        self.assertEqual(sorted(self.placeholders(ev, d2["rev"])),
                         [("DECODING_FAILED", True), ("UNAVAILABLE", True)])

    def test_every_reason_in_one_session(self):
        """The coverage matrix of C2h §7.2 on one session: all four reasons, every one valid."""
        c = self.client()
        d1 = c.go(BASE + "matrix")
        self.assertEqual(sorted(d1["placeholders"]), ["CACHE_FULL", "TOO_LARGE", "UNAVAILABLE"])
        c.report(12, d1["draws"][0])
        d2 = c.reload()
        self.assertEqual(sorted(d2["placeholders"]),
                         ["CACHE_FULL", "DECODING_FAILED", "TOO_LARGE", "UNAVAILABLE"])
        c.check(self)
        ev = c.events()
        s = ev[-1]
        self.assertEqual(s["placeholders"], {"TOO_LARGE": 2, "CACHE_FULL": 2, "UNAVAILABLE": 2,
                                             "DECODING_FAILED": 1})
        self.assertEqual((s["invalid_placeholders"], s["problems"]), (0, 0))


if __name__ == "__main__":
    unittest.main()
